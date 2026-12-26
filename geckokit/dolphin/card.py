"""A FAT16 image of files with short (8.3) names, for an SD card in Dolphin's tests: in slot B (user_folder's sd) or
as the Wii's."""
import struct

SECTOR = 512
CLUSTER = 8 * SECTOR                    # doubled for big files, up to 64 KB
FAT16_MOST = 65525                      # clusters
ROOT_ENTRIES = 512
FOLDER, FILE = 0x10, 0x20


def entry(name, attributes, cluster, size):
    return struct.pack("<11sB10xHHHI", name, attributes, 0, 0x5821, cluster, size)


def short_name(name):
    stem, _, suffix = name.upper().rpartition(".")
    if not stem:
        stem, suffix = suffix, ""
    assert 0 < len(stem) <= 8 and len(suffix) <= 3 and stem.isalnum(), f"not an 8.3 name: {name}"
    return stem.ljust(8).encode() + suffix.ljust(3).encode()


def image(files, label=b"GECKOKIT   "):
    """The image of files, a list of (path like GAMES/GAME.ISO, bytes), with folders made from their paths."""
    tree = {}                           # nested dicts of the folders, bytes for the files
    for path, content in files:
        *parents, name = path.upper().split("/")
        at = tree
        for parent in parents:
            at = at.setdefault(parent, {})
        at[name] = content

    def folders(at):
        return sum(1 + folders(inside) for inside in at.values() if isinstance(inside, dict))
    cluster_size = CLUSTER
    while True:
        data = sum(-(-len(content) // cluster_size) for _, content in files) + 2 + folders(tree)
        if data + 16 < FAT16_MOST:
            break
        cluster_size *= 2
    clusters = max(data + 16, 4096)     # FatFs reads FAT16 from 4086 clusters
    fat_sectors = -(-(clusters + 2) * 2 // SECTOR)
    root_sectors = ROOT_ENTRIES * 32 // SECTOR
    first_data = 1 + 2 * fat_sectors + root_sectors
    total = first_data + clusters * cluster_size // SECTOR
    out = bytearray(total * SECTOR)
    fat = [0xFFF8, 0xFFFF] + [0] * clusters
    next_cluster = 2

    def spot(cluster):
        return (first_data + (cluster - 2) * cluster_size // SECTOR) * SECTOR

    def place(content):
        nonlocal next_cluster
        count = max(1, -(-len(content) // cluster_size))
        first = next_cluster
        for i in range(count):
            fat[first + i] = first + i + 1 if i < count - 1 else 0xFFFF
        out[spot(first):spot(first) + len(content)] = content
        next_cluster += count
        return first

    def listing(at, parent):
        """The directory entries of a folder, its files and subfolders placed."""
        nonlocal next_cluster
        listed = b""
        for name, inside in at.items():
            if not isinstance(inside, dict):
                listed += entry(short_name(name), FILE, place(inside), len(inside))
                continue
            cluster = next_cluster
            next_cluster += 1
            fat[cluster] = 0xFFFF
            own = listing(inside, cluster)
            assert len(own) + 64 <= cluster_size, "too many files for one folder cluster"
            dots = entry(b".          ", FOLDER, cluster, 0) + entry(b"..         ", FOLDER, parent, 0)
            out[spot(cluster):spot(cluster) + 64 + len(own)] = dots + own
            assert 0 < len(name) <= 8 and name.isalnum(), f"not a short name: {name}"
            listed += entry(name.ljust(11).encode(), FOLDER, cluster, 0)
        return listed

    root = (1 + 2 * fat_sectors) * SECTOR
    top = listing(tree, 0)
    assert len(top) <= ROOT_ENTRIES * 32, "too many files in the root"
    out[root:root + len(top)] = top
    fat_bytes = struct.pack(f"<{len(fat)}H", *fat)
    for copy in range(2):
        at = (1 + copy * fat_sectors) * SECTOR
        out[at:at + len(fat_bytes)] = fat_bytes
    out[:62] = struct.pack("<3s8sHBHBHHBHHHII", b"\xEB\x3C\x90", b"GECKOKIT", SECTOR, cluster_size // SECTOR, 1, 2,
                           ROOT_ENTRIES, total if total < 0x10000 else 0, 0xF8, fat_sectors, 63, 255, 0,
                           total if total >= 0x10000 else 0) + struct.pack("<BBBI11s8s", 0x80, 0, 0x29, 0x55AD,
                                                                           label, b"FAT16   ")
    out[510:512] = b"\x55\xAA"
    return bytes(out)
