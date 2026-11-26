"""Tests for check.py: one case per rule, plus the file loading on a temp tree.
The datfile here is made up; the real one is only read by the games_db ctest."""
import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import check

A, B, C, H = "a" * 40, "b" * 40, "c" * 40, "d" * 64
DAT_XML = """<?xml version="1.0"?>
<datafile>
  <header><name>test</name></header>
  <game name="Ridge Racer (USA)">
    <category>Games</category>
    <rom name="Ridge Racer (USA).cue" size="10" crc="0" md5="0" sha1="SHA1A"/>
    <rom name="Ridge Racer (USA) (Track 01).bin" size="2352" crc="0" md5="0" sha1="SHA1B"/>
  </game>
  <game name="Tekken (USA)">
    <rom name="Tekken (USA).cue" size="5" crc="0" md5="0" sha1="SHA1C"/>
  </game>
</datafile>
""".replace("SHA1A", A.upper()).replace("SHA1B", B).replace("SHA1C", C)
DAT = check.load_dat(DAT_XML)
RR = "ridge-racer-ntsc-u"
DUMPS = [{"file": "Ridge Racer (USA).cue", "format": "cue", "size": 10, "sha1": A, "sha256": H},
         {"file": "Ridge Racer (USA) (Track 01).bin", "format": "cue", "size": 2352, "sha1": B.upper(), "sha256": H}]
MANIFEST = {"id": RR, "platform": "ps1", "title": "Ridge Racer", "region": "NTSC-U", "dump": DUMPS}


def game(**over):
    g = {"id": RR, "title": "Ridge Racer", "region": "NTSC-U", "redump": "Ridge Racer (USA)",
         "serials": ["SCUS-94300"], "status": "untested"}
    g.update(over)
    return {k: v for k, v in g.items() if v is not None}


def manifest(**over):
    m = dict(MANIFEST)
    m.update(over)
    return {m["id"]: m}


class LoadDatTest(unittest.TestCase):
    def test_files_sizes_and_lowercase_sha1s(self):
        self.assertEqual(DAT["Ridge Racer (USA)"],
                         {("Ridge Racer (USA).cue", 10, A), ("Ridge Racer (USA) (Track 01).bin", 2352, B)})
        self.assertEqual(len(DAT), 2)


class CheckGamesTest(unittest.TestCase):
    def problems(self, games, manifests=None):
        return check.check_games(games, manifests or {}, DAT)

    def assertOne(self, games, text, manifests=None):
        p = self.problems(games, manifests)
        self.assertEqual(len(p), 1, p)
        self.assertIn(text, p[0])

    def test_good_entry(self):
        self.assertEqual(self.problems([game()]), [])
        self.assertEqual(self.problems([game(serials=None)]), [])
        self.assertEqual(self.problems([game(status="playable", notes="ok")], manifest()), [])

    def test_missing_and_unknown_keys(self):
        self.assertOne([game(title=None)], "missing title")
        self.assertOne([game(redump=None)], "missing redump")
        self.assertOne([game(sha256="00")], "unknown key sha256")

    def test_not_a_table(self):
        self.assertOne(["ridge-racer"], "game 1: not a table")

    def test_bad_and_duplicate_ids(self):
        self.assertOne([game(id="Ridge Racer")], "id must be")
        self.assertOne([game(id="ridge--racer")], "id must be")
        self.assertOne([game(id=7)], "id must be")
        self.assertOne([game(), game(redump="Tekken (USA)", serials=None)], "duplicate id")

    def test_sorted_by_id(self):
        self.assertOne([game(id="b"), game(id="a", redump="Tekken (USA)", serials=None)], "not sorted")

    def test_title_region_status_notes(self):
        self.assertOne([game(title=" ")], "title must be")
        self.assertOne([game(region="USA")], "region must be")
        self.assertOne([game(region=["NTSC-U"])], "region must be")
        self.assertOne([game(status="menu")], "status must be")
        self.assertOne([game(status=["boots"])], "status must be")
        self.assertOne([game(notes=1)], "notes must be")

    def test_redump_name(self):
        self.assertOne([game(redump="Ridge Racer (Japan)")], "is not a game in manifests/db/redump-ps1.dat")
        self.assertOne([game(redump=["Ridge Racer (USA)"])], "is not a game")
        self.assertOne([game(), game(id="z", serials=None)], "redump 'Ridge Racer (USA)' already used by " + RR)

    def test_serials(self):
        self.assertOne([game(serials=[])], "non-empty list")
        self.assertOne([game(serials="SCUS-94300")], "non-empty list")
        self.assertOne([game(serials=["SCUS-943.00"])], "is not like")
        self.assertOne([game(serials=["SCUS_94300"])], "is not like")
        self.assertOne([game(serials=["scus-94300"])], "is not like")
        self.assertOne([game(serials=["SC-94300"])], "is not like")
        self.assertOne([game(serials=["SCUS-9430"])], "is not like")
        self.assertEqual(self.problems([game(serials=["LSP-990121"])]), [])
        self.assertOne([game(), game(id="z", redump="Tekken (USA)")], "serial SCUS-94300 already used by " + RR)
        self.assertOne([game(serials=["SLUS-00001", "SLUS-00001"])], "already used")
        self.assertEqual(self.problems([game(serials=["SLUS-00001", "SLUS-00002"])]), [])

    def test_status_needs_manifest(self):
        self.assertOne([game(status="boots")], f"needs manifests/{RR}.toml")
        self.assertOne([game(status="playable")], "needs manifests/")

    def test_manifest_must_agree(self):
        self.assertOne([game()], "title 'Ridge Racer' but the manifest has 'Ridge Racer Type 4'",
                       manifest(title="Ridge Racer Type 4"))
        self.assertOne([game()], "region", manifest(region="PAL"))
        self.assertOne([game()], "platform is 'ps2'", manifest(platform="ps2"))

    def test_manifest_dump_must_match_redump(self):
        bad = "needs file, size, sha1 and sha256"
        self.assertOne([game()], bad, manifest(dump=[]))
        self.assertOne([game()], bad, manifest(dump=[dict(DUMPS[0], sha1=None)]))
        for key in ("file", "size", "sha1", "sha256"):
            self.assertOne([game()], bad, manifest(dump=[{k: v for k, v in DUMPS[0].items() if k != key}, DUMPS[1]]))
        self.assertOne([game()], bad, manifest(dump=[dict(DUMPS[0], size=True), DUMPS[1]]))
        self.assertOne([game()], bad, manifest(dump=[dict(DUMPS[0], sha1="aa"), DUMPS[1]]))
        self.assertOne([game()], bad, manifest(dump=[dict(DUMPS[0], sha256="<from tools/hash_dump.py>"), DUMPS[1]]))
        self.assertOne([game()], "differ from Redump's", manifest(dump=DUMPS[:1]))
        self.assertOne([game()], "differ from Redump's", manifest(dump=[DUMPS[0], dict(DUMPS[1], size=2353)]))
        self.assertOne([game()], "differ from Redump's", manifest(dump=[DUMPS[0], dict(DUMPS[1], sha1=C)]))
        self.assertOne([game()], "differ from Redump's", manifest(dump=[DUMPS[0], dict(DUMPS[1], file="x.bin")]))

    def test_every_ps1_manifest_has_an_entry(self):
        tekken = dict(MANIFEST, id="tekken-ntsc-u", title="Tekken")
        self.assertOne([game()], "manifest tekken-ntsc-u: no entry", dict(manifest(), **{"tekken-ntsc-u": tekken}))
        x360 = dict(MANIFEST, id="halo-ntsc-u", platform="x360")
        self.assertEqual(self.problems([game()], {"halo-ntsc-u": x360}), [])


