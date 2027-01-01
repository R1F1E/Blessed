"""Check local Markdown links and HTML images against files tracked by Git."""
import posixpath
import re
import subprocess
from pathlib import Path
from urllib.parse import unquote, urlsplit


def main():
    files = subprocess.check_output(["git", "ls-files", "-z"]).decode().split("\0")
    paths = {Path(name) for name in files if name}
    targets = paths | {parent for path in paths for parent in path.parents}
    errors = []
    for doc in sorted(path for path in paths if path.suffix == ".md"):
        fenced = False
        for line_no, line in enumerate(doc.read_text(encoding="utf-8").splitlines(), 1):
            if line.lstrip().startswith(("```", "~~~")):
                fenced = not fenced
                continue
            if fenced:
                continue
            for match in re.finditer(r'\]\(([^)]+)\)|(?:href|src)="([^"]+)"', line):
                url = urlsplit(match[1] or match[2])
                if url.scheme or url.netloc or not url.path:
                    continue
                path = unquote(url.path)
                target = Path(path[1:]) if path.startswith("/") else doc.parent / path
                if Path(posixpath.normpath(target.as_posix())) not in targets:
                    errors.append(f"{doc}:{line_no}: missing link target {path}")
    if errors:
        raise SystemExit("\n".join(errors))


if __name__ == "__main__":
    main()
