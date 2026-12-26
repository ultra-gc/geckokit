"""Compares an ISO file by file with the manifest of another, as code.same does for the DOL. The manifest's first line
is the whole ISO, so a change in file order or shared bytes shows up too. boot.bin is hashed without its layout
fields.

Run: python -m geckokit.disc.same <iso> <manifest> [--keep]
     --keep writes the manifest of the ISO instead.
"""
import hashlib
import sys
from pathlib import Path

from geckokit.disc import CHUNK, Disc


def sha1(iso, offset, size):
    found = hashlib.sha1()
    iso.seek(offset)
    while size:
        block = iso.read(min(CHUNK, size))
        found.update(block)
        size -= len(block)
    return found.hexdigest()


def manifest(path):
    """{path: (sha1, size)} for every file, and "*" for the whole ISO"""
    disc = Disc(path)
    size = Path(path).stat().st_size
    with open(path, "rb") as iso:
        found = {"*": (sha1(iso, 0, size), size)}
        for name, (offset, length) in disc.retail.items():
            found[name] = (sha1(iso, offset, length), length)
    # The DOL and FST offsets and sizes, the first file's offset and the files' size
    boot = bytearray(disc.read("sys/boot.bin"))
    boot[0x420:0x430] = bytes(16)
    boot[0x434:0x43C] = bytes(8)
    found["sys/boot.bin"] = (hashlib.sha1(boot).hexdigest(), len(boot))
    return found


def main():
    if len(sys.argv) not in (3, 4) or sys.argv[3:] not in ([], ["--keep"]):
        sys.exit("python -m geckokit.disc.same <iso> <manifest> [--keep]")
    iso, kept = sys.argv[1], Path(sys.argv[2])
    if not sys.argv[3:] and not kept.is_file():
        sys.exit(f"no {kept}: keep one of the build to compare with first, with --keep")
    now = manifest(iso)
    if sys.argv[3:]:
        kept.write_text("".join(f"{sha} {size} {name}\n" for name, (sha, size) in sorted(now.items())))
        print(f"ok: {kept}")
        return 0
    before = {}
    for line in kept.read_text().splitlines():
        sha, size, name = line.split(" ", 2)
        before[name] = (sha, int(size))
    if now["*"] == before["*"]:
        print(f"the same ISO as {kept}")
        return 0
    for name in sorted(before.keys() | now.keys()):
        if name == "*" or before.get(name) == now.get(name):
            continue
        if name not in now:
            print(f"gone {name}")
        elif name not in before:
            print(f"new {name}")
        else:
            print(f"changed {name} ({before[name][1]:,} -> {now[name][1]:,})")
    if all(before.get(name) == now.get(name) for name in before.keys() | now.keys() if name != "*"):
        print("the same files in another layout (order or shared bytes)")
    print(f"the ISO: {before['*'][1]:,} -> {now['*'][1]:,} bytes")
    return 1


if __name__ == "__main__":
    sys.exit(main())
