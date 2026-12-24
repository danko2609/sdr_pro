#!/usr/bin/env python3
"""Makes assets/map/streets_XX.bin: the streets of one country, for the map when it is zoomed in.

Run it only to refresh the streets or to add a country; the result is kept in the repository so
that builds need no network. The data is Overture Maps (overturemaps.org), which is made from
OpenStreetMap and others, under the Open Database Licence: credit "OpenStreetMap contributors".

  pip install pyarrow shapely numpy
  tools/street_data.py BA 15.70,42.54,19.65,45.29 CACHE_FOLDER assets/map/streets_BA.bin

The box (west,south,east,north) has to hold the country; the rest is cut away. The file is read by
src/streets.cpp, which describes its form.
"""
import collections
import concurrent.futures
import math
import os
import struct
import sys
import time
import unicodedata
import urllib.parse

import numpy as np
import pyarrow as pa
import pyarrow.compute as pc
import pyarrow.fs as fs
import pyarrow.parquet as pq
import shapely

RELEASE = "2026-12-16.0"
UNIT = 100000  # steps in a degree, about 1 m
NEAR = (0.04, 0.03)  # a tile, in degrees east and north
WIDE = (0.32, 0.24)

GREEN, FOREST, WATER, BLOCKS, BUILDINGS, STREAM, RIVER, PATH, TRACK, SERVICE, STREET, TERTIARY, SECONDARY, PRIMARY, TRUNK, MOTORWAY, RAIL, TRAM, SPOTS = range(19)
ROADS = {
    "motorway": MOTORWAY, "trunk": TRUNK, "primary": PRIMARY, "secondary": SECONDARY, "tertiary": TERTIARY,
    "residential": STREET, "unclassified": STREET, "living_street": STREET, "pedestrian": STREET, "unknown": STREET,
    "service": SERVICE, "track": TRACK, "path": PATH, "footway": PATH, "steps": PATH, "cycleway": PATH, "bridleway": PATH,
    "standard_gauge": RAIL, "narrow_gauge": RAIL, "funicular": RAIL, "tram": TRAM, "light_rail": TRAM,
}  # fmt: skip
MAST, PEAK, FUEL, HOSPITAL, SCHOOL, CHURCH, MOSQUE, STATION, PARK = range(9)

THEMES = {
    "segment": ("transportation/type=segment", ["geometry", "names", "class"]),
    "area": ("divisions/type=division_area", ["geometry", "subtype", "country", "class"]),
    "water": ("base/type=water", ["geometry", "names", "class"]),
    "use": ("base/type=land_use", ["geometry", "names", "class"]),
    "land": ("base/type=land", ["geometry", "names", "class"]),
    "infra": ("base/type=infrastructure", ["geometry", "names", "class"]),
    "place": ("places/type=place", ["geometry", "names", "basic_category"]),
    "building": ("buildings/type=building", ["geometry"]),
}


def store():
    proxy = os.environ.get("HTTPS_PROXY") or os.environ.get("https_proxy")
    options = {}
    if proxy:
        p = urllib.parse.urlparse(proxy)
        options = {"proxy_options": {"scheme": "http", "host": p.hostname, "port": p.port, **({"username": p.username, "password": p.password or ""} if p.username else {})}}
    return fs.S3FileSystem(anonymous=True, region="us-west-2", **options)


