"""MkDocs hook: give each page a description for search results.

A page without a `description` in its front matter gets its first paragraph
of at least 40 characters, cut to about 160. The home page keeps the site
description. The text is HTML-escaped, ready for an attribute.
"""

import html
import re

_PARAGRAPH = re.compile(r"<p>(.*?)</p>", re.S)
_TAG = re.compile(r"<[^>]+>")


def on_page_content(content, page, config, files):
    if page.is_homepage or page.meta.get("description"):
        return content
    for match in _PARAGRAPH.finditer(content):
        text = " ".join(html.unescape(_TAG.sub("", match.group(1))).split())
        if len(text) < 40:
            continue
        if len(text) > 160:
            text = text[:157].rsplit(" ", 1)[0].rstrip(",;:") + "..."
        page.meta["description"] = html.escape(text)
        break
    return content
