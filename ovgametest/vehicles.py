"""Leest de bestanden van OV Game (alleen lezen): dienstregeling, routes, spoor en voertuigmodellen."""
import glob, gzip, json, math, os, re, struct
import numpy as np

GAME = os.environ.get("OVGAME", "/ovgame")
HOURLY = {}   # serie-index -> 1 (vanaf :30) of 2 (vanaf :00), uit de serietabel van het spel


class R:
    def __init__(s, b): s.b, s.o = b, 0
    def g(s, f):
        r = struct.unpack_from("<" + f, s.b, s.o); s.o += struct.calcsize("<" + f)
        return r[0] if len(r) == 1 else r
    def st(s, n=None):
        n = s.g("I") if n is None else n
        r = s.b[s.o:s.o + n].decode("utf8", "replace"); s.o += n
        return r
    def arr(s, t, n):
        a = np.frombuffer(s.b, t, n, s.o); s.o += a.nbytes
        return a


def simplify(p, tol):
    """Douglas-Peucker in 3D; geeft de indexen die blijven."""
    keep = np.zeros(len(p), bool); keep[[0, -1]] = True
    todo = [(0, len(p) - 1)]
    # eerst in stukken van 400 punten: diepe recursie over lange paden is onnodig werk
    cuts = list(range(0, len(p), 400)) + [len(p) - 1]
    keep[cuts] = True
    todo = [(a, b) for a, b in zip(cuts, cuts[1:]) if b > a + 1]
    while todo:
        a, b = todo.pop()
        q = p[a + 1:b]; d = p[b] - p[a]; L = float(d @ d)
        t = np.clip(((q - p[a]) @ d) / L, 0, 1) if L > 1e-9 else np.zeros(len(q))
        e = np.linalg.norm(q - p[a] - t[:, None] * d, axis=1)
        i = int(e.argmax())
        if e[i] > tol:
            i += a + 1; keep[i] = True
            if i > a + 1: todo.append((a, i))
            if b > i + 1: todo.append((i, b))
    return np.nonzero(keep)[0]


STOCK = {"VIRMm": "virm", "ICNG": "icng", "SNG": "sng", "SLT": "slt", "ICMm": "icm", "DDZ": "ddz"}


def stock_of(num, name):
    if name.startswith("FLIRT"):
        return "flirt_arriva" if num in ("18900", "32400") else "flirt_keolis" if num in ("7900", "17900") else "flirt"
    if name.startswith("GTW"):
        return "gtw_vechtdal" if num in ("3800", "8000") else "gtw"
    return STOCK.get(name, "virm")


class Paths:
    def __init__(s): s.blobs, s.n = [], 0
    def add(s, p, tol):
        p = np.asarray(p, np.float64)
        d = np.concatenate([[0], np.cumsum(np.hypot(np.diff(p[:, 0]), np.diff(p[:, 2])))])
        k = simplify(p, tol)
        a = np.column_stack([p[k], d[k]]).astype("<f4")
        s.blobs.append(a.tobytes()); r = [s.n, len(a)]; s.n += len(a)
        return r, d


