"""Wereld-cellen uit open data: hoogte (AHN), brugdekken en bomen (AHN + BGT). Alles in RD, op het tegelraster van PDOK."""
import gzip, io, math, os, struct, threading, urllib.request
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

Image.MAX_IMAGE_PIXELS = None
UA = {"User-Agent": "ovgametest/0.1"}
OX, OY = -285401.92, 903401.92
S0 = 3440.64 * 256                 # breedte van de ene tegel op zoom 0
WCS = "https://service.pdok.nl/rws/ahn/wcs/v1_0"
BGT = "https://api.pdok.nl/kadaster/bgt/ogc/v1/tiles/NetherlandsRDNewQuad/12/{r}/{c}?f=mvt"
_net = threading.Semaphore(10)     # netjes blijven tegenover PDOK


def fetch(url, timeout=40):
    last = None
    for _ in range(3):
        try:
            with _net, urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=timeout) as r:
                b = r.read()
                return gzip.decompress(b) if b[:2] == b"\x1f\x8b" else b
        except urllib.error.HTTPError as e:
            if e.code in (404, 400, 204):
                return b""
            last = e
        except Exception as e:
            last = e
    raise last


def size(z):
    return S0 / 2 ** z


def cell(z, c, r):
    """(x0, y0, x1, y1) in RD"""
    s = size(z)
    return OX + c * s, OY - (r + 1) * s, OX + (c + 1) * s, OY - r * s


def coverage(cov, x0, y0, x1, y1, w=None, h=None):
    """Hoogteraster, rij 0 = noord; NaN waar niets is."""
    u = (f"{WCS}?SERVICE=WCS&VERSION=2.0.1&REQUEST=GetCoverage&FORMAT=image/tiff&COVERAGEID={cov}"
         f"&SUBSET=x({x0:.3f},{x1:.3f})&SUBSET=y({y0:.3f},{y1:.3f})")
    if w:
        u += f"&SCALESIZE=x({w}),y({h})"
    b = fetch(u)
    if b[:2] not in (b"II", b"MM"):     # buiten het dekkingsgebied: een XML-melding
        return None
    a = np.array(Image.open(io.BytesIO(b)), dtype=np.float32)
    a[(a > 1000) | (a < -100)] = np.nan
    return a


