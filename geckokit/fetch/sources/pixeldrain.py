"""{"from": "pixeldrain", "id": ...}: a file on Pixeldrain."""
from geckokit.fetch.sources.http import get


def download(source, dest):
    return get(f"https://pixeldrain.com/api/file/{source['id']}", dest)