def fetch(name, box, folder):
    """The rows of one Overture theme that touch the box, kept in the folder for the next run."""
    path = os.path.join(folder, name + ".parquet")
    if not os.path.exists(path):
        s3, (x0, y0, x1, y1) = store(), box
        theme, columns = THEMES[name]
        files = [f.path for f in s3.get_file_info(fs.FileSelector(f"overturemaps-us-west-2/release/{RELEASE}/theme={theme}")) if f.path.endswith(".parquet")]

        def one(file):
            f, found = pq.ParquetFile(file, filesystem=s3), []
            names = [f.metadata.schema.column(i).path for i in range(f.metadata.num_columns)]
            at = {k: names.index("bbox." + k) for k in ("xmin", "xmax", "ymin", "ymax")}
            for g in range(f.metadata.num_row_groups):
                s = {k: f.metadata.row_group(g).column(i).statistics for k, i in at.items()}
                if s["xmin"].min > x1 or s["xmax"].max < x0 or s["ymin"].min > y1 or s["ymax"].max < y0:
                    continue
                t = f.read_row_group(g, columns=columns + ["bbox"])
                b = t["bbox"].combine_chunks()
                in_x = pc.and_(pc.less_equal(b.field("xmin"), x1), pc.greater_equal(b.field("xmax"), x0))
                in_y = pc.and_(pc.less_equal(b.field("ymin"), y1), pc.greater_equal(b.field("ymax"), y0))
                found.append(t.filter(pc.and_(in_x, in_y)))
            return found

        with concurrent.futures.ThreadPoolExecutor(24) as pool:
            parts = [t for r in pool.map(one, files) for t in r if t.num_rows]
        pq.write_table(pa.concat_tables(parts, promote_options="permissive"), path)
    return pq.read_table(path)


CYRILLIC = dict(zip("абвгдђежзијклљмнњопрстћуфхцчџш", "a b v g d dj e z z i j k l lj m n nj o p r s t c u f h c c dz s".split()))
LETTERS = {"đ": "d", "Đ": "D", "ł": "l", "Ł": "L", "ß": "ss", "ø": "o", "Ø": "O", "æ": "ae", "Æ": "Ae", "œ": "oe", "ı": "i", "’": "'", "‘": "'", "`": "'", "–": "-", "„": '"', "“": '"', "”": '"'}


def fold(s):
    """Plain Latin letters, which is all the app's fonts have."""
    o = []
    for c in s or "":
        low = c.lower()
        if low in CYRILLIC:
            t = CYRILLIC[low].replace("dj", "d")
            o.append(t if c == low else t.capitalize())
        else:
            o.append(LETTERS.get(c, c))
    return " ".join("".join(c for c in unicodedata.normalize("NFKD", "".join(o)) if 32 <= ord(c) < 127).split())


def varint(out, v):
    while v > 127:
        out.append(v & 127 | 128)
        v >>= 7
    out.append(v)


def signed(out, v):
    varint(out, v * 2 if v >= 0 else -v * 2 - 1)


class Names:
    def __init__(self):
        self.of, self.blob = {"": 0}, bytearray(b"\0")

    def id(self, s):  # where it begins in the blob
        if s not in self.of:
            self.of[s] = len(self.blob)
            self.blob += s.encode() + b"\0"
        return self.of[s]


def chain(out, xy, x0, y0):
    """Points as steps from one to the next, the first from the tile's corner. False if nothing is left."""
    q = np.round(np.asarray(xy) * UNIT).astype(np.int64) - (x0, y0)
    keep = np.ones(len(q), bool)
    keep[1:] = np.any(q[1:] != q[:-1], axis=1)
    q = q[keep]
    if len(q) < 2:
        return False
    varint(out, len(q))
    lx = ly = 0
    for x, y in q.tolist():
        signed(out, x - lx), signed(out, y - ly)
        lx, ly = x, y
    return True