def trains(P):
    hourly = {}
    try:
        for l in open(f"{GAME}/src/game/traffic.cpp", encoding="latin1"):
            m = re.search(r"-?\d+, -?\d+, ([12])\},?\s*//\s*(\d+)", l)
            if m: hourly[int(m[2])] = int(m[1])
    except OSError:
        pass
    r = R(open(f"{GAME}/data/world/timetable.bin", "rb").read())
    if r.g("I") != 0x3154544F: raise ValueError("timetable.bin: onbekend formaat")
    if r.g("I") not in (10, 11): raise ValueError("timetable.bin: andere versie")
    r.g("Q"); r.st()
    out = []
    for _ in range(r.g("I")):
        di = r.g("i"); r.g("i"); r.g("i"); r.g("I")
        n = r.g("I"); pts = r.arr("<f4", 3 * n).reshape(-1, 3)
        n = r.g("I"); r.o += 8 * n
        stops = []
        for _ in range(r.g("I")):
            nm = r.st(); tr = r.g("i"); d = r.g("f"); a = r.g("d"); e = r.g("d"); halt = r.g("I"); r.g("f")
            stops.append([nm, tr, round(d, 1), round(a, 1), round(e, 1), halt])
        n = r.g("I"); r.o += 12 * n
        entry = r.g("d"); r.g("2f"); r.g("6f"); info = r.st()
        m = re.match(r"(.+) (\d+) naar (.+) \((\w+)", info)
        ref, dist = P.add(pts, .04)
        out.append(dict(kind=m[1], num=m[2], dest=m[3], model=stock_of(m[2], m[4]), path=ref, len=round(float(dist[-1]), 1),
                        entry=round(entry, 1), hourly=hourly.get(di, 0), stops=stops))
    return out


def secs(s):
    p = s.rstrip("~").split(":")
    return int(p[0]) * 3600 + int(p[1]) * 60 + (int(p[2]) if len(p) > 2 else 0)


def project(p, d, x, z):
    """Alle plekken op de route binnen bereik van een halte: [(afstand, d)], een per nadering."""
    a, b = p[:-1, [0, 2]], p[1:, [0, 2]]
    v = b - a; L = (v * v).sum(1); L[L == 0] = 1
    t = np.clip(((np.array([x, z]) - a) * v).sum(1) / L, 0, 1)
    q = a + t[:, None] * v
    e = np.hypot(q[:, 0] - x, q[:, 1] - z)
    s = d[:-1] + t * np.sqrt(L)
    lim = min(90, e.min() + 25)
    idx = np.nonzero(e <= lim)[0]
    out, last = [], None
    for i in idx:
        if last is not None and s[i] - out[-1][1] < 80:
            if e[i] < out[-1][0]: out[-1] = (float(e[i]), float(s[i]))
        else:
            out.append((float(e[i]), float(s[i])))
        last = i
    return out


def match(p, d, stops):
    """Haltes in volgorde op de route leggen (kortste totale afwijking); None als het niet past."""
    best = [(0.0, -100.0, ())]
    miss = 0
    for x, z in stops:
        c = project(p, d, x, z)
        if not c:
            miss += 1
            if miss > max(1, len(stops) * .25): return None
            best = [(k, s, h + (None,)) for k, s, h in best]
            continue
        nxt = {}
        for e, s in c:
            for k, s0, h in best:
                if s > s0 + 5:
                    v = k + e
                    if s not in nxt or v < nxt[s][0]: nxt[s] = (v, s, h + (s,))
        if not nxt: return None
        best = sorted(nxt.values())[:6]
    k, _, h = min(best)
    return k + miss * 60, h


def cum(p):
    q = np.array(p)
    return q, np.concatenate([[0], np.cumsum(np.hypot(np.diff(q[:, 0]), np.diff(q[:, 2])))])


