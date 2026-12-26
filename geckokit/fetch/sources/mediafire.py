"""{"from": "mediafire", "url": ...}: a file on MediaFire, by the download link on its page."""
import re

from geckokit.fetch.sources.http import get, page


def download(source, dest):
    link = re.search(r'href="(https://download\d+\.mediafire\.com/[^"]+)"', page(source["url"]))
    if not link:
        raise OSError(f"no download link on {source['url']}")
    return get(link.group(1), dest)
