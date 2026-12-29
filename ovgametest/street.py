"""Straat uit de luchtfoto: geparkeerde auto's, witte strepen en de echte kleur van het wegdek, per BGT-tegel (215 m)."""
import io, math, struct
import numpy as np
from PIL import Image, ImageDraw
from scipy import fft, ndimage
import geo

WMS = ("https://service.pdok.nl/hwh/luchtfotorgb/wms/v1_0?SERVICE=WMS&VERSION=1.3.0&REQUEST=GetMap&LAYERS=Actueel_orthoHR&STYLES="
       "&CRS=EPSG:28992&BBOX={:.3f},{:.3f},{:.3f},{:.3f}&WIDTH={}&HEIGHT={}&FORMAT=image/jpeg")
N = 2048                        # 0,105 m per pixel
ROAD, FIETS, STOEP, KLINKER, BETON = 1, 2, 3, 4, 14      # zelfde nummers als in worker.js
LAYERS = {"wegdeel", "ondersteunendwegdeel", "onbegroeidterreindeel", "begroeidterreindeel", "pand", "waterdeel"}


def surface(name, p):
    f, v, w = (str(p.get(k) or "") for k in ("functie", "fysiek_voorkomen", "plus_fysiek_voorkomen"))
    if name in ("wegdeel", "ondersteunendwegdeel"):
        if "spoorbaan" in f or any(s in v for s in ("groen", "gras", "onverhard", "zand", "half")): return 0
        if "fietspad" in f: return STOEP if "open" in v else FIETS
        if "voet" in f or "trap" in f: return STOEP if "open" in v or not v else BETON
        if "beton" in w: return BETON
        return KLINKER if "open" in v else ROAD
    if name == "onbegroeidterreindeel" and "erf" not in v:
        if "gesloten" in v: return BETON
        if "open" in v: return STOEP
    return 0


def kernels(shape):
    """Per richting een autovorm (binnen +, smalle rand eromheen -), al getransformeerd. Raster 0,21 m."""
    out = []
    yy, xx = np.mgrid[-24:25, -24:25] * .21
    for i in range(18):
        a = math.pi * i / 18
        u, v = xx * math.cos(a) + yy * math.sin(a), -xx * math.sin(a) + yy * math.cos(a)
        body = (abs(u) <= 2.1) & (abs(v) <= .85)
        side = (abs(u) <= 1.9) & (abs(v) > 1.0) & (abs(v) <= 1.3)
        ends = (abs(v) <= .75) & (abs(u) > 2.3) & (abs(u) <= 2.7)
        k = body / body.sum() - .62 * side / side.sum() - .38 * ends / ends.sum()
        q = body / body.sum()
        out.append((a, fft.rfft2(k[::-1, ::-1], shape), fft.rfft2(q[::-1, ::-1], shape)))
    return out


_K = {}


def markings(lab, n, mat):
    """Welke vlekken zijn echt markering: rechte strepen, pijlen, en rijtjes haaientanden of blokken. Resten van auto's niet."""
    keep = np.zeros(n + 1, bool); some = []                      # some: alleen goed als er soortgelijke naast staan
    for i, b in enumerate(ndimage.find_objects(lab), 1):
        hh, ww = b[0].stop - b[0].start, b[1].stop - b[1].start
        if max(hh, ww) < 4: continue
        y, x = np.nonzero(lab[b] == i)
        if len(y) < 12: continue
        cy, cx = y.mean(), x.mean(); Y, X = y - cy, x - cx
        t = .5 * math.atan2(2 * (X * Y).mean(), (X * X).mean() - (Y * Y).mean())
        u, v = X * math.cos(t) + Y * math.sin(t), -X * math.sin(t) + Y * math.cos(t)
        lo, wi = (np.ptp(u) + 1) * .105, (np.ptp(v) + 1) * .105
        if wi > lo: lo, wi, t = wi, lo, t + math.pi / 2
        fill = len(y) * .011 / (lo * wi); py, px = b[0].start + cy, b[1].start + cx
        brick = mat[int(py), int(px)] == KLINKER
        if lo > (3 if brick else 2.4) and wi < .75 and fill > .5: keep[i] = True          # lange streep
        elif lo > 7 and fill < .3 and not brick: keep[i] = True                            # strepen die aan elkaar vastzitten
        elif lo > 3.5 and .7 < wi < 1.3 and .3 < fill < .75 and not brick: keep[i] = True  # pijl
        elif wi < .8 and fill > .42 and (not brick or lo / wi > 4): some.append((i, py * .105, px * .105, t, lo, wi))
    if some:
        q = np.array(some); d = np.hypot(q[:, 1:2] - q[:, 1], q[:, 2:3] - q[:, 2])
        turn = np.abs((q[:, 3:4] - q[:, 3] + math.pi / 2) % math.pi - math.pi / 2)
        same = (d < np.maximum(2.2, q[:, 4:5] * 3.2)) & (d > 0) & (np.abs(np.log(q[:, 4:5] / q[:, 4])) < .35) & ((turn < .2) | (q[:, 4:5] / q[:, 5:6] < 1.6))
        keep[q[same.sum(1) >= 2, 0].astype(int)] = True
    return keep


