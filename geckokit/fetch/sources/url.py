"""{"from": "url", "url": ...}: a direct download."""
from geckokit.fetch.sources.http import get


def download(source, dest):
    return get(source["url"], dest)
