#!/usr/bin/env python3
"""Seal a build of ps5-theme: write in the SHA-256 of the whole program, taken with the seal's own digits as zeros.

    tools/seal.py <ps5-theme.elf>            seal it in place (sealing again gives the same bytes)
    tools/seal.py check <ps5-theme.elf>      exit 1 unless it is sealed and whole

src/build.c checks it before any copy of the plugin is started or installed.
"""
import hashlib
import re
import sys

SEAL = re.compile(rb"(?<=PS5THEME-SHA256:)[0-9a-f]{64}(?=\0)")


def sealed(elf):
    if len(SEAL.findall(elf)) != 1:
        sys.exit("expected one place for the seal in the program")
    blank = SEAL.sub(b"0" * 64, elf)
    return SEAL.sub(hashlib.sha256(blank).hexdigest().encode(), blank)


def main():
    args = sys.argv[1:]
    check = args[:1] == ["check"]
    if len(args) != 1 + check:
        sys.exit(__doc__)
    path = args[-1]
    with open(path, "rb") as f:
        elf = f.read()
    out = sealed(elf)
    if check:
        if out != elf:
            sys.exit(f"{path} isn't sealed, or was changed since")
    else:
        with open(path, "r+b") as f:   # in place: the file keeps its mode
            f.write(out)
    print(f"{path}: {SEAL.search(out).group().decode()}")


if __name__ == "__main__":
    main()
