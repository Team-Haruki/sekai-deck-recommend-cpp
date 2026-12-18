"""Check an installed wheel: its tag, then the binding tests against its native module.

cibuildwheel runs this in a fresh environment for every interpreter it builds or tests.
"""
import importlib.metadata
import os
import subprocess
import sys
import sysconfig
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
PACKAGE = "haruki-sekai-deck-recommend-cpp"
# pyproject.toml sets wheel.py-api = "cp312": CPython 3.12+ with the GIL gets the abi3 wheel.
ABI3_FROM = (3, 12)


def wheel_tags():
    wheel = importlib.metadata.distribution(PACKAGE).read_text("WHEEL") or ""
    return [line.split(":", 1)[1].strip() for line in wheel.splitlines() if line.startswith("Tag:")]


def main():
    free_threaded = bool(sysconfig.get_config_var("Py_GIL_DISABLED"))
    expect_abi3 = (
        sys.implementation.name == "cpython" and sys.version_info >= ABI3_FROM and not free_threaded
    )
    tags = wheel_tags()
    print(f"python {sys.version.split()[0]} free_threaded={free_threaded} wheel tags: {tags}")
    if not tags:
        raise SystemExit("the installed distribution has no wheel tags")
    has_abi3 = any(tag.split("-")[1] == "abi3" for tag in tags)
    if has_abi3 != expect_abi3:
        raise SystemExit(f"expected {'an abi3' if expect_abi3 else 'a version-specific'} wheel, found {tags}")

    import sekai_deck_recommend_cpp

    env = dict(os.environ, SEKAI_BINDING_DIR=str(Path(sekai_deck_recommend_cpp.__file__).parent))
    command = [sys.executable, "-m", "unittest", "discover", "-s", "tests", "-p", "test_binding*.py"]
    raise SystemExit(subprocess.run(command, cwd=REPO_ROOT, env=env).returncode)


if __name__ == "__main__":
    main()
