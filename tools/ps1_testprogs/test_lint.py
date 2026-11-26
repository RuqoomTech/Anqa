"""lint.py (#80): each R3000A rule, on objdump text in the format llvm-objdump 18 prints."""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lint  # noqa: E402


def run(*lines):
    text = "\n".join(f"      {4 * i:x}:      \t{line}" for i, line in enumerate(lines))
    return lint.check(lint.parse(text))


class LintTest(unittest.TestCase):
    def test_clean_code_passes(self):
        self.assertEqual([], run(
            "lui\t$8, 0x1234 <f+0x1234>",
            "ori\t$9, $8, 0x5678 <f+0x5678>",
            "lw\t$2, 0x0($sp)",
            "nop",
            "addu\t$2, $2, $9",
            "beqz\t$2, 0x0 <f>",
            "sw\t$2, 0x4($sp)",
            "jr\t$ra",
            "nop"))

    def test_non_mips1_instructions_fail(self):
        for line in ("teq\t$1, $zero, 0x7", "beql\t$2, $3, 0x0 <f>", "ll\t$2, 0x0($4)",
                     "sync", "<unknown>"):
            with self.subTest(line=line):
                found = run(line)
                self.assertEqual(1, len(found), found)
                self.assertIn("not an R3000A instruction", found[0])

    def test_load_used_in_delay_slot_fails(self):
        found = run("lw\t$2, 0x0($sp)", "addiu\t$3, $2, 0x1")
        self.assertEqual(1, len(found), found)
        self.assertIn("0x00000000: lw $2, 0x0($sp)", found[0])
        # A store of the loaded register and a branch on it read it too.
        self.assertEqual(1, len(run("lbu\t$4, 0x0($5)", "sb\t$4, 0x0($6)")))
        self.assertEqual(1, len(run("lh\t$4, 0x0($5)", "bnez\t$4, 0x0 <f>")))
        # As the base of the next access.
        self.assertEqual(1, len(run("lw\t$4, 0x0($5)", "lw\t$6, 0x8($4)")))

    def test_names_and_numbers_are_the_same_register(self):
        self.assertEqual(1, len(run("lw\t$t0, 0x0($sp)", "addu\t$2, $8, $3")))
        self.assertEqual(1, len(run("lw\t$31, 0x0($sp)", "jr\t$ra")))

    def test_neg_is_known_and_reads_its_operand(self):
        # objdump's name for sub $rd, $zero, $rt
        self.assertEqual([], run("neg\t$9, $10"))
        self.assertEqual(1, len(run("lw\t$10, 0x0($sp)", "neg\t$9, $10")))

    def test_delay_slot_that_doesnt_read_the_register_passes(self):
        self.assertEqual([], run("lw\t$2, 0x0($sp)", "lw\t$3, 0x4($sp)", "nop"))
        self.assertEqual([], run("lw\t$zero, 0x0($sp)", "addu\t$2, $zero, $zero"))

    def test_write_in_delay_slot_fails(self):
        # psx-spx doesn't say whether the load or the next instruction's write wins.
        found = run("lw\t$2, 0x0($sp)", "addiu\t$2, $3, 0x1")
        self.assertEqual(1, len(found), found)
        self.assertIn("writes the register", found[0])
        self.assertEqual(1, len(run("lw\t$2, 0x0($sp)", "lw\t$2, 0x4($sp)")))
        self.assertEqual(1, len(run("mfc0\t$8, $12, 0x0 <f>", "lui\t$8, 0x1")))
        # Calls write $ra without naming it.
        for call in ("jal\t0x80010000 <f>", "bal\t0x0 <f>", "bgezal\t$4, 0x0 <f>", "bltzal\t$4, 0x0 <f>"):
            with self.subTest(call=call):
                self.assertEqual(1, len(run("lw\t$ra, 0x0($sp)", call)))
        self.assertEqual([], run("lw\t$2, 0x0($sp)", "jal\t0x80010000 <f>"))

    def test_lwl_lwr_pair_passes(self):
        self.assertEqual([], run("lwl\t$3, 0x3($4)", "lwr\t$3, 0x0($4)", "nop"))
        self.assertEqual([], run("lwr\t$3, 0x0($4)", "lwl\t$3, 0x3($4)", "nop"))
        self.assertEqual(1, len(run("lwl\t$3, 0x3($4)", "lwr\t$5, 0x0($3)")))

    def test_coprocessor_moves_have_a_delay_slot(self):
        self.assertEqual(1, len(run("mfc0\t$8, $12, 0x0 <f>", "andi\t$9, $8, 0x1")))
        self.assertEqual(1, len(run("mfc2\t$2, $3, 0x0 <f>", "sw\t$2, 0x0($4)")))
        # $12 there is a coprocessor register, not GPR 12.
        self.assertEqual([], run("mfc0\t$8, $12, 0x0 <f>", "addu\t$2, $12, $3"))
        self.assertEqual([], run("lw\t$12, 0x0($sp)", "mtc0\t$8, $12, 0x0 <f>"))

    def test_hilo_write_after_mfhi_or_mflo_fails(self):
        for gap in (0, 1):
            with self.subTest(gap=gap):
                found = run("mflo\t$2", *["addu\t$3, $3, $3"] * gap, "mult\t$4, $5")
                self.assertEqual(1, len(found), found)
                self.assertIn("HI/LO", found[0])
        self.assertEqual([], run("mfhi\t$2", "nop", "nop", "div\t$zero, $4, $5"))
        for writer in ("multu\t$4, $5", "div\t$zero, $4, $5", "divu\t$zero, $4, $5",
                       "mthi\t$4", "mtlo\t$4"):
            with self.subTest(writer=writer):
                self.assertEqual(1, len(run("mfhi\t$2", writer)))

    def test_jalr_forms(self):
        self.assertEqual(1, len(run("lw\t$25, 0x0($sp)", "jalr\t$25")))
        self.assertEqual(1, len(run("lw\t$25, 0x0($sp)", "jalr\t$8, $25")))
        self.assertEqual(1, len(run("lw\t$8, 0x0($sp)", "jalr\t$8, $25")))  # writes $8
        self.assertEqual([], run("lw\t$8, 0x0($sp)", "jalr\t$9, $25"))

    def test_parse_skips_headers_and_keeps_unknown(self):
        text = ("\nc.elf:\tfile format elf32-mips\n\nDisassembly of section .text:\n\n"
                "80010000 <_start>:\n80010000:      \tlui\t$sp, 0x801f <f>\n"
                "80010004:      \t<unknown>\n\t\t...\n")
        self.assertEqual([(0x80010000, "lui", ["$sp", "0x801f"]), (0x80010004, "<unknown>", [])],
                         lint.parse(text))


class SectionTest(unittest.TestCase):
    @staticmethod
    def elf(sections):
        """A minimal ELF32 file whose section headers are [(name, flags)]."""
        names = b"\0" + b"".join(n.encode() + b"\0" for n, _ in sections) + b".shstrtab\0"
        heads, off = [bytes(40)], 1
        for n, flags in sections:
            heads.append(struct.pack("<10I", off, 1, flags, 0, 0, 0, 0, 0, 1, 0))
            off += len(n) + 1
        heads.append(struct.pack("<10I", off, 3, 0, 0, 0x34, len(names), 0, 0, 1, 0))
        head = bytearray(0x34)
        struct.pack_into("<I", head, 0x20, 0x34 + len(names))
        struct.pack_into("<3H", head, 0x2E, 40, len(heads), len(heads) - 1)
        return bytes(head) + names + b"".join(heads)

    def test_alloc_sections(self):
        data = self.elf([(".text", 6), (".debug_info", 0), (".eh_frame", 2), (".bss", 3)])
        self.assertEqual([".text", ".eh_frame", ".bss"], lint.alloc_sections(data))


if __name__ == "__main__":
    unittest.main()
