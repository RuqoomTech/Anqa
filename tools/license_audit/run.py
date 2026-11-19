#!/usr/bin/env python3
"""License audit for Anqa (ADR 0001).

Scans every git submodule path and every directory under third_party/. Fails when any
dependency contains GPL, LGPL, AGPL or noncommercial licensed files, or has no license we
recognise as MIT, BSD, zlib or Apache-2.0.

Reviewed exceptions live in tools/license_audit/exceptions.json: a list of
{"path", "license", "reason", "adr"} objects. "path" is a file relative to the repo root,
"license" is the license we use it under, "adr" is the 4-digit ADR that approves it. A
listed file's problems are dropped. A bad entry, a missing file or ADR, or an entry that
no longer matches any problem fails the audit.

Usage: python3 tools/license_audit/run.py [--root REPO_ROOT]
Exit code 0 = pass, 1 = fail.
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

ALLOWED_SPDX = {"MIT", "BSD-2-Clause", "BSD-3-Clause", "Zlib", "Apache-2.0"}
ALLOWED_EXCEPTIONS = {"LLVM-exception"}

# The license named first in the text wins: the GPLv3 text mentions the AGPL in section 13,
# LGPL and AGPL texts mention the GPL after their own title.
FORBIDDEN_TEXT = [
    ("AGPL", re.compile(r"GNU\s+AFFERO\s+GENERAL\s+PUBLIC\s+LICENSE", re.I)),
    ("LGPL", re.compile(r"GNU\s+(LESSER|LIBRARY)\s+GENERAL\s+PUBLIC\s+LICENSE", re.I)),
    ("GPL", re.compile(r"GNU\s+GENERAL\s+PUBLIC\s+LICENSE", re.I)),
    ("PolyForm-Noncommercial", re.compile(r"PolyForm\s+Noncommercial", re.I)),
    ("CC-NC", re.compile(r"Creative\s+Commons.{0,200}?Non-?Commercial|\bCC[\s-]BY(-SA)?-NC\b", re.I | re.S)),
]
ALLOWED_TEXT = [
    ("Apache-2.0", re.compile(r"Apache\s+License.{0,40}?Version\s+2\.0", re.I | re.S)),
    ("MIT", re.compile(r"Permission\s+is\s+hereby\s+granted,\s+free\s+of\s+charge", re.I)),
    ("BSD", re.compile(r"Redistribution\s+and\s+use\s+in\s+source\s+and\s+binary\s+forms", re.I)),
    ("Zlib", re.compile(r"Permission\s+is\s+granted\s+to\s+anyone\s+to\s+use\s+this\s+software\s+for\s+any\s+purpose", re.I)),
]

LICENSE_FILE = re.compile(r"^(LICEN[CS]E|COPYING|UNLICENSE)([.\-_].*)?$", re.I)
SPDX_TAG = re.compile(r"SPDX-License-Identifier:\s*([A-Za-z0-9.+\-() ]+)")
HEAD_BYTES = 4096
LICENSE_BYTES = 65536
EXCEPTIONS_FILE = "tools/license_audit/exceptions.json"
EXCEPTION_KEYS = ("path", "license", "reason", "adr")


class AuditError(Exception):
    """The audit cannot tell what to scan; it must fail rather than pass."""


def submodule_paths(gitmodules: Path) -> list[str]:
    """Submodule paths as Git reads them (case-insensitive keys, quoting, comments)."""
    try:
        result = subprocess.run(
            ["git", "config", "-z", "--file", str(gitmodules), "--get-regexp", r"^submodule\..*\.path$"],
            capture_output=True, text=True, encoding="utf-8",
        )
    except FileNotFoundError:
        raise AuditError(".gitmodules: git is not installed, cannot read submodule paths")
    if result.returncode == 1 and not result.stderr.strip():
        return []  # valid file, no submodule paths
    if result.returncode != 0:
        raise AuditError(f".gitmodules: git cannot read it: {result.stderr.strip()}")
    # -z output: "key\nvalue\0" per entry, so paths with spaces stay intact.
    return [entry.split("\n", 1)[1] for entry in result.stdout.split("\0") if "\n" in entry]


def dependency_dirs(root: Path) -> list[Path]:
    """Submodule paths from .gitmodules plus each directory directly under third_party/."""
    dirs: list[Path] = []
    gitmodules = root / ".gitmodules"
    if gitmodules.is_file():
        for rel in submodule_paths(gitmodules):
            path = (root / rel).resolve()
            if not path.is_relative_to(root.resolve()):
                raise AuditError(f".gitmodules: submodule path '{rel}' is outside the repo")
            dirs.append(path)
    third_party = root / "third_party"
    if third_party.is_dir():
        dirs.extend(p for p in sorted(third_party.iterdir()) if p.is_dir())
    # Resolve so relative_to() works when a Python mixes / and \ in Windows paths (MSYS2).
    unique: list[Path] = []
    for d in (d.resolve() for d in dirs):
        if d not in unique:
            unique.append(d)
    return unique


def load_exceptions(root: Path) -> dict[str, dict]:
    """Reviewed exceptions by path. A missing file means no exceptions."""
    path = root / EXCEPTIONS_FILE
    if not path.is_file():
        return {}
    try:
        entries = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise AuditError(f"{EXCEPTIONS_FILE}: cannot read it: {e}")
    if not isinstance(entries, list):
        raise AuditError(f"{EXCEPTIONS_FILE}: must be a JSON list")
    exceptions: dict[str, dict] = {}
    for i, entry in enumerate(entries, 1):
        where = f"{EXCEPTIONS_FILE} entry {i}"
        if not isinstance(entry, dict):
            raise AuditError(f"{where}: must be an object")
        missing = [k for k in EXCEPTION_KEYS if not isinstance(entry.get(k), str) or not entry[k].strip()]
        if missing:
            raise AuditError(f"{where}: missing {', '.join(missing)}")
        rel, adr = entry["path"], entry["adr"]
        if not re.fullmatch(r"\d{4}", adr) or not any((root / "docs" / "decisions").glob(f"{adr}-*.md")):
            raise AuditError(f"{where}: ADR '{adr}' not found in docs/decisions")
        target = (root / rel).resolve()
        if not target.is_relative_to(root) or target.relative_to(root).as_posix() != rel or not target.is_file():
            raise AuditError(f"{where}: '{rel}' is not a file in the repo (use a / path relative to the root)")
        if rel in exceptions:
            raise AuditError(f"{where}: '{rel}' is listed twice")
        exceptions[rel] = entry
    return exceptions


def classify_text(text: str) -> tuple[str, str | None]:
    """Return ("forbidden"|"allowed"|"unknown", license name)."""
    hits = [(m.start(), name) for name, pattern in FORBIDDEN_TEXT if (m := pattern.search(text))]
    if hits:
        return "forbidden", min(hits)[1]
    for name, pattern in ALLOWED_TEXT:
        if pattern.search(text):
            return "allowed", name
    return "unknown", None


def classify_spdx(expression: str) -> bool:
    """True if we can use the code under allowed licenses only.

    SPDX grammar: OR binds loosest, then AND, then WITH; parentheses group.
    OR passes if either side passes, AND only if both do. A malformed expression fails.
    """
    tokens = re.findall(r"\(|\)|[^\s()]+", expression)
    pos = 0

    def peek() -> str | None:
        return tokens[pos] if pos < len(tokens) else None

    def take() -> str:
        nonlocal pos
        if pos >= len(tokens):
            raise ValueError("unexpected end")
        pos += 1
        return tokens[pos - 1]

    def parse_or() -> bool:
        result = parse_and()
        while (peek() or "").upper() == "OR":
            take()
            right = parse_and()  # always parse the right side so syntax errors surface
            result = result or right
        return result

    def parse_and() -> bool:
        result = parse_term()
        while (peek() or "").upper() == "AND":
            take()
            right = parse_term()
            result = result and right
        return result

    def parse_term() -> bool:
        token = take()
        if token == "(":
            result = parse_or()
            if take() != ")":
                raise ValueError("missing )")
            return result
        if token == ")" or token.upper() in ("AND", "OR", "WITH"):
            raise ValueError(f"unexpected {token}")
        ok = token in ALLOWED_SPDX
        if (peek() or "").upper() == "WITH":
            take()
            ok = ok and take() in ALLOWED_EXCEPTIONS
        return ok

    try:
        result = parse_or()
        return result and pos == len(tokens)
    except ValueError:
        return False


def read_head(path: Path, size: int) -> str:
    try:
        with path.open("rb") as f:
            return f.read(size).decode("utf-8", errors="replace")
    except OSError:
        return ""


def audit_dependency(dep: Path, root: Path, exceptions: dict[str, dict] | None = None) -> tuple[list[str], list[str], set[str]]:
    """Return (allowed license names found, problems, excepted paths that had problems)."""
    exceptions = exceptions or {}
    found: list[str] = []
    problems: list[str] = []
    excepted: set[str] = set()
    for path in sorted(dep.rglob("*")):
        if ".git" in path.relative_to(dep).parts or not path.is_file():
            continue
        rel = path.relative_to(root).as_posix()
        file_found: list[str] = []
        file_problems: list[str] = []
        if LICENSE_FILE.match(path.name):
            verdict, name = classify_text(read_head(path, LICENSE_BYTES))
            if verdict == "forbidden":
                file_problems.append(f"{rel}: {name} license text")
            elif verdict == "allowed":
                file_found.append(name)
            else:
                file_problems.append(f"{rel}: license file not recognised as MIT, BSD, zlib or Apache-2.0")
        for m in SPDX_TAG.finditer(read_head(path, HEAD_BYTES)):
            expression = m.group(1).strip(" -")  # drop comment tails like "-->"
            if classify_spdx(expression):
                file_found.append(expression)
            else:
                file_problems.append(f"{rel}: SPDX '{expression}' is not allowed")
        # An excepted file never counts as the dependency's license (Codex review on #48).
        if file_problems and rel in exceptions:
            excepted.add(rel)
        else:
            found.extend(file_found)
            problems.extend(file_problems)
    if not found and not problems:
        problems.append(f"{dep.relative_to(root).as_posix()}: no license found")
    return sorted(set(found)), problems, excepted


def audit(root: Path) -> tuple[list[str], list[str]]:
    """Return (report lines, problems). An empty problems list means the audit passed."""
    root = root.resolve()
    report: list[str] = []
    problems: list[str] = []
    try:
        deps = dependency_dirs(root)
        exceptions = load_exceptions(root)
    except AuditError as e:
        return report, [str(e)]
    used: set[str] = set()
    for dep in deps:
        name = dep.relative_to(root).as_posix()
        if not dep.is_dir():
            problems.append(f"{name}: listed in .gitmodules but not checked out")
            continue
        found, dep_problems, excepted = audit_dependency(dep, root, exceptions)
        problems.extend(dep_problems)
        used |= excepted
        status = "FAIL" if dep_problems else "OK"
        report.append(f"{status:4} {name} ({', '.join(found) or 'none'})")
    for rel, entry in sorted(exceptions.items()):
        if rel in used:
            report.append(f"EXCEPTED {rel} ({entry['license']}, ADR {entry['adr']})")
        else:
            problems.append(f"{EXCEPTIONS_FILE}: '{rel}' has no license problem to except; remove the entry")
    return report, problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    args = parser.parse_args(argv)

    report, problems = audit(args.root.resolve())
    if not report and not problems:
        print("license audit: no third-party dependencies found")
    for line in report:
        print(line)
    for problem in problems:
        print(f"PROBLEM: {problem}", file=sys.stderr)
    print(f"license audit: {'FAILED' if problems else 'passed'}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
