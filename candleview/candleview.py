"""CandleView: eigen grafiek-app (watchlist, candles, fibs) met SQLite-opslag.

Bronnen:
  BINANCE:<SYMBOOL>  crypto via de publieke Binance market-data API (live via websocket in de browser)
  STOCK:<TICKER>     aandelen/ETF's via Alpaca (met API key) of anders Yahoo Finance (live = pollen)

Afgesloten candles gaan in een SQLite-cache; die vult aan waar de bron geen geschiedenis
meer geeft (Yahoo: 1m alleen ~30 dagen, 5m-30m ~60 dagen, 1h ~2 jaar) of als de bron plat ligt.
"""
import concurrent.futures
import json
import os
import re
import sqlite3
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime, timedelta
from zoneinfo import ZoneInfo

from flask import Flask, abort, g, jsonify, render_template, request

DB_PATH = os.environ.get("CANDLEVIEW_DB", "/data/candleview.db")
BINANCE_API = os.environ.get("BINANCE_API", "https://data-api.binance.vision").rstrip("/")
BINANCE_WS = os.environ.get("BINANCE_WS", "wss://data-stream.binance.vision").rstrip("/")
YAHOO_API = os.environ.get("YAHOO_API", "https://query1.finance.yahoo.com").rstrip("/")
UA = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36"

INTERVAL_SEC = {
    "1s": 1, "1m": 60, "3m": 180, "5m": 300, "15m": 900, "30m": 1800,
    "1h": 3600, "2h": 7200, "4h": 14400, "6h": 21600, "8h": 28800, "12h": 43200,
    "1d": 86400, "3d": 259200, "1w": 604800, "1M": 2592000,
}
BINANCE_INTERVALS = list(INTERVAL_SEC)
YAHOO_INTERVALS = [i for i in INTERVAL_SEC if i != "1s"]

DEFAULT_WATCHLIST = ["BINANCE:BTCUSDC", "BINANCE:BTCUSDT", "BINANCE:ETHUSDC", "BINANCE:SOLUSDC", "STOCK:NVDA", "STOCK:MSTR"]

app = Flask(__name__)


class SourceError(Exception):
    def __init__(self, msg, status=502):
        super().__init__(msg)
        self.status = status


@app.errorhandler(SourceError)
def _source_error(e):
    return jsonify(error=str(e)), e.status


def fail(msg, status=400):
    abort(jsonify(error=msg), status)


# ---------------------------------------------------------------- database

SCHEMA = """
CREATE TABLE IF NOT EXISTS watchlist (
    id       TEXT PRIMARY KEY,
    position INTEGER NOT NULL DEFAULT 0,
    added    INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS drawings (
    id      TEXT PRIMARY KEY,
    data    TEXT NOT NULL,
    updated INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS settings (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS candles (
    id TEXT NOT NULL, iv TEXT NOT NULL, t INTEGER NOT NULL,
    o REAL, h REAL, l REAL, c REAL, v REAL,
    PRIMARY KEY (id, iv, t)
) WITHOUT ROWID;
"""


def connect():
    conn = sqlite3.connect(DB_PATH, timeout=15)
    conn.row_factory = sqlite3.Row
    return conn


def db():
    if "db" not in g:
        g.db = connect()
    return g.db


@app.teardown_appcontext
def close_db(_exc):
    conn = g.pop("db", None)
    if conn is not None:
        conn.close()


def init_db():
    os.makedirs(os.path.dirname(DB_PATH) or ".", exist_ok=True)
    conn = connect()
    conn.execute("PRAGMA journal_mode=WAL")
    conn.executescript(SCHEMA)
    if conn.execute("SELECT COUNT(*) FROM settings WHERE key='initialized'").fetchone()[0] == 0:
        now = int(time.time())
        for i, sid in enumerate(DEFAULT_WATCHLIST):
            conn.execute("INSERT OR IGNORE INTO watchlist(id, position, added) VALUES (?,?,?)", (sid, i, now))
        conn.execute("INSERT INTO settings(key, value) VALUES ('initialized', 'true')")
    conn.commit()
    conn.close()


init_db()

ID_RE = re.compile(r"^(BINANCE|STOCK):([A-Z0-9.^=_-]{1,24})$")


def parse_id(raw):
    sid = (raw or "").strip().upper()
    if ":" not in sid:
        sid = "BINANCE:" + sid.replace("/", "")
    m = ID_RE.match(sid)
    if not m:
        fail("Ongeldig symbool")
    return sid, m.group(1), m.group(2)


