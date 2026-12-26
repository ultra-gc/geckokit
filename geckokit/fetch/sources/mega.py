"""Public MEGA file and folder links without MEGAcmd. A file already there at the right size is skipped.

Run: python -m geckokit.fetch.sources.mega <link> <dest> [folder or file inside the link]
"""
import base64
import json
import struct
import sys
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

API = "https://g.api.mega.co.nz/cs"


def b64(text):
    text = text.replace("-", "+").replace("_", "/").replace(",", "")
    return base64.b64decode(text + "=" * (-len(text) % 4))


def decrypt(key, mode, data):
    decryptor = Cipher(algorithms.AES(key), mode).decryptor()
    return decryptor.update(data) + decryptor.finalize()


def retried(action):
    for attempt in range(6):
        try:
            return action()
        except (urllib.error.URLError, TimeoutError, ConnectionError):
            if attempt == 5:
                raise
            time.sleep(10 * (attempt + 1))


def api(payload, folder=None):
    def call():
        request = urllib.request.Request(API + (f"?n={folder}" if folder else ""), json.dumps([payload]).encode())
        with urllib.request.urlopen(request, timeout=120) as response:
            return json.loads(response.read())
    for attempt in range(6):
        result = retried(call)
        error = result if isinstance(result, int) else result[0] if isinstance(result[0], int) else None
        if error != -3:             # -3 is "try again"
            break
        time.sleep(5 * (attempt + 1))
    if error is not None:
        raise OSError(f"MEGA API error {error}")
    return result[0]


def file_key(key):
    """The AES key and CTR nonce from a 32-byte node key."""
    a = struct.unpack(">8I", key)
    return struct.pack(">4I", a[0] ^ a[4], a[1] ^ a[5], a[2] ^ a[6], a[3] ^ a[7]), struct.pack(">2I", a[4], a[5])


def name(attributes, key):
    plain = decrypt(key, modes.CBC(bytes(16)), b64(attributes)).rstrip(b"\0")
    if not plain.startswith(b"MEGA"):
        raise ValueError("wrong key")
    return json.loads(plain[4:].decode("utf-8"))["n"]


def save(url, key, nonce, size, path):
    if path.exists() and path.stat().st_size == size:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    part = path.with_name(path.name + ".part")

    def get():
        decryptor = Cipher(algorithms.AES(key), modes.CTR(nonce + bytes(8))).decryptor()
        with urllib.request.urlopen(url, timeout=120) as response, open(part, "wb") as f:
            while block := response.read(1 << 20):
                f.write(decryptor.update(block))
            f.write(decryptor.finalize())
    retried(get)
    if part.stat().st_size != size:
        raise OSError(f"{path}: {part.stat().st_size} bytes instead of {size}")
    part.replace(path)


def node_keys(nodes, secret):
    """A node key is encrypted with the link's key or a parent folder's, so this loops until no more keys decrypt."""
    keys, names = {}, {}
    progress = True
    while progress:
        progress = False
        for h, node in nodes.items():
            if h in names:
                continue
            for part in node.get("k", "").split("/"):
                owner, _, encrypted = part.partition(":")
                if not encrypted:
                    continue
                for candidate in [secret] + ([keys[owner]] if owner in keys else []):
                    try:
                        key = decrypt(candidate, modes.ECB(), b64(encrypted))
                        names[h] = name(node["a"], file_key(key)[0] if node["t"] == 0 else key[:16])
                    except ValueError:
                        continue
                    keys[h] = key if node["t"] == 0 else key[:16]
                    progress = True
                    break
                if h in names:
                    break
    return keys, names


def download_folder(handle, secret, dest, inside):
    nodes = {node["h"]: node for node in api({"a": "f", "c": 1, "ca": 1, "r": 1}, handle)["f"]}
    keys, names = node_keys(nodes, secret)

    def relative(h):
        parts = []
        while nodes[h].get("p") in names:     # up to the link's folder, which isn't included
            parts.append(names[h])
            h = nodes[h]["p"]
        return "/".join(reversed(parts))

    files = [(h, relative(h)) for h, node in nodes.items() if node["t"] == 0 and h in names]
    files = [(h, path) for h, path in files if not inside or path == inside or path.startswith(inside + "/")]
    if not files:
        raise OSError(f"nothing found in {inside or 'the folder'}")

    def get(job):
        h, path = job
        info = api({"a": "g", "g": 1, "n": h}, handle)
        save(info["g"], *file_key(keys[h]), nodes[h]["s"], dest / path[len(inside):].lstrip("/"))

    with ThreadPoolExecutor(4) as pool:
        list(pool.map(get, files))
    return len(files), sum(nodes[h]["s"] for h, _ in files)


def download_link(link, dest, inside=""):
    """Returns the number of files and bytes."""
    kind, rest = link.split("mega.nz/", 1)[1].split("/", 1)
    handle, secret = rest.split("#", 1)
    secret = b64(secret.split("/")[0])
    dest, inside = Path(dest), inside.strip("/")
    if kind == "file":
        info = api({"a": "g", "g": 1, "p": handle})
        key, nonce = file_key(secret)
        save(info["g"], key, nonce, info["s"], dest / name(info["at"], key))
        return 1, info["s"]
    return download_folder(handle, secret, dest, inside)


def download(source, dest):
    """{"from": "mega", "link": ..., "inside": ...}"""
    download_link(source["link"], dest, source.get("inside", ""))
    if dest.is_file():          # inside named a single file
        return dest
    found = list(dest.iterdir())
    return dest if source.get("inside") or len(found) != 1 else found[0]


if __name__ == "__main__":
    files, size = download_link(*sys.argv[1:4])
    print(f"ok: {sys.argv[2]} ({files} files, {size / 1e6:.0f} MB)")
