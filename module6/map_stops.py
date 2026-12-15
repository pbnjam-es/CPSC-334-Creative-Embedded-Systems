"""Map New Haven bus stops onto the 36 x 36 in board.

Usage:
    python3 map_stops.py <ct_gtfs_dir> <boundary.csv> <board data.json> <out_dir>

Outputs (in out_dir):
    stops_map.svg      every CT Transit stop in the city (grey) + the board's LEDs/pads
    board_pixels.csv   one row per LED: strip, pixel #, pad?, name, real stops it stands for,
                       lat/lon, position on the board in mm and inches
    pixel_map.h        C header for the ESP32: strip lengths and which pixels are touch pads

Pixel numbering matches the cut file guides (W1, G1, E1, S1, R1 ...): each strip starts
at the Green and runs outward.
"""
import csv
import json
import math
import os
import sys

import pandas as pd

CT, BOUNDARY, DATA, OUT = sys.argv[1:5]
os.makedirs(OUT, exist_ok=True)

# ---------- board <-> lat/lon (same projection as the layout export) ----------
KX, KY = 111320 * math.cos(math.radians(41.3)), 111320
BOARD, MARGIN = 914.4, 30.0

ring = []
with open(BOUNDARY) as f:
    for row in csv.reader(f):
        if len(row) >= 2 and row[0].strip():
            ring.append((float(row[0]), float(row[1])))
mx = [lon * KX for _, lon in ring]
my = [lat * KY for lat, _ in ring]
minx, maxx, miny, maxy = min(mx), max(mx), min(my), max(my)
s = min((BOARD - 2 * MARGIN) / (maxx - minx), (BOARD - 2 * MARGIN) / (maxy - miny))
ox = MARGIN + ((BOARD - 2 * MARGIN) - (maxx - minx) * s) / 2
oy = MARGIN + ((BOARD - 2 * MARGIN) - (maxy - miny) * s) / 2


def to_board(lat, lon):
    return ox + (lon * KX - minx) * s, oy + (maxy - lat * KY) * s


def to_latlon(x, y):
    return (maxy - (y - oy) / s) / KY, ((x - ox) / s + minx) / KX


def inside_city(lat, lon):
    """Ray casting point-in-polygon on the boundary ring."""
    hit, n = False, len(ring)
    for i in range(n):
        (a_lat, a_lon), (b_lat, b_lon) = ring[i], ring[(i + 1) % n]
        if (a_lat > lat) != (b_lat > lat):
            t = (lat - a_lat) / (b_lat - a_lat)
            if lon < a_lon + t * (b_lon - a_lon):
                hit = not hit
    return hit


# ---------- board layout ----------
D = json.load(open(DATA))
L, RL = D["leds"], D.get("railLeds", [])
ROUTES = D["routes"]
TAG = ["W", "G", "E", "S"]
hub = L[0]

pixels = []  # rows for the CSV, in wiring order
pixels.append(dict(strip="HUB", n=1, tag="HUB1", route="Green (shared)", pad=True,
                   name="The Green", x=hub["x"], y=hub["y"], led=0))
for ri, r in enumerate(ROUTES):
    rem = [k for k, l in enumerate(L) if l.get("route") == ri]
    cur, seq = hub, []
    while rem:  # nearest-neighbour chain from the Green outward (matches the cut file)
        k = min(rem, key=lambda k: math.hypot(L[k]["x"] - cur["x"], L[k]["y"] - cur["y"]))
        rem.remove(k)
        cur = L[k]
        seq.append(k)
    # spur stops (e.g. the airport detour) go right after their nearest neighbour in the chain
    for sk in [k for k in seq if L[k].get("spur")]:
        seq.remove(sk)
        nb = min(seq, key=lambda k: math.hypot(L[k]["x"] - L[sk]["x"], L[k]["y"] - L[sk]["y"]))
        seq.insert(seq.index(nb) + 1, sk)
    for n, k in enumerate(seq, 1):
        pixels.append(dict(strip=TAG[ri], n=n, tag=f"{TAG[ri]}{n}", route=f"{r['num']} {r['name']}",
                           pad=L[k]["pad"], name=L[k]["name"], x=L[k]["x"], y=L[k]["y"], led=k))
