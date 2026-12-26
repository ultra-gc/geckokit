"""Extracts a file from an archive on a disc, by its name in any of the archive's folders.

Run: arc_file.py <iso> <path of the arc on the disc> <name> <out>
"""
import sys
from pathlib import Path

from geckokit.disc import Disc
from geckokit.disc.rarc import Archive

iso, arc_path, name, out = sys.argv[1:]
archive = Archive.from_bytes(Disc(iso).read(arc_path))
for folder in archive.root.walk():
    for found, file in folder.files.items():
        if found.lower() == name.lower():
            Path(out).write_bytes(file.getvalue())
            sys.exit()
sys.exit(f"no {name} in {arc_path}")
