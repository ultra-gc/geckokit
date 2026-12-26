"""RARC archives, without Yaz0. As in the games' own, every folder lists its files, then its subfolders, then . and ..
"""
import struct
from io import BytesIO
from pathlib import Path

ALIGN = 32
HEADER = 0x20
INFO = 0x20
NODE = 0x10
ENTRY = 0x14
FILE_FLAGS = 0x1100
FOLDER_FLAGS = 0x0200
SYNCED = 0x100      # a file's ID is its index in the entries


def aligned(value):
    return (value + ALIGN - 1) & -ALIGN


def name_hash(name):
    value = 0
    for byte in name.encode("ascii"):
        value = (value * 3 + byte) & 0xFFFF
    return value


class File(BytesIO):
    def __init__(self, name, data=b""):
        super().__init__(data)
        self.name = name

    def replace(self, data):
        self.seek(0)
        self.write(data)
        self.truncate()


class Folder:
    def __init__(self, name):
        self.name = name
        self.subdirs = {}
        self.files = {}

    def __getitem__(self, path):
        name, _, rest = path.partition("/")
        if not rest:
            return self.files[name] if name in self.files else self.subdirs[name]
        return self.subdirs[name][rest]

    def add(self, name, data):
        """Adds or replaces a file."""
        self.files[name] = File(name, data)

    def walk(self):
        """Every folder before its subfolders."""
        yield self
        for folder in self.subdirs.values():
            yield from folder.walk()


class Archive:
    def __init__(self, root):
        self.root = root

    def __getitem__(self, path):
        """By path with the root's name first: mram/race2d.arc."""
        name, _, rest = path.partition("/")
        if name != self.root.name:
            raise KeyError(path)
        return self.root[rest] if rest else self.root

    @classmethod
    def from_bytes(cls, data):
        assert data[:4] == b"RARC", f"no archive: {data[:4]}"
        data_offset = struct.unpack(">I", data[12:16])[0] + HEADER
        node_offset, _, entry_offset, _, strings = struct.unpack(">5I", data[0x24:0x38])
        strings += HEADER

        def text(offset):
            start = strings + offset
            return data[start:data.index(0, start)].decode("ascii")

        def folder(node, name=None):
            # A folder's name comes from its entry in the parent; some archives have a different one in its node
            _, node_name, _, count, first = struct.unpack_from(">4sIHHI", data, node_offset + HEADER + node * NODE)
            found = Folder(name or text(node_name))
            for entry in range(first, first + count):
                _, _, flags, name, offset, size, _ = struct.unpack_from(">HHHHIII", data,
                                                                        entry_offset + HEADER + entry * ENTRY)
                name = text(name)
                if flags & FOLDER_FLAGS:
                    if name not in (".", ".."):
                        found.subdirs[name] = folder(offset, name)
                else:
                    found.files[name] = File(name, data[data_offset + offset:data_offset + offset + size])
            return found

        return cls(folder(0))

    @classmethod
    def from_folder(cls, path):
        """The folder becomes the root."""
        def folder(path):
            found = Folder(path.name)
            for entry in sorted(path.iterdir()):
                if entry.is_dir():
                    found.subdirs[entry.name] = folder(entry)
                elif entry.name != ".DS_Store":
                    found.add(entry.name, entry.read_bytes())
            return found

        return cls(folder(Path(path)))

    def extract(self, path):
        """Writes the root as a folder in path."""
        def write(folder, at):
            at = at / folder.name
            at.mkdir(parents=True, exist_ok=True)
            for name, file in folder.files.items():
                (at / name).write_bytes(file.getvalue())
            for sub in folder.subdirs.values():
                write(sub, at)

        write(self.root, Path(path))

    def to_bytes(self):
        folders = list(self.root.walk())
        numbers = {id(folder): number for number, folder in enumerate(folders)}
        strings, offsets = bytearray(), {}

        def string(text):
            if text not in offsets:
                offsets[text] = len(strings)
                strings.extend(text.encode("ascii") + b"\0")
            return offsets[text]

        string(".")
        string("..")
        nodes, entries, blobs = [], [], []
        data_size = 0
        parents = {id(sub): folder for folder in folders for sub in folder.subdirs.values()}
        for number, folder in enumerate(folders):
            ident = b"ROOT" if number == 0 else folder.name.encode("ascii")[:4].upper().ljust(4)
            count = len(folder.files) + len(folder.subdirs) + 2
            nodes.append(struct.pack(">4sIHHI", ident, string(folder.name), name_hash(folder.name), count,
                                     len(entries)))
            for name, file in folder.files.items():
                blob = file.getvalue()
                entries.append(struct.pack(">HHHHIII", len(entries), name_hash(name), FILE_FLAGS, string(name),
                                           data_size, len(blob), 0))
                blobs.append(blob + bytes(aligned(len(blob)) - len(blob)))
                data_size += len(blobs[-1])
            parent = parents.get(id(folder))
            subs = [(name, numbers[id(sub)]) for name, sub in folder.subdirs.items()]
            for name, node in [*subs, (".", number), ("..", numbers[id(parent)] if parent else 0xFFFFFFFF)]:
                entries.append(struct.pack(">HHHHIII", 0xFFFF, name_hash(name), FOLDER_FLAGS, string(name), node, NODE,
                                           0))

        table = strings + bytes(aligned(len(strings)) - len(strings))
        node_offset = HEADER + INFO
        entry_offset = aligned(node_offset + len(nodes) * NODE)
        string_offset = aligned(entry_offset + len(entries) * ENTRY)
        data_offset = string_offset + len(table)
        out = bytearray(data_offset)
        out[:HEADER] = b"RARC" + struct.pack(">5IQ", data_offset + data_size, HEADER, data_offset - HEADER, data_size,
                                             data_size, 0)
        out[HEADER:HEADER + INFO] = struct.pack(">6IHHI", len(nodes), node_offset - HEADER, len(entries),
                                                entry_offset - HEADER, len(table), string_offset - HEADER,
                                                len(entries), SYNCED, 0)
        out[node_offset:node_offset + len(nodes) * NODE] = b"".join(nodes)
        out[entry_offset:entry_offset + len(entries) * ENTRY] = b"".join(entries)
        out[string_offset:string_offset + len(table)] = table
        return bytes(out) + b"".join(blobs)