def fill(a):
    """Gaten vullen: steeds grover gemiddelde (push-pull)."""
    bad = ~np.isfinite(a)
    if not bad.any():
        return a
    if bad.all():
        return np.zeros_like(a)
    h, w = a.shape
    if min(h, w) <= 2:
        return np.where(bad, np.nanmean(a), a)
    H, W = h + (h & 1), w + (w & 1)
    p = np.pad(a, ((0, H - h), (0, W - w)), mode="edge")
    ok = np.isfinite(p)
    v = np.where(ok, p, 0).reshape(H // 2, 2, W // 2, 2).sum((1, 3))
    n = ok.reshape(H // 2, 2, W // 2, 2).sum((1, 3))
    with np.errstate(invalid="ignore", divide="ignore"):
        low = np.where(n > 0, v / n, np.nan).astype(np.float32)
    low = fill(low)
    yy, xx = np.mgrid[0:h, 0:w]
    up = ndimage.map_coordinates(low, [(yy - .5) / 2, (xx - .5) / 2], order=1, mode="nearest")
    return np.where(bad, up, a).astype(np.float32)


def to_cm(a):
    return np.clip(np.round(a * 100), -32000, 32000).astype("<i2")


N = 129
MARGIN = 16


def height(z, c, r):
    """129 x 129 hoogtes (cm NAP) op de hoekpunten van de cel; buurcellen delen hun randpunten."""
    x0, y0, x1, y1 = cell(z, c, r)
    s = (x1 - x0) / (N - 1)
    m = MARGIN * s + s / 2
    n = N + 2 * MARGIN
    a = coverage("dtm_05m", x0 - m, y0 - m, x1 + m, y1 + m, n, n)
    if a is None:
        return to_cm(np.zeros((N, N))).tobytes()
    a = fill(a[:n, :n])
    return to_cm(a[MARGIN:MARGIN + N, MARGIN:MARGIN + N]).tobytes()


# ---- vectortegels (eigen, kleine lezer) ----
def _varint(b, o):
    r = s = 0
    while True:
        c = b[o]; o += 1
        r |= (c & 127) << s
        if c < 128:
            return r, o
        s += 7


def _fields(b):
    o, n = 0, len(b)
    while o < n:
        k, o = _varint(b, o)
        t = k & 7
        if t == 2:
            l, o = _varint(b, o)
            yield k >> 3, b[o:o + l]
            o += l
        elif t == 0:
            v, o = _varint(b, o)
            yield k >> 3, v
        elif t == 5:
            yield k >> 3, b[o:o + 4]; o += 4
        else:
            yield k >> 3, b[o:o + 8]; o += 8


def _packed(b):
    o, r = 0, []
    while o < len(b):
        v, o = _varint(b, o)
        r.append(v)
    return r


def _value(b):
    for f, v in _fields(b):
        if f == 1:
            return v.decode("utf8", "replace")
        if f == 2:
            return struct.unpack("<f", v)[0]
        if f == 3:
            return struct.unpack("<d", v)[0]
        if f == 6:
            return (v >> 1) ^ -(v & 1)
        return v
    return None


def _geom(cmds):
    parts, cur, x, y, i = [], [], 0, 0, 0
    while i < len(cmds):
        c = cmds[i]; i += 1
        op, n = c & 7, c >> 3
        if op == 7:
            continue
        for _ in range(n):
            dx, dy = cmds[i], cmds[i + 1]; i += 2
            x += (dx >> 1) ^ -(dx & 1)
            y += (dy >> 1) ^ -(dy & 1)
            if op == 1:
                if cur:
                    parts.append(cur)
                cur = [(x, y)]
            else:
                cur.append((x, y))
    if cur:
        parts.append(cur)
    return parts


def mvt(b, want):
    out = {}
    for f, lay in _fields(b):
        if f != 3:
            continue
        name, keys, vals, feats = None, [], [], []
        for g, v in _fields(lay):
            if g == 1: name = v.decode()
            elif g == 2: feats.append(v)
            elif g == 3: keys.append(v.decode())
            elif g == 4: vals.append(v)
        if name not in want:
            continue
        L = out.setdefault(name, [])
        for ft in feats:
            tags, ty, ge = [], 0, []
            for g, v in _fields(ft):
                if g == 2: tags = _packed(v)
                elif g == 3: ty = v
                elif g == 4: ge = _packed(v)
            p = {keys[tags[i]]: _value(vals[tags[i + 1]]) for i in range(0, len(tags) - 1, 2)}
            L.append((p, ty, _geom(ge)))
    return out


def level(p):
    try:
        v = int(p.get("relatieve_hoogteligging") or 0)
        return v - 2 ** 64 if v >= 2 ** 63 else v        # negatief staat als u64 in de tegel
    except ValueError:
        return 0


LAYERS = {"pand", "overigbouwwerk", "wegdeel", "ondersteunendwegdeel", "spoor", "overbruggingsdeel", "waterdeel", "begroeidterreindeel", "vegetatieobject"}
DN = 257                      # dekraster: 1,68 m


def objects(c, r):
    """Voor een cel van zoom 11 (430 m): (dekraster als int16 cm, bomen als u16 x4)."""
    x0, y0, x1, y1 = cell(11, c, r)
    m, px = 10.0, 0.5
    n = int(round((x1 - x0 + 2 * m) / px))
    X0, Y1 = x0 - m, y1 + m
    dsm = coverage("dsm_05m", X0, Y1 - n * px, X0 + n * px, Y1)
    dtm = coverage("dtm_05m", X0, Y1 - n * px, X0 + n * px, Y1)
    empty = (np.full((DN, DN), -32768, "<i2").tobytes(), b"")
    if dsm is None or dtm is None or not np.isfinite(dtm).any():
        return empty
    n = min(dsm.shape + dtm.shape)
    dsm, dtm = dsm[:n, :n], fill(dtm[:n, :n])
    dsm = np.where(np.isfinite(dsm), dsm, dtm)
    build, deck, water, wood, conif = (Image.new("L", (n, n)) for _ in range(5))
    db, dd, dw, dv, dc = (ImageDraw.Draw(i) for i in (build, deck, water, wood, conif))
    s12 = size(12)
    for r2 in (2 * r, 2 * r + 1):
        for c2 in (2 * c, 2 * c + 1):
            tx, ty = OX + c2 * s12, OY - r2 * s12
            k = s12 / 4096
            for name, fs in mvt(fetch(BGT.format(r=r2, c=c2)), LAYERS).items():
                for p, t, g in fs:
                    lv = level(p)
                    if t != 3:
                        continue
                    d = None
                    if name in ("pand", "overigbouwwerk"): d = db
                    elif name == "overbruggingsdeel" or (lv >= 1 and name in ("wegdeel", "ondersteunendwegdeel", "spoor")): d = dd
                    elif name == "waterdeel": d = dw
                    elif name == "begroeidterreindeel":
                        v = str(p.get("fysiek_voorkomen") or p.get("class") or "")
                        if "bos" in v: d = dc if "naald" in v else dv
                    if d is None:
                        continue
                    for ring in g:
                        q = [((tx + a * k - X0) / px, (Y1 - (ty - b * k)) / px) for a, b in ring]
                        if len(q) > 2:
                            # gaten in vlakken: tegengestelde draairichting = niets doen (klein verschil)
                            area = sum(q[i][0] * q[i - 1][1] - q[i - 1][0] * q[i][1] for i in range(len(q)))
                            if area < 0 or ring is g[0]:
                                d.polygon(q, fill=1)
    build, deck, water, wood, conif = (np.asarray(i, bool) for i in (build, deck, water, wood, conif))
    # --- brugdek: laag percentiel van het oppervlak binnen het dek (auto's, borden en bomen vallen weg) ---
    D = np.full((DN, DN), -32768, "<i2")
    deck &= ~build                 # overkapte stationshallen: het dak is geen dek
    deck &= (dsm - dtm) < 30
    if deck.any():
        v = np.where(deck, dsm, np.nan).astype(np.float32)
        H = n // 6
        b = v[:H * 6, :H * 6].reshape(H, 6, H, 6).transpose(0, 2, 1, 3).reshape(H, H, 36)
        with np.errstate(all="ignore"):
            import warnings
            with warnings.catch_warnings():
                warnings.simplefilter("ignore")
                q = np.nanpercentile(b, 30, axis=2)
        near = ndimage.binary_dilation(np.isfinite(q), iterations=2)
        q = fill(q.astype(np.float32))
        q = ndimage.median_filter(q, 5)
        q = ndimage.gaussian_filter(q, 1.2)
        ii = (np.arange(DN) * (x1 - x0) / (DN - 1) + m) / (6 * px) - .5
        yy, xx = np.meshgrid(ii, ii, indexing="ij")
        val = ndimage.map_coordinates(q, [yy, xx], order=1, mode="nearest")
        ok = ndimage.map_coordinates(near.astype(np.float32), [yy, xx], order=0, mode="nearest") > 0
        D = np.where(ok, to_cm(val), D).astype("<i2")
    # --- bomen: toppen in het hoogteverschil ---
    ch = dsm - dtm
    ch[ndimage.binary_dilation(build, iterations=3) | ndimage.binary_dilation(deck, iterations=2)] = 0
    ch[water & (ch < 4)] = 0
    ch = np.clip(ndimage.gaussian_filter(ch, 1.0), 0, 45)
    far = ndimage.distance_transform_edt(~build) * px     # afstand tot het dichtstbijzijnde gebouw
    ch[(ch > 34) | (far < np.clip(ch * .2, 1.2, 5))] = 0   # dakranden, reclamemasten en gevels die net buiten het BGT-vlak vallen
    out = []
    taken = np.zeros_like(ch, bool)
    # kroonbreedte groeit met de hoogte: grote bomen eerst, met een groter zoekvenster
    for lo, hi, win in ((16, 99, 13), (9, 16, 9), (3.0, 9, 7)):
        mx = ndimage.maximum_filter(ch, size=win)
        yy, xx = np.nonzero((ch == mx) & (ch >= lo) & (ch < hi) & ~taken)
        for y, x in zip(yy, xx):
            if taken[y, x]:
                continue
            h = ch[y, x]
            # masten, hijskranen en hekken: smalle pieken zonder kroon
            w = ch[max(0, y - 2):y + 3, max(0, x - 2):x + 3]
            if (w > h * .55).mean() < .75:
                continue
            rad = min(6.5, max(1.0, h * .27 + .5)) if not wood[y, x] else min(5, max(1.3, h * .2 + .8))
            k = int(rad / px * .55)
            taken[max(0, y - k):y + k + 1, max(0, x - k):x + k + 1] = True
            gx, gy = X0 + (x + .5) * px - x0, y1 - (Y1 - (y + .5) * px)
            if 0 <= gx < x1 - x0 and 0 <= gy < y1 - y0:
                out.append((round(gx * 100), round(gy * 100), round(h * 100), round(rad * 100) | (0x8000 if conif[y, x] else 0) | (0x4000 if wood[y, x] else 0)))
    return D.tobytes(), np.array(out, "<u2").tobytes()
