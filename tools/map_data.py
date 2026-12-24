#!/usr/bin/env python3
"""Makes assets/map/map.bin, the offline map: land, lakes, borders, rivers, main roads and towns.

Run it only to refresh the map; the result is kept in the repository so that builds need no
network. Put these in one folder and pass it:
  ne_10m_{land,lakes,admin_0_boundary_lines_land,rivers_lake_centerlines,roads,populated_places}.geojson
      from github.com/nvkelso/natural-earth-vector (Natural Earth, public domain)
  towns.json    [[name, country, population, lon, lat], ...] from GeoNames (CC BY 4.0), all over 1000 people
  mcc.json      {"218": "BA", ...}, mobile country codes, which DMR radio numbers begin with

  tools/map_data.py FOLDER assets/map/map.bin
"""
import json
import math
import struct
import sys
import unicodedata

UNIT = 1000  # steps in a degree, about 100 m


def simplify(p, tol):
    """Douglas and Peucker, without recursion."""
    keep = bytearray(len(p))
    keep[0] = keep[-1] = 1
    todo = [(0, len(p) - 1)]
    while todo:
        a, b = todo.pop()
        ax, ay = p[a]
        dx, dy = p[b][0] - ax, p[b][1] - ay
        k = math.cos(math.radians(ay))
        dx *= k
        n = math.hypot(dx, dy)
        best, at = tol, -1
        for i in range(a + 1, b):
            x, y = (p[i][0] - ax) * k, p[i][1] - ay
            d = abs(x * dy - y * dx) / n if n else math.hypot(x, y)
            if d > best:
                best, at = d, i
        if at > 0:
            keep[at] = 1
            todo += [(a, at), (at, b)]
    return [q for q, k in zip(p, keep) if k]


def varint(out, v):
    v = v * 2 if v >= 0 else -v * 2 - 1
    while v > 127:
        out.append(v & 127 | 128)
        v >>= 7
    out.append(v)


def lines(geometry):
    if not geometry or not geometry["coordinates"]:
        return
    kind, c = geometry["type"], geometry["coordinates"]
    if kind == "LineString":
        yield c
    elif kind in ("MultiLineString", "Polygon"):
        yield from c
    elif kind == "MultiPolygon":
        for polygon in c:
            yield from polygon


def layer(features, tol, closed, blob):
    rows = []
    for f in features:
        for line in lines(f["geometry"]):
            p = [(c[0], c[1]) for c in line]
            if closed:  # a ring has no ends, so it is simplified in two halves
                h = len(p) // 2
                p = simplify(p[: h + 1], tol)[:-1] + simplify(p[h:], tol)
            else:
                p = simplify(p, tol)
            q = []
            for x, y in p:
                s = (round(x * UNIT), round(y * UNIT))
                if not q or q[-1] != s:
                    q.append(s)
            if len(q) < (4 if closed else 2):
                continue
            # Long lines are cut up, so that only what is on the screen has to be drawn.
            for part in [q] if closed else [q[i : i + 49] for i in range(0, len(q) - 1, 48)]:
                xs, ys = [a for a, _ in part], [b for _, b in part]
                rows.append(struct.pack("<iiiiII", min(xs), min(ys), max(xs), max(ys), len(part), len(blob)))
                lx = ly = 0
                for x, y in part:
                    varint(blob, x - lx)
                    varint(blob, y - ly)
                    lx, ly = x, y
    return rows


def fold(s):
    """Plain letters, which is all the app's fonts have."""
    for a, b in {"đ": "d", "Đ": "D", "ð": "d", "ł": "l", "Ł": "L", "ß": "ss", "ø": "o", "Ø": "O", "æ": "ae", "Æ": "Ae", "œ": "oe", "ı": "i", "þ": "th", "Þ": "Th", "ə": "e", "Ə": "E", "’": "'", "‘": "'", "`": "'", "–": "-"}.items():
        s = s.replace(a, b)
    return "".join(c for c in unicodedata.normalize("NFKD", s) if 32 <= ord(c) < 127)


def main(folder, out):
    def load(name):
        with open(f"{folder}/ne_10m_{name}.geojson") as f:
            return json.load(f)["features"]

    def rank(f, most):
        return (f["properties"].get("scalerank") or 0) <= most

    blob, layers = bytearray(), []
    layers.append(layer(load("land"), 0.003, True, blob))
    layers.append(layer([f for f in load("lakes") if rank(f, 6)], 0.003, True, blob))
    layers.append(layer(load("admin_0_boundary_lines_land"), 0.003, False, blob))
    layers.append(layer([f for f in load("rivers_lake_centerlines") if rank(f, 9)], 0.006, False, blob))
    layers.append(layer([f for f in load("roads") if "Highway" in (f["properties"]["type"] or "") and rank(f, 7)], 0.008, False, blob))

    with open(f"{folder}/towns.json") as f:
        towns = sorted(json.load(f), key=lambda t: -t[2])
    # The names people use at home, where GeoNames has the English one: Wien, München, Beograd.
    near = {}
    for i, t in enumerate(towns):
        near.setdefault((round(t[4]), round(t[3])), []).append(i)
    other = {}
    for f in load("populated_places"):
        p, (x, y) = f["properties"], f["geometry"]["coordinates"][:2]
        around = [i for a in (-1, 0, 1) for b in (-1, 0, 1) for i in near.get((round(y) + a, round(x) + b), []) if math.hypot(towns[i][4] - y, towns[i][3] - x) < 0.15]
        if not around:
            continue
        i = min(around)
        names = {p.get(k) for k in p if k.lower() in ("name", "namealt", "name_de", "name_it", "name_pl", "name_hu", "name_es", "name_fr", "name_nl", "name_pt", "name_sv", "name_tr", "name_en")}
        names |= {{"Belgrade": "Beograd", "Prague": "Praha", "Copenhagen": "København", "Bucharest": "București", "Athens": "Athina"}.get(towns[i][0])}
        extra = {fold(n) for n in names if n and len(fold(n)) >= 0.8 * len(n)} - {fold(towns[i][0])}
        other.setdefault(i, set()).update(extra)
    names, rows = bytearray(), []
    for i, (name, country, people, x, y) in enumerate(towns):
        rows.append(struct.pack("<iiI2sH", round(x * 10000), round(y * 10000), len(names), country.encode()[:2], min(65535, people // 100)))
        # The name as shown, then other ways to find it, if there are any.
        names += "\n".join([fold(name), *sorted(other.get(i, ()))]).encode() + b"\0"
    with open(f"{folder}/mcc.json") as f:
        codes = sorted((int(k), v) for k, v in json.load(f).items() if not 310 <= int(k) <= 316)
    codes += [(k, "US") for k in range(310, 317)]
    codes.sort()

    head = bytearray(b"SDRMAP01")
    parts = [b"".join(r) for r in layers] + [bytes(blob), b"".join(rows), bytes(names), b"".join(struct.pack("<H2s", k, v.encode()) for k, v in codes)]
    counts = [len(r) for r in layers] + [len(blob), len(rows), len(names), len(codes)]
    at = 8 + 8 * len(parts)
    for n, p in zip(counts, parts):
        at += -at % 4
        head += struct.pack("<II", n, at)
        at += len(p)
    body = bytes(head)
    for p in parts:
        body += b"\0" * (-len(body) % 4) + p
    with open(out, "wb") as f:
        f.write(body)
    print(f"{len(body) / 1e6:.1f} MB:", counts)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
