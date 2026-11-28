"""Tests for make.py on made-up dump files and a stand-in ps1_recomp (no game data)."""
import contextlib
import hashlib
import io
import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path

import make

CUE, BIN = b"FILE \"t.bin\" BINARY\n", b"\x00" * 2352


def dump_entry(name, data):
    return {"file": name, "format": "cue", "size": len(data), "sha1": hashlib.sha1(data).hexdigest().upper(),
            "sha256": hashlib.sha256(data).hexdigest()}


class LoadEntries(unittest.TestCase):
    def test_sorted(self):
        self.assertEqual(make.load_entries({"recomp": {"entries": [0x80040010, 0x80020000]}}), [0x80020000, 0x80040010])

    def test_none(self):
        self.assertEqual(make.load_entries({}), [])

    def test_refused(self):
        for bad in ("0x80020000", 0x80020002, -4, 2**32, True, [0x80020000, 0x80020000]):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                make.load_entries({"recomp": {"entries": bad if isinstance(bad, list) else [bad]}})
        with self.assertRaises(ValueError):
            make.load_entries({"recomp": {"entries": 0x80020000}})


class CheckDump(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        (self.dir / "g.cue").write_bytes(CUE)
        (self.dir / "t.bin").write_bytes(BIN)
        self.manifest = {"dump": [dump_entry("g.cue", CUE), dump_entry("t.bin", BIN)]}

    def tearDown(self):
        self.tmp.cleanup()

    def test_ok(self):
        self.assertEqual(make.check_dump(self.manifest, self.dir), [])

    def test_missing_size_and_hash(self):
        (self.dir / "t.bin").unlink()
        self.assertEqual(make.check_dump(self.manifest, self.dir), ["t.bin: missing"])
        (self.dir / "t.bin").write_bytes(BIN + b"\x00")
        self.assertEqual(make.check_dump(self.manifest, self.dir), ["t.bin: 2353 bytes, the manifest has 2352"])
        (self.dir / "t.bin").write_bytes(b"\x01" * 2352)
        self.assertEqual(make.check_dump(self.manifest, self.dir), ["t.bin: SHA-1 differs from the manifest's"])

    def test_malformed_entry(self):
        self.assertEqual(make.check_dump({"dump": [{"file": "g.cue"}]}, self.dir),
                         ["[[dump]] {'file': 'g.cue'} needs file, size and sha1"])

    def test_no_dump_listed(self):
        self.assertEqual(make.check_dump({}, self.dir), ["the manifest lists no [[dump]] files"])


class Command(unittest.TestCase):
    def test_entries_as_hex(self):
        self.assertEqual(make.command("r", "g.cue", "o.c", [0x80020000, 0x8004E824]),
                         ["r", "g.cue", "-o", "o.c", "--entry", "80020000", "--entry", "8004e824"])


@unittest.skipIf(os.name == "nt", "the stand-in ps1_recomp is a script run by its #! line")
class Main(unittest.TestCase):
    def run_main(self, manifest_text, bin_data=BIN):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            (d / "g.cue").write_bytes(CUE)
            (d / "t.bin").write_bytes(bin_data)
            recomp = d / "fake_recomp"
            recomp.write_text(f"#!{sys.executable}\nimport sys\nopen(sys.argv[3], 'w').write(' '.join(sys.argv[1:]))\n")
            recomp.chmod(recomp.stat().st_mode | stat.S_IEXEC)
            (d / "m.toml").write_text(manifest_text)
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code = make.main(["--recomp", str(recomp), str(d / "m.toml"), str(d / "g.cue"), str(d / "out.c")])
            out = (d / "out.c").read_text() if (d / "out.c").exists() else None
            return code, out, err.getvalue()

    def manifest(self):
        lines = ["[recomp]", "entries = [0x8004e824, 0x80020000]"]
        for e in (dump_entry("g.cue", CUE), dump_entry("t.bin", BIN)):
            lines += ["[[dump]]"] + [f'{k} = {v!r}'.replace("'", '"') for k, v in e.items()]
        return "\n".join(lines) + "\n"

    def test_runs_recomp(self):
        code, out, _ = self.run_main(self.manifest())
        self.assertEqual(code, 0)
        self.assertTrue(out.endswith("--entry 80020000 --entry 8004e824"), out)

    def test_wrong_dump_stops(self):
        code, out, err = self.run_main(self.manifest(), b"\x01" * 2352)
        self.assertEqual((code, out), (1, None))
        self.assertIn("t.bin: SHA-1 differs", err)

    def test_bad_manifest_stops(self):
        code, out, err = self.run_main("[recomp]\nentries = [1]\n")
        self.assertEqual((code, out), (1, None))
        self.assertIn("not a word-aligned", err)


if __name__ == "__main__":
    unittest.main()