arm_rank = {"trunk": 0, "north": 1, "east": 2}
for n, r in enumerate(sorted(RL, key=lambda r: (arm_rank[r["arm"]], r["s"])), 1):
    pixels.append(dict(strip="R", n=n, tag=f"R{n}", route=f"Rail ({r['arm']})", pad=False,
                       name=r["station"] or "", x=r["x"], y=r["y"], led=None))

# ---------- real stops from GTFS ----------
routes = pd.read_csv(f"{CT}/routes.txt", dtype=str)
trips = pd.read_csv(f"{CT}/trips.txt", dtype=str)
trips.columns = [c.lstrip("﻿") for c in trips.columns]
stops = pd.read_csv(f"{CT}/stops.txt", dtype={"stop_id": str})
st = pd.read_csv(f"{CT}/stop_times.txt", dtype=str, usecols=["trip_id", "stop_id"])
nh = routes[routes.agency_id == "2"]
served = st[st.trip_id.isin(trips[trips.route_id.isin(nh.route_id)].trip_id)].stop_id.unique()
city_stops = stops[stops.stop_id.isin(served)].copy()
city_stops["in_city"] = [inside_city(a, b) for a, b in zip(city_stops.stop_lat, city_stops.stop_lon)]
city_stops = city_stops[city_stops.in_city]
city_stops["x"], city_stops["y"] = zip(*[to_board(a, b) for a, b in zip(city_stops.stop_lat, city_stops.stop_lon)])

# stops served by each board route
route_stops = {}
for ri, r in enumerate(ROUTES):
    rid = nh[nh.route_short_name == r["num"]].route_id
    ids = st[st.trip_id.isin(trips[trips.route_id.isin(rid)].trip_id)].stop_id.unique()
    route_stops[ri] = stops[stops.stop_id.isin(ids)].copy()
    route_stops[ri]["x"], route_stops[ri]["y"] = zip(*[to_board(a, b) for a, b in zip(route_stops[ri].stop_lat, route_stops[ri].stop_lon)])

# assign every real stop of a board route to its nearest LED on that route (within ~2 cm on the board)
for p in pixels:
    p["stops"] = []
for ri in route_stops:
    mine = [p for p in pixels if p["strip"] in (TAG[ri], "HUB")]
    for _, row in route_stops[ri].iterrows():
        best = min(mine, key=lambda p: math.hypot(p["x"] - row.x, p["y"] - row.y))
        if math.hypot(best["x"] - row.x, best["y"] - row.y) <= 20:
            label = f"{row.stop_name} [{row.stop_id}]"
            if label not in best["stops"]:
                best["stops"].append(label)

# ---------- CSV ----------
with open(f"{OUT}/board_pixels.csv", "w", newline="") as f:
    w = csv.writer(f)
    w.writerow(["strip", "pixel", "tag", "route", "touch_pad", "label", "real_stops", "lat", "lon",
                "x_mm", "y_mm", "x_in", "y_in"])
    for p in pixels:
        lat, lon = to_latlon(p["x"], p["y"])
        w.writerow([p["strip"], p["n"], p["tag"], p["route"], "yes" if p["pad"] else "", p["name"],
                    " | ".join(p["stops"]), f"{lat:.6f}", f"{lon:.6f}",
                    f"{p['x']:.1f}", f"{p['y']:.1f}", f"{p['x']/25.4:.2f}", f"{p['y']/25.4:.2f}"])

# ---------- C header for the ESP32 ----------
strips = ["HUB"] + TAG[:len(ROUTES)] + (["R"] if RL else [])
lines = ["// Generated by map_stops.py. Pixel 0 of each strip is the one nearest the Green.",
         "#pragma once", "#include <stdint.h>", ""]
for sname in strips:
    pp = [p for p in pixels if p["strip"] == sname]
    pads = [p["n"] - 1 for p in pp if p["pad"]]
    lines.append(f"#define STRIP_{sname}_LEN {len(pp)}")
    if pads:  # C++ does not allow an empty array
        lines.append(f"static const uint8_t STRIP_{sname}_PADS[] = {{{', '.join(map(str, pads))}}};  // 0-based")
    lines.append(f"#define STRIP_{sname}_NPADS {len(pads)}")
    lines.append("")
