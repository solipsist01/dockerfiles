#!/usr/bin/env python3
"""Maakt routes_brabant.txt: de Eindhovense buslijnen uit OpenStreetMap (ODbL), met het gereedschap van OV Game.
Gebruik: make_brabant.py <map van ovgame> <werkmap>"""
import json, math, os, re, sys
sys.path.insert(0, sys.argv[1] + "/tools/bus")
sys.dont_write_bytecode = True
import city_lines as C
work = sys.argv[2]
src = os.path.join(work, "brabant_bus.json")
if not os.path.exists(src):
    # met ophalen van 'refs' en losse regio: alleen de relaties en hun wegen
    C.overpass('[out:json][timeout:300];relation[type=route][route=bus][ref~"^(8|9|18|24|156|401|402)$"](51.33,5.22,51.70,5.60)->.r;.r out body;.r >;out body qt;', src)
d = json.load(open(src, encoding="utf8"))
nodes, tags, ways, rels = {}, {}, {}, []
for e in d["elements"]:
    if e["type"] == "node": nodes[e["id"]] = C.wgs_to_rd(e["lat"], e["lon"]); tags[e["id"]] = e.get("tags", {})
    elif e["type"] == "way": ways[e["id"]] = e
    else: rels.append(e)
out = ["# Buslijnen rond Eindhoven uit OpenStreetMap (ODbL): route <sleutel> <naam> / p x y z / s x z s lat flags naam"]
for rel in sorted(rels, key=lambda e: e["tags"]["ref"]):
    t = rel["tags"]
    pts, stops, L = C.build_route(rel, ways, nodes, tags)
    gap = max(math.hypot(b[0] - a[0], b[2] - a[2]) for a, b in zip(pts, pts[1:])) if len(pts) > 1 else 0
    print(t["ref"], t.get("name"), "|", t.get("operator"), "|", f"{L / 1000:.1f} km, {len(stops)} haltes, sprong {gap:.0f} m")
    if L < 2000: continue
    out.append(f"route br{t['ref']} {C.latin1(t.get('name', ''))}")
    out += [f"p {p[0]:.2f} {p[1]:.2f} {p[2]:.2f}" for p in pts]
    out += [f"s {s[1]:.2f} {s[2]:.2f} {s[3]:.1f} {s[4]:.2f} {s[5]} {C.latin1(s[0])}" for s in stops]
open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "routes_brabant.txt"), "w", encoding="latin1", errors="replace").write("\n".join(out) + "\n")
