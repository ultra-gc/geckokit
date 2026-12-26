"""Third-party files a game builds with, fetched and checked against the hash in its third-party.json:

  {"mods/tracks/some-course": {"from": "mega", "link": "https://mega.nz/folder/...", "inside": "Courses/...",
                               "root": "trackinfo.ini", "sha256": "...", "files": 23, "bytes": 18324551},
   "art/logo.webp": {"from": "url", "url": "https://...", "file": true, "sha256": "..."}}

- from: a module in fetch.sources;
- file: true for a file used as downloaded; otherwise an archive, unpacked into a folder;
- root: keep only the unpacked folder that contains this file;
- mirrors: more sources, tried in order;
- sha256: for a folder the SHA-256 of its sorted lines "<path>\\0<SHA-256>\\n", so it doesn't depend on the archive.

Run: python -m geckokit.fetch <third-party.json> [path ...]        fetch what's missing, check the rest once
     python -m geckokit.fetch <third-party.json> --check [path ...] hash what's on disk again
     python -m geckokit.fetch <third-party.json> --pin [path ...]   write the hashes of what's on disk into the manifest
"""
import hashlib
import re
import shutil
import subprocess
import sys
import time
from pathlib import PurePosixPath

from geckokit.fetch import sources

JUNK = {".DS_Store"}             # in packages made on a Mac


def files_of(folder):
    return sorted((path for path in folder.rglob("*") if path.is_file() and path.name not in JUNK),
                  key=lambda path: path.relative_to(folder).as_posix())


def sha256_of(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def content_hash(path):
    """The sha256 to pin, see above."""
    if path.is_file():
        return sha256_of(path)
    lines = "".join(f"{file.relative_to(path).as_posix()}\0{sha256_of(file)}\n" for file in files_of(path))
    return hashlib.sha256(lines.encode()).hexdigest()


def size_of(path):
    files = [path] if path.is_file() else files_of(path)
    return len(files), sum(file.stat().st_size for file in files)


def members(archive):
    listing = subprocess.run(["7z", "l", "-ba", "-slt", str(archive)], capture_output=True, text=True,
                             check=True).stdout
    return [line[len("Path = "):] for line in listing.splitlines() if line.startswith("Path = ")]


def unpack(archive, out):
    """Refuses a path outside the archive, a link or a device."""
    magic = archive.read_bytes()[:6]
    # MZ: a self-extracting cab, like Microsoft's font installers
    if not magic.startswith((b"PK", b"Rar!", b"7z", b"MZ")):
        raise OSError(f"not an archive (it starts with {magic!r})")
    for name in members(archive):
        path = PurePosixPath(name.replace("\\", "/"))
        if path.is_absolute() or ".." in path.parts or re.match(r"^[A-Za-z]:", name):
            raise OSError(f"the archive has a path outside itself: {name}")
    subprocess.run(["7z", "x", "-y", "-bso0", "-bsp0", f"-o{out}", str(archive)], check=True)
    for path in out.rglob("*"):
        if path.is_symlink() or not (path.is_file() or path.is_dir()):
            raise OSError(f"the archive has a link or a device: {path.relative_to(out)}")
    return out


def package(entry, work):
    """The download from the first source that gives what is pinned, each tried twice; the last failed attempt stays in
    work."""
    failures = []
    for source in [source for source in [entry, *entry.get("mirrors", [])] for _ in range(2)]:
        shutil.rmtree(work, ignore_errors=True)
        work.mkdir(parents=True)
        try:
            got = sources.download(source, work / "download")
            if not entry.get("file"):
                got = got if got.is_dir() else unpack(got, work / "unpacked")
                if entry.get("root"):
                    roots = sorted({marker.parent for marker in got.rglob(entry["root"])})
                    if len(roots) != 1:
                        raise OSError(f"not one folder with {entry['root']}: "
                                      f"{[str(root.relative_to(got)) for root in roots]}")
                    got = roots[0]
                for junk in [path for path in got.rglob("*") if path.name in JUNK]:
                    junk.unlink()
            found = content_hash(got)
            if entry.get("sha256") and found != entry["sha256"]:
                raise ValueError(f"not what is pinned (check what's in {got}, then --pin)")
            return got, found
        except (OSError, ValueError, subprocess.CalledProcessError) as failure:
            failures.append(f"{source['from']}: {failure}")
    raise OSError("; ".join(failures))


def move(source, dest):
    # On Windows a virus scanner can hold a new file for a moment
    for _ in range(10):
        try:
            return source.rename(dest)
        except PermissionError:
            time.sleep(3)
    source.rename(dest)


def fetch(root, name, entry):
    dest = root / name
    work = dest.with_name(dest.name + ".fetching")
    try:
        got, found = package(entry, work)
    except OSError as failure:
        sys.exit(f"{name} can't be fetched: {failure}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    move(got, dest)
    shutil.rmtree(work, ignore_errors=True)
    files, size = size_of(dest)
    print(f"ok: {name} ({files} files, {size / 1e6:.1f} MB)", flush=True)
    return found