def add_named(info, v, day, f, routes, names, refs, P, lines, pats, trips, cache):
    """Rit met haltenamen in plaats van nummers: zoek de namen bij de haltes van de route."""
    m = re.match(r"\d+ (?:- ([^|]*)\|)?(.*)", v)
    seq = [s.rsplit("=", 1) for s in m[2].split(";") if "=" in s]
    key = ("naam",) + tuple(a for a, _ in seq)
    if key not in cache:
        best = None
        norm = lambda t: re.sub(r"[^a-z0-9]", "", t.lower().split(",")[-1])
        for i, p in enumerate(routes.get(info["route"], [])):
            q, d = cum(p); S = [(norm(n), x, z) for n, x, z in names[id(p)]]
            pos, at, got = [], 0, 0
            for a, _ in seq:
                a = norm(a)
                k = next((k for k in range(at, len(S)) if a and (a in S[k][0] or S[k][0] in a) and S[k][0]), None)
                pos.append(None if k is None else S[k][1:])
                if k is not None: at = k + 1; got += 1
            if got < 2: continue
            r = match(q, d, [t for t in pos if t])
            if r and (best is None or got > best[0]):
                it = iter(r[1]); best = (got, [next(it) if t else None for t in pos], i)
        cache[key] = None
        if best:
            rk = (info["route"], best[2])
            if rk not in refs: refs[rk] = P.add(routes[rk[0]][rk[1]], .08)[0]
            if not lines or lines[-1]["f"] != f:
                lines.append(dict(f=f, num=info["lijn"], op=info.get("vervoerder", "Hermes"), bus=info["bus"].split(",")))
            ix = [i for i, s in enumerate(best[1]) if s is not None]
            cache[key] = (len(pats), ix)
            pats.append(dict(line=len(lines) - 1, path=refs[rk], stops=[[seq[i][0], round(best[1][i], 1)] for i in ix]))
    if cache[key]:
        c = cache[key]; t = [secs(seq[i][1]) for i in c[1]]
        trips.append([c[0], day, m[1] or seq[-1][0], t[0]] + [b - a for a, b in zip(t, t[1:])])


def buses(P):
    routes, names = {}, {}
    files = sorted(glob.glob(f"{GAME}/data/bus/routes_*.txt"))
    here = os.path.dirname(os.path.abspath(__file__))
    for f in files + [os.path.join(here, "routes_brabant.txt")]:
        if not os.path.exists(f): continue
        cur = None
        for l in open(f, encoding="latin1"):
            w = l.split()
            if not w or w[0][0] == "#": continue
            if w[0] == "route":
                cur = []; routes.setdefault(w[1], []).append(cur); names[id(cur)] = []
            elif w[0] == "s":
                names[id(cur)].append((" ".join(w[6:]), float(w[1]), float(w[2])))
            elif w[0] == "p":
                cur.append((float(w[1]), float(w[2]), float(w[3])))
    refs = {}
    lines, pats, trips = [], [], []
    default = {"18": ("br18", ["citea12"]), "24": ("br24", ["citea12"]), "156": ("br156", ["citea12"]), "8": ("br8", ["citea12"]), "9": ("br9", ["citea12"]),
               "401": ("br401", ["citea18"]), "402": ("br402", ["citea18"])}
    for f in sorted(glob.glob(f"{GAME}/data/bus/lijn*.txt")):
        info, halte, day, cache = {}, {}, None, {}
        for l in open(f, encoding="utf8", errors="replace"):
            l = l.strip()
            k, _, v = l.partition(" ")
            if k == "halte":
                i, x, z, nm = v.split(" ", 3); halte[i] = (float(x), float(z), nm)
            elif k == "dag":
                day = {"ma-vr": 0, "za": 1, "zo": 2}.get(v)
            elif k == "rit" and day is not None:
                if "route" not in info:
                    df = default.get(info.get("lijn"))
                    if not df: continue
                    info["route"], info["bus"] = df[0], ",".join(df[1])
                m = re.match(r"\d+ (?:- )?(.*?)\|?(g\w+=.*)", v)
                if not m:
                    add_named(info, v, day, f, routes, names, refs, P, lines, pats, trips, cache)
                    continue
                seq = [s.split("=") for s in m[2].split(";") if "=" in s]
                seq = [(a[1:], secs(b)) for a, b in seq if a[1:] in halte]
                if len(seq) < 2: continue
                key = tuple(a for a, _ in seq)
                if key not in cache:
                    res = None
                    for i, p in enumerate(routes.get(info["route"], [])):
                        q = np.array(p); d = np.concatenate([[0], np.cumsum(np.hypot(np.diff(q[:, 0]), np.diff(q[:, 2])))])
                        r = match(q, d, [halte[a][:2] for a in key])
                        if r and (res is None or r[0] < res[0]): res = (r[0], r[1], i)
                    if res:
                        rk = (info["route"], res[2])
                        if rk not in refs: refs[rk] = P.add(routes[rk[0]][rk[1]], .08)[0]
                        if not lines or lines[-1]["f"] != f:
                            lines.append(dict(f=f, num=info["lijn"], op=info.get("vervoerder", "Hermes"), bus=info["bus"].split(",")))
                        ix = [i for i, s in enumerate(res[1]) if s is not None]
                        cache[key] = (len(pats), ix)
                        pats.append(dict(line=len(lines) - 1, path=refs[rk], stops=[[halte[key[i]][2], round(res[1][i], 1)] for i in ix]))
                    else:
                        cache[key] = None
                c = cache[key]
                if c is None: continue
                t = [seq[i][1] for i in c[1]]
                trips.append([c[0], day, m[1].strip() or halte[key[-1]][2], t[0]] + [b - a for a, b in zip(t, t[1:])])
            elif k in ("lijn", "route", "bus", "vervoerder"):
                info[k] = v
        bad = sum(v is None for v in cache.values())
        print(f"{os.path.basename(f)}: {len(cache)} halterijen, {bad} zonder passende route", flush=True)
    for l in lines: del l["f"]
    return dict(lines=lines, patterns=pats, trips=trips)


