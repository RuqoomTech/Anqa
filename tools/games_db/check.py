#!/usr/bin/env python3
"""Check the PS1 game database against Redump's datfile and the manifests (ADR 0012).

Usage: python3 tools/games_db/check.py [--root DIR]
Reads DIR/manifests/db/ps1.toml, DIR/manifests/db/redump-ps1.dat and DIR/manifests/*.toml
(files starting with "_" are templates). Prints one line per problem and exits 1, or exits 0
when there are none.
"""
import argparse
import re
import sys
import tomllib
import xml.etree.ElementTree as ET
from pathlib import Path

DB = Path("manifests/db/ps1.toml")
DAT = Path("manifests/db/redump-ps1.dat")
REGIONS = {"NTSC-U", "NTSC-J", "PAL"}
STATUSES = {"untested", "boots", "playable"}
NEEDS_MANIFEST = {"boots", "playable"}
REQUIRED = {"id", "title", "region", "redump", "status"}
KEYS = REQUIRED | {"serials", "notes"}
ID_RE = re.compile(r"[a-z0-9]+(?:-[a-z0-9]+)*")
# Most PS1 serials are four letters and five digits; a few (educational discs) are three and six.
SERIAL_RE = re.compile(r"[A-Z]{3,4}-[0-9]{5,6}")
SHA1_RE = re.compile(r"[0-9a-f]{40}")
SHA256_RE = re.compile(r"[0-9a-f]{64}")


def load_dat(text):
    """Redump datfile XML -> {game name: {(file, size, sha1), ...}}."""
    games = {}
    for g in ET.fromstring(text).iter("game"):
        games[g.get("name")] = {(r.get("name"), int(r.get("size")), r.get("sha1").lower()) for r in g.iter("rom")}
    return games


def dump_files(manifest):
    """The manifest's [[dump]] entries as {(file, size, sha1)}, or None if any is malformed
    (each needs file, size, sha1 and sha256)."""
    dumps = manifest.get("dump")
    if not isinstance(dumps, list) or not dumps:
        return None
    files = set()
    for d in dumps:
        if not isinstance(d, dict) or not isinstance(d.get("file"), str) or type(d.get("size")) is not int:
            return None
        for key, pattern in (("sha1", SHA1_RE), ("sha256", SHA256_RE)):
            if not isinstance(d.get(key), str) or not pattern.fullmatch(d[key].lower()):
                return None
        files.add((d["file"], d["size"], d["sha1"].lower()))
    return files


