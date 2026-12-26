"""Plain HTTP downloads, which the other sources use."""
import shutil
import urllib.request

HEADERS = {"User-Agent": "geckokit"}         # SourceForge refuses a bare Mozilla/5.0


def get(url, path):
    request = urllib.request.Request(url, headers=HEADERS)
    with urllib.request.urlopen(request, timeout=300) as response, open(path, "wb") as f:
        shutil.copyfileobj(response, f, 1 << 20)
    return path


def page(url):
    request = urllib.request.Request(url, headers=HEADERS)
    return urllib.request.urlopen(request, timeout=60).read().decode("utf-8", "replace")
