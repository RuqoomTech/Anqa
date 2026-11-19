"""Tests for run.py. Fixtures are built in a temp dir, so no GPL text is committed."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import run

HERE = Path(__file__).resolve().parent

# Short identifying lines only; enough for the audit's patterns.
MIT = "MIT License\n\nPermission is hereby granted, free of charge, to any person obtaining a copy\n"
BSD = "Redistribution and use in source and binary forms, with or without modification,\n"
ZLIB = "Permission is granted to anyone to use this software for any purpose,\n"
APACHE = "                                 Apache License\n                           Version 2.0, January 2004\n"
GPL = "                    GNU GENERAL PUBLIC LICENSE\n                       Version 3, 29 June 2007\n"
LGPL = "                  GNU LESSER GENERAL PUBLIC LICENSE\n                       Version 2.1, February 1999\n"
AGPL = "                    GNU AFFERO GENERAL PUBLIC LICENSE\n                       Version 3, 19 November 2007\n"
POLYFORM_NC = "# PolyForm Noncommercial License 1.0.0\n"
CC_NC = "Creative Commons Attribution-NonCommercial 4.0 International\n"


class AuditTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def write(self, rel, text):
        path = self.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def problems(self):
        return run.audit(self.root)[1]

    def assert_passes(self):
        self.assertEqual(self.problems(), [])

    def assert_fails(self, needle):
        problems = self.problems()
        self.assertTrue(problems, "expected the audit to fail")
        self.assertTrue(any(needle in p for p in problems), problems)

    def test_no_dependencies_passes(self):
        self.write("third_party/.gitkeep", "")
        self.assert_passes()

    def test_allowed_licenses_pass(self):
        for name, text in [("mit", MIT), ("bsd", BSD), ("zlib", ZLIB), ("apache", APACHE)]:
            self.write(f"third_party/{name}/LICENSE", text)
        self.write("third_party/copying/COPYING.txt", MIT)
        self.assert_passes()

    def test_forbidden_licenses_fail(self):
        for name, text, expected in [
            ("gpl", GPL, "GPL"), ("lgpl", LGPL, "LGPL"), ("agpl", AGPL, "AGPL"),
            ("polyform", POLYFORM_NC, "PolyForm-Noncommercial"), ("ccnc", CC_NC, "CC-NC"),
        ]:
            with self.subTest(name=name):
                self.write(f"third_party/{name}/LICENSE", text)
                self.assert_fails(f"third_party/{name}/LICENSE: {expected} license text")

    def test_missing_license_fails(self):
        self.write("third_party/nolicense/src/main.c", "int main(void) { return 0; }\n")
        self.assert_fails("third_party/nolicense: no license found")

    def test_unrecognised_license_fails(self):
        self.write("third_party/odd/LICENSE", "Do whatever you like, but ask first.\n")
        self.assert_fails("not recognised")

    def test_nested_lgpl_file_in_mit_dependency_fails(self):
        # Like xboxrecomp: MIT at the top, LGPL files deeper in the tree.
        self.write("third_party/mixed/LICENSE", MIT)
        self.write("third_party/mixed/src/apu/apu.c", "// SPDX-License-Identifier: LGPL-2.1-or-later\n")
        self.assert_fails("third_party/mixed/src/apu/apu.c: SPDX 'LGPL-2.1-or-later'")

    def test_nested_gpl_license_file_fails(self):
        self.write("third_party/mixed/LICENSE", MIT)
        self.write("third_party/mixed/extras/COPYING", GPL)
        self.assert_fails("third_party/mixed/extras/COPYING: GPL")

    def test_spdx_expressions(self):
        self.assertTrue(run.classify_spdx("MIT"))
        self.assertTrue(run.classify_spdx("Apache-2.0 WITH LLVM-exception"))
        self.assertTrue(run.classify_spdx("MIT OR GPL-2.0-only"))
        self.assertTrue(run.classify_spdx("(BSD-3-Clause AND Zlib)"))
        self.assertFalse(run.classify_spdx("GPL-2.0-or-later"))
        self.assertFalse(run.classify_spdx("MIT AND GPL-3.0-only"))
        self.assertFalse(run.classify_spdx("GPL-2.0-only WITH Classpath-exception-2.0"))
        self.assertFalse(run.classify_spdx("CC-BY-NC-4.0"))
        self.assertFalse(run.classify_spdx("BSL-1.0"))

    def test_spdx_grouping(self):
        # Regression (Codex review on #14): GPL stays mandatory despite the allowed OR inside.
        self.assertFalse(run.classify_spdx("GPL-2.0-only AND (MIT OR BSD-3-Clause)"))
        self.assertFalse(run.classify_spdx("(MIT OR BSD-3-Clause) AND GPL-2.0-only"))
        self.assertTrue(run.classify_spdx("(MIT OR GPL-2.0-only) AND Apache-2.0"))
        self.assertTrue(run.classify_spdx("MIT AND (Zlib OR GPL-3.0-only)"))
        # AND binds tighter than OR: this is MIT OR (GPL AND Zlib).
        self.assertTrue(run.classify_spdx("MIT OR GPL-3.0-only AND Zlib"))
        self.assertFalse(run.classify_spdx("GPL-3.0-only OR GPL-2.0-only AND MIT"))
        self.assertTrue(run.classify_spdx("((Apache-2.0 WITH LLVM-exception))"))

    def test_spdx_malformed_fails(self):
        for expression in ["", "MIT AND", "(MIT", "MIT)", "OR MIT", "MIT WITH", "MIT GPL-2.0-only"]:
            with self.subTest(expression=expression):
                self.assertFalse(run.classify_spdx(expression))

    def test_grouped_spdx_tag_in_dependency_fails(self):
        self.write("third_party/dep/LICENSE", MIT)
        self.write("third_party/dep/src/x.c", "// SPDX-License-Identifier: GPL-2.0-only AND (MIT OR BSD-3-Clause)\n")
        self.assert_fails("SPDX 'GPL-2.0-only AND (MIT OR BSD-3-Clause)' is not allowed")

    def test_spdx_only_dependency_passes(self):
        self.write("third_party/tagged/lib.h", "/* SPDX-License-Identifier: Zlib */\n")
        self.assert_passes()

    def test_gitmodules_paths_are_scanned(self):
        self.write(".gitmodules", '[submodule "ext"]\n\tpath = external/ext\n\turl = https://example.invalid/ext\n')
        self.write("external/ext/LICENSE", GPL)
        self.assert_fails("external/ext/LICENSE: GPL")

    def test_gitmodules_key_case_is_ignored(self):
        # Regression (Codex review on #14, issue #17): Git keys are case-insensitive.
        self.write(".gitmodules", '[Submodule "ext"]\n\tPath = external/ext\n')
        self.write("external/ext/LICENSE", GPL)
        self.assert_fails("external/ext/LICENSE: GPL")

    def test_gitmodules_quoted_path_with_spaces(self):
        self.write(".gitmodules", '# comment\n[submodule "ext"]\n\tpath = "ext lib/dep" ; trailing comment\n')
        self.write("ext lib/dep/LICENSE", GPL)
        self.assert_fails("ext lib/dep/LICENSE: GPL")

    def test_malformed_gitmodules_fails(self):
        self.write(".gitmodules", '[submodule "broken"\n\tpath = x\n')
        self.assert_fails(".gitmodules: git cannot read it")

    def test_gitmodules_path_outside_repo_fails(self):
        self.write(".gitmodules", '[submodule "escape"]\n\tpath = ../elsewhere\n')
        self.assert_fails("outside the repo")

    def test_gitmodules_without_paths_passes(self):
        self.write(".gitmodules", '[submodule "x"]\n\turl = https://example.invalid/x\n')
        self.assert_passes()

    def test_submodule_not_checked_out_fails(self):
        self.write(".gitmodules", '[submodule "gone"]\n\tpath = third_party/gone\n')
        self.assert_fails("not checked out")

    def test_dot_git_is_ignored(self):
        self.write("third_party/dep/LICENSE", MIT)
        self.write("third_party/dep/.git/COPYING", GPL)
        self.assert_passes()

    def test_license_named_first_wins(self):
        # Regression: the GPLv3 text mentions the AGPL in section 13 and was labelled AGPL.
        affero = "\n  13. Use with the GNU Affero General Public License.\n"
        self.assertEqual(run.classify_text(GPL + affero), ("forbidden", "GPL"))
        self.assertEqual(run.classify_text(LGPL + "GNU General Public License\n"), ("forbidden", "LGPL"))
        self.assertEqual(run.classify_text(AGPL + "GNU General Public License\n"), ("forbidden", "AGPL"))

    # Reviewed exceptions (issue #21).
    def except_files(self, *entries):
        self.write("docs/decisions/0007-dep.md", "# 0007: dep\n")
        self.write(run.EXCEPTIONS_FILE, json.dumps(list(entries)))

    def entry(self, rel, **overrides):
        return {"path": rel, "license": "BSD-3-Clause", "reason": "tri-licensed, we take BSD", "adr": "0007", **overrides}

    def test_excepted_file_passes_and_is_reported(self):
        self.write("third_party/dep/LICENSE", MIT)
        self.write("third_party/dep/hid/LICENSE-gpl3.txt", GPL)
        self.except_files(self.entry("third_party/dep/hid/LICENSE-gpl3.txt"))
        report, problems = run.audit(self.root)
        self.assertEqual(problems, [])
        self.assertIn("EXCEPTED third_party/dep/hid/LICENSE-gpl3.txt (BSD-3-Clause, ADR 0007)", report)

    def test_unlisted_gpl_file_still_fails(self):
        self.write("third_party/dep/LICENSE", MIT)
        self.write("third_party/dep/hid/LICENSE-gpl3.txt", GPL)
        self.write("third_party/dep/other/COPYING", GPL)
        self.except_files(self.entry("third_party/dep/hid/LICENSE-gpl3.txt"))
        self.assertEqual(self.problems(), ["third_party/dep/other/COPYING: GPL license text"])

    def test_excepted_file_is_not_the_dependency_license(self):
        self.write("third_party/dep/COPYING", "Placed in the public domain.\n")
        self.except_files(self.entry("third_party/dep/COPYING", license="public domain"))
        self.assert_fails("third_party/dep: no license found")

    def test_excepted_file_allowed_text_is_not_the_dependency_license(self):
        # Regression (Codex review on #48): MIT text plus a forbidden SPDX tag in one excepted file.
        self.write("third_party/dep/LICENSE", MIT + "SPDX-License-Identifier: GPL-3.0-only\n")
        self.except_files(self.entry("third_party/dep/LICENSE", license="MIT"))
        self.assert_fails("third_party/dep: no license found")

    def test_exception_entry_needs_every_field(self):
        self.write("third_party/dep/LICENSE", GPL)
        for key in run.EXCEPTION_KEYS:
            with self.subTest(key=key):
                self.except_files(self.entry("third_party/dep/LICENSE", **{key: " "}))
                self.assert_fails(f"entry 1: missing {key}")

    def test_exception_adr_must_exist(self):
        self.write("third_party/dep/LICENSE", GPL)
        for adr in ["0099", "7", "../0007"]:
            with self.subTest(adr=adr):
                self.except_files(self.entry("third_party/dep/LICENSE", adr=adr))
                self.assert_fails(f"ADR '{adr}' not found")

    def test_exception_path_must_be_an_existing_repo_file(self):
        self.write("third_party/dep/LICENSE", GPL)
        for path in ["third_party/dep/GONE", "third_party/dep", "third_party/dep/../dep/LICENSE", "../outside"]:
            with self.subTest(path=path):
                self.except_files(self.entry(path))
                self.assert_fails("is not a file in the repo")

    def test_stale_exception_fails(self):
        self.write("third_party/dep/LICENSE", MIT)
        self.except_files(self.entry("third_party/dep/LICENSE"))
        self.assert_fails("'third_party/dep/LICENSE' has no license problem to except")

    def test_duplicate_exception_fails(self):
        self.write("third_party/dep/LICENSE", GPL)
        self.except_files(self.entry("third_party/dep/LICENSE"), self.entry("third_party/dep/LICENSE"))
        self.assert_fails("listed twice")

    def test_malformed_exceptions_file_fails(self):
        for text, expected in [("[{", "cannot read it"), ("{}", "must be a JSON list"), ("[1]", "must be an object")]:
            with self.subTest(text=text):
                self.write(run.EXCEPTIONS_FILE, text)
                self.assert_fails(expected)

    def test_repo_exceptions_file_is_valid(self):
        run.load_exceptions(HERE.parents[1])  # raises AuditError on a bad entry

    def test_cli_exit_codes(self):
        script = HERE / "run.py"
        self.write("third_party/ok/LICENSE", MIT)
        ok = subprocess.run([sys.executable, str(script), "--root", str(self.root)], capture_output=True, text=True)
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.write("third_party/bad/LICENSE", GPL)
        bad = subprocess.run([sys.executable, str(script), "--root", str(self.root)], capture_output=True, text=True)
        self.assertEqual(bad.returncode, 1, bad.stdout + bad.stderr)
        self.assertIn("PROBLEM: third_party/bad/LICENSE: GPL", bad.stderr)


if __name__ == "__main__":
    unittest.main()
