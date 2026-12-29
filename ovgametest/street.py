"""Straat uit de luchtfoto: geparkeerde auto's, witte strepen en de echte kleur van het wegdek, per BGT-tegel (215 m)."""
import io, math, struct, threading
from concurrent.futures import ThreadPoolExecutor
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
        out.append(fft.rfft2(k[::-1, ::-1].astype(np.float32), shape))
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


def place(every, edge, dev, small, B, bgsat, bay, lot, side, road):
    """Zet gevonden auto's neer zoals men parkeert: in een vak haaks of langs (naar de vorm van het vak), op een terrein in
    rijen, langs de stoep evenwijdig met de stoep rechts. Raster 0,21 m."""
    h = len(bay); M = .21; p2 = bay | lot
    gauss = lambda a, m: ndimage.zoom(ndimage.gaussian_filter(a.reshape(h // 4, 4, h // 4, 4).mean((1, 3)), m / M / 4), 4, order=1)
    # richting dwars op de lange kant van het vak; de kant van de rijbaan telt zwaarder
    gy, gx = np.gradient(ndimage.gaussian_filter(p2.astype(np.float32), 1.5))
    w = 1 + 2.5 * np.clip(ndimage.uniform_filter(road.astype(np.float32), 9) * 3, 0, 1)
    phi = .5 * np.arctan2(gauss(2 * gx * gy * w, 3.2), gauss((gx * gx - gy * gy) * w, 3.2))
    depth = 2 * M * ndimage.maximum_filter(ndimage.distance_transform_edt(p2).astype(np.float32), 17)
    wide = lot | (bay & (depth > 7.5))
    # stemmen: welke richting hebben de duidelijke auto's in de buurt
    first = every.max(0); best = every.argmax(0)
    yy, xx = np.nonzero((first == ndimage.maximum_filter(first, 9)) & (first > 14) & p2)
    vote = lambda v, m: gauss(np.bincount(yy * h + xx, v, h * h).reshape(h, h).astype(np.float32), m)
    t, sc = best[yy, xx] * math.pi / 18, first[yy, xx] - 8
    tot = vote(sc, 6) + 1e-6; c2, s2 = vote(sc * np.cos(2 * t), 6), vote(sc * np.sin(2 * t), 6)
    row = np.arctan2(vote(sc * np.sin(4 * t), 8) + 1e-4 * np.sin(4 * phi), vote(sc * np.cos(4 * t), 8) + 1e-4 * np.cos(4 * phi)) / 4
    at = lambda a: np.take_along_axis(every, (np.round(a / math.pi * 18).astype(int) % 18)[None], 0)[0]
    r0, r1 = at(row), at(row + math.pi / 2)
    peak = lambda a: gauss(np.where((a == ndimage.maximum_filter(a, 9)) & (a > 11), a - 8, 0), 3.5)
    want = np.where(peak(r1) > peak(r0), row + math.pi / 2, row)
    skew = .5 * np.arctan2(s2, c2); off = np.abs((skew - phi + math.pi / 2) % math.pi - math.pi / 2)
    slant = (np.hypot(c2, s2) / tot > .8) & (off > .4) & (off < 1.05)                      # schuine vakken
    want = np.where(wide, want, np.where(depth < 3.5, phi + math.pi / 2, np.where(slant, skew, phi)))
    ky, kx = np.gradient(edge); want = np.where(side, np.arctan2(ky, kx) + math.pi / 2, want)
    score = at(want); g = np.hypot(kx, ky)
    score[side & (g < .3)] = -99
    y, x = np.nonzero((score == ndimage.maximum_filter(score, 5)) & (score > np.where(side, 13, 9.5)))
    o = np.argsort(-score[y, x])[:3000]
    ix = lambda v: np.clip(np.round(v / M).astype(int), 0, h - 1)

    def grid(hu, hv, du, dv):
        u, v = np.meshgrid(np.linspace(-hu, hu, int(2 * hu / du) + 1), np.linspace(-hv, hv, int(2 * hv / dv) + 1)); return u.ravel(), v.ravel()
    U, V = grid(2.1, .75, .3, .25); foot = {l: grid(l / 2 + .12, 1.05, .2, .2) for l in (4.4, 5.3)}
    mid = np.abs(U) > .55; E = {sg: (np.array([sg * d for d in (2.45, 2.75) for _ in range(3)]), np.array([-.5, 0, .5] * 2)) for sg in (-1, 1)}
    ring = (np.concatenate([np.linspace(-2, 2, 14)] * 2), np.repeat([-1.35, 1.35], 14))
    taken, cars = np.zeros((h, h), bool), []
    for q in o:
        cy, cx = int(y[q]), int(x[q]); t = float(want[cy, cx]); ca, sa = math.cos(t), math.sin(t); X, Y = cx * M, cy * M
        if taken[cy, cx]: continue
        spot = lambda u, v: (ix(Y + u * sa + v * ca), ix(X + u * ca - v * sa))
        k = spot(U, V); inside = dev[k]
        if (inside > 6).mean() < .55: continue
        c = small[k]; lum = c @ np.array([.3, .59, .11], np.float32)
        # egaal donker vlak = schaduw, egaal in de kleur van gras of struik = groen
        if lum.std() < 9 and lum.mean() < B[cy, cx]: continue
        if ((c[:, 1] > c[:, 0] + 6) & (c[:, 1] > c[:, 2] + 6)).mean() > .5: continue
        kerb = side[cy, cx]
        if kerb:
            # niet in een bocht of op de hoek van een kruising
            a = [(ix(Y + m * sa), ix(X + m * ca)) for m in (-3.4, 3.4)]
            if min((kx[p] * kx[cy, cx] + ky[p] * ky[cy, cx]) / (g[p] * g[cy, cx] + 1e-6) for p in a) < .9: continue
            # een strook zon of schaduw langs de stoep loopt door; een auto heeft een begin, een eind en ramen
            tone = lambda u, v: small[spot(u, v)].mean(0)
            me = c.mean(0); w5 = np.linspace(-.6, .6, 5)
            gap = [np.abs(tone(np.repeat([m, m + sg * .25], 5), np.tile(w5, 2)) - me).max() for sg, m in ((1, 2.55), (-1, -2.55))]
            prof = lum.reshape(-1, len(np.unique(U))).mean(0)
            if max(gap) < 16 or min(gap) < 7 or prof.std() < 9: continue
            # buiten de vakken: boomschaduw lijkt op een donkere auto, dus er moet echt iets lichts of kleurigs aan zitten
            if lum.std() < 9: continue
            if np.percentile(lum, 88) - B[cy, cx] < 14 and np.median(c.max(1) - c.min(1)) - bgsat < 22:
                if score[cy, cx] < 19 or (inside > 10).mean() < .8 or (dev[spot(*ring)] < 12).mean() < .5: continue
        l = 5.3 if any((dev[spot(*e)] > 12).mean() > .8 for e in E.values()) else 4.4
        body = c[mid]; r = np.argsort(body.sum(1)); col = body[r[int(len(r) * (.6 if lum.mean() > 105 else .5))]]
        h1 = (cx * 7919 + cy * 104729) % 1000 / 1000; h2 = (cx * 31337 + cy * 6007) % 1000 / 1000
        # netjes zetten: midden in het vak, of met de wielen vlak langs de stoep
        f = float(phi[cy, cx]); nx, ny = math.cos(f), math.sin(f); away = None
        if kerb:
            nx, ny = kx[cy, cx] / g[cy, cx], ky[cy, cx] / g[cy, cx]; m = 1.12 - edge[cy, cx] * M; X += nx * m; Y += ny * m; away = -1; sx, sy = ca, sa
        elif not wide[cy, cx]:
            z = np.arange(0, 7.6, M); run = [z[np.argmin(np.append(p2[ix(Y + s * ny * z), ix(X + s * nx * z)], False)[:len(z)]) or 0] for s in (1, -1)]
            if 1.5 < sum(run) < 8: X += nx * (run[0] - run[1]) / 2; Y += ny * (run[0] - run[1]) / 2
            z = np.arange(sum(run) / 2 + .4, sum(run) / 2 + 3, .4); a = [road[ix(Y + s * ny * z), ix(X + s * nx * z)].mean() for s in (1, -1)]
            if a[0] != a[1]: away = -1 if a[0] > a[1] else 1            # stoepkant
            sx, sy = -ny, nx
        else: sx, sy = -sa, ca
        for d in (0, .25, -.25, .5, -.5, .8, -.8, 1.1, -1.1):           # past het niet, dan een stukje opschuiven in de rij
            k = (ix(Y + sy * d + foot[l][0] * sa + foot[l][1] * ca), ix(X + sx * d + foot[l][0] * ca - foot[l][1] * sa))
            if taken[k].mean() < .02 and (kerb or p2[k].mean() > (.5 if depth[cy, cx] < 3.5 else .74)): break
        else: continue
        taken[k] = True; X += sx * d; Y += sy * d
        # neus: in een vak meestal naar binnen, langs de weg met de stoep rechts
        if away is not None:
            if abs(ca * nx + sa * ny) > .5: flip = (ca * nx + sa * ny) * away < 0; flip ^= h1 > .78
            else: flip = (-sa * nx + ca * ny) * away < 0; flip ^= h1 > .92
        else: flip = h1 > .5
        cars.append([X + M / 2, Y + M / 2, t + math.pi * flip + (h2 - .5) * .035, l, col, bool(wide[cy, cx]), float(score[cy, cx])])
    # op een terrein: buren in dezelfde rij op een lijn
    for _ in range(3):
        W = [c for c in cars if c[5]]; move = []
        for a in W:
            ca, sa = math.cos(a[2]), math.sin(a[2]); n = []
            for b in W:
                dx, dy = b[0] - a[0], b[1] - a[1]
                if a is b or abs(dx) + abs(dy) > 5: continue
                u, v = dx * ca + dy * sa, -dx * sa + dy * ca
                if 1.7 < abs(v) < 3.6 and abs(u) < 1.4 and abs(math.sin(a[2] - b[2])) < .15: n.append(u)
            move.append((ca, sa, sum(n) / (len(n) + 1)) if n else (0, 0, 0))
        for a, (ca, sa, u) in zip(W, move): a[0] += ca * u; a[1] += sa * u
    lim = h * M - .02
    for c in cars: c[0], c[1], c[2] = min(lim, max(0, c[0])), min(lim, max(0, c[1])), c[2] % (2 * math.pi)
    return cars, taken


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
    F = fft.rfft2(dev.astype(np.float32), pad)
    # afstand tot de stoeprand (cellen, op de stoep negatief): rijbaan en vakken tellen als binnen
    way = p2 | lane2 | np.isin(mat[::2, ::2], (ROAD, KLINKER))
    din, dout = ndimage.distance_transform_edt(way).astype(np.float32), ndimage.distance_transform_edt(~way).astype(np.float32)
    edge = ndimage.gaussian_filter(din - dout, 2)
    broad = ndimage.maximum_filter(din, 25) * 2 * .21 > 4.2          # in een smal pad staat niemand langs de kant
    near = ndimage.binary_dilation(lane2, iterations=5) & s2         # half op de stoep mag ook
    kant = near & ~p2 & broad & (edge > -4) & (edge < 11.4)
    ok = p2 | kant
    every = np.stack([fft.irfft2(F * ke, pad)[24:24 + h, 24:24 + h] for ke in _K[pad]])
    every[:, ~ok] = -99
    cars, taken = place(every, edge, dev, small, B, bgsat, park[::2, ::2], y2 & ~park[::2, ::2], kant, way & ~p2)
    # --- strepen: dun, licht en kleurloos op het wegdek; niet onder een auto ---
    B2 = np.repeat(np.repeat(B, 2, 0), 2, 1)
    clean = ndimage.zoom(ndimage.binary_dilation(taken, iterations=1).astype(np.uint8), 2, order=0) > 0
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


_few = threading.Semaphore(4)       # hoogtes gaan voor: niet alle verbindingen met PDOK bezet houden


def source(c, r):
    """Foto en kaartvlakken ophalen (alleen wachten, dus buiten de rekenprocessen)."""
    with _few, ThreadPoolExecutor(2) as e:
        a, b = e.submit(geo.fetch, WMS.format(*geo.cell(12, c, r), N, N)), e.submit(geo.fetch, geo.BGT.format(r=r, c=c)); return a.result(), b.result()


def load(c, r, lots, b, tiles):
    x0, y0, x1, y1 = geo.cell(12, c, r)
    if b[:2] != b"\xff\xd8": return None
    rgb = np.asarray(Image.open(io.BytesIO(b)).convert("RGB"))
    im = {k: Image.new("L", (N, N)) for k in ("mat", "park", "lane", "other", "lot", "house")}; d = {k: ImageDraw.Draw(v) for k, v in im.items()}
    k = N / 4096
    tile = geo.mvt(tiles, LAYERS)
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
                d["lane"].polygon(q, fill=1 if (m in (KLINKER, ROAD) and ("lokale weg" in f or "inrit" in f)) or (name == "onbegroeidterreindeel" and m) else 0)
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


def street(c, r, lots, photo, tiles):
    s = load(c, r, lots, photo, tiles)
    if s is None: return b""
    cars, S, table, lot, tone = analyse(*s)
    out = [struct.pack("<II", 0x31525453, len(cars))]
    for x, z, t, l, col, parked, _ in cars:
        out.append(struct.pack("<HHHBBBB2x", int(x * 100), int(z * 100), int(t * 10000), int(l * 10), *(int(v) for v in col)))
    return b"".join(out) + table.tobytes() + b"\0\0" + tone.tobytes() + np.packbits(lot).tobytes() + S.tobytes()