def rails():
    """Spoor uit world.bin, geknipt per cel van zoom 11: {(c, r): bytes}"""
    from geo import OX, OY, size
    r = R(open(f"{GAME}/data/world/world.bin", "rb").read()); r.g("I"); r.g("i")
    n = r.g("I"); r.o += 9 * n
    for _ in range(r.g("I")): r.g("B"); n = r.g("I"); r.o += 8 * n
    for _ in range(r.g("I")): r.g("B"); r.g("2f"); n = r.g("H"); r.o += n
    n = r.g("I"); r.o += 16 * n
    dt = np.dtype([("x", "<f4"), ("y", "<f4"), ("z", "<f4"), ("n", "<i8")])
    s = size(11); cells = {}
    for _ in range(r.g("I")):
        fl = r.g("B"); a = r.arr(dt, r.g("I"))
        if fl & 2 or len(a) < 2: continue
        p = np.column_stack([a["x"], a["y"], a["z"]]).astype("<f4")
        mx, mz = (p[:-1, 0] + p[1:, 0]) / 2 + 161420, 383770 - (p[:-1, 2] + p[1:, 2]) / 2
        c, w = np.floor((mx - OX) / s).astype(int), np.floor((OY - mz) / s).astype(int)
        cut = np.nonzero((np.diff(c) != 0) | (np.diff(w) != 0))[0] + 1
        for i, j in zip([0, *cut], [*cut, len(c)]):
            q = p[i:j + 1]
            cells.setdefault((int(c[i]), int(w[i])), []).append(struct.pack("<II", fl, len(q)) + q.tobytes())
    return cells


def build(out):
    P = Paths()
    net = dict(trains=trains(P), buses=buses(P))
    os.makedirs(out, exist_ok=True)
    cells = rails()
    idx, off = {}, 0
    with open(f"{out}/rails.bin", "wb") as f:
        for (c, r), l in cells.items():
            b = b"".join(l); f.write(b); idx[f"{c}/{r}"] = [off, len(b)]; off += len(b)
    json.dump(idx, open(f"{out}/rails.json", "w"))
    with gzip.open(f"{out}/paths.bin.gz", "wb", 6) as f: f.write(b"".join(P.blobs))
    with gzip.open(f"{out}/net.json.gz", "wt", 6, encoding="utf8") as f:
        json.dump(net, f, ensure_ascii=False, separators=(",", ":"))
    print(f"dienstregeling: {len(net['trains'])} treinseries, {len(net['buses']['trips'])} busritten, {P.n} routepunten, {len(idx)} spoorcellen", flush=True)