class CheckRootTest(unittest.TestCase):
    GOOD = ('[[game]]\nid = "ridge-racer-ntsc-u"\ntitle = "Ridge Racer"\nregion = "NTSC-U"\n'
            'redump = "Ridge Racer (USA)"\nstatus = "boots"\n')
    MANIFEST_TOML = ('id = "ridge-racer-ntsc-u"\nplatform = "ps1"\ntitle = "Ridge Racer"\nregion = "NTSC-U"\n'
                     f'[[dump]]\nfile = "Ridge Racer (USA).cue"\nsize = 10\nsha1 = "{A}"\nsha256 = "{H}"\n'
                     f'[[dump]]\nfile = "Ridge Racer (USA) (Track 01).bin"\nsize = 2352\nsha1 = "{B}"\nsha256 = "{H}"\n')

    def tree(self, db, manifests=(), dat=DAT_XML):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        (root / "manifests/db").mkdir(parents=True)
        (root / "manifests/db/ps1.toml").write_text(db, encoding="utf-8")
        (root / "manifests/db/redump-ps1.dat").write_text(dat, encoding="utf-8")
        (root / "manifests/_template.toml").write_text('id = "x"\nplatform = "ps1"\n', encoding="utf-8")
        for name, text in manifests:
            (root / "manifests" / name).write_text(text, encoding="utf-8")
        return root

    def main(self, root):
        with contextlib.redirect_stdout(io.StringIO()):
            return check.main(["--root", str(root)])

    def test_good_tree_skips_templates(self):
        root = self.tree(self.GOOD, [("ridge-racer-ntsc-u.toml", self.MANIFEST_TOML)])
        self.assertEqual(check.check_root(root), [])
        self.assertEqual(self.main(root), 0)

    def test_bad_files(self):
        self.assertIn("manifests/db/ps1.toml:", check.check_root(self.tree("[[game]\n"))[0])
        self.assertIn("unknown top-level key games", check.check_root(self.tree("[[games]]\n"))[0])
        self.assertIn("array of tables", check.check_root(self.tree('game = "x"\n'))[0])
        self.assertIn("redump-ps1.dat:", check.check_root(self.tree(self.GOOD, dat="<datafile>"))[0])
        bad_size = DAT_XML.replace('size="10"', 'size="ten"')
        self.assertIn("redump-ps1.dat:", check.check_root(self.tree(self.GOOD, dat=bad_size))[0])
        no_sha1 = DAT_XML.replace(f'sha1="{B}"', '')
        self.assertIn("redump-ps1.dat:", check.check_root(self.tree(self.GOOD, dat=no_sha1))[0])
        root = self.tree(self.GOOD, [("ridge-racer-ntsc-u.toml", "id = \n")])
        self.assertTrue(check.check_root(root)[0].startswith("ridge-racer-ntsc-u.toml:"))
        self.assertEqual(self.main(root), 1)

    def test_manifest_id_must_match_file_name(self):
        root = self.tree(self.GOOD, [("ridge-racer.toml", self.MANIFEST_TOML)])
        p = check.check_root(root)
        self.assertIn("must match the file name", p[0])
        self.assertIn("needs manifests/ridge-racer-ntsc-u.toml", p[1])

    def test_missing_files(self):
        root = self.tree(self.GOOD)
        (root / "manifests/db/ps1.toml").unlink()
        self.assertEqual(len(check.check_root(root)), 1)
        (root / "manifests/db/redump-ps1.dat").unlink()
        self.assertEqual(len(check.check_root(root)), 1)


if __name__ == "__main__":
    unittest.main()
