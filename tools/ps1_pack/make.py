#!/usr/bin/env python3
"""Make a PS1 game pack's module source from the user's dump (#92, ADR 0021).

Usage: python3 tools/ps1_pack/make.py --recomp <ps1_recomp> <manifest.toml> <dump.cue> <out.c>

Checks each file the manifest's [[dump]] lists, beside the CUE, against its size and SHA-1,
then runs ps1_recomp on the CUE with the manifest's [recomp] entries (code the analysis can't
find: functions only reached through pointers). Reads the dump only; never copies it.
"""
import argparse
import hashlib
import subprocess
import sys
import tomllib
from pathlib import Path


def load_entries(manifest):
    """The manifest's [recomp] entries: sorted word-aligned addresses. Raises ValueError."""
    entries = manifest.get("recomp", {}).get("entries", [])
    if not isinstance(entries, list):
        raise ValueError("[recomp] entries must be a list of addresses")
    for e in entries:
        if type(e) is not int or not 0 <= e < 2**32 or e % 4:
            raise ValueError(f"[recomp] entry {e!r} is not a word-aligned 32-bit address")
    if len(set(entries)) != len(entries):
        raise ValueError("[recomp] entries has duplicates")
    return sorted(entries)


def sha1_of(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        while chunk := f.read(8 * 1024 * 1024):
            h.update(chunk)
    return h.hexdigest()


def check_dump(manifest, directory):
    """Problem lines for the dump files in directory that differ from the manifest's [[dump]]."""
    problems = []
    for d in manifest.get("dump", []):
        keys = (("file", str), ("size", int), ("sha1", str))
        if not isinstance(d, dict) or not all(isinstance(d.get(k), t) for k, t in keys):
            problems.append(f"[[dump]] {d!r} needs file, size and sha1")
            continue
        path = Path(directory) / d["file"]
        if not path.is_file():
            problems.append(f"{d['file']}: missing")
        elif path.stat().st_size != d["size"]:
            problems.append(f"{d['file']}: {path.stat().st_size} bytes, the manifest has {d['size']}")
        elif sha1_of(path) != d["sha1"].lower():
            problems.append(f"{d['file']}: SHA-1 differs from the manifest's")
    if not manifest.get("dump"):
        problems.append("the manifest lists no [[dump]] files")
    return problems


def command(recomp, cue, out, entries):
    cmd = [str(recomp), str(cue), "-o", str(out)]
    for e in entries:
        cmd += ["--entry", f"{e:08x}"]
    return cmd


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--recomp", required=True, help="the ps1_recomp binary")
    ap.add_argument("manifest")
    ap.add_argument("cue")
    ap.add_argument("out")
    a = ap.parse_args(argv)
    try:
        manifest = tomllib.loads(Path(a.manifest).read_text(encoding="utf-8"))
        entries = load_entries(manifest)
    except (OSError, UnicodeDecodeError, tomllib.TOMLDecodeError, ValueError) as e:
        print(f"make.py: {a.manifest}: {e}", file=sys.stderr)
        return 1
    problems = check_dump(manifest, Path(a.cue).parent)
    for p in problems:
        print(f"make.py: {p}", file=sys.stderr)
    if problems:
        return 1
    return subprocess.run(command(a.recomp, a.cue, a.out, entries)).returncode


if __name__ == "__main__":
    sys.exit(main())