def cache_store(sid, iv, bars):
    now = time.time()
    sec = INTERVAL_SEC[iv]
    rows = [(sid, iv, b["time"], b["open"], b["high"], b["low"], b["close"], b["volume"])
            for b in bars if b["time"] + sec <= now]
    if not rows:
        return
    conn = db()
    conn.executemany("INSERT OR REPLACE INTO candles VALUES (?,?,?,?,?,?,?,?)", rows)
    conn.commit()


def cache_before(sid, iv, before, limit):
    rows = db().execute(
        "SELECT t, o, h, l, c, v FROM candles WHERE id=? AND iv=? AND t<? ORDER BY t DESC LIMIT ?",
        (sid, iv, before, limit)).fetchall()
    return [{"time": r["t"], "open": r["o"], "high": r["h"], "low": r["l"], "close": r["c"], "volume": r["v"]}
            for r in reversed(rows)]


# ---------------------------------------------------------------- http

def http_json(url, timeout=12, what="bron"):
    req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return json.load(resp)
    except urllib.error.HTTPError as e:
        try:
            body = json.load(e)
            msg = body.get("msg") or ((body.get("chart") or {}).get("error") or {}).get("description") or str(e)
        except Exception:
            msg = str(e)
        raise SourceError(f"{what}: {msg}", 404 if e.code in (400, 404) else 502)
    except (urllib.error.URLError, TimeoutError, OSError) as e:
        raise SourceError(f"{what} onbereikbaar: {e}")


class TTLCache:
    def __init__(self):
        self.data = {}
        self.lock = threading.Lock()

    def get(self, key, ttl, fn, fail_ttl=60):
        with self.lock:
            hit = self.data.get(key)
            if hit and time.time() - hit[0] < (fail_ttl if isinstance(hit[1], SourceError) else ttl):
                if isinstance(hit[1], SourceError):
                    raise hit[1]
                return hit[1]
        try:
            val = fn()
        except SourceError as e:
            if e.status != 404:
                with self.lock:
                    self.data[key] = (time.time(), e)
            raise
        with self.lock:
            self.data[key] = (time.time(), val)
            if len(self.data) > 2000:
                self.data.clear()
        return val


cache = TTLCache()


def decimals_of(step):
    s = ("%.12f" % float(step)).rstrip("0")
    return len(s.split(".")[1]) if "." in s else 0


# ---------------------------------------------------------------- binance

def binance(path, params=None, timeout=12):
    url = f"{BINANCE_API}{path}" + (f"?{urllib.parse.urlencode(params)}" if params else "")
    return http_json(url, timeout, "Binance")


def binance_symbols():
    def load():
        info = binance("/api/v3/exchangeInfo", {"permissions": "SPOT", "symbolStatus": "TRADING"}, timeout=30)
        out = {}
        for s in info.get("symbols", []):
            tick = "0.01"
            for f in s.get("filters", []):
                if f.get("filterType") == "PRICE_FILTER":
                    tick = f.get("tickSize", tick)
            out[s["symbol"]] = {"base": s["baseAsset"], "quote": s["quoteAsset"], "precision": decimals_of(tick)}
        return out
    return cache.get("binance-symbols", 6 * 3600, load)


def binance_info(sym):
    s = binance_symbols().get(sym)
    if not s:
        raise SourceError(f"Onbekend paar {sym}", 404)
    return {
        "id": f"BINANCE:{sym}", "source": "binance", "symbol": sym,
        "display": f"{s['base']}/{s['quote']}", "name": f"{s['base']} / {s['quote']}",
        "exchange": "Binance", "type": "crypto", "currency": s["quote"],
        "precision": s["precision"], "intervals": BINANCE_INTERVALS, "live": "ws",
        "stream": sym.lower(),
    }


def binance_klines(sym, iv, end=None, since=None, limit=1000):
    params = {"symbol": sym, "interval": iv, "limit": min(limit, 1000)}
    if since:
        params["startTime"] = int(since) * 1000
    elif end:
        params["endTime"] = int(end) * 1000 - 1
    raw = binance("/api/v3/klines", params)
    bars = [{"time": k[0] // 1000, "open": float(k[1]), "high": float(k[2]), "low": float(k[3]),
             "close": float(k[4]), "volume": float(k[5])} for k in raw]
    return bars, len(raw) >= params["limit"]