# ---- modellen ----
def pack_model(name):
    """model.bin + texturen -> een compact bestand voor de browser (gehele getallen, een download)."""
    base = f"{GAME}/data/trains/{name}"
    r = R(open(f"{base}/model.bin", "rb").read())
    if r.b[:4] != b"OVTM": raise ValueError(name)
    r.o = 4; ver, nt = r.g("II")
    tex = [(r.st(r.g("H")), r.g("B")) for _ in range(nt)]
    blob, off = [], 0

    def put(b):
        nonlocal off
        p = -len(b) % 4
        blob.append(b + b"\0" * p); o = off; off += len(b) + p
        return o
    used, cars = set(), []
    for _ in range(r.g("I")):
        nm = r.st(r.g("H")); fr, bk, z0, z1, ym = r.g("5f")
        nodes = [[r.st(r.g("H")), r.g("i"), [round(float(v), 5) for v in r.arr("<f4", 16)]] for _ in range(r.g("I"))]
        bs = []
        for _ in range(r.g("I")):
            t, kind, fl, nd = r.g("HBBi")
            mn = r.g("f") if ver >= 2 else 0.0
            mxr = r.g("f"); col = [round(float(v), 3) for v in r.arr("<f4", 4)]
            v = r.arr("<f4", r.g("I") * 8).reshape(-1, 8); ix = r.arr("<u4", r.g("I"))
            if not len(ix): continue
            lo, hi = v[:, :3].min(0), v[:, :3].max(0); sc = np.maximum((hi - lo) / 65534, 1e-9)
            pos = np.zeros((len(v), 4), "<u2"); pos[:, :3] = np.round((v[:, :3] - lo) / sc)
            nr = np.zeros((len(v), 4), "i1"); nr[:, :3] = np.clip(np.round(v[:, 3:6] * 127), -127, 127)
            ix = ix.astype("<u2" if len(v) < 65536 else "<u4")
            bs.append(dict(t=-1 if t == 0xFFFF else t, k=kind, f=fl, n=nd, r0=round(mn, 1), r1=round(min(mxr, 1e6), 1), c=col, nv=len(v), ni=len(ix),
                           lo=[round(float(x), 5) for x in lo], sc=[float(f"{x:.6g}") for x in sc],
                           p=put(pos.tobytes()), m=put(nr.tobytes()), u=put(v[:, 6:8].astype("<f4").tobytes()), i=put(ix.tobytes()), w=ix.itemsize))
            if t != 0xFFFF: used.add(t)
        if ver >= 3: n = r.g("I"); r.o += 25 * n
        cars.append(dict(name=nm, front=fr, back=bk, z0=z0, z1=z1, y=ym, nodes=nodes, batches=bs))
    tx = []
    for i, (fn, al) in enumerate(tex):
        e = None
        try:
            if i not in used: raise OSError
            q = R(open(f"{base}/{fn}", "rb").read())             # naam is al "tex/0.tex"
            if q.b[:4] != b"OVTX": raise OSError
            q.o = 4; w, h, fmt, mips = q.g("4I"); lv = []
            for m in range(mips):
                n = q.g("I"); d = q.b[q.o:q.o + n]; q.o += n
                ww, hh = max(1, w >> m), max(1, h >> m)
                if max(ww, hh) > 1024 and m + 1 < mips: continue      # 1024 is genoeg in de browser en scheelt veel downloaden
                lv.append([ww, hh, put(d), n])
            e = dict(f=fmt, a=al, m=lv)
        except (OSError, struct.error) as x:
            if i in used: print(f'textuur {name}/{fn}: {x!r}', flush=True)
        tx.append(e)
    head = json.dumps(dict(cars=cars, tex=tx), separators=(",", ":")).encode()
    head += b" " * (-len(head) % 4)
    return gzip.compress(struct.pack("<II", 0x3147564F, len(head)) + head + b"".join(blob), 5)


if __name__ == "__main__":
    import sys
    build(sys.argv[1])
