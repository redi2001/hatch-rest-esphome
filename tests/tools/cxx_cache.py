#!/usr/bin/env python3
"""A compiler that remembers: stands in for c++ / g++ / clang++ / cc while the tests run (tests/conftest.py puts a
folder of these first on PATH), so a host test program whose source has not changed is not compiled again.

Each test compiles its own small program with the real firmware sources, about a hundred compiles a run, nearly all
of them the same as the run before. For a call that makes a file (-o), the sources are run through the preprocessor
(-E -P): that text holds every line the compiler would see, whichever header it came from. Its hash, with the
compiler's version, the flags and any object files given, is the name the made file is kept under. The same name
again: the kept file is copied out and nothing is compiled. Anything else (no -o, a failed preprocess, a failed
compile) goes to the real compiler as it was asked.

  HATCH_TEST_CACHE      where the files are kept (default ~/.cache/hatch-host-tests)
  HATCH_TEST_CACHE=off  no remembering: every call goes straight to the real compiler
"""
import hashlib
import os
import shutil
import subprocess
import sys

SOURCES = (".c", ".cc", ".cpp", ".cxx", ".C")
OBJECTS = (".o", ".a")
# Flags that only say where to look for headers: what was found is in the preprocessed text, so they are no part of
# the name (and a folder made for one run of the tests would make every name new).
SEARCH = ("-I", "-isystem", "-iquote", "-idirafter", "-include", "-imacros")


def real_compiler(name: str) -> str:
    here = os.path.dirname(os.path.abspath(sys.argv[0]))
    path = os.pathsep.join(p for p in os.environ.get("PATH", "").split(os.pathsep) if os.path.abspath(p or ".") != here)
    found = shutil.which(name, path=path)
    if not found:
        sys.exit(f"{name}: not found outside the tests' own folder")
    return found


def main() -> int:
    name, args = os.path.basename(sys.argv[0]), sys.argv[1:]
    real = real_compiler(name)
    where = os.environ.get("HATCH_TEST_CACHE", os.path.expanduser("~/.cache/hatch-host-tests"))
    plain = lambda: subprocess.call([real, *args])  # noqa: E731
    if where == "off" or "-o" not in args or args.index("-o") + 1 >= len(args) or any(a in ("-E", "-M", "-MM", "-S") for a in args):
        return plain()
    out = args[args.index("-o") + 1]
    rest = args[:args.index("-o")] + args[args.index("-o") + 2:]
    sources = [a for a in rest if a.endswith(SOURCES) and os.path.isfile(a)]
    objects = [a for a in rest if a.endswith(OBJECTS) and os.path.isfile(a)]
    if not sources and not objects:
        return plain()
    h = hashlib.sha256()
    h.update(subprocess.run([real, "--version"], capture_output=True).stdout)
    flags, skip = [], False
    for a in rest:
        if skip:
            skip = False
        elif a in SEARCH:
            skip = True
        elif a.startswith(SEARCH) or a in sources or a in objects:
            pass
        else:
            flags.append(a)
    h.update(("\0".join([name, *flags]) + "\0").encode())
    for obj in objects:
        with open(obj, "rb") as f:
            h.update(hashlib.sha256(f.read()).digest())
    if sources:
        text = subprocess.run([real, *[a for a in rest if a not in objects and a != "-c"], "-E", "-P"], capture_output=True)
        if text.returncode != 0:
            return plain()  # the real compile says what is wrong, in its own words
        h.update(text.stdout)
    kept = os.path.join(where, h.hexdigest()[:2], h.hexdigest())
    if os.path.isfile(kept):
        try:
            shutil.copy2(kept, out)
            os.utime(kept)  # used now: the clearing-out goes by this
            return 0
        except OSError:
            pass
    code = plain()
    if code == 0 and os.path.isfile(out):
        try:
            os.makedirs(os.path.dirname(kept), exist_ok=True)
            tmp = f"{kept}.{os.getpid()}"
            shutil.copy2(out, tmp)
            os.replace(tmp, kept)
        except OSError:
            pass
    return code


if __name__ == "__main__":
    sys.exit(main())
