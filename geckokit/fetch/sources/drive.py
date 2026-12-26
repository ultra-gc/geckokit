"""{"from": "drive", "id": ...}: a file on Google Drive, past its warning about large files."""
from geckokit.fetch.sources.http import get


def download(source, dest):
    return get(f"https://drive.usercontent.google.com/download?id={source['id']}&export=download&confirm=t", dest)