def tiles_of(geometry, size, box):
    """Every shape cut at the edges of the tiles: indexes of shapes, tile numbers, pieces."""
    w = math.ceil((box[2] - box[0]) / size[0])
    b = shapely.bounds(geometry)
    i0, j0 = np.floor((b[:, 0] - box[0]) / size[0]).astype(int), np.floor((b[:, 1] - box[1]) / size[1]).astype(int)
    i1, j1 = np.floor((b[:, 2] - box[0]) / size[0]).astype(int), np.floor((b[:, 3] - box[1]) / size[1]).astype(int)
    h = math.ceil((box[3] - box[1]) / size[1])
    i0, i1, j0, j1 = i0.clip(0, w - 1), i1.clip(0, w - 1), j0.clip(0, h - 1), j1.clip(0, h - 1)
    single = (i0 == i1) & (j0 == j1)
    which = [np.flatnonzero(single)]
    tile = [j0[single] * w + i0[single]]
    piece = [geometry[single]]
    a, t = [], []
    for k in np.flatnonzero(~single):
        for j in range(j0[k], j1[k] + 1):
            for i in range(i0[k], i1[k] + 1):
                a.append(k), t.append(j * w + i)
    if a:
        a, t = np.array(a), np.array(t)
        x, y = box[0] + (t % w) * size[0], box[1] + (t // w) * size[1]
        cut = shapely.intersection(geometry[a], shapely.box(x, y, x + size[0], y + size[1]))
        full = ~shapely.is_empty(cut)
        which.append(a[full]), tile.append(t[full]), piece.append(cut[full])
    return np.concatenate(which), np.concatenate(tile), np.concatenate(piece)


class Level:
    def __init__(self, size, box):
        self.size, self.box = size, box
        self.w, self.h = math.ceil((box[2] - box[0]) / size[0]), math.ceil((box[3] - box[1]) / size[1])
        self.tiles = collections.defaultdict(dict)  # tile: {kind: [count, bytes]}

    def corner(self, t):
        return round((self.box[0] + t % self.w * self.size[0]) * UNIT), round((self.box[1] + t // self.w * self.size[1]) * UNIT)

    def slot(self, t, kind):
        return self.tiles[t].setdefault(kind, [0, bytearray()])

    def lines(self, geometry, kinds, names, tolerance):
        which, tile, piece = tiles_of(geometry, self.size, self.box)
        groups = collections.defaultdict(list)
        for k, t, g in zip(which, tile, piece):
            groups[(int(t), int(kinds[k]), int(names[k]))].append(g)
        for (t, kind, name), gs in groups.items():
            flat = [p for p in shapely.get_parts(shapely.get_parts(np.array(gs, dtype=object))) if shapely.get_type_id(p) == 1]
            if not flat:
                continue
            merged = shapely.get_parts(shapely.simplify(shapely.line_merge(shapely.multilinestrings(flat)), tolerance))
            slot, (x0, y0) = self.slot(t, kind), self.corner(t)
            for g in merged:
                b = bytearray()
                varint(b, name)
                if chain(b, shapely.get_coordinates(g), x0, y0):
                    slot[0] += 1
                    slot[1] += b

    def areas(self, geometry, kind, tolerance, least):
        """least: square degrees below which a piece is left out."""
        geometry = shapely.make_valid(shapely.simplify(geometry, tolerance))
        _, tile, piece = tiles_of(geometry, self.size, self.box)
        for t, g in zip(tile, piece):
            for p in shapely.get_parts(shapely.get_parts(g)):
                if shapely.get_type_id(p) != 3 or shapely.area(p) < least:
                    continue
                b, n = bytearray(), 0
                x0, y0 = self.corner(int(t))
                for ring in shapely.get_rings(p):
                    n += chain(b, shapely.get_coordinates(ring), x0, y0)
                if n:
                    slot = self.slot(int(t), kind)
                    slot[0] += 1
                    varint(slot[1], n)
                    slot[1] += b

    def buildings(self, boxes, corners):
        """Most houses are near enough a rectangle: its middle, two sides and a turn, in seven bytes or so."""
        x, y, length, width, turn = boxes
        i, j = np.floor((x - self.box[0]) / self.size[0]).astype(int), np.floor((y - self.box[1]) / self.size[1]).astype(int)
        good = (i >= 0) & (j >= 0) & (i < self.w) & (j < self.h)
        t = np.where(good, j * self.w + i, -1)
        # Neighbours one after the other make small steps.
        cell_x, cell_y = ((x - self.box[0]) / self.size[0] % 1 * 24).astype(int), ((y - self.box[1]) / self.size[1] % 1 * 24).astype(int)
        order = np.lexsort((y, np.where(cell_x % 2, -cell_y, cell_y), cell_x, t))
        last = None
        for k in order.tolist():
            if t[k] < 0:
                continue
            if t[k] != last:
                last = t[k]
                slot, (x0, y0) = self.slot(int(last), BLOCKS), self.corner(int(last))
                lx = ly = 0
            qx, qy = round(x[k] * UNIT) - x0, round(y[k] * UNIT) - y0
            signed(slot[1], qx - lx), signed(slot[1], qy - ly)
            slot[1] += bytes((min(255, round(length[k])), min(255, round(width[k])), int(turn[k]) % 180))
            slot[0] += 1
            lx, ly = qx, qy

    def spots(self, spots, names):
        for x, y, kind, name in spots:
            i, j = int((x - self.box[0]) / self.size[0]), int((y - self.box[1]) / self.size[1])
            if not (0 <= i < self.w and 0 <= j < self.h):
                continue
            t = j * self.w + i
            slot, (x0, y0) = self.slot(t, SPOTS), self.corner(t)
            slot[0] += 1
            slot[1].append(kind)
            varint(slot[1], names.id(name))
            signed(slot[1], round(x * UNIT) - x0), signed(slot[1], round(y * UNIT) - y0)

    def pack(self):
        index, blob = [], bytearray()
        for t in range(self.w * self.h):
            kinds = {k: v for k, v in self.tiles.get(t, {}).items() if v[0]}
            index.append(len(blob))
            for kind in sorted(kinds):
                n, b = kinds[kind]
                blob.append(kind)
                varint(blob, n), varint(blob, len(b))
                blob += b
        index.append(len(blob))
        return struct.pack("<iiiiII", round(self.box[0] * UNIT), round(self.box[1] * UNIT), round(self.size[0] * UNIT), round(self.size[1] * UNIT), self.w, self.h) + struct.pack(f"<{len(index)}I", *index), bytes(blob)


def towns(path):
    """The towns of map.bin with more than a thousand people."""
    with open(path, "rb") as f:
        d = f.read()
    (count, at), (_, names) = struct.unpack_from("<II", d, 8 + 8 * 6), struct.unpack_from("<II", d, 8 + 8 * 7)
    for i in range(count):
        x, y, name, _, hundreds = struct.unpack_from("<iiI2sH", d, at + i * 16)
        s = d[names + name : d.index(b"\0", names + name)].decode().split("\n")[0]
        yield x / 1e4, y / 1e4, s, hundreds


def main(country, box, folder, out):
    began = time.time()

    def say(*a):
        print(f"{time.time() - began:5.0f} s", *a, flush=True)

    box = tuple(float(v) for v in box.split(","))
    os.makedirs(folder, exist_ok=True)
    rows = [r for r in fetch("area", box, folder).to_pylist() if r["country"] == country and r["subtype"] == "country" and r["class"] == "land"]
    here = shapely.buffer(shapely.simplify(shapely.union_all(shapely.from_wkb([r["geometry"] for r in rows])), 0.002), 0.05)  # and some 5 km across the border
    shapely.prepare(here)
    x0, y0, x1, y1 = shapely.bounds(here)
    grid = (math.floor(x0 / WIDE[0]) * WIDE[0], math.floor(y0 / WIDE[1]) * WIDE[1], x1, y1)
    near, wide, names = Level(NEAR, grid), Level(WIDE, grid), Names()

    def load(name, columns=("class", "names")):
        t = fetch(name, box, folder)
        g = shapely.from_wkb(t["geometry"].to_numpy(zero_copy_only=False))
        keep = np.flatnonzero(shapely.intersects(here, g))
        g = g[keep]
        return [g] + [np.array([(v or {}).get("primary") or "" for v in t[c].to_pylist()] if c == "names" else [v or "" for v in t[c].to_pylist()], dtype=object)[keep] for c in columns]

    # Roads and railways.
    g, kind, name = load("segment")
    known = np.array([k in ROADS for k in kind])
    g, kind, name = g[known], np.array([ROADS[k] for k in kind[known]]), np.array([fold(n) for n in name[known]], dtype=object)
    ids = np.array([names.id(n) for n in name])
    near.lines(g, kind, ids, 2.2e-5)
    big = np.isin(kind, (TERTIARY, SECONDARY, PRIMARY, TRUNK, MOTORWAY, RAIL))
    wide.lines(g[big], kind[big], np.zeros(big.sum(), int), 2.5e-4)
    say("roads", len(g))

    # The streets to search for: one entry for each name in each town.
    town = list(towns(os.path.join(os.path.dirname(out) or ".", "map.bin")))
    town = [t for t in town if x0 - 0.2 < t[0] < x1 + 0.2 and y0 - 0.2 < t[1] < y1 + 0.2]
    town_at, k = np.array([(t[0], t[1]) for t in town]), math.cos(math.radians((y0 + y1) / 2))
    named = np.flatnonzero([bool(n) and STREET <= q <= MOTORWAY or bool(n) and q in (SERVICE, PATH) for n, q in zip(name, kind)])
    middle = shapely.line_interpolate_point(g[named], 0.5, normalized=True)
    mx, my = shapely.get_x(middle), shapely.get_y(middle)
    # A city reaches further than a village, so the distance is weighed by the size.
    reach = np.maximum(np.array([t[3] for t in town]), 5) ** 0.3
    belongs = np.concatenate([np.argmin(np.hypot((mx[i : i + 2000, None] - town_at[:, 0]) * k, my[i : i + 2000, None] - town_at[:, 1]) / reach, axis=1) for i in range(0, len(mx), 2000)])
    entries = collections.defaultdict(list)
    for i, n in enumerate(named):
        entries[(name[n], int(belongs[i]))].append(i)
    search = []
    for (n, t), members in entries.items():
        cx, cy = np.mean(mx[members]), np.mean(my[members])
        best = min(members, key=lambda i: (mx[i] - cx) ** 2 + (my[i] - cy) ** 2)
        search.append((n, town[t][2], town[t][3], mx[best], my[best]))
    search.sort(key=lambda s: (-s[2], s[1], s[0]))  # the largest towns first
    say("streets to search for", len(search))

    # Water, and what grows.
    g, kind, name = load("water")
    line = np.isin(shapely.get_type_id(g), (1, 5))
    river = line & np.isin(kind, ("river", "canal"))
    brook = line & np.isin(kind, ("stream",))
    both = river | brook
    near.lines(g[both], np.where(river[both], RIVER, STREAM), [names.id(fold(n)) if r else 0 for n, r in zip(name[both], river[both])], 4e-5)
    wide.lines(g[river], np.full(river.sum(), RIVER), np.zeros(river.sum(), int), 3e-4)
    area = np.isin(shapely.get_type_id(g), (3, 6))
    near.areas(g[area], WATER, 3e-5, 8e-9)
    large = area & (shapely.area(g) > 2e-5)
    wide.areas(g[large], WATER, 3e-4, 1e-6)
    g, kind, name = load("land")
    area = np.isin(shapely.get_type_id(g), (3, 6)) & np.isin(kind, ("forest", "wood")) & (shapely.area(g) > 1.5e-6)
    near.areas(g[area], FOREST, 2.5e-4, 1.5e-6)
    peaks = [(p.x, p.y, PEAK, fold(n)) for p, n in zip(g[kind == "peak"], name[kind == "peak"]) if n and p.geom_type == "Point"]
    say("water and forest")
    g, kind, name = load("use")
    area = np.isin(shapely.get_type_id(g), (3, 6)) & np.isin(kind, ("park", "cemetery", "grave_yard", "pitch", "garden", "recreation_ground", "stadium", "golf_course", "playground"))
    near.areas(g[area], GREEN, 3e-5, 2e-8)

    # Things to find one's way by, and the masts a signal may come from.
    spots = list(peaks)
    middle = shapely.point_on_surface(g)
    for want, code in (("park", PARK), ("school", SCHOOL)):
        spots += [(p.x, p.y, code, fold(n)) for p, n in zip(middle[kind == want], name[kind == want]) if n]
    g, kind, name = load("infra")
    middle = shapely.point_on_surface(g)
    masts = np.isin(kind, ("communication_tower", "mobile_phone_tower", "communication_line", "radar", "mast", "radio_mast"))
    spots += [(p.x, p.y, MAST, fold(n)) for p, n in zip(middle[masts], name[masts])]
    g, kind, name = load("place", ("basic_category", "names"))
    for p, q, n in zip(g, kind, name):
        q = q.lower()
        code = FUEL if q in ("gas_station", "fuel_station") else HOSPITAL if "hospital" in q else MOSQUE if "mosque" in q or "muslim" in q else CHURCH if "church" in q or "christian" in q else STATION if q in ("train_station", "bus_station") else None
        if code is not None and n:
            spots.append((p.x, p.y, code, fold(n)))
    near.spots(sorted(spots, key=lambda s: s[2]), names)
    say("spots", collections.Counter(s[2] for s in spots))

    # Buildings. Sheds are left out.
    t = fetch("building", box, folder)
    g = shapely.from_wkb(t["geometry"].to_numpy(zero_copy_only=False))
    c = shapely.centroid(g)
    g = g[shapely.contains(here, c)]
    m = 111190.0
    g = shapely.transform(g, lambda p: p * (k * m, m))
    size = shapely.area(g)
    g, size = g[size > 35], size[size > 35]
    r = shapely.oriented_envelope(g)
    p = shapely.get_coordinates(r).reshape(-1, 5, 2)
    a, b = p[:, 1] - p[:, 0], p[:, 2] - p[:, 1]
    la, lb = np.hypot(a[:, 0], a[:, 1]), np.hypot(b[:, 0], b[:, 1])
    swap = lb > la
    turn = np.degrees(np.arctan2(np.where(swap, b[:, 1], a[:, 1]), np.where(swap, b[:, 0], a[:, 0]))) % 180
    boxy = ((size > 0.72 * la * lb) | (size < 220)) & (np.maximum(la, lb) < 250)
    mid = (p[:, 0] + p[:, 2]) / 2 / (k * m, m)
    # What an L leaves out of its rectangle is taken off all round.
    thin = np.sqrt(np.clip(size / np.maximum(la * lb, 1), 0.5, 1))
    near.buildings([v[boxy] for v in (mid[:, 0], mid[:, 1], np.maximum(la, lb) * thin, np.minimum(la, lb) * thin, np.round(turn))], None)
    near.areas(shapely.transform(g[~boxy], lambda q: q / (k * m, m)), BUILDINGS, 1.5e-5, 0)
    say("buildings", len(g), "of them not a rectangle", int((~boxy).sum()))

    index = b"".join(struct.pack("<IIiiI", names.id(n), names.id(t), round(x * UNIT), round(y * UNIT), h) for n, t, h, x, y in search)
    a, b = near.pack(), wide.pack()
    parts = [a[0], a[1], b[0], b[1], index, bytes(names.blob)]
    head, at = bytearray(b"SDRSTR01" + country.encode() + b"\0\0"), 12 + 8 * len(parts)
    body = b""
    for part in parts:
        at += -at % 4
        head += struct.pack("<II", at, len(part))
        at += len(part)
    body = bytearray(head)
    for part in parts:
        body += b"\0" * (-len(body) % 4) + part
    with open(out, "wb") as f:
        f.write(body)
    by = collections.Counter()
    for kinds in near.tiles.values():
        for kind, (_, b) in kinds.items():
            by[kind] += len(b)
    say(f"{len(body) / 1e6:.1f} MB:", [len(p) for p in parts], dict(sorted(by.items())))


if __name__ == "__main__":
    main(*sys.argv[1:])
