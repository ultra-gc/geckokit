"""Results kept in GECKOKIT_CACHE (build/cache, set by env.sh) under an md5 of what makes them: the input and the code.
Without GECKOKIT_CACHE nothing is kept. The folder can be deleted at any time.
"""
import hashlib
import os
from pathlib import Path


def cached(kind, parts, make):
    """make()'s bytes, kept under the md5 of parts, a list of bytes"""
    folder = os.environ.get("GECKOKIT_CACHE")
    if not folder:
        return make()
    digest = hashlib.md5()
    for part in parts:
        digest.update(len(part).to_bytes(8, "little") + part)
    file = Path(folder) / kind / digest.hexdigest()
    if file.is_file():
        return file.read_bytes()
    data = make()
    file.parent.mkdir(parents=True, exist_ok=True)
    # So parallel workers and a stopped build never leave half a file
    part = file.with_name(f"{file.name}.{os.getpid()}.part")
    part.write_bytes(data)
    try:
        part.replace(file)
    except PermissionError:
        # Windows, while another worker reads the same result
        part.unlink()
    return data
