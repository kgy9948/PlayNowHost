#!/usr/bin/env python3
"""Writes playnow-host-linux-latest.json, the list PlayNow Host for Linux reads when it looks for updates.

usage: manifest.py <version> <release tag> <folder with the Linux files> [output file]
"""
import hashlib
import json
import os
import re
import sys

version, tag, folder = sys.argv[1:4]
target = sys.argv[4] if len(sys.argv) > 4 else os.path.join(folder, "playnow-host-linux-latest.json")
pattern = re.compile(r"^PlayNowHost-" + re.escape(version) + r"-linux-(x64|arm64)\.(AppImage|deb|rpm|tar\.gz)$")
files = []
for name in sorted(os.listdir(folder)):
    m = pattern.match(name)
    if not m:
        continue
    with open(os.path.join(folder, name), "rb") as f:
        data = f.read()
    files.append({
        "name": name,
        "arch": m[1],
        "url": f"https://github.com/kgy9948/PlayNowHost/releases/download/{tag}/{name}",
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
    })
if not files:
    sys.exit("no Linux files for " + version)
with open(target, "w", encoding="utf-8", newline="\n") as f:
    json.dump({"product": "PlayNow Host", "version": version, "files": files}, f, indent=2)
    f.write("\n")
print(target, len(files), "files")
