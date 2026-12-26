"""The hosts third-party.json downloads from: one module per "from" value, each with download(source, dest)."""
from geckokit.fetch.sources import drive, mediafire, mega, pixeldrain, url

SOURCES = {"url": url, "drive": drive, "mega": mega, "pixeldrain": pixeldrain, "mediafire": mediafire}


def download(source, dest):
    if source["from"] not in SOURCES:
        raise ValueError(f"unknown source {source['from']}")
    return SOURCES[source["from"]].download(source, dest)
