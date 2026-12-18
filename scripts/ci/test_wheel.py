"""Check an installed wheel: its tag, then the binding tests against its native module.

cibuildwheel runs this in a fresh environment for every interpreter it builds or tests.
"""
import importlib.metadata
import sys
import sysconfig
import unittest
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

    # Import through the package, not from its directory: on Windows the wheel carries its
    # runtime DLLs in a sibling directory that only the package's __init__ makes loadable.
    # The tests import the bare module name, so register the loaded extension under it.
    import sekai_deck_recommend_cpp

    sys.modules["sekai_deck_recommend"] = sekai_deck_recommend_cpp.sekai_deck_recommend
    tests = unittest.defaultTestLoader.discover(str(REPO_ROOT / "tests"), pattern="test_binding*.py")
    result = unittest.TextTestRunner().run(tests)
    raise SystemExit(0 if result.wasSuccessful() and result.testsRun else 1)

if __name__ == "__main__":
    main()
