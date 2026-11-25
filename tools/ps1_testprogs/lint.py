#!/usr/bin/env python3
"""Check a linked PS1 test program for code the R3000A can't run (#80, ADR 0011).

Usage: lint.py --objdump <llvm-objdump> <program.elf>

clang's MIPS I support is experimental, so every test program is checked before it becomes
an EXE. Fails on:
- an instruction outside the R3000A's MIPS I set (traps, branch-likely, ll/sc, sync, ...),
  or one objdump can't decode;
- a load (or mfc0/mfc2) whose register the next instruction reads or writes: the R3000A's
  load delay slot still holds the old value there, and psx-spx doesn't say which of two
  writes wins (lwl followed by lwr on the same register, or the reverse, is the one allowed
  pair);
- mult, multu, div, divu, mthi or mtlo within two instructions after mfhi or mflo, which
  the R3000A documentation calls undefined. Stricter than some emulators need; harmless;
- an allocated ELF section the linker script doesn't name (lld would place it anywhere,
  maybe after .bss, and objcopy would copy it into the EXE).
"""
import argparse
import re
import struct
import subprocess
import sys

REGS = {"zero": 0, "at": 1, "v0": 2, "v1": 3, "gp": 28, "sp": 29, "fp": 30, "s8": 30, "ra": 31,
        "k0": 26, "k1": 27, "t8": 24, "t9": 25}
REGS.update({f"a{i}": 4 + i for i in range(4)})
REGS.update({f"t{i}": 8 + i for i in range(8)})
REGS.update({f"s{i}": 16 + i for i in range(8)})

LOADS = {"lb", "lbu", "lh", "lhu", "lw", "lwl", "lwr"}
DELAYED = LOADS | {"mfc0", "mfc2"}  # their register is written one instruction late
STORES = {"sb", "sh", "sw", "swl", "swr"}
READ_ALL = STORES | {"beq", "bne", "mult", "multu", "div", "divu"}
READ_FIRST = {"bgez", "bgezal", "bgtz", "blez", "bltz", "bltzal", "beqz", "bnez", "jr",
              "mthi", "mtlo", "mtc0", "mtc2"}
WRITE_FIRST_ONLY = {"lui", "mfhi", "mflo", "mfc0", "mfc2"}
NO_GPR = {"j", "jal", "b", "bal", "nop", "syscall", "break", "lwc2", "swc2"}
ALU = {"add", "addi", "addiu", "addu", "and", "andi", "nor", "or", "ori", "slt", "slti",
       "sltiu", "sltu", "sub", "subu", "xor", "xori", "sll", "sllv", "sra", "srav", "srl",
       "srlv", "move", "neg", "negu", "not", "jalr"}
MIPS1 = LOADS | DELAYED | READ_ALL | READ_FIRST | WRITE_FIRST_ONLY | NO_GPR | ALU
HILO_WRITERS = {"mult", "multu", "div", "divu", "mthi", "mtlo"}

SECTIONS = {".header", ".text", ".rodata", ".data", ".bss"}  # the ones ps1.ld places

LINE = re.compile(r"^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$")


def reg(text):
    """GPR number of '$8' or '$t0', else None (an immediate, label or coprocessor field)."""
    m = re.fullmatch(r"\$(\w+)", text.strip())
    if not m:
        return None
    name = m.group(1)
    return int(name) if name.isdigit() else REGS.get(name)


def parse(text):
    """objdump -d --no-show-raw-insn output -> [(address, mnemonic, operands)]."""
    out = []
    for line in text.splitlines():
        m = LINE.match(line)
        if m:  # objdump's mnemonic "<unknown>" stays; "<symbol>" notes after operands go
            ops = re.sub(r"\s*<[^>]*>", "", m.group(3))
            out.append((int(m.group(1), 16), m.group(2), [o.strip() for o in ops.split(",") if o.strip()]))
    return out


def uses(mn, ops):
    """(registers written, registers read) of one instruction."""
    regs = []
    for o in ops:
        base = re.search(r"\((\$\w+)\)", o)  # offset($base): the base is read
        regs.append(("base", reg(base.group(1))) if base else ("reg", reg(o)))
    gprs = [r for _, r in regs]
    bases = {r for kind, r in regs if kind == "base"}
    link = {31} if mn in {"jal", "bal", "bgezal", "bltzal"} else set()  # they write $ra
    if mn in NO_GPR:
        return link, bases
    if mn in LOADS:
        return {gprs[0]}, bases
    if mn in READ_ALL:
        return set(), {r for r in gprs if r is not None}
    if mn in READ_FIRST:
        return link, {gprs[0]}
    if mn in WRITE_FIRST_ONLY:
        return {gprs[0]}, set()
    if mn == "jalr" and len(gprs) == 1:
        return {31}, {gprs[0]}
    return {gprs[0]}, {r for r in gprs[1:] if r is not None}  # rd first, then sources


def check(insns):
    """Problems as 'address: message' strings."""
    problems = []
    for i, (addr, mn, ops) in enumerate(insns):
        where = f"0x{addr:08x}: {mn} {', '.join(ops)}".rstrip()
        if mn not in MIPS1:
            problems.append(f"{where}: not an R3000A instruction")
            continue
        nxt = insns[i + 1] if i + 1 < len(insns) else None
        # shortcut: only the next instruction in memory is checked, not a branch target for a
        # load in a delay slot; hand-written assembly avoids that case.
        if mn in DELAYED and nxt and nxt[1] in MIPS1:
            written = uses(mn, ops)[0] - {0}
            nxt_written, nxt_read = uses(*nxt[1:])
            pair = mn in {"lwl", "lwr"} and nxt[1] in {"lwl", "lwr"} and nxt_written == written
            if written & nxt_read and not pair:
                problems.append(f"{where}: next instruction reads the register in its load delay slot")
            elif written & nxt_written and not pair:
                problems.append(f"{where}: next instruction writes the register in its load delay slot")
        if mn in {"mfhi", "mflo"}:
            for _, later, _ in insns[i + 1:i + 3]:
                if later in HILO_WRITERS:
                    problems.append(f"{where}: {later} within two instructions writes HI/LO")
                    break
    return problems


def alloc_sections(elf):
    """Names of the SHF_ALLOC sections of a little-endian ELF32 file."""
    shoff, = struct.unpack_from("<I", elf, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<3H", elf, 0x2E)
    heads = [struct.unpack_from("<3I", elf, shoff + i * shentsize) for i in range(shnum)]
    strtab = struct.unpack_from("<I", elf, shoff + shstrndx * shentsize + 0x10)[0]

    def name(off):
        return elf[strtab + off:elf.index(b"\0", strtab + off)].decode()
    return [name(n) for n, _, flags in heads if flags & 2]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--objdump", required=True)
    ap.add_argument("elf")
    args = ap.parse_args()
    text = subprocess.run([args.objdump, "-d", "--no-show-raw-insn", args.elf],
                          check=True, capture_output=True, text=True).stdout
    insns = parse(text)
    problems = check(insns)
    with open(args.elf, "rb") as f:
        problems += [f"section {s} isn't placed by ps1.ld" for s in alloc_sections(f.read())
                     if s not in SECTIONS]
    for p in problems:
        print(f"{args.elf}: {p}", file=sys.stderr)
    if not insns:
        print(f"{args.elf}: no code found", file=sys.stderr)
        return 1
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