def analyse(rgb, mat, park, lane, other, lot):
    """rgb N x N x 3; mat: materiaal; park: parkeervlak; lane: rijbaan waar langs geparkeerd wordt; other: gebouw, groen, water; lot: parkeerterrein uit OSM"""
    a = rgb.astype(np.float32)
    L = a @ np.array([.3, .59, .11], np.float32)
    street = mat > 0
    # --- wegdek zonder auto's: de vaakst voorkomende helderheid in de buurt ---
    h = N // 2
    small = a.reshape(h, 2, h, 2, 3).mean((1, 3))
    l = small @ np.array([.3, .59, .11], np.float32)
    street = street | lot; s2 = street[::2, ::2]
    y2, lotN = lot[::2, ::2], lot
    p2, lane2, oth2 = park[::2, ::2] | y2, lane[::2, ::2], other[::2, ::2] & ~y2
    w = s2 * (1 + 1.5 * (s2 & ~park[::2, ::2]))
    bins = np.clip(l / 8, 0, 31).astype(int)
    best, bg = np.zeros((h // 4, h // 4), np.float32), np.full((h // 4, h // 4), 110, np.float32)
    H = np.stack([(w * (bins == b)).reshape(h // 4, 4, h // 4, 4).sum((1, 3)) for b in range(32)]).astype(np.float32)
    H = ndimage.uniform_filter(H, (3, 13, 13))
    k = H.argmax(0); top = H.max(0)
    bg = np.where(top > .02, k * 8 + 4, np.nan).astype(np.float32)
    bg = ndimage.gaussian_filter(geo.fill(bg), 1.5)
    ii = (np.arange(h) + .5) / 4 - .5
    B = ndimage.map_coordinates(bg, np.meshgrid(ii, ii, indexing="ij"), order=1, mode="nearest")
    # --- auto's: vlak dat afwijkt van het wegdek, met een smalle strook wegdek eromheen ---
    sat = small.max(2) - small.min(2)
    bgsat = np.median(sat[s2]) if s2.any() else 0
    dev = np.clip(np.abs(l - B) - 9, 0, 45) + np.clip(sat - bgsat - 16, 0, 45) * .9
    dev = np.clip(dev, 0, 45)
    dev[oth2] = 0
    pad = (fft.next_fast_len(h + 49), fft.next_fast_len(h + 49, real=True))
    if pad not in _K: _K[pad] = kernels(pad)
    F = fft.rfft2(dev, pad)
    ok = p2 | lane2
    ride = s2 & ~ok                    # gewone rijbaan: auto's daar rijden, die worden alleen uit de strepen gehouden
    edge = ndimage.gaussian_filter(ndimage.distance_transform_edt(s2 | p2).astype(np.float32), 2)      # afstand tot de rand van de straat (cellen)
    gy, gx = np.gradient(edge)
    D = fft.rfft2(ok.astype(np.float32), pad); D2 = fft.rfft2(ride.astype(np.float32), pad)
    every, rs, ra = [], np.full((h, h), -99, np.float32), np.zeros((h, h), np.int16)
    for i, (_, ke, bo) in enumerate(_K[pad]):
        s = fft.irfft2(F * ke, pad)[24:24 + h, 24:24 + h]
        on = fft.irfft2(D * bo, pad)[24:24 + h, 24:24 + h]
        every.append(np.where(on > .72, s, -99).astype(np.float32))
        m = (s > rs) & (fft.irfft2(D2 * bo, pad)[24:24 + h, 24:24 + h] > .6)
        rs[m], ra[m] = s[m], i
    every = np.stack(every)
    # op een parkeerterrein staan auto's netjes in rijen: haaks of evenwijdig aan hun buren
    first = every.max(0); w9 = np.zeros((9, h // 8, h // 8), np.float32)
    yy, xx = np.nonzero((first == ndimage.maximum_filter(first, 9)) & (first > 16) & p2)
    np.add.at(w9, (every[:, yy, xx].argmax(0) % 9, yy // 8, xx // 8), first[yy, xx] - 10)
    w9 = np.stack([ndimage.gaussian_filter(v, 6) for v in w9])
    w9 = w9 + .6 * (np.roll(w9, 1, 0) + np.roll(w9, -1, 0)); w9 /= w9.max(0) + 1e-4
    for i in range(18):
        fit = np.repeat(np.repeat(w9[i % 9], 8, 0), 8, 1)
        every[i] = np.where(p2 & (every[i] > 0), every[i] * (.62 + .38 * fit), every[i])
    ang = every.argmax(0); score = every.max(0)
    cand = (score == ndimage.maximum_filter(score, 5)) & (score > 9.5)
    y, x = np.nonzero(cand)
    order = np.argsort(-score[y, x])[:6000]
    cars, taken, moving = [], np.zeros((h, h), bool), np.zeros((h, h), bool)
    for q in order:
        cy, cx = int(y[q]), int(x[q]); t = math.pi * ang[cy, cx] / 18
        ca, sa = math.cos(t), math.sin(t)
        u, v = np.meshgrid(np.arange(-2.1, 2.11, .3), np.arange(-.75, .76, .25))
        px = np.clip(np.round(cx + (u * ca - v * sa) / .21).astype(int), 0, h - 1)
        py = np.clip(np.round(cy + (u * sa + v * ca) / .21).astype(int), 0, h - 1)
        if taken[py, px].mean() > .04: continue
        inside = dev[py, px]
        if (inside > 6).mean() < .55: continue
        c = small[py, px].reshape(-1, 3); lum = c @ np.array([.3, .59, .11])
        # egaal donker vlak = schaduw, egaal in de kleur van gras of struik = groen
        if lum.std() < 9 and lum.mean() < B[cy, cx]: continue
        if ((c[:, 1] > c[:, 0] + 6) & (c[:, 1] > c[:, 2] + 6)).mean() > .5: continue
        sc = float(score[cy, cx]); parked = p2[py, px].mean() > .45
        bright = np.percentile(lum, 88) - B[cy, cx]; colour = np.median(c.max(1) - c.min(1)) - bgsat
        if not parked:
            # buiten de vakken: boomschaduw lijkt op een donkere auto, dus er moet echt iets lichts of kleurigs aan zitten
            if sc < 13 or (bright < 14 and colour < 22) or lum.std() < 14: continue
        if not parked:
            g = math.hypot(gx[cy, cx], gy[cy, cx])
            if edge[cy, cx] * .21 > 2.3 or g < .3 or abs(gx[cy, cx] * ca + gy[cy, cx] * sa) / g > .3: continue
        u2, v2 = np.meshgrid(np.arange(-2.4, 2.41, .2), np.arange(-1.05, 1.06, .2))
        qx = np.clip(np.round(cx + (u2 * ca - v2 * sa) / .21).astype(int), 0, h - 1); qy = np.clip(np.round(cy + (u2 * sa + v2 * ca) / .21).astype(int), 0, h - 1)
        taken[qy, qx] = True
        # langer dan een gewone auto (bestelbus): afwijking loopt door voorbij de bumpers
        far = 0
        for sg in (-1, 1):
            e = np.array([(sg * d, z) for d in (2.45, 2.75) for z in (-.5, 0, .5)])
            ex = np.clip(np.round(cx + (e[:, 0] * ca - e[:, 1] * sa) / .21).astype(int), 0, h - 1); ey = np.clip(np.round(cy + (e[:, 0] * sa + e[:, 1] * ca) / .21).astype(int), 0, h - 1)
            far += (dev[ey, ex] > 12).mean() > .8
        body = c[np.abs(u).ravel() > .55]; o = np.argsort(body.sum(1)); col = body[o[int(len(o) * (.6 if lum.mean() > 105 else .5))]]
        cars.append((cx * .21 + .105, cy * .21 + .105, t, 5.3 if far else 4.4, col, int(parked), sc))
    # rijdende auto's op de rijbaan: niet neerzetten, wel uit de strepen houden
    y, x = np.nonzero((rs == ndimage.maximum_filter(rs, 9)) & (rs > 14))
    for cy, cx in zip(y, x):
        t = math.pi * ra[cy, cx] / 18; ca, sa = math.cos(t), math.sin(t)
        at = lambda a, b: (np.clip(np.round(cy + (a * sa + b * ca) / .21).astype(int), 0, h - 1), np.clip(np.round(cx + (a * ca - b * sa) / .21).astype(int), 0, h - 1))
        if (dev[at(*np.meshgrid(np.arange(-2, 2.1, .25), np.arange(-.7, .71, .2)))] > 9).mean() > .78:          # een zebra of pijl vult het vlak maar half
            moving[at(*np.meshgrid(np.arange(-2.8, 2.81, .2), np.arange(-1.4, 1.41, .2)))] = True
    # --- strepen: dun, licht en kleurloos op het wegdek; niet onder een auto ---
    B2 = np.repeat(np.repeat(B, 2, 0), 2, 1)
    clean = ndimage.zoom(ndimage.binary_dilation(taken | moving, iterations=1).astype(np.uint8), 2, order=0) > 0
    thin = L - ndimage.grey_opening(ndimage.uniform_filter(L, 2), size=(9, 9))
    ref = np.maximum(B2, 28)          # ten opzichte van het wegdek, zodat strepen in de schaduw ook meetellen
    S = np.clip((np.minimum(thin * 1.25, L - B2) / ref - .17) / .3, 0, 1) * ((a.max(2) - a.min(2)) < 46)
    drive = (mat == ROAD) | (mat == FIETS) | park | (lane & street) | (mat == KLINKER) | (mat == BETON) | lotN
    S[~drive | clean] = 0
    lab, n = ndimage.label(S > .3, np.ones((3, 3)))
    if n: S = np.where(ndimage.binary_dilation(markings(lab, n, mat)[lab], iterations=1), S, 0)
    # --- kleur per soort wegdek (zonder schaduw) en het lokale verschil daarin ---
    table = np.zeros((18, 3), np.uint8)
    free = ~ndimage.binary_dilation(taken, iterations=2)
    if lot.any(): mat = np.where(lotN & (mat == 0), ROAD, mat)
    for m in (ROAD, FIETS, STOEP, KLINKER, BETON):
        q = (mat[::2, ::2] == m) & free
        if q.sum() > 200:
            c = small[q]; t = c.sum(1); c = c[(t > np.percentile(t, 45)) & (t < np.percentile(t, 85))]
            if len(c): table[m] = np.median(c, 0)
    med = np.median(bg[ndimage.zoom(s2.astype(np.uint8), .25, order=0)[:h // 4, :h // 4] > 0]) if s2.any() else 110
    tone = np.clip(ndimage.gaussian_filter(bg, 3) / max(30, med), .8, 1.2)
    return cars, (S * 255).astype(np.uint8), table, lot[::4, ::4], np.round((tone[::2, ::2] - .8) / .4 * 255).astype(np.uint8)


def load(c, r, lots=()):
    x0, y0, x1, y1 = geo.cell(12, c, r)
    b = geo.fetch(WMS.format(x0, y0, x1, y1, N, N))
    if b[:2] != b"\xff\xd8": return None
    rgb = np.asarray(Image.open(io.BytesIO(b)).convert("RGB"))
    im = {k: Image.new("L", (N, N)) for k in ("mat", "park", "lane", "other", "lot", "house")}; d = {k: ImageDraw.Draw(v) for k, v in im.items()}
    k = N / 4096
    tile = geo.mvt(geo.fetch(geo.BGT.format(r=r, c=c)), LAYERS)
    for name in ("onbegroeidterreindeel", "begroeidterreindeel", "waterdeel", "ondersteunendwegdeel", "wegdeel", "pand"):
        for p, t, g in tile.get(name, []):
            if t != 3 or geo.level(p) < 0 or (geo.level(p) > 0 and name == "pand"): continue
            m = surface(name, p); f = str(p.get("functie") or "")
            for ring in g:
                q = [(x * k, y * k) for x, y in ring]
                area = sum(q[i][0] * q[i - 1][1] - q[i - 1][0] * q[i][1] for i in range(len(q)))
                hole = area > 0 and ring is not g[0]
                if len(q) < 3 or hole: continue
                d["mat"].polygon(q, fill=m)
                d["other"].polygon(q, fill=0 if m else 1)
                d["park"].polygon(q, fill=1 if "parkeervlak" in f else 0)
                # langs de stoep parkeren: klinkerstraten, inritten en verharde terreinen
                d["lane"].polygon(q, fill=1 if (m == KLINKER and ("lokale weg" in f or "inrit" in f)) or (name == "onbegroeidterreindeel" and m) else 0)
            if name == "pand":
                for ring in g: d["house"].polygon([(x * k, y * k) for x, y in ring], fill=1)
    for q in lots:
        d["lot"].polygon([((x - x0) / .105, (y1 - y) / .105) for x, y in q], fill=1)
    green = [q for name in ("begroeidterreindeel", "waterdeel") for p, t, g in tile.get(name, []) if t == 3 and geo.level(p) == 0 for q in g[:1]]
    for q in green: d["lot"].polygon([(x * k, y * k) for x, y in q], fill=0)
    im["lot"] = Image.fromarray(np.asarray(im["lot"]) & (1 - np.asarray(im["house"])))
    return rgb, *(np.asarray(im[k]) if k == "mat" else np.asarray(im[k], bool) for k in ("mat", "park", "lane", "other", "lot"))


def lots(c, r):
    """Parkeerterreinen uit OpenStreetMap in een vak van 3,4 km (zoom 8), als vlakken in RD."""
    import json, urllib.parse
    from pyproj import Transformer
    x0, y0, x1, y1 = geo.cell(8, c, r)
    inv = Transformer.from_crs("EPSG:28992", "EPSG:4326", always_xy=True); fwd = Transformer.from_crs("EPSG:4326", "EPSG:28992", always_xy=True)
    lo, la = inv.transform([x0, x1, x0, x1], [y0, y0, y1, y1])
    q = (f'[out:json][timeout:25];way[amenity=parking][parking!~"underground|multi-storey|rooftop"]({min(la):.5f},{min(lo):.5f},{max(la):.5f},{max(lo):.5f});out geom qt;')
    err = None
    for host in ("https://overpass-api.de", "https://overpass.kumi.systems", "https://overpass.private.coffee"):
        try:
            req = geo.urllib.request.Request(host + "/api/interpreter", data=urllib.parse.urlencode({"data": q}).encode(), headers=geo.UA)
            with geo.urllib.request.urlopen(req, timeout=30) as f: d = json.loads(f.read())
            out = []
            for w in d["elements"]:
                g = w.get("geometry") or []
                if len(g) > 3:
                    x, y = fwd.transform([p["lon"] for p in g], [p["lat"] for p in g]); out.append([[round(a, 1), round(b, 1)] for a, b in zip(x, y)])
            return json.dumps(out).encode()
        except Exception as e:
            err = e
    raise err


def street(c, r, lots=()):
    s = load(c, r, lots)
    if s is None: return b""
    cars, S, table, lot, tone = analyse(*s)
    out = [struct.pack("<II", 0x31525453, len(cars))]
    for x, z, t, l, col, parked, _ in cars:
        out.append(struct.pack("<HHHBBBB2x", int(x * 100), int(z * 100), int(t * 10000), int(l * 10), *(int(v) for v in col)))
    return b"".join(out) + table.tobytes() + b"\0\0" + tone.tobytes() + np.packbits(lot).tobytes() + S.tobytes()
