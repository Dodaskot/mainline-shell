# SPDX-License-Identifier: MIT
"""The Browser's own record of the sites its user opens most.

The start page shows these under its shortcuts. Only what the user really
loaded is counted: a site's origin, how many pages of it finished loading and
when the last one did. No page address, title or content is kept, and nothing
is listed before the first visit. The record lives in the Browser's private
profile and is erased with the rest of its browsing data.
"""
from __future__ import annotations

import json
import os
import sys
from pathlib import Path
import time
from urllib.parse import urlsplit

from common import ShellError, atomic_json

MAX_SITES = 200
TOP_SITES = 12
RECORD = "history.json"
TOP = "top-sites.json"
DEFAULT_PORTS = {"http": 80, "https": 443}


def origin(address):
    """scheme://host[:port] of an HTTP(S) page, or None for anything else."""
    try:
        parts = urlsplit(address or "")
        port = parts.port
    except ValueError:
        return None
    host = (parts.hostname or "").rstrip(".")
    if parts.scheme not in DEFAULT_PORTS or not host or len(host) > 253:
        return None
    if ":" in host:
        host = f"[{host}]"
    suffix = "" if port in (None, DEFAULT_PORTS[parts.scheme]) else f":{port}"
    return f"{parts.scheme}://{host}{suffix}"


def page(address):
    """An address without its fragment: the same page for the visit count."""
    return (address or "").split("#", 1)[0]


class History:
    def __init__(self, directory: Path, clock=time.time):
        self.record = Path(directory) / RECORD
        self.top_file = Path(directory) / TOP
        self.clock = clock
        self.sites = {}
        try:
            stored = json.loads(self.record.read_text(encoding="utf-8"))
            for site, row in stored["sites"].items():
                visits, last = row["visits"], row["last"]
                if (origin(site) == site and type(visits) is int and visits > 0
                        and type(last) is int and last >= 0):
                    self.sites[site] = [visits, last]
        except (OSError, ValueError, KeyError, TypeError, AttributeError):
            # A missing or damaged record is an empty one: sites are never guessed.
            self.sites = {}

    def ranked(self):
        return sorted(self.sites, key=lambda site: (-self.sites[site][0], -self.sites[site][1], site))

    def top(self, limit=TOP_SITES):
        return [{"url": site + "/", "visits": self.sites[site][0]} for site in self.ranked()[:limit]]

    def visit(self, address, previous=None):
        """Count a finished page load. A reload of PREVIOUS is the same visit."""
        site = origin(address)
        if site is None or page(address) == page(previous):
            return False
        visits = self.sites.get(site, [0, 0])[0]
        self.sites[site] = [visits + 1, int(self.clock())]
        for stale in self.ranked()[MAX_SITES:]:
            del self.sites[stale]
        self.save()
        return True

    def clear(self):
        self.sites = {}
        for path in (self.record, self.top_file):
            try:
                path.unlink()
            except FileNotFoundError:
                pass

    def save(self):
        try:
            atomic_json(self.record, {"version": 1, "sites": {
                site: {"visits": visits, "last": last} for site, (visits, last) in self.sites.items()}})
            # The renderer reads this short list; the full record stays here.
            atomic_json(self.top_file, {"version": 1, "sites": self.top()})
        except (OSError, ShellError) as error:
            print(f"Mainline Browser: visit record not saved: {error}", file=sys.stderr)