def binance_quotes(syms):
    raw = binance("/api/v3/ticker/24hr", {"symbols": json.dumps(syms, separators=(",", ":")), "type": "MINI"})
    out = {}
    for t in raw:
        last, open_ = float(t["lastPrice"]), float(t["openPrice"])
        out[f"BINANCE:{t['symbol']}"] = {"last": last, "ref": open_, "open": True}
    return out


# Vooraf laden (met --preload erven de gunicorn-workers dit van de master).
try:
    binance_symbols()
except SourceError:
    pass


# ---------------------------------------------------------------- yahoo

# interval -> (yahoo-interval, horizon in dagen (None = alles), venster per request in dagen)
YAHOO_IV = {
    "1m": ("1m", 29, 5), "3m": ("1m", 29, 7), "5m": ("5m", 59, 20), "15m": ("15m", 59, 59),
    "30m": ("30m", 59, 59), "1h": ("60m", 729, 200), "2h": ("60m", 729, 400), "4h": ("60m", 729, 729),
    "6h": ("60m", 729, 729), "8h": ("60m", 729, 729), "12h": ("60m", 729, 729),
    "1d": ("1d", None, 365 * 6), "3d": ("1d", None, 365 * 18), "1w": ("1wk", None, 365 * 60),
    "1M": ("1mo", None, 365 * 60),
}


def yahoo_chart(sym, params):
    url = f"{YAHOO_API}/v8/finance/chart/{urllib.parse.quote(sym, safe='')}?{urllib.parse.urlencode(params)}"
    data = http_json(url, 15, "Yahoo")
    chart = data.get("chart") or {}
    if chart.get("error"):
        raise SourceError("Yahoo: " + (chart["error"].get("description") or "fout"), 404)
    res = (chart.get("result") or [None])[0]
    if not res:
        raise SourceError(f"Yahoo: geen data voor {sym}", 404)
    return res


def yahoo_meta(sym):
    return cache.get(("ymeta", sym), 10, lambda: yahoo_chart(sym, {"range": "1d", "interval": "1d"})["meta"])


def yahoo_info(sym):
    meta = cache.get(("yinfo", sym), 3600, lambda: yahoo_meta(sym))
    itype = (meta.get("instrumentType") or "EQUITY").lower()
    return {
        "id": f"STOCK:{sym}", "source": "stock", "symbol": sym, "display": sym,
        "name": meta.get("longName") or meta.get("shortName") or sym,
        "exchange": meta.get("fullExchangeName") or meta.get("exchangeName") or "",
        "type": {"equity": "aandeel", "etf": "etf", "index": "index", "mutualfund": "fonds",
                 "currency": "valuta", "future": "future", "cryptocurrency": "crypto"}.get(itype, itype),
        "currency": meta.get("currency") or "",
        "precision": int(meta.get("priceHint") or 2), "intervals": YAHOO_INTERVALS, "live": "poll",
        "timezone": meta.get("exchangeTimezoneName") or "America/New_York",
        "firstTrade": meta.get("firstTradeDate"),
    }


def yahoo_session(meta):
    """Lokale tijd (seconden na middernacht) waarop de reguliere handel begint."""
    tz = ZoneInfo(meta.get("exchangeTimezoneName") or "America/New_York")
    reg = ((meta.get("currentTradingPeriod") or {}).get("regular") or {}).get("start")
    if not reg:
        return tz, 9 * 3600 + 1800
    d = datetime.fromtimestamp(reg, tz)
    return tz, d.hour * 3600 + d.minute * 60


