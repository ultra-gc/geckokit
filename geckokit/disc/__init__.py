"""An ISO's files with a folder laid out like an extracted disc over them, written out as a new ISO. Links and removals
only exist in this Disc, so other code that needs them makes the same calls on its own Disc.

The disc ends at the 32 KiB boundary after its last file, since reads round up to 32 bytes and Dolphin hangs the game on
a read past the end of the ISO.
"""
import fnmatch
import struct
from pathlib import Path

MAX_SIZE = 1459978240
BOOT = 0x440
BI2 = 0x2000
APPLOADER = 0x2440
DOL_ALIGN = 0x2000
FILES_ALIGN = 0x8000
FILE_ALIGN = 4
CHUNK = 1 << 24
# A DOL header: 7 text then 11 data sections, each with file offset, address and size
DOL_SECTIONS = struct.Struct(">18I18I18I")


def align(value, alignment):
    return (value + alignment - 1) & -alignment


def dol_size(head):
    """The size up to the end of the last section, from a DOL header."""
    fields = DOL_SECTIONS.unpack_from(head)
    return max(offset + size for offset, size in zip(fields[:18], fields[36:]) if size)


def read_fst(data):
    """The paths of the files in an FST with their offset and size, in its order."""
    count = struct.unpack(">I", data[8:12])[0]
    strings = count * 12
    found = {}
    ends = [(count, "")]
    for entry in range(1, count):
        while entry >= ends[-1][0]:
            ends.pop()
        kind_name, first, second = struct.unpack_from(">III", data, entry * 12)
        start = strings + (kind_name & 0xFFFFFF)
        path = ends[-1][1] + data[start:data.index(0, start)].decode("ascii")
        if kind_name >> 24:
            ends.append((second, path + "/"))
        else:
            found[path] = (first, second)
    return found


def build_fst(paths):
    """FST entries [is folder, name offset, parent or path, next entry] and the name table; save() adds the offsets."""
    tree = {}
    for path in paths:
        folder = tree
        *parents, name = path.split("/")
        for parent in parents:
            folder = folder.setdefault(parent, {})
        folder[name] = path
    entries, names = [], bytearray()

    def add(folder, parent):
        for name in sorted(folder, key=str.upper):
            child = folder[name]
            number = len(entries) + 1
            offset = len(names)
            names.extend(name.encode("ascii") + b"\0")
            if isinstance(child, dict):
                entry = [1, offset, parent, None]
                entries.append(entry)
                add(child, number)
                entry[3] = len(entries) + 1
            else:
                entries.append([0, offset, child, None])

    add(tree, 0)
    return entries, bytes(names)