lines.append(f"#define TOTAL_PIXELS {len(pixels)}")
lines.append(f"#define TOTAL_PADS {sum(p['pad'] for p in pixels)}")
lines.append("")
lines.append("// Touch pads in a fixed order (wire pad k to MPR121/ESP32 touch input k):")
k = 0
for p in pixels:
    if p["pad"]:
        lines.append(f"//   pad {k:2d} -> {p['tag']:<5} {p['name']}")
        k += 1
open(f"{OUT}/pixel_map.h", "w").write("\n".join(lines) + "\n")

# ---------- map ----------
def esc(t):
    return str(t).replace("&", "&amp;").replace("<", "&lt;")


svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{BOARD}mm" height="{BOARD}mm" viewBox="0 0 {BOARD} {BOARD}" font-family="Arial, sans-serif">',
       f'<rect width="{BOARD}" height="{BOARD}" fill="#ffffff"/>']
pts = " ".join(f"{x:.1f},{y:.1f}" for x, y in (to_board(a, b) for a, b in ring))
svg.append(f'<polygon points="{pts}" fill="#f4f1ea" stroke="#777" stroke-width="1" stroke-dasharray="6 4"/>')
for d in D.get("railArms", {}).values():
    svg.append(f'<path d="{d}" fill="none" stroke="#999" stroke-width="2.5"/>')
for r in ROUTES:
    svg.append(f'<path d="{r["d"]}" fill="none" stroke="{r["color"]}" stroke-width="3" stroke-opacity=".5"/>')
for x, y in zip(city_stops.x, city_stops.y):
    svg.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="1.6" fill="#b5b0a6"/>')
for ri in route_stops:
    for x, y in zip(route_stops[ri].x, route_stops[ri].y):
        if 0 <= x <= BOARD and 0 <= y <= BOARD:
            svg.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="2" fill="{ROUTES[ri]["color"]}" opacity=".55"/>')
for p in pixels:
    col = "#222" if p["strip"] in ("HUB", "R") else ROUTES[TAG.index(p["strip"])]["color"]
    if p["pad"]:
        svg.append(f'<circle cx="{p["x"]:.1f}" cy="{p["y"]:.1f}" r="11" fill="none" stroke="#c8844a" stroke-width="4"/>')
    svg.append(f'<circle cx="{p["x"]:.1f}" cy="{p["y"]:.1f}" r="5" fill="#fff" stroke="{col}" stroke-width="2"/>')
    svg.append(f'<text x="{p["x"]:.1f}" y="{p["y"] - 8:.1f}" font-size="5" text-anchor="middle" fill="#333">{esc(p["tag"])}</text>')
    if p["pad"] and p["name"]:
        svg.append(f'<text x="{p["x"] + 14:.1f}" y="{p["y"] + 2:.1f}" font-size="7" fill="#111">{esc(p["name"])}</text>')
lx, ly = 40, 760
svg.append(f'<text x="{lx}" y="{ly}" font-size="16" font-weight="700" fill="#111">New Haven bus stops on the board</text>')
svg.append(f'<text x="{lx}" y="{ly + 16}" font-size="8" fill="#555">grey: all {len(city_stops)} CT Transit stops in the city · tinted: stops on the four board routes</text>')
svg.append(f'<text x="{lx}" y="{ly + 28}" font-size="8" fill="#555">white dots: the {len(pixels)} LED pixels (tag = strip + pixel #) · copper rings: {sum(p["pad"] for p in pixels)} touch pads</text>')
svg.append("</svg>")
open(f"{OUT}/stops_map.svg", "w").write("\n".join(svg))

print(f"city stops: {len(city_stops)} | pixels: {len(pixels)} | pads: {sum(p['pad'] for p in pixels)}")
for sname in strips:
    pp = [p for p in pixels if p["strip"] == sname]
    print(f"  strip {sname}: {len(pp)} pixels, {sum(p['pad'] for p in pp)} pads")
unmapped = sum(1 for p in pixels if p["strip"] not in ("R",) and not p["stops"])
print("LED pixels with no real stop matched:", unmapped)