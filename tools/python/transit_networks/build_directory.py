#!/usr/bin/env python3
"""Builds data/transit_networks.json from the Transitous catalogue and the map borders."""

import argparse
import bisect
import csv
import io
import json
import os
import re
import socket
import sys
import time
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET
import zipfile
from array import array
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

CATALOGUE_URL = "https://raw.githubusercontent.com/public-transport/transitous/main/feeds/{}.json"
USER_AGENT = "CoMaps-transit-directory"
DOWNLOAD_DEADLINE_SECONDS = 600
BAND_COUNT = 256
FEED_FORMATS = {None: "gtfs", "gtfs": "gtfs", "netex": "netex"}


class FeedError(Exception):
    """A feed that cannot be used; the message is the reason grouped in the final report."""


class Ring:
    def __init__(self, xs, ys):
        self.xs = xs
        self.ys = ys
        self.min_x, self.max_x = min(xs), max(xs)
        self.min_y, self.max_y = min(ys), max(ys)
        self._bands = None

    def _build_bands(self):
        count = max(1, min(BAND_COUNT, len(self.xs) // 8))
        self._band_height = (self.max_y - self.min_y) / count or 1.0
        self._band_count = count
        bands = [[] for _ in range(count)]
        n = len(self.xs)
        for i in range(n):
            x1, y1 = self.xs[i], self.ys[i]
            x2, y2 = self.xs[(i + 1) % n], self.ys[(i + 1) % n]
            if y1 == y2:
                continue
            edge = (x1, y1, x2, y2)
            for b in range(self._band(min(y1, y2)), self._band(max(y1, y2)) + 1):
                bands[b].append(edge)
        self._bands = bands

    def _band(self, y):
        return min(self._band_count - 1, max(0, int((y - self.min_y) / self._band_height)))

    def contains(self, x, y):
        if x < self.min_x or x > self.max_x or y < self.min_y or y > self.max_y:
            return False
        if self._bands is None:
            self._build_bands()
        inside = False
        for x1, y1, x2, y2 in self._bands[self._band(y)]:
            if (y1 > y) != (y2 > y) and x < x1 + (y - y1) * (x2 - x1) / (y2 - y1):
                inside = not inside
        return inside


class Polygon:
    def __init__(self, outers, holes):
        self.outers = outers
        self.holes = holes
        if outers:
            self.min_x = min(r.min_x for r in outers)
            self.max_x = max(r.max_x for r in outers)
            self.min_y = min(r.min_y for r in outers)
            self.max_y = max(r.max_y for r in outers)
        else:
            self.min_x = self.min_y = 1.0
            self.max_x = self.max_y = 0.0

    def intersects_box(self, min_x, min_y, max_x, max_y):
        return not (max_x < self.min_x or min_x > self.max_x or max_y < self.min_y or min_y > self.max_y)

    def contains(self, lon, lat):
        if lon < self.min_x or lon > self.max_x or lat < self.min_y or lat > self.max_y:
            return False
        if not any(r.contains(lon, lat) for r in self.outers):
            return False
        return not any(r.contains(lon, lat) for r in self.holes)


def parse_poly(text):
    outers, holes = [], []
    lines = [line.strip() for line in text.splitlines()]
    i = 1  # the first line is the name
    while i < len(lines):
        header = lines[i]
        i += 1
        if not header or header == "END":
            continue
        xs, ys = array("d"), array("d")
        while i < len(lines) and lines[i] != "END":
            parts = lines[i].split()
            if len(parts) >= 2:
                xs.append(float(parts[0]))
                ys.append(float(parts[1]))
            i += 1
        i += 1
        if len(xs) >= 3:
            (holes if header.startswith("!") else outers).append(Ring(xs, ys))
    return Polygon(outers, holes)


def load_borders(directory):
    polys = {}
    for path in sorted(Path(directory).glob("*.poly")):
        polys[path.stem] = parse_poly(path.read_text(encoding="utf-8"))
    return polys


def select_feeds(catalogue):
    sources = catalogue["sources"]
    realtime = {}
    for s in sources:
        if s.get("spec") == "gtfs-rt" and not s.get("skip"):
            realtime.setdefault(s["name"], []).append(s["url"])

    networks = {}
    for s in sources:
        if s.get("type") != "http" or s.get("skip") or s.get("spec") not in FEED_FORMATS:
            continue
        if s["name"] in networks:
            continue
        lic = s.get("license") or {}
        networks[s["name"]] = {
            "id": s["name"],
            "format": FEED_FORMATS[s.get("spec")],
            "url": s["url"],
            "realtime": realtime.get(s["name"], []),
            "license": lic.get("spdx-identifier") or "",
            "license_url": lic.get("url") or "",
        }
    return [networks[k] for k in sorted(networks)]


def _open_zip(source):
    try:
        return zipfile.ZipFile(io.BytesIO(source) if isinstance(source, (bytes, bytearray)) else source)
    except zipfile.BadZipFile as e:
        raise FeedError("not a zip") from e


def _find_member(z, name):
    # Same rule as ZipGtfsSource: at the root, or in exactly one first-level folder.
    names = z.namelist()
    if name in names:
        return name
    nested = [n for n in names if n.count("/") == 1 and n.split("/", 1)[1] == name]
    return nested[0] if len(nested) == 1 else None


def _read_table(z, name):
    member = _find_member(z, name)
    if member is None:
        return None
    try:
        with z.open(member) as f:
            return list(csv.DictReader(io.TextIOWrapper(f, encoding="utf-8-sig", newline="")))
    except (UnicodeDecodeError, csv.Error, zipfile.BadZipFile, NotImplementedError, RuntimeError) as e:
        raise FeedError(f"unreadable {name}") from e


def read_stops(zip_source):
    with _open_zip(zip_source) as z:
        rows = _read_table(z, "stops.txt")
    if rows is None:
        raise FeedError("no stops.txt")
    stops = []
    for row in rows:
        if (row.get("location_type") or "").strip() not in ("", "0"):
            continue
        try:
            stops.append((float(row["stop_lon"]), float(row["stop_lat"])))
        except (KeyError, TypeError, ValueError):
            continue
    return stops


def read_names(zip_source):
    """Agency names, the feed publisher, and how many routes each agency name runs."""
    with _open_zip(zip_source) as z:
        agencies = _read_table(z, "agency.txt") or []
        info = _read_table(z, "feed_info.txt") or []
        routes = _read_table(z, "routes.txt") or []
    names = []
    name_by_id = {}
    for row in agencies:
        name = (row.get("agency_name") or "").strip()
        if not name:
            continue
        name_by_id[(row.get("agency_id") or "").strip()] = name
        if name not in names:
            names.append(name)
    routes_by_name = {}
    for row in routes:
        agency_id = (row.get("agency_id") or "").strip()
        name = name_by_id.get(agency_id)
        # Without an id the route belongs to the only agency; when there are several, to none we can tell.
        if agency_id and name:
            routes_by_name[name] = routes_by_name.get(name, 0) + 1
    publisher = (info[0].get("feed_publisher_name") or "").strip() if info else ""
    return names, publisher or None, routes_by_name


def _local_name(tag):
    return tag.rsplit("}", 1)[-1]


def _child(element, name):
    return next((c for c in element if _local_name(c.tag) == name), None)


def _child_text(element, name):
    child = _child(element, name)
    return (child.text or "").strip() if child is not None else ""


def _iter_netex(zip_source, wanted):
    """Yields every element whose local name is in `wanted`, complete, from all the XML members of the archive.
    Everything else is dropped as soon as it ends, so a member of several hundred megabytes is never held whole."""
    with _open_zip(zip_source) as z:
        for member in z.namelist():
            if not member.lower().endswith(".xml"):
                continue
            try:
                with z.open(member) as f:
                    stack = []
                    kept = 0  # how many elements of `stack` are wanted
                    for event, element in ET.iterparse(f, events=("start", "end")):
                        if event == "start":
                            stack.append(element)
                            if _local_name(element.tag) in wanted:
                                kept += 1
                            continue
                        stack.pop()
                        if _local_name(element.tag) in wanted:
                            kept -= 1
                            yield element
                        if kept == 0 and stack:
                            stack[-1].remove(element)
            except ET.ParseError as e:
                raise FeedError(f"invalid XML {member}") from e
            except (zipfile.BadZipFile, NotImplementedError, RuntimeError) as e:
                raise FeedError(f"unreadable {member}") from e


def _netex_location(location):
    if location is None:
        return None
    try:
        return float(_child_text(location, "Longitude")), float(_child_text(location, "Latitude"))
    except ValueError:
        return None


def read_stops_netex(zip_source):
    """Scheduled stop points where they have a position, otherwise the centroids of the stop places."""
    points, places = [], []
    for element in _iter_netex(zip_source, {"ScheduledStopPoint", "StopPlace"}):
        if _local_name(element.tag) == "ScheduledStopPoint":
            position = _netex_location(_child(element, "Location"))
            target = points
        else:
            centroid = _child(element, "Centroid")
            position = _netex_location(_child(centroid, "Location") if centroid is not None else None)
            target = places
        if position is not None:
            target.append(position)
    return points or places


def read_names_netex(zip_source):
    """Same result as read_names: operator names, no publisher, and how many lines each operator name runs."""
    name_by_id = {}
    names = []
    line_operators = []
    for element in _iter_netex(zip_source, {"Operator", "Line"}):
        if _local_name(element.tag) == "Operator":
            name = _child_text(element, "Name")
            if not name:
                continue
            name_by_id[element.get("id")] = name
            if name not in names:
                names.append(name)
        else:
            ref = _child(element, "OperatorRef")
            if ref is not None and ref.get("ref"):
                line_operators.append(ref.get("ref"))
    routes_by_name = {}
    # A line may come before the operator it references, even in another member.
    for operator_id in line_operators:
        name = name_by_id.get(operator_id)
        if name:
            routes_by_name[name] = routes_by_name.get(name, 0) + 1
    return names, None, routes_by_name


def _is_word_boundary(text, i):
    if i == 0 or i == len(text):
        return True
    before, after = text[i - 1], text[i]
    if not (before.isalnum() and after.isalnum()):
        return True
    return (before.islower() and after.isupper()) or before.isdigit() != after.isdigit()


def _common_word_prefix(names):
    """Compares letters case-insensitively and cuts only between words, camelCase humps or letters and digits."""
    end = 0
    while all(end < len(n) for n in names) and len({n[end].casefold() for n in names}) == 1:
        end += 1
    while end > 0 and not all(_is_word_boundary(n, end) for n in names):
        end -= 1
    return names[0][:end]


def _first_word(name):
    match = re.search(r"[^\W_]+", name)
    return match.group(0).casefold() if match else ""


def _majority_prefix(names, routes_by_name):
    """What the agencies running more than half of the routes start with: a feed often adds an operator or two,
    sometimes more of them than it has agencies of its own. Without route counts every agency weighs the same."""
    weight = (lambda name: routes_by_name.get(name, 0)) if any(routes_by_name.get(n) for n in names) else (lambda name: 1)
    groups = {}
    for name in names:
        groups.setdefault(_first_word(name), []).append(name)
    key, group = max(groups.items(), key=lambda item: sum(weight(n) for n in item[1]))
    if not key or 2 * sum(weight(n) for n in group) <= sum(weight(n) for n in names):
        group = names
    if len(group) == 1:
        return group[0]
    return re.sub(r"^\W+|\W+$", "", _common_word_prefix(group))


def _words(text):
    return " ".join(re.findall(r"[^\W_]+", text.casefold()))


def display_name(network_id, agency_names, publisher, routes_by_name=None):
    if len(agency_names) == 1:
        return agency_names[0]
    if len(agency_names) > 1:
        prefix = _majority_prefix(agency_names, routes_by_name or {})
        if len(prefix) < 3:
            prefix = ""
        # The catalogue id comes from the dataset title: whichever of the two it names is the network. A publisher
        # it does not name is often the software vendor.
        named = lambda text: f" {_words(text)} " in f" {_words(network_id)} "
        if prefix and (named(prefix) or not (publisher and named(publisher))):
            return prefix
        if publisher and named(publisher):
            return publisher
        if publisher and any(publisher.casefold() in name.casefold() for name in agency_names):
            return publisher
        if len(agency_names) <= 3:
            return ", ".join(agency_names)
    elif publisher:
        return publisher
    return network_id.replace("-", " ")


def count_in_maps(stops, polys):
    if not stops:
        return {}
    xs = [s[0] for s in stops]
    ys = [s[1] for s in stops]
    box = (min(xs), min(ys), max(xs), max(ys))
    counts = {}
    for name, poly in polys.items():
        if not poly.intersects_box(*box):
            continue
        n = sum(1 for lon, lat in stops if poly.contains(lon, lat))
        if n:
            counts[name] = n
    return counts


def attach(stops, polys, min_stops):
    total = len(stops)
    counts = count_in_maps(stops, polys)
    return sorted(m for m, n in counts.items() if n >= min_stops or 2 * n >= total)


def _request(url):
    return urllib.request.Request(url, headers={"User-Agent": USER_AGENT})


def fetch_catalogue(country, cache):
    path = Path(cache) / f"catalogue-{country}.json"
    if not path.exists():
        with urllib.request.urlopen(_request(CATALOGUE_URL.format(country)), timeout=60) as r:
            data = r.read()
        path.write_bytes(data)
    return json.loads(path.read_text(encoding="utf-8"))


def _failure_reason(e):
    if isinstance(e, FeedError):
        return str(e)
    if isinstance(e, urllib.error.HTTPError):
        return f"HTTP {e.code}"
    if isinstance(e, (socket.timeout, TimeoutError)):
        return "timeout"
    if isinstance(e, urllib.error.URLError):
        reason = e.reason
        if isinstance(reason, (socket.timeout, TimeoutError)):
            return "timeout"
        return f"connection: {type(reason).__name__}"
    return type(e).__name__


def download(url, target):
    if target.exists():
        return
    part = target.with_suffix(".part")
    deadline = time.monotonic() + DOWNLOAD_DEADLINE_SECONDS
    try:
        with urllib.request.urlopen(_request(url), timeout=60) as r, open(part, "wb") as f:
            while chunk := r.read(1 << 20):
                if time.monotonic() > deadline:
                    raise TimeoutError
                f.write(chunk)
        if not zipfile.is_zipfile(part):
            raise FeedError("not a zip")
        part.replace(target)
    finally:
        part.unlink(missing_ok=True)


def load_feed(network, cache):
    safe_id = re.sub(r"[^A-Za-z0-9._-]", "_", network["id"])
    target = Path(cache) / f"{safe_id}.zip"
    try:
        download(network["url"], target)
        if network["format"] == "netex":
            stops = read_stops_netex(str(target))
            names = read_names_netex(str(target))
        else:
            stops = read_stops(str(target))
            names = read_names(str(target))
        if not stops:
            raise FeedError("no stops")
        return stops, names, None
    except Exception as e:  # one broken feed never stops the run
        return None, None, _failure_reason(e)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--country", required=True, help="Transitous catalogue name, e.g. fr")
    parser.add_argument("--borders", required=True, help="directory of .poly files")
    parser.add_argument("--cache", required=True, help="download cache; catalogue and feeds are reused if present")
    parser.add_argument("--out", required=True)
    parser.add_argument("--min-stops", type=int, default=10)
    parser.add_argument("--report", help="CSV: id,name,stops,map,stops_in_map,attached")
    parser.add_argument("--jobs", type=int, default=8, help="parallel downloads")
    args = parser.parse_args()

    started = time.monotonic()
    cache = Path(args.cache)
    cache.mkdir(parents=True, exist_ok=True)

    networks = select_feeds(fetch_catalogue(args.country, cache))
    print(f"{len(networks)} feeds selected", file=sys.stderr)

    polys = load_borders(args.borders)
    print(f"{len(polys)} borders loaded", file=sys.stderr)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(lambda n: load_feed(n, cache), networks))

    failures = {}
    out_networks = []
    report_rows = []
    for network, (stops, names, failure) in zip(networks, results):
        if failure:
            failures.setdefault(failure, []).append(network["id"])
            print(f"FAILED {network['id']}: {failure}", file=sys.stderr)
            continue
        name = display_name(network["id"], *names)
        counts = count_in_maps(stops, polys)
        maps = attach(stops, polys, args.min_stops)
        for m in sorted(counts):
            report_rows.append((network["id"], name, len(stops), m, counts[m], m in maps))
        if not maps:
            continue
        out_networks.append({
            "id": network["id"],
            "name": name,
            "format": network["format"],
            "url": network["url"],
            "realtime": network["realtime"],
            "license": network["license"],
            "license_url": network["license_url"],
            "maps": maps,
        })

    Path(args.out).write_text(
        json.dumps({"version": 1, "networks": out_networks}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")

    if args.report:
        with open(args.report, "w", encoding="utf-8", newline="") as f:
            w = csv.writer(f)
            w.writerow(["id", "name", "stops", "map", "stops_in_map", "attached"])
            for row in report_rows:
                w.writerow(row[:5] + (int(row[5]),))

    failed = sum(len(v) for v in failures.values())
    print(f"{len(networks)} selected, {len(networks) - failed} read, {failed} failed, "
          f"{len(out_networks)} written, {time.monotonic() - started:.0f}s", file=sys.stderr)
    for reason, ids in sorted(failures.items(), key=lambda kv: -len(kv[1])):
        print(f"  {len(ids):4d} {reason}", file=sys.stderr)


if __name__ == "__main__":
    main()