def check_games(games, manifests, dat):
    """games: the [[game]] tables; manifests: {id: manifest table}; dat: from load_dat().
    Returns problem lines."""
    problems = []
    ids = set()
    serials = {}
    redump_names = {}
    prev_id = None
    for n, g in enumerate(games, 1):
        if not isinstance(g, dict):
            problems.append(f"game {n}: not a table")
            continue
        gid = g.get("id")
        where = gid if isinstance(gid, str) and gid else f"game {n}"
        problems += [f"{where}: missing {k}" for k in sorted(REQUIRED - g.keys())]
        problems += [f"{where}: unknown key {k}" for k in sorted(g.keys() - KEYS)]

        if "id" in g:
            if not isinstance(gid, str) or not ID_RE.fullmatch(gid):
                problems.append(f"{where}: id must be lowercase letters, digits and dashes")
            elif gid in ids:
                problems.append(f"{where}: duplicate id")
            else:
                if prev_id is not None and gid < prev_id:
                    problems.append(f"{where}: not sorted by id (comes after {prev_id})")
                ids.add(gid)
                prev_id = gid
        if "title" in g and (not isinstance(g["title"], str) or not g["title"].strip()):
            problems.append(f"{where}: title must be a non-empty string")
        if "region" in g and not (isinstance(g["region"], str) and g["region"] in REGIONS):
            problems.append(f"{where}: region must be one of {', '.join(sorted(REGIONS))}")
        status = g.get("status") if isinstance(g.get("status"), str) else None
        if "status" in g and status not in STATUSES:
            problems.append(f"{where}: status must be one of {', '.join(sorted(STATUSES))}")
        if "notes" in g and not isinstance(g["notes"], str):
            problems.append(f"{where}: notes must be a string")

        redump = g.get("redump")
        if "redump" in g:
            if not isinstance(redump, str) or redump not in dat:
                problems.append(f"{where}: redump {redump!r} is not a game in {DAT.as_posix()}")
                redump = None
            elif redump in redump_names:
                problems.append(f"{where}: redump {redump!r} already used by {redump_names[redump]}")
            else:
                redump_names[redump] = where

        if "serials" in g:
            s = g["serials"]
            if not isinstance(s, list) or not s:
                problems.append(f"{where}: serials must be a non-empty list")
                s = []
            for serial in s:
                if not isinstance(serial, str) or not SERIAL_RE.fullmatch(serial):
                    problems.append(f"{where}: serial {serial!r} is not like SLUS-01234 (or ABC-123456)")
                elif serial in serials:
                    problems.append(f"{where}: serial {serial} already used by {serials[serial]}")
                else:
                    serials[serial] = where

        m = manifests.get(gid) if isinstance(gid, str) else None
        if m is None:
            if status in NEEDS_MANIFEST:
                problems.append(f"{where}: status {status} needs manifests/{gid}.toml")
            continue
        for key in ("title", "region"):
            if key in g and m.get(key) != g[key]:
                problems.append(f"{where}: {key} {g[key]!r} but the manifest has {m.get(key)!r}")
        if m.get("platform") != "ps1":
            problems.append(f"{where}: the manifest's platform is {m.get('platform')!r}, not 'ps1'")
        if redump is not None:
            files = dump_files(m)
            if files is None:
                problems.append(f"{where}: every manifest [[dump]] needs file, size, sha1 and sha256")
            elif files != dat[redump]:
                problems.append(f"{where}: the manifest's dump files, sizes and sha1s differ from Redump's {redump!r}")

    for mid in sorted(k for k, m in manifests.items() if m.get("platform") == "ps1" and k not in ids):
        problems.append(f"manifest {mid}: no entry in {DB.as_posix()}")
    return problems


def load_manifests(directory):
    """Returns ({id: table}, problems) for every manifest in directory except templates."""
    manifests, problems = {}, []
    for path in sorted(directory.glob("*.toml")):
        if path.name.startswith("_"):
            continue
        try:
            m = tomllib.loads(path.read_text(encoding="utf-8"))
        except (OSError, UnicodeDecodeError, tomllib.TOMLDecodeError) as e:
            problems.append(f"{path.name}: {e}")
            continue
        mid = m.get("id")
        if mid != path.stem:
            problems.append(f"{path.name}: id {mid!r} must match the file name")
            continue
        manifests[mid] = m
    return manifests, problems


def check_root(root):
    """Checks the database, datfile and manifests under root. Returns problem lines."""
    try:
        dat = load_dat((root / DAT).read_bytes())
    except (OSError, ET.ParseError, AttributeError, TypeError, ValueError) as e:
        return [f"{DAT.as_posix()}: {e}"]
    try:
        db = tomllib.loads((root / DB).read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, tomllib.TOMLDecodeError) as e:
        return [f"{DB.as_posix()}: {e}"]
    problems = [f"{DB.as_posix()}: unknown top-level key {k}" for k in sorted(db.keys() - {"game"})]
    games = db.get("game", [])
    if not isinstance(games, list):
        return problems + [f"{DB.as_posix()}: game must be an array of tables ([[game]])"]
    manifests, mproblems = load_manifests(root / "manifests")
    return problems + mproblems + check_games(games, manifests, dat)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    args = parser.parse_args(argv)
    problems = check_root(args.root)
    for p in problems:
        print(p)
    if not problems:
        print(f"{DB.as_posix()}: ok")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