class Disc:
    def __init__(self, iso, layer=None):
        self.iso = Path(iso)
        self.layer = Path(layer) if layer else None
        with open(self.iso, "rb") as disc:
            boot = disc.read(BOOT)
            dol_offset, fst_offset, fst_size = struct.unpack(">III", boot[0x420:0x42C])
            disc.seek(APPLOADER + 0x14)
            loader, trailer = struct.unpack(">II", disc.read(8))
            disc.seek(dol_offset)
            head = disc.read(DOL_SECTIONS.size)
            disc.seek(fst_offset)
            fst = disc.read(fst_size)
        self.retail = {"sys/boot.bin": (0, BOOT), "sys/bi2.bin": (BOOT, BI2),
                       "sys/apploader.img": (APPLOADER, 0x20 + loader + trailer),
                       "sys/main.dol": (dol_offset, dol_size(head))}
        self.retail.update({f"files/{path}": place for path, place in read_fst(fst).items()})
        self.fst = (fst_offset, fst_size)
        self.links = {}
        self.removed = set()

    def _place(self, path):
        """Where a file is: the file in the layer, or its offset and size in the ISO."""
        file = self.layer / path if self.layer else None
        if file and file.is_file():
            return file
        return self._place(self.links[path]) if path in self.links else self.retail[path]

    def paths(self):
        """Every path on the disc now."""
        found = set(self.retail) | set(self.links)
        if self.layer:
            found |= {file.relative_to(self.layer).as_posix() for file in self.layer.rglob("*")
                      if file.is_file() and file.name != ".DS_Store"}
        return found - self.removed

    def read(self, path):
        place = self._place(path)
        if isinstance(place, Path):
            return place.read_bytes()
        with open(self.iso, "rb") as disc:
            disc.seek(place[0])
            return disc.read(place[1])

    def write(self, path, data):
        file = self.layer / path
        file.parent.mkdir(parents=True, exist_ok=True)
        # It can be a hard link to a file that must not change
        file.unlink(missing_ok=True)
        file.write_bytes(data)
        self.removed.discard(path)

    def link(self, path, source):
        """Makes path a copy of another file on the disc."""
        self.links[path] = source
        self.removed.discard(path)

    def remove(self, path):
        self.removed.add(path)

    def _copy(self, path, out):
        place = self._place(path)
        if isinstance(place, Path):
            with open(place, "rb") as file:
                while block := file.read(CHUNK):
                    out.write(block)
            return
        offset, size = place
        with open(self.iso, "rb") as disc:
            disc.seek(offset)
            while size:
                block = disc.read(min(CHUNK, size))
                out.write(block)
                size -= len(block)

    def _size(self, path):
        place = self._place(path)
        return place.stat().st_size if isinstance(place, Path) else place[1]

    def save(self, out, last=None):
        """last: a file of case-insensitive patterns below files/ for the files that go at the end, on the faster outer
        edge, in that order."""
        out = Path(out)
        paths = self.paths()
        files = sorted(path for path in paths if path.startswith("files/"))
        names = {path.upper() for path in files}
        assert len(names) == len(files), "two paths that differ only in case"
        entries, strings = build_fst([path.removeprefix("files/") for path in files])

        boot = bytearray(self.read("sys/boot.bin"))
        apploader = self.read("sys/apploader.img")
        dol = self.read("sys/main.dol")
        dol_offset = align(APPLOADER + len(apploader), DOL_ALIGN)
        fst_offset = align(dol_offset + len(dol), FILE_ALIGN)
        fst_size = (len(entries) + 1) * 12 + len(strings)
        first = align(fst_offset + fst_size, FILES_ALIGN)

        in_fst = [f"files/{value}" for kind, _, value, _ in entries if not kind]
        at_end = {}
        for line in Path(last).read_text().splitlines() if last else ():
            at_end.update(dict.fromkeys(path for path in in_fst if path not in at_end and fnmatch.fnmatchcase(
                path.removeprefix("files/").upper(), line.upper())))
        # Paths with the same source, such as links to one file, share its bytes, written at the last of them so a
        # file in last stays at the end
        listed = [path for path in in_fst if path not in at_end] + list(at_end)
        source = {path: self._place(path) for path in listed}
        last_use = {source[path]: path for path in listed}
        position = first
        order = []
        at = {}
        for path in listed:
            if last_use[source[path]] == path:
                position = align(position, FILE_ALIGN)
                order.append((path, position))
                at[source[path]] = position
                position += self._size(path)
        places = {path: at[source[path]] for path in listed}
        fst = bytearray(struct.pack(">III", 0x01000000, 0, len(entries) + 1))
        for kind, name, value, next_entry in entries:
            if kind:
                fst += struct.pack(">III", 1 << 24 | name, value, next_entry)
            else:
                path = f"files/{value}"
                fst += struct.pack(">III", name, places[path], self._size(path))
        fst += strings
        end = align(position, FILES_ALIGN)
        assert end <= MAX_SIZE, f"{end:,} bytes, a real disc holds {MAX_SIZE:,}"
        struct.pack_into(">IIII", boot, 0x420, dol_offset, fst_offset, fst_size, fst_size)
        struct.pack_into(">II", boot, 0x434, first, position - first)

        temporary = out.with_name(out.name + ".tmp")
        try:
            with open(temporary, "wb") as iso:
                iso.write(boot)
                iso.write(self.read("sys/bi2.bin"))
                iso.write(apploader)
                iso.write(bytes(dol_offset - iso.tell()))
                iso.write(dol)
                iso.write(bytes(fst_offset - iso.tell()))
                iso.write(fst)
                for path, offset in order:
                    iso.write(bytes(offset - iso.tell()))
                    self._copy(path, iso)
                iso.write(bytes(end - iso.tell()))
            temporary.replace(out)
        finally:
            temporary.unlink(missing_ok=True)
        print(f"ok: {out}, {end:,} bytes")
