"""OV Game test: webversie met een wereld uit open data (3DBAG, PDOK, AHN, BGT) en de voertuigen van OV Game."""
import gzip, json, os, re, threading, time, urllib.parse
import multiprocessing
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from flask import Flask, Response, abort, request, send_from_directory
from pyproj import Transformer
import geo, street, vehicles

DATA = os.environ.get("OVTEST_DATA", "/data")
HERE = os.path.dirname(os.path.abspath(__file__))
VERSION = 2                                  # ophogen als de inhoud van de cache verandert
CACHE = os.path.join(DATA, f"cache{VERSION}")
LONG = "public, max-age=604800"
MODEL = re.compile(r"^[a-z0-9_]{2,24}$")

_locks, _lk = {}, threading.Lock()


def cached(path, make):
    """Bestand uit de cache, of een keer maken (ook als er tien tegelijk om vragen)."""
    f = os.path.join(CACHE, path)
    try:
        return open(f, "rb").read()
    except FileNotFoundError:
        pass
    with _lk:
        lock = _locks.setdefault(path, threading.Lock())
    with lock:
        try:
            return open(f, "rb").read()
        except FileNotFoundError:
            b = make()
            os.makedirs(os.path.dirname(f), exist_ok=True)
            tmp = f"{f}.{threading.get_ident()}.tmp"
            with open(tmp, "wb") as h: h.write(b)
            os.replace(tmp, f)
    with _lk:
        _locks.pop(path, None)
    return b


def reply(b, gz=False, mime="application/octet-stream", cache=LONG):
    r = Response(b, mimetype=mime)
    if gz: r.headers["Content-Encoding"] = "gzip"
    r.headers["Cache-Control"] = cache
    return r


# ---- gebouwentegels van 3DBAG: index en plaatsing ----
BAG = "https://data.3dbag.nl/latest/cesium3dtiles/lod22/"


def bag_index():
    """Alle tegels van 3DBAG: adres, RD-vak en de afbeelding van tegelcoordinaten naar RD/NAP (door de browser gebruikt)."""
    import numpy as np
    top = json.loads(geo.fetch(BAG + "tileset.json"))
    M = np.array(top["root"].get("transform") or np.eye(4).ravel(), float).reshape(4, 4).T
    tiles, subs = [], []

    def walk(n, base):
        c = n.get("content") or {}
        u = c.get("uri") or c.get("url")
        if u:
            u = urllib.parse.urljoin(base, u)
            if u.endswith(".json"): subs.append(u)
            elif "region" in n["boundingVolume"]: tiles.append((u, n["boundingVolume"]["region"]))
        for k in n.get("children", []): walk(k, base)
    walk(top["root"], BAG)
    done = set()
    while subs:
        todo = [u for u in dict.fromkeys(subs) if u not in done]; subs.clear(); done.update(todo)
        with ThreadPoolExecutor(8) as ex:
            for u, b in zip(todo, ex.map(geo.fetch, todo)):
                if b: walk(json.loads(b)["root"], u)
    ll = Transformer.from_crs("EPSG:4979", "EPSG:4978", always_xy=True)     # lengte/breedte/hoogte -> geocentrisch
    rd = Transformer.from_crs("EPSG:4937", "EPSG:7415", always_xy=True)     # ETRS89 -> RD + NAP
    inv = Transformer.from_crs("EPSG:4978", "EPSG:4937", always_xy=True)
    R = np.array([r for _, r in tiles], float)
    lo, la = np.degrees((R[:, 0] + R[:, 2]) / 2), np.degrees((R[:, 1] + R[:, 3]) / 2)
    P = np.array(ll.transform(lo, la, np.full(len(lo), 45.0)))
    Mi = np.linalg.inv(M)
    enu = (Mi[:3, :3] @ P) + Mi[:3, 3:4]
    h = 500.0

    def to_rd(e):
        q = M[:3, :3] @ e + M[:3, 3:4]
        return np.array(rd.transform(*inv.transform(*q)))
    c0 = to_rd(enu); D = []
    for a in range(3):
        d = np.zeros((3, 1)); d[a] = h
        D.append((to_rd(enu + d) - to_rd(enu - d)) / (2 * h))
    x0, y0, _ = rd.transform(np.degrees(R[:, 0]), np.degrees(R[:, 1]), np.zeros(len(R)))
    x1, y1, _ = rd.transform(np.degrees(R[:, 2]), np.degrees(R[:, 3]), np.zeros(len(R)))
    out = []
    for i, (u, _) in enumerate(tiles):
        if not np.isfinite(c0[:, i]).all(): continue
        out.append([u[len(BAG):] if u.startswith(BAG) else u, round(float(x0[i])), round(float(y0[i])), round(float(x1[i])), round(float(y1[i])),
                    [round(float(v), 3) for v in enu[:, i]], [round(float(v), 3) for v in c0[:, i]],
                    [round(float(D[a][k, i]), 9) for k in range(3) for a in range(3)]])
    if len(out) < 100: raise RuntimeError("3DBAG-index onvolledig")
    return gzip.compress(json.dumps(dict(base=BAG, tiles=out), separators=(",", ":")).encode())


def heavy_job(c, r):
    d, t = geo.objects(c, r)
    return gzip.compress(len(d).to_bytes(4, "little") + d + t, 6)


class NoLots(Exception):
    pass