def yahoo_bucket(raw_bars, iv, tz, reg):
    """Zet Yahoo-bars om naar candles van interval iv, verankerd op de sessiestart (zoals TradingView)."""
    sec = INTERVAL_SEC[iv]
    out = {}
    order = []
    for t, o, h, l, c, v in raw_bars:
        d = datetime.fromtimestamp(t, tz)
        midnight = d.replace(hour=0, minute=0, second=0, microsecond=0)
        if iv in ("1w", "1M"):
            key = t  # Yahoo levert die al goed uitgelijnd; laatste (lopende) bar wordt hieronder samengevoegd
        elif iv == "1d":
            key = int((midnight + timedelta(seconds=reg)).timestamp())
        elif iv == "3d":
            day = (midnight.date() - datetime(1970, 1, 1).date()).days
            start = midnight - timedelta(days=day % 3)
            key = int((start + timedelta(seconds=reg)).timestamp())
        else:
            secs = d.hour * 3600 + d.minute * 60 + d.second - reg
            k = secs // sec
            key = int((midnight + timedelta(seconds=reg + k * sec)).timestamp())
        if order and iv in ("1w", "1M") and key - order[-1] < sec * 0.7:
            key = order[-1]
        b = out.get(key)
        if b is None:
            out[key] = {"time": key, "open": o, "high": h, "low": l, "close": c, "volume": v or 0}
            order.append(key)
        else:
            b["high"] = max(b["high"], h)
            b["low"] = min(b["low"], l)
            b["close"] = c
            b["volume"] += v or 0
    return [out[k] for k in sorted(order)]


def yahoo_fetch(sym, iv, p1, p2, tz, reg):
    yiv = YAHOO_IV[iv][0]
    res = yahoo_chart(sym, {"period1": int(p1), "period2": int(p2), "interval": yiv,
                            "includePrePost": "false", "events": ""})
    ts = res.get("timestamp") or []
    q = ((res.get("indicators") or {}).get("quote") or [{}])[0]
    raw = []
    for i, t in enumerate(ts):
        try:
            o, h, l, c = q["open"][i], q["high"][i], q["low"][i], q["close"][i]
        except (KeyError, IndexError):
            continue
        if None in (o, h, l, c):
            continue
        raw.append((t, o, h, l, c, (q.get("volume") or [0] * len(ts))[i] or 0))
    return yahoo_bucket(raw, iv, tz, reg)


def yahoo_klines(sym, iv, end=None, since=None, limit=1000):
    _base, horizon_days, window_days = YAHOO_IV[iv]
    meta = yahoo_meta(sym)
    tz, reg = yahoo_session(meta)
    now = time.time()
    horizon = now - horizon_days * 86400 if horizon_days else max(meta.get("firstTradeDate") or 0, 0)
    sec = INTERVAL_SEC[iv]

    def day_start(t):
        d = datetime.fromtimestamp(t, tz)
        if iv == "3d":
            d -= timedelta(days=(d.date() - datetime(1970, 1, 1).date()).days % 3)
        return d.replace(hour=0, minute=0, second=0, microsecond=0).timestamp()

    if since:
        p1 = max(day_start(since) if sec < 86400 else since - 7 * sec, horizon)
        bars = yahoo_fetch(sym, iv, p1, now + 60, tz, reg)
        return [b for b in bars if b["time"] >= since], True

    p2 = min(end, now + 60) if end else now + 60
    bars = []
    p1 = p2
    for _ in range(6):
        if p2 <= horizon + 60:
            break
        p1 = max(p2 - window_days * 86400, horizon)
        if sec < 86400 * 7:
            aligned = day_start(p1)
            p1 = aligned if aligned >= horizon else p1
        bars = yahoo_fetch(sym, iv, p1, p2, tz, reg)
        if end:
            bars = [b for b in bars if b["time"] < end]
        if bars:
            break
        p2 = p1
    more = p1 > horizon + 60
    if len(bars) > limit:
        bars, more = bars[-limit:], True
    return bars, more


def yahoo_quote(sym):
    meta = yahoo_meta(sym)
    period = (meta.get("currentTradingPeriod") or {}).get("regular") or {}
    now = time.time()
    return {
        "last": meta.get("regularMarketPrice"),
        "ref": meta.get("chartPreviousClose") or meta.get("previousClose"),
        "open": bool(period.get("start") and period["start"] <= now < period.get("end", 0)),
    }


def yahoo_search(q):
    def load():
        url = f"{YAHOO_API}/v1/finance/search?" + urllib.parse.urlencode(
            {"q": q, "quotesCount": 12, "newsCount": 0, "listsCount": 0, "enableFuzzyQuery": "false"})
        data = http_json(url, 8, "Yahoo")
        out = []
        for r in data.get("quotes", []):
            qt = r.get("quoteType")
            if qt not in ("EQUITY", "ETF", "INDEX", "MUTUALFUND", "FUTURE", "CURRENCY") or not r.get("symbol"):
                continue
            sym = r["symbol"].upper()
            if not ID_RE.match(f"STOCK:{sym}"):
                continue
            out.append({
                "id": f"STOCK:{sym}", "display": sym,
                "name": r.get("longname") or r.get("shortname") or sym,
                "exchange": r.get("exchDisp") or r.get("exchange") or "",
                "type": {"EQUITY": "aandeel", "ETF": "etf", "INDEX": "index", "MUTUALFUND": "fonds",
                         "FUTURE": "future", "CURRENCY": "valuta"}[qt],
            })
        return out
    try:
        return cache.get(("ysearch", q), 600, load)
    except SourceError:
        return []


