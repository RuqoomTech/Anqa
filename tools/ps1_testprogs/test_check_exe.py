"""check_exe.py (#80): a good header passes, each kind of bad header is named."""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_exe  # noqa: E402


def exe(pc=0x80010000, addr=0x80010000, size=0x800, body=0x800, magic=b"PS-X EXE", gp=0):
    head = bytearray(0x800)
    head[:8] = magic
    struct.pack_into("<4I", head, 0x10, pc, gp, addr, size)
    return bytes(head) + bytes(body)


class CheckExeTest(unittest.TestCase):
    def test_good_header(self):
        self.assertEqual([], check_exe.problems(exe()))
        self.assertEqual([], check_exe.problems(exe(size=0x1000, body=0x1000)))

    def test_each_bad_field_is_named(self):
        cases = {
            "magic": exe(magic=b"PS-X EXF"),
            "load address": exe(addr=0x80020000, pc=0x80020000),
            "entry": exe(pc=0x80010010),
            "size field": exe(size=0x1000),
            "multiple": exe(size=0x400, body=0x400),
            "past RAM": exe(size=0x1F0800, body=0x1F0800),
            "aren't zero": exe(gp=1),
            "shorter": b"PS-X EXE",
        }
        for word, data in cases.items():
            with self.subTest(word=word):
                found = check_exe.problems(data)
                self.assertTrue(any(word in p for p in found), found)


if __name__ == "__main__":
    unittest.main()
