#!/usr/bin/env python3
"""Hash disc images for Anqa game manifests.

Usage: python3 tools/hash_dump.py <image> [<image> ...]
Prints size, SHA-256, SHA-1 and MD5. Reads the file only; never copies or uploads it.
"""
import hashlib
import os
import sys


def hash_file(path: str) -> dict:
    h256, h1, h5 = hashlib.sha256(), hashlib.sha1(), hashlib.md5()
    with open(path, "rb") as f:
        while chunk := f.read(8 * 1024 * 1024):
            h256.update(chunk)
            h1.update(chunk)
            h5.update(chunk)
    return {
        "size": os.path.getsize(path),
        "sha256": h256.hexdigest(),
        "sha1": h1.hexdigest(),
        "md5": h5.hexdigest(),
    }


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__.strip())
        return 1
    for path in sys.argv[1:]:
        if not os.path.isfile(path):
            print(f"Not a file: {path}", file=sys.stderr)
            continue
        r = hash_file(path)
        print(f"{os.path.basename(path)}")
        print(f"  size   = {r['size']}")
        print(f"  sha256 = \"{r['sha256']}\"")
        print(f"  sha1   = \"{r['sha1']}\"")
        print(f"  md5    = {r['md5']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