# ---------------------------------------------------------------- generic

def info_for(sid):
    _sid, src, sym = parse_id(sid)
    if src == "BINANCE":
        return binance_info(sym)
    return yahoo_info(sym)


def klines_for(sid, iv, end, since, limit):
    _sid, src, sym = parse_id(sid)
    allowed = BINANCE_INTERVALS if src == "BINANCE" else YAHOO_INTERVALS
    if iv not in allowed:
        fail("Interval niet beschikbaar voor deze bron")
    fn = binance_klines if src == "BINANCE" else yahoo_klines
    err = None
    try:
        bars, more = fn(sym, iv, end=end, since=since, limit=limit)
        cache_store(sid, iv, bars)
    except SourceError as e:
        if since or e.status == 404:
            raise
        bars, more, err = [], False, e
    if since:
        return {"bars": bars, "more": True}
    # Bron is aan het eind van haar geschiedenis (of plat): vul aan uit de eigen cache.
    if not more and len(bars) < limit:
        before = bars[0]["time"] if bars else (end or int(time.time()) + 1)
        want = limit - len(bars)
        older = cache_before(sid, iv, before, want)
        bars = older + bars
        more = len(older) == want
    if err and not bars:
        raise err
    return {"bars": bars, "more": more, "cached": bool(err)}


# ---------------------------------------------------------------- pages

@app.get("/")
def index():
    return render_template("index.html", ws_base=BINANCE_WS)


@app.get("/healthz")
def healthz():
    return "ok"


# ---------------------------------------------------------------- api

@app.get("/api/search")
def api_search():
    q = re.sub(r"[^A-Za-z0-9.^=\- ]", "", request.args.get("q", "")).strip()[:30]
    if not q:
        return jsonify([])
    qn = q.upper().replace(" ", "").replace("-", "")
    crypto_exact, crypto = [], []
    try:
        syms = binance_symbols()
    except SourceError:
        syms = {}
    quote_rank = {"USDC": 0, "USDT": 1, "EUR": 2, "FDUSD": 3, "BTC": 4, "ETH": 5}
    for sym, s in syms.items():
        if sym == qn:
            crypto_exact.append((sym, s))
        elif sym.startswith(qn) or s["base"] == qn:
            crypto.append((sym, s))
    crypto.sort(key=lambda x: (x[1]["base"] != qn, quote_rank.get(x[1]["quote"], 9), x[0]))

    def c(sym, s):
        return {"id": f"BINANCE:{sym}", "display": f"{s['base']}/{s['quote']}",
                "name": f"{s['base']} / {s['quote']}", "exchange": "Binance", "type": "crypto"}

    stocks = yahoo_search(q)
    stock_exact = [s for s in stocks if s["display"] == qn]
    stock_rest = [s for s in stocks if s["display"] != qn]
    out = stock_exact + [c(*x) for x in crypto_exact]
    if crypto and crypto[0][1]["base"] == qn:
        out += [c(*x) for x in crypto[:14]] + stock_rest
    else:
        out += stock_rest + [c(*x) for x in crypto[:14]]
    return jsonify(out[:30])


@app.get("/api/info")
def api_info():
    return jsonify(info_for(request.args.get("id")))


@app.get("/api/klines")
def api_klines():
    sid, _src, _sym = parse_id(request.args.get("id"))
    iv = request.args.get("interval", "1h")
    if iv not in INTERVAL_SEC:
        fail("Ongeldig interval")
    end = int(request.args["end"]) if request.args.get("end") else None
    since = int(request.args["since"]) if request.args.get("since") else None
    limit = max(10, min(int(request.args.get("limit", 1000)), 1000))
    return jsonify(klines_for(sid, iv, end, since, limit))


