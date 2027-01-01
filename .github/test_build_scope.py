import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from build_scope import build_required, docs_only


class BuildScopeTests(unittest.TestCase):
    def test_allowlist(self):
        self.assertTrue(docs_only([b"README.en.md", b"docs/media/demo.wav"]))
        for path in (b"Source/Amp.cpp", b"Tests/x.md", b"Presets/new.worm",
                     b"Calibration/Data/x.npz", b".github/workflows/build.yml",
                     b"build.ps1", b"CMakeLists.txt", b"unknown\nfile"):
            self.assertFalse(docs_only([b"README.md", path]))
        self.assertFalse(docs_only([]))

    def test_manual(self):
        with patch.dict(os.environ, GITHUB_EVENT_NAME="workflow_dispatch"):
            self.assertTrue(build_required())

    def test_rename_and_documentation(self):
        def git(*args):
            return subprocess.check_output(["git", *args]).decode().strip()

        with tempfile.TemporaryDirectory() as folder:
            original = os.getcwd()
            try:
                os.chdir(folder)
                git("init", "-q")
                git("config", "user.name", "CI")
                git("config", "user.email", "ci@example.invalid")
                for name in ["input.cpp", "notes.md"]:
                    if name == "input.cpp":
                        Path(name).write_text("test\n")
                    else:
                        git("mv", "input.cpp", name)
                    git("add", name)
                    git("-c", "commit.gpgsign=false", "commit", "-qm", name)
                with patch.dict(os.environ, GITHUB_EVENT_NAME="pull_request",
                                BASE_SHA=git("rev-parse", "HEAD^")):
                    self.assertTrue(build_required())
                    Path("notes.md").write_text("update\n")
                    git("-c", "commit.gpgsign=false", "commit", "-qam", "docs")
                    os.environ["BASE_SHA"] = git("rev-parse", "HEAD^")
                    self.assertFalse(build_required())
            finally:
                os.chdir(original)


if __name__ == "__main__":
    unittest.main()
