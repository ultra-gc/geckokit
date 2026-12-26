"""Run: python -m geckokit.disc read <iso> <path> <out>           writes one file of a disc
     python -m geckokit.disc save <iso> <out.iso> <layer> [last]  writes the disc with the layer over it"""
import sys
from pathlib import Path

from geckokit.disc import Disc

command, iso, *args = sys.argv[1:]
if command == "read":
    Path(args[1]).parent.mkdir(parents=True, exist_ok=True)
    Path(args[1]).write_bytes(Disc(iso).read(args[0]))
elif command == "save":
    Disc(iso, args[1]).save(args[0], *args[2:])
else:
    sys.exit(f"no command {command}")
