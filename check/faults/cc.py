#!/usr/bin/env python3
"""check/faults/cc.py: the compiler check/faults/faults puts first on PATH,
under the names gcc, clang and cc (each a copy of this file).

A compile (-c) is done as asked, by the real compiler, and once more by
clang with its checks (CHECKS, below) and its counts of what ran: the
checked twin, kept under the sha256 of the object it is the twin of, so it
is found again wherever the object is copied, a store included. A link of a
program for this machine takes each object's twin in its place; any other
link (a shell's, a core's image) takes the objects as they are, so what a
build makes to ship, and to pack, is what it always makes. Standard library
only.

    FLOP_FAULTS_LOG   a directory: one line of `links` a program linked,
                      `refused` what clang said of a source it could not
                      check"""

import hashlib
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TWINS = os.path.join(os.path.dirname(HERE), "twins")
# Memory first: outside an object, outside an array within one, and, where
# clang knows it, outside the object a pointer is to. Then the sums C gives
# no answer for. Each is said and the program goes on.
CHECKS = ["-fsanitize=address,bounds,object-size,signed-integer-overflow,shift-exponent,integer-divide-by-zero",
          "-fsanitize-recover=all", "-fno-omit-frame-pointer", "-g"]
COUNTS = ["-fprofile-instr-generate", "-fcoverage-mapping", "-fprofile-update=atomic"]
# gcc's words clang has no use for, and warnings: the build's own compile gave them.
DROP = re.compile(r"-W(?!l,|p,).*|-Wa,.*|-fopenmp|-s$|-g\d?$|-fno-tree-.*|-fconserve-stack|-flto.*|-fuse-ld=.*")
FOREIGN = re.compile(r"-nostdlib|-static|-shared|--?target|-target|-m32|-fsanitize|-r$")
PACKERS = re.compile(r"(^|/)floplib/(pack|windows|linux|tools|locket|check/memo)/")   # what makes the game, not the game


def real(name):
    for d in os.environ.get("PATH", "/usr/bin:/bin").split(os.pathsep):
        p = os.path.join(d, name)
        if os.path.abspath(d) != HERE and os.access(p, os.X_OK):
            return p
    sys.exit(f"check/faults: no {name}")


def sha(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def say(name, text):
    d = os.environ.get("FLOP_FAULTS_LOG")
    if d:
        with open(os.path.join(d, name), "a") as f:
            f.write(text.rstrip("\n") + "\n")


def source(a):
    return a.endswith(".c") and not a.startswith("-")


def words(args):
    """args with each response file (@FILE) read in its place."""
    out = []
    for a in args:
        if a.startswith("@") and os.path.isfile(a[1:]):
            with open(a[1:]) as f:
                out += f.read().split()
        else:
            out.append(a)
    return out


def twin(args, out):
    srcs = [a for a in args if source(a)]
    if len(srcs) != 1 or not os.path.isfile(out) or PACKERS.search(srcs[0]):
        return
    to = os.path.join(TWINS, sha(out) + ".o")
    if os.path.exists(to):
        return
    tmp = f"{to}.{os.getpid()}"
    rest = [a for a in args if not DROP.match(a)]
    rest[rest.index("-o") + 1] = tmp
    if srcs[0].endswith("base/rt.c"):       # the C library's own memcpy and the like, which the checks know
        rest = ["-c", "-x", "c", "/dev/null", "-o", tmp]
    r = subprocess.run([real("clang"), *rest, "-w", *CHECKS, *COUNTS], stderr=subprocess.PIPE, text=True)
    if r.returncode:
        say("refused", f"{srcs[0]}: {r.stderr.strip()[-600:]}")
    else:
        os.replace(tmp, to)


def main():
    name = os.path.basename(sys.argv[0])
    exe, args = real(name), sys.argv[1:]
    all_ = words(args)
    foreign = any(FOREIGN.match(a) for a in all_)
    if "-E" in all_ or "-S" in all_ or "-M" in all_ or "-MM" in all_ or "-o" not in all_ or foreign:
        os.execv(exe, [exe, *args])
    out = all_[all_.index("-o") + 1]
    if "-c" in all_:
        code = subprocess.run([exe, *args]).returncode
        if code == 0:
            twin(all_, out)
        sys.exit(code)
    # a program for this machine
    link, twins, plain = [], 0, []
    for a in all_:
        t = os.path.join(TWINS, sha(a) + ".o") if a.endswith(".o") and os.path.isfile(a) else None
        if t and os.path.exists(t):
            twins += 1
            link.append(t)
        else:
            if t:
                plain.append(a)
            if not DROP.match(a):
                link.append(a)
    srcs = [a for a in all_ if source(a)]
    if not twins and (not srcs or any(PACKERS.search(s) for s in srcs)):
        os.execv(exe, [exe, *args])
    r = subprocess.run([real("clang"), *link, "-w", *CHECKS, *COUNTS], stderr=subprocess.PIPE, text=True)
    if r.returncode:                        # a program clang does not take: as asked, unchecked
        say("refused", f"{out}: {r.stderr.strip()[-600:]}")
        os.execv(exe, [exe, *args])
    say("links", f"{os.path.abspath(out)}\t{twins}\t{' '.join(plain)}")
    sys.exit(0)


if __name__ == "__main__":
    main()
