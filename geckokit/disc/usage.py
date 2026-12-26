"""How full an ISO is, per folder. "Free in total" includes the gaps a patcher leaves, which a rebuild gets back.

Run: python -m geckokit.disc.usage <iso> [...]
"""
import sys
from collections import defaultdict
from pathlib import Path

from geckokit.disc import MAX_SIZE, Disc

for path in sys.argv[1:]:
    files = {name: place for name, place in Disc(path).retail.items() if name.startswith("files/")}
    total = sum(size for _, size in files.values())
    end = max(offset + size for offset, size in files.values())
    folders = defaultdict(int)
    for name, (_, size) in files.items():
        parts = name.split("/")
        folders["/".join(parts[:3] if len(parts) > 3 else parts[:2])] += size
    print(f"{Path(path).name}: {len(files)} files, {total / 1e6:.0f} MB, last byte at {end / 1e6:.0f} MB, "
          f"free in total {(MAX_SIZE - total) / 1e6:.0f} MB of {MAX_SIZE / 1e6:.0f} MB")
    for folder, size in sorted(folders.items(), key=lambda kv: -kv[1])[:8]:
        print(f"  {size / 1e6:7.1f} MB  {folder}")
