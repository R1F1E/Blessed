#!/usr/bin/env python3
"""Build and verify a Universal 2 installer. Signing only touches staging copies."""
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
PRODUCTS = ROOT / "build-universal/FjordAmp_artefacts/Release"
OUTPUT = ROOT / "Release"
PACKAGE_ID = "audio.borderlinepersonality.blessed"
BUNDLES = (
    ("standalone", "Blessed 独立版", "Standalone/Blessed.app", "/Applications/Borderline Personality"),
    ("au", "Audio Unit · Logic Pro / GarageBand", "AU/Blessed.component", "/Library/Audio/Plug-Ins/Components"),
    ("vst3", "VST3 · Cubase / Live / REAPER", "VST3/Blessed.vst3", "/Library/Audio/Plug-Ins/VST3"),
)


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def build(stage):
    app_id = os.getenv("BLESSED_SIGN_APP")
    installer_id = os.getenv("BLESSED_SIGN_INSTALLER")
    if bool(app_id) != bool(installer_id):
        raise SystemExit("Set both Developer ID identities or leave both unset for local builds.")
    run("cmake", "--workflow", "--preset", "mac-universal")
    info = PRODUCTS / "Standalone/Blessed.app/Contents/Info.plist"
    version = plistlib.loads(info.read_bytes())["CFBundleShortVersionString"]
    label = f"Blessed-{version}-macOS-Universal" + ("" if app_id else "-local")
    disk = stage / "disk"
    disk.mkdir()
    dist = ET.Element("installer-gui-script", minSpecVersion="2")
    ET.SubElement(dist, "title").text = f"Blessed {version}"
    ET.SubElement(dist, "options", customize="always", hostArchitectures="arm64,x86_64",
                  **{"require-scripts": "false"})
    ET.SubElement(dist, "domains", enable_anywhere="false", enable_currentUserHome="false",
                  enable_localSystem="true")
    check = ET.SubElement(dist, "volume-check")
    ET.SubElement(ET.SubElement(check, "allowed-os-versions"), "os-version", min="12.0")
    choices = ET.SubElement(dist, "choices-outline")

    def component(key, title, location, *args):
        identifier = f"{PACKAGE_ID}.{key}"
        name = f"{key}.pkg"
        run("pkgbuild", "--root", stage / key, "--identifier", identifier,
            "--version", version, "--install-location", location, "--ownership", "recommended",
            *args, stage / name)
        ET.SubElement(choices, "line", choice=key)
        choice = ET.SubElement(dist, "choice", id=key, title=title, start_selected="true")
        ET.SubElement(choice, "pkg-ref", id=identifier)
        ET.SubElement(dist, "pkg-ref", id=identifier, version=version).text = name

    for key, title, source, location in BUNDLES:
        src = PRODUCTS / source
        bundle = stage / key / src.name
        shutil.copytree(src, bundle, symlinks=True)
        arches = subprocess.check_output(["lipo", "-archs", bundle / "Contents/MacOS/Blessed"], text=True)
        if set(arches.split()) != {"arm64", "x86_64"}:
            raise SystemExit(f"Expected Universal 2 for {bundle}, got {arches}")
        if app_id:
            options = []
            if key == "standalone":
                entitlements = stage / "audio-input.plist"
                entitlements.write_bytes(plistlib.dumps({"com.apple.security.device.audio-input": True}))
                options = ["--entitlements", entitlements]
            run("codesign", "--force", "--options", "runtime", "--timestamp", *options, "--sign", app_id, bundle)
        run("codesign", "--verify", "--strict", "--all-architectures", bundle)
        # Avoid relocating an install into another copy (e.g. the build tree).
        plist = stage / f"{key}.plist"
        run("pkgbuild", "--analyze", "--root", stage / key, plist)
        entries = plistlib.loads(plist.read_bytes())
        for entry in entries:
            entry["BundleIsRelocatable"] = False
        plist.write_bytes(plistlib.dumps(entries))
        component(key, title, location, "--component-plist", plist)

    for group, pattern in (("WORM", "*.worm"), ("SHEEP", "Sheep*.blessed")):
        folder = stage / "presets" / group
        folder.mkdir(parents=True)
        files = sorted((ROOT / "Presets").glob(pattern))
        if not files:
            raise SystemExit(f"Missing {group} factory presets")
        for src in files:
            shutil.copyfile(src, folder / src.name)
    run(PRODUCTS.parents[1] / "FjordTests", "--presets", stage / "presets")
    component("presets", "WORM 与 SHEEP 出厂预设", "/Library/Audio/Presets/Borderline Personality/Blessed")
    manual = stage / "manual"
    manual.mkdir()
    for file in ["macOS.html", "WORM.png", "SHEEP.png"]:
        shutil.copyfile(ROOT / "docs" / file, manual / file)
    # Keep the offline manual self-contained when the optional presets are omitted.
    guide = (ROOT / "docs/guide.md").read_text(encoding="utf-8")
    guide = guide[guide.index("### 校准输入"):guide.index("[返回项目首页]")]
    guide = re.sub(r"\[([^\]]+)\]\(\.\./Presets/[^)]*\)", r"\1", guide)
    (manual / "guide.md").write_text("# Blessed · macOS\n\n[快速入门](macOS.html)\n\n" + guide, encoding="utf-8")
    component("manual", "快速入门和使用手册", "/Library/Documentation/Borderline Personality/Blessed")
    shutil.copyfile(manual / 'macOS.html', disk / '快速入门.html')
    xml = stage / "Distribution.xml"
    ET.ElementTree(dist).write(xml, encoding="utf-8", xml_declaration=True)
    package = disk / f"{label}.pkg"
    signing = ["--sign", installer_id, "--timestamp"] if installer_id else []
    run("productbuild", "--distribution", xml, "--package-path", stage, *signing, package)
    result = subprocess.check_output(["/usr/sbin/installer", "-showChoiceChangesXML", "-pkg", package,
                                      "-target", "/"])
    selected = {item["choiceIdentifier"] for item in plistlib.loads(result)
                if item["choiceAttribute"] == "selected" and item["attributeSetting"] == 1}
    if selected != {"standalone", "au", "vst3", "presets", "manual"}:
        raise SystemExit(f"Unexpected package selections: {selected}")
    image = stage / f"{label}.dmg"
    run("hdiutil", "create", "-format", "UDZO", "-fs", "HFS+", "-volname",
        f"Blessed {version}", "-srcfolder", disk, image)
    if app_id:
        run("codesign", "--timestamp", "--sign", app_id, image)
    run("hdiutil", "verify", image)
    for product in [package, image]:
        product.replace(OUTPUT / product.name)
        print(OUTPUT / product.name)


if __name__ == "__main__":
    OUTPUT.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUTPUT) as tmp:
        build(Path(tmp))
