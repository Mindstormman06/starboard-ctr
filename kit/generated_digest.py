#!/usr/bin/env python3
"""generated_digest.py DIR: one SHA-256 over the generated C++ (every .cpp and .h, by name), the
identity the kit's profile was collected for (kit/profile/profile.json)."""
import hashlib
import sys
from pathlib import Path

digest = hashlib.sha256()
for path in sorted(Path(sys.argv[1]).iterdir()):
    if path.suffix in (".cpp", ".h"):
        digest.update(path.name.encode() + b"\0")
        digest.update(path.read_bytes())
print(digest.hexdigest())
