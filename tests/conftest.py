"""What every test run sets up.

The compilers the tests call (c++, g++, clang++, cc) are stood in for by tests/tools/cxx_cache.py, which keeps each
program it has made and hands it back when the same source is compiled again. A run after a small change compiles
only what the change touched. HATCH_TEST_CACHE=off turns it off; HATCH_TEST_CACHE=<folder> says where to keep them.

The tests are independent of each other (each builds in its own temporary folder, the page's simulator takes a port of
its own), so they run side by side:   python -m pytest tests -q -n auto     (needs pytest-xdist)
"""
import os
import pathlib
import shutil
import stat
import sys
import time

TOOL = pathlib.Path(__file__).resolve().parent / "tools" / "cxx_cache.py"
CACHE = os.environ.get("HATCH_TEST_CACHE", os.path.expanduser("~/.cache/hatch-host-tests"))
KEEP_DAYS, KEEP_BYTES = 21, 2 * 1024**3


def _stand_ins() -> None:
    if CACHE == "off":
        return
    folder = pathlib.Path(CACHE) / "bin"
    folder.mkdir(parents=True, exist_ok=True)
    outside = os.pathsep.join(p for p in os.environ.get("PATH", "").split(os.pathsep) if pathlib.Path(p or ".").resolve() != folder.resolve())
    for name in ("c++", "g++", "clang++", "cc"):
        stand_in = folder / name
        if not shutil.which(name, path=outside):
            stand_in.unlink(missing_ok=True)  # a compiler this machine does not have stays not found
            continue
        # (The tool reads the compiler's name from its own: a small script per name, each saying which it is.)
        text = f"#!{sys.executable}\nimport sys\nsys.argv[0] = {str(stand_in)!r}\nexec(compile(open({str(TOOL)!r}).read(), {str(TOOL)!r}, 'exec'))\n"
        if not stand_in.exists() or stand_in.read_text() != text:
            tmp = folder / f".{name}.{os.getpid()}"
            tmp.write_text(text)
            tmp.chmod(tmp.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
            os.replace(tmp, stand_in)
    os.environ["PATH"] = str(folder) + os.pathsep + outside


def _clear_out() -> None:
    """Kept programs not used for three weeks go; then the oldest, until the folder is under its size."""
    root = pathlib.Path(CACHE)
    files = [f for d in root.iterdir() if d.is_dir() and len(d.name) == 2 for f in d.iterdir() if f.is_file()] if root.is_dir() else []
    now, total, alive = time.time(), 0, []
    for f in files:
        try:
            st = f.stat()
        except OSError:
            continue
        if now - st.st_mtime > KEEP_DAYS * 86400:
            f.unlink(missing_ok=True)
        else:
            alive.append((st.st_mtime, st.st_size, f))
            total += st.st_size
    for _, size, f in sorted(alive):
        if total <= KEEP_BYTES:
            break
        f.unlink(missing_ok=True)
        total -= size


_stand_ins()


def pytest_sessionstart(session):
    # Once a run, and not in each of the side-by-side workers.
    if CACHE != "off" and not hasattr(session.config, "workerinput"):
        _clear_out()