@app.get("/api/quotes")
def api_quotes():
    ids = [parse_id(x)[0] for x in request.args.get("ids", "").split(",") if x][:100]
    out = {}
    bsyms = [i.split(":", 1)[1] for i in ids if i.startswith("BINANCE:")]
    ysyms = [i.split(":", 1)[1] for i in ids if i.startswith("STOCK:")]
    if bsyms:
        try:
            known = binance_symbols()
            bsyms = [s for s in bsyms if s in known]
            if bsyms:
                out.update(binance_quotes(bsyms))
        except SourceError:
            pass
    if ysyms:
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
            for sym, res in zip(ysyms, ex.map(lambda s: _safe(yahoo_quote, s), ysyms)):
                if res:
                    out[f"STOCK:{sym}"] = res
    return jsonify(out)


def _safe(fn, *a):
    try:
        return fn(*a)
    except SourceError:
        return None


@app.get("/api/watchlist")
def watchlist_get():
    rows = db().execute("SELECT id FROM watchlist ORDER BY position, added").fetchall()
    ids = [r["id"] for r in rows]
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
        infos = list(ex.map(lambda i: _safe(info_for, i), ids))
    out = []
    for sid, info in zip(ids, infos):
        if info is None:
            src, sym = sid.split(":", 1)
            info = {"id": sid, "source": src.lower(), "symbol": sym, "display": sym, "name": "niet beschikbaar",
                    "exchange": "", "type": "", "precision": 2, "intervals": [], "live": "none", "broken": True}
        out.append(info)
    return jsonify(out)


@app.post("/api/watchlist")
def watchlist_add():
    sid, _src, _sym = parse_id((request.get_json(silent=True) or {}).get("id"))
    info_for(sid)  # bestaat het?
    conn = db()
    pos = conn.execute("SELECT COALESCE(MAX(position), -1) + 1 FROM watchlist").fetchone()[0]
    conn.execute("INSERT OR IGNORE INTO watchlist(id, position, added) VALUES (?,?,?)", (sid, pos, int(time.time())))
    conn.commit()
    return watchlist_get()


@app.delete("/api/watchlist")
def watchlist_delete():
    sid, _src, _sym = parse_id(request.args.get("id"))
    conn = db()
    conn.execute("DELETE FROM watchlist WHERE id=?", (sid,))
    conn.commit()
    return jsonify(ok=True)


@app.put("/api/watchlist/order")
def watchlist_order():
    order = (request.get_json(silent=True) or {}).get("ids") or []
    conn = db()
    for i, x in enumerate(order):
        conn.execute("UPDATE watchlist SET position=? WHERE id=?", (i, parse_id(x)[0]))
    conn.commit()
    return jsonify(ok=True)


@app.get("/api/drawings")
def drawings_get():
    sid = parse_id(request.args.get("id"))[0]
    row = db().execute("SELECT data FROM drawings WHERE id=?", (sid,)).fetchone()
    return app.response_class(row["data"] if row else "[]", mimetype="application/json")


@app.put("/api/drawings")
def drawings_put():
    sid = parse_id(request.args.get("id"))[0]
    data = request.get_json(silent=True)
    if not isinstance(data, list):
        fail("Verwacht een lijst")
    blob = json.dumps(data, separators=(",", ":"))
    if len(blob) > 2_000_000:
        fail("Te veel tekeningen", 413)
    conn = db()
    if data:
        conn.execute("INSERT INTO drawings(id, data, updated) VALUES (?,?,?) "
                     "ON CONFLICT(id) DO UPDATE SET data=excluded.data, updated=excluded.updated",
                     (sid, blob, int(time.time())))
    else:
        conn.execute("DELETE FROM drawings WHERE id=?", (sid,))
    conn.commit()
    return jsonify(ok=True)


@app.get("/api/settings")
def settings_get():
    out = {}
    for r in db().execute("SELECT key, value FROM settings WHERE key != 'initialized'"):
        try:
            out[r["key"]] = json.loads(r["value"])
        except ValueError:
            out[r["key"]] = r["value"]
    return jsonify(out)


@app.put("/api/settings")
def settings_put():
    data = request.get_json(silent=True)
    if not isinstance(data, dict):
        fail("Verwacht een object")
    conn = db()
    for k, v in data.items():
        if isinstance(k, str) and 0 < len(k) <= 64 and k != "initialized":
            conn.execute("INSERT INTO settings(key, value) VALUES (?,?) "
                         "ON CONFLICT(key) DO UPDATE SET value=excluded.value", (k, json.dumps(v)))
    conn.commit()
    return jsonify(ok=True)


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=8000, debug=True)
