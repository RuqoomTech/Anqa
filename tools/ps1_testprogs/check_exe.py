#!/usr/bin/env python3
"""Check the PS-X EXE header of our PS1 test programs (#80).

Usage: check_exe.py <program.exe> [...]

Layout from psx-spx: "PS-X EXE" magic, initial pc at 0x10, load address at 0x18, size of
everything after the 0x800-byte header at 0x1c (a multiple of 0x800). Our crt0.S leaves every
other header byte zero.
"""
import struct
import sys

LOAD = 0x80010000
RAM_END = 0x80200000


def problems(data):
    if len(data) < 0x800:
        return [f"{len(data)} bytes, shorter than the 0x800-byte header"]
    out = []
    pc, gp, addr, size = struct.unpack_from("<4I", data, 0x10)
    if data[:8] != b"PS-X EXE":
        out.append(f"magic {data[:8]!r}")
    if addr != LOAD:
        out.append(f"load address 0x{addr:08x}, expected 0x{LOAD:08x}")
    if pc != addr:
        out.append(f"entry 0x{pc:08x} is not the load address 0x{addr:08x}")
    if size != len(data) - 0x800:
        out.append(f"size field 0x{size:x}, file has 0x{len(data) - 0x800:x} bytes after the header")
    if size == 0 or size % 0x800:
        out.append(f"size 0x{size:x} is not a positive multiple of 0x800")
    if addr + size > RAM_END:
        out.append(f"ends at 0x{addr + size:08x}, past RAM at 0x{RAM_END:08x}")
    rest = data[8:0x10] + struct.pack("<I", gp) + data[0x20:0x800]
    if any(rest):
        out.append("header bytes outside magic, pc, load address and size aren't zero")
    return out


def main(paths):
    if not paths:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    bad = 0
    for path in paths:
        with open(path, "rb") as f:
            found = problems(f.read())
        for p in found:
            print(f"{path}: {p}", file=sys.stderr)
        bad += bool(found)
        if not found:
            print(f"{path}: ok")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