def near(lots, c, r):
    x0, y0, x1, y1 = geo.cell(12, c, r)
    return [q for q in lots if min(p[0] for p in q) < x1 and max(p[0] for p in q) > x0 and min(p[1] for p in q) < y1 and max(p[1] for p in q) > y0]


def street_job(*a):
    return gzip.compress(street.street(*a), 4)


def create_app():
    app = Flask(__name__, static_folder=None)
    os.makedirs(CACHE, exist_ok=True)
    net = os.path.join(DATA, "net")
    state = dict(ready=False, error=None, rails={}, rf=None)

    def prepare():
        try:
            src = [f"{vehicles.GAME}/data/world/timetable.bin", f"{vehicles.GAME}/data/world/world.bin", os.path.join(HERE, "vehicles.py"), f"{vehicles.GAME}/data/bus"]
            key = json.dumps([[p, os.path.getmtime(p)] for p in src if os.path.exists(p)])
            kf = os.path.join(net, "key.json")
            if not os.path.exists(kf) or open(kf).read() != key:
                vehicles.build(net)
                with open(kf, "w") as f: f.write(key)
            state["rails"] = json.load(open(os.path.join(net, "rails.json")))
            state["rf"] = os.open(os.path.join(net, "rails.bin"), os.O_RDONLY)
            state["ready"] = True
        except Exception as e:
            state["error"] = str(e); print("dienstregeling mislukt:", repr(e), flush=True)
        try:
            cached("bag.json.gz", bag_index)
        except Exception as e:
            print("3DBAG-index mislukt:", repr(e), flush=True)
    threading.Thread(target=prepare, daemon=True).start()

    @app.get("/")
    def home():
        r = send_from_directory(HERE + "/static", "index.html"); r.headers["Cache-Control"] = "no-cache"
        return r

    @app.get("/static/<path:p>")
    def static_(p):
        r = send_from_directory(HERE + "/static", p, conditional=True)
        r.headers["Cache-Control"] = LONG if p.startswith("vendor/") else "no-cache"
        return r

    @app.get("/healthz")
    def health():
        return dict(ok=state["error"] is None, dienstregeling=state["ready"], fout=state["error"])

    @app.get("/api/height/<int:z>/<int:c>/<int:r>")
    def height(z, c, r):
        if z not in (5, 8, 11) or c >= 2 ** z or r >= 2 ** z: abort(404)
        return reply(cached(f"h/{z}/{c}_{r}.gz", lambda: gzip.compress(geo.height(z, c, r), 6)), True)

    # bomen en bruggen zijn rekenwerk: eigen processen met lage prioriteit, zodat hoogtes meteen antwoord krijgen
    jobs = ProcessPoolExecutor(int(os.environ.get("OVTEST_PROCS", "8")), mp_context=multiprocessing.get_context("spawn"), initializer=os.nice, initargs=(10,))

    def obj(c, r):
        return jobs.submit(heavy_job, c, r).result(timeout=110)

    @app.get("/api/objects/<int:c>/<int:r>")
    def objects(c, r):
        if c >= 2048 or r >= 2048: abort(404)
        return reply(cached(f"o/{c}_{r}.gz", lambda: obj(c, r)), True)

    osm = [0.0]                            # na een storing van OpenStreetMap vijf minuten niet proberen

    @app.get("/api/street/<int:c>/<int:r>")
    def street_(c, r):
        """Geparkeerde auto's, strepen en wegkleur uit de luchtfoto, een keer per vak uitgerekend."""
        if c >= 4096 or r >= 4096: abort(404)

        def make():
            q = c >> 4, r >> 4
            if time.time() < osm[0]: raise NoLots()
            try:
                lots = json.loads(cached(f"p/{q[0]}_{q[1]}.json", lambda: street.lots(*q)))
            except Exception as e:
                osm[0] = time.time() + 300; print("parkeerterreinen niet opgehaald:", repr(e), flush=True)
                raise NoLots() from e
            return jobs.submit(street_job, c, r, near(lots, c, r), *street.source(c, r)).result(timeout=110)
        try:
            return reply(cached(f"s2/{c}_{r}.gz", make), True)
        except NoLots:                     # OpenStreetMap even niet bereikbaar: wel strepen en vakken, maar niet bewaren
            return reply(jobs.submit(street_job, c, r, [], *street.source(c, r)).result(timeout=110), True, cache="no-store")

    @app.get("/api/rails/<int:c>/<int:r>")
    def rails(c, r):
        if not state["ready"]: abort(503)
        e = state["rails"].get(f"{c}/{r}")
        return reply(os.pread(state["rf"], e[1], e[0]) if e else b"")

    @app.get("/api/bag.json")
    def bag():
        return reply(cached("bag.json.gz", bag_index), True, "application/json")

    @app.get("/api/net/<any('net.json','paths.bin'):n>")
    def netfile(n):
        if not state["ready"]: abort(503)
        return reply(open(os.path.join(net, n + ".gz"), "rb").read(), True, "application/json" if n.endswith("json") else "application/octet-stream", "no-cache")

    @app.get("/api/model/<name>")
    def model(name):
        if not MODEL.match(name) or not os.path.exists(f"{vehicles.GAME}/data/trains/{name}/model.bin"): abort(404)
        return reply(cached(f"m2/{name}.gz", lambda: vehicles.pack_model(name)), True)

    @app.after_request
    def headers(r):
        r.headers["X-Content-Type-Options"] = "nosniff"
        return r
    return app
