"""Only skip native builds when the entire change is documentation."""
import os
import subprocess


def docs_only(paths):
    return bool(paths) and all(
        path.startswith(b"docs/") or (b"/" not in path and path.endswith(b".md"))
        for path in paths
    )


def build_required():
    if os.environ["GITHUB_EVENT_NAME"] == "workflow_dispatch":
        return True
    base = os.environ.get("BASE_SHA")
    if not base or base == "0" * 40:
        return True
    # A multi-commit push may be deeper than the shallow checkout.
    if subprocess.run(["git", "cat-file", "-e", base + "^{commit}"]).returncode:
        return True
    # Compare the PR merge result with its base, including both sides of renames.
    changes = subprocess.check_output(
        ["git", "diff", "--no-renames", "--name-only", "-z", base, "HEAD", "--"]
    )
    return not docs_only(changes.split(b"\0")[:-1])


if __name__ == "__main__":
    print("build=" + str(build_required()).lower())
