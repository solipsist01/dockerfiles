"""CandleView: eigen grafiek-app (watchlist, candles, fibs) met SQLite-opslag.

Bronnen:
  OKX:<INSTID>       crypto (spot + perpetual swaps) via de publieke OKX API (live via websocket in de browser)
  STOCK:<TICKER>     aandelen/ETF's via Alpaca (met API key) of anders Yahoo Finance (live = pollen)

Afgesloten candles gaan in een SQLite-cache; die vult aan waar de bron geen geschiedenis
meer geeft (Yahoo: 1m alleen ~30 dagen, 5m-30m ~60 dagen, 1h ~2 jaar) of als de bron plat ligt.
"""
import base64
import concurrent.futures
import hashlib
import hmac
import json
import os
import re
import sqlite3
import threading
import time
import urllib.parse
from datetime import datetime, timedelta, timezone
from zoneinfo import ZoneInfo

import requests
import requests.adapters

from flask import Flask, abort, g, jsonify, render_template, request

DB_PATH = os.environ.get("CANDLEVIEW_DB", "/data/candleview.db")
OKX_API = os.environ.get("OKX_API", "https://www.okx.com").rstrip("/")
OKX_WS = os.environ.get("OKX_WS", "wss://ws.okx.com")  # poort 8443 wordt uitgefaseerd.rstrip("/")
YAHOO_API = os.environ.get("YAHOO_API", "https://query1.finance.yahoo.com").rstrip("/")
ENV_ALPACA_KEY = os.environ.get("ALPACA_KEY_ID", "").strip()
ENV_ALPACA_SECRET = os.environ.get("ALPACA_SECRET_KEY", "").strip()
ALPACA_DATA = os.environ.get("ALPACA_DATA_API", "https://data.alpaca.markets").rstrip("/")
ALPACA_TRADING = os.environ.get("ALPACA_TRADING_API", "https://paper-api.alpaca.markets").rstrip("/")
ENV_ALPACA_FEED = os.environ.get("ALPACA_FEED", "iex")
ALPACA_KEYS = ("alpaca_key_id", "alpaca_secret", "alpaca_feed")
T212_KEYS = ("t212_key", "t212_secret", "t212_env")
OKXK_KEYS = ("okx_key", "okx_secret", "okx_pass", "okx_region", "okx_demo")
SPARCERO_KEYS = ("sparcero_key",)
SPARCERO_API = os.environ.get("SPARCERO_API", "https://mifid.sparcero.com/api/1.0").rstrip("/")
SPARCERO_MAPPER = os.environ.get("SPARCERO_MAPPER", "https://mapper.sparcero.com/api/1.0").rstrip("/")
SECRET_KEYS = ALPACA_KEYS + T212_KEYS + OKXK_KEYS + SPARCERO_KEYS  # in settings, nooit via /api/settings
UA = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36"

INTERVAL_SEC = {
    "1s": 1, "1m": 60, "3m": 180, "5m": 300, "15m": 900, "30m": 1800,
    "1h": 3600, "2h": 7200, "4h": 14400, "6h": 21600, "8h": 28800, "12h": 43200,
    "1d": 86400, "3d": 259200, "1w": 604800, "1M": 2592000,
}
YAHOO_INTERVALS = [i for i in INTERVAL_SEC if i != "1s"]

DEFAULT_WATCHLIST = ["OKX:BTC-USDC", "OKX:BTC-USDT", "OKX:BTC-USDT-SWAP", "OKX:ETH-USDC", "OKX:SOL-USDC", "STOCK:NVDA", "STOCK:MSTR"]

app = Flask(__name__)


class SourceError(Exception):
    def __init__(self, msg, status=502):
        super().__init__(msg)
        self.status = status


@app.errorhandler(SourceError)
def _source_error(e):
    return jsonify(error=str(e)), e.status


def fail(msg, status=400):
    # abort(jsonify(...), status) negeert de status (dan 200); via de errorhandler wel goed
    raise SourceError(msg, status)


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


def _binance_to_okx(sid):
    sym = sid.split(":", 1)[1]
    for q in ("FDUSD", "USDC", "USDT", "EUR", "BTC", "ETH", "BNB", "TRY", "BRL"):
        if sym.endswith(q) and len(sym) > len(q):
            return f"OKX:{sym[:-len(q)]}-{q}"
    return None


def migrate_binance(conn):
    """Eenmalig: BINANCE:BTCUSDC -> OKX:BTC-USDC in watchlist, tekeningen en laatst gekozen symbool."""
    for (sid,) in conn.execute("SELECT id FROM watchlist WHERE id LIKE 'BINANCE:%'").fetchall():
        new = _binance_to_okx(sid)
        if new:
            conn.execute("UPDATE OR IGNORE watchlist SET id=? WHERE id=?", (new, sid))
        conn.execute("DELETE FROM watchlist WHERE id=?", (sid,))
    for (sid,) in conn.execute("SELECT id FROM drawings WHERE id LIKE 'BINANCE:%'").fetchall():
        new = _binance_to_okx(sid)
        if new:
            conn.execute("UPDATE OR IGNORE drawings SET id=? WHERE id=?", (new, sid))
        conn.execute("DELETE FROM drawings WHERE id=?", (sid,))
    row = conn.execute("SELECT value FROM settings WHERE key='symbol'").fetchone()
    if row and json.loads(row[0]).startswith("BINANCE:"):
        new = _binance_to_okx(json.loads(row[0])) or "OKX:BTC-USDC"
        conn.execute("UPDATE settings SET value=? WHERE key='symbol'", (json.dumps(new),))
    conn.execute("DELETE FROM candles WHERE id LIKE 'BINANCE:%'")


def init_db():
    os.makedirs(os.path.dirname(DB_PATH) or ".", exist_ok=True)
    conn = connect()
    conn.execute("PRAGMA journal_mode=WAL")
    conn.executescript(SCHEMA)
    migrate_binance(conn)
    if conn.execute("SELECT COUNT(*) FROM settings WHERE key='initialized'").fetchone()[0] == 0:
        now = int(time.time())
        for i, sid in enumerate(DEFAULT_WATCHLIST):
            conn.execute("INSERT OR IGNORE INTO watchlist(id, position, added) VALUES (?,?,?)", (sid, i, now))
        conn.execute("INSERT INTO settings(key, value) VALUES ('initialized', 'true')")
    conn.commit()
    conn.close()


init_db()

_creds = {"at": 0, "val": None}


def alpaca_creds(refresh=False):
    """(key, secret, feed): uit de webinterface (SQLite), anders uit de omgeving. 10 s gecachet per worker."""
    if refresh or _creds["val"] is None or time.time() - _creds["at"] > 10:
        conn = connect()
        rows = {r["key"]: json.loads(r["value"]) for r in conn.execute(
            "SELECT key, value FROM settings WHERE key IN (?,?,?)", ALPACA_KEYS)}
        conn.close()
        key = rows.get("alpaca_key_id") or ENV_ALPACA_KEY
        secret = rows.get("alpaca_secret") or ENV_ALPACA_SECRET
        feed = rows.get("alpaca_feed") or ENV_ALPACA_FEED
        _creds["val"] = (key, secret, feed if feed in ("iex", "sip") else "iex")
        _creds["at"] = time.time()
    return _creds["val"]


def use_alpaca():
    key, secret, _feed = alpaca_creds()
    return bool(key and secret)

ID_RE = re.compile(r"^(OKX|STOCK):([A-Z0-9.^=_-]{1,24})$")


def parse_id(raw):
    sid = (raw or "").strip().upper()
    if ":" not in sid:
        sid = "OKX:" + sid.replace("/", "-")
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

_local = threading.local()


def session():
    """Per thread een requests-sessie: verbindingen (TLS) blijven open tussen requests."""
    sess = getattr(_local, "sess", None)
    if sess is None:
        sess = requests.Session()
        sess.mount("https://", requests.adapters.HTTPAdapter(pool_connections=8, pool_maxsize=8))
        _local.sess = sess
    return sess


def http_json(url, timeout=12, what="bron", headers=None):
    try:
        resp = session().get(url, timeout=timeout,
                             headers={"User-Agent": UA, "Accept": "application/json", **(headers or {})})
    except requests.RequestException as e:
        raise SourceError(f"{what} onbereikbaar: {e}")
    if resp.status_code >= 400:
        msg = f"HTTP {resp.status_code}"
        try:
            body = resp.json()
            if isinstance(body, dict):
                msg = (body.get("msg") or body.get("message")
                       or ((body.get("chart") or {}).get("error") or {}).get("description") or msg)
        except ValueError:
            pass
        raise SourceError(f"{what}: {msg}", 404 if resp.status_code in (400, 404, 422) else 502)
    try:
        return resp.json()
    except ValueError:
        raise SourceError(f"{what}: ongeldig antwoord")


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


# ---------------------------------------------------------------- okx

# interval -> OKX bar (6h en langer in UTC, zodat dagcandles om 00:00 UTC beginnen)
OKX_BAR = {"1s": "1s", "1m": "1m", "3m": "3m", "5m": "5m", "15m": "15m", "30m": "30m", "1h": "1H", "2h": "2H",
           "4h": "4H", "6h": "6Hutc", "12h": "12Hutc", "1d": "1Dutc", "3d": "3Dutc", "1w": "1Wutc", "1M": "1Mutc"}
OKX_INTERVALS = [i for i in INTERVAL_SEC if i in OKX_BAR]
OKX_POOL = concurrent.futures.ThreadPoolExecutor(max_workers=12)


def okx(path, params=None, timeout=10):
    url = f"{OKX_API}{path}" + (f"?{urllib.parse.urlencode(params)}" if params else "")
    data = http_json(url, timeout, "OKX")
    if str(data.get("code")) != "0":
        code = str(data.get("code"))
        raise SourceError(f"OKX: {data.get('msg') or code}", 404 if code in ("51001", "51000") else 502)
    return data.get("data") or []


def okx_instruments():
    def load():
        out = {}
        for inst_type in ("SPOT", "SWAP"):
            for i in okx("/api/v5/public/instruments", {"instType": inst_type}, timeout=30):
                if i.get("state") != "live":
                    continue
                if inst_type == "SPOT":
                    base, quote = i["baseCcy"], i["quoteCcy"]
                else:
                    if i.get("ctType") != "linear":
                        continue  # alleen USDT/USDC-perps
                    base, quote = (i.get("ctValCcy") or i["uly"].split("-")[0]), i["settleCcy"]
                out[i["instId"]] = {"base": base, "quote": quote, "type": inst_type,
                                    "precision": decimals_of(i.get("tickSz") or "0.01")}
        return out
    return cache.get("okx-instruments", 6 * 3600, load)


def okx_info(inst):
    s = okx_instruments().get(inst)
    if not s:
        raise SourceError(f"Onbekend paar {inst}", 404)
    perp = s["type"] == "SWAP"
    return {
        "id": f"OKX:{inst}", "source": "okx", "symbol": inst,
        "display": f"{s['base']}/{s['quote']}" + (" perp" if perp else ""),
        "name": f"{s['base']} / {s['quote']}" + (" perpetual swap" if perp else " spot"),
        "exchange": "OKX", "type": "perp" if perp else "crypto", "currency": s["quote"],
        "precision": s["precision"], "intervals": OKX_INTERVALS, "live": "ws", "instId": inst,
        "barMap": OKX_BAR,
    }


def _okx_rows(rows, perp):
    # [ts, o, h, l, c, vol, volCcy, volCcyQuote, confirm]; bij swaps is vol in contracten -> volCcy (basismunt)
    return [{"time": int(r[0]) // 1000, "open": float(r[1]), "high": float(r[2]), "low": float(r[3]),
             "close": float(r[4]), "volume": float(r[6] if perp else r[5])} for r in rows]


def okx_klines(inst, iv, end=None, since=None, limit=1000):
    """Alleen het recente deel van OKX (/candles bewaart de laatste ~1440 candles). Geeft (bars, more):
    more=True betekent 'er is ouder, maar niet bij OKX recent' (de historie komt dan uit andere bronnen)."""
    bar, sec = OKX_BAR[iv], INTERVAL_SEC[iv]
    perp = inst.endswith("-SWAP")
    now = time.time()
    if since:
        rows = okx("/api/v5/market/candles", {"instId": inst, "bar": bar, "before": int(since) * 1000 - 1, "limit": 300})
        return sorted(_okx_rows(rows, perp), key=lambda b: b["time"]), True
    if iv == "1M":
        if end:
            return [], True
        rows = okx("/api/v5/market/candles", {"instId": inst, "bar": bar, "limit": 300})
        return sorted(_okx_rows(rows, perp), key=lambda b: b["time"]), True

    # Blokken van 300 op tijd berekend en parallel opgehaald; overlap (gaten in de data) wordt ontdubbeld.
    ref = int(end) if end else (int(now) // sec + 1) * sec
    oldest = now - 1430 * sec
    chunks, got, cursor = [], 0, ref
    while got < limit and cursor - sec > oldest:
        n = min(300, limit - got, max(1, int((cursor - oldest) // sec)))
        chunks.append((cursor * 1000 if (end or got) else None, n))
        cursor -= n * sec
        got += n
    if not chunks:
        return [], True

    def fetch(c):
        params = {"instId": inst, "bar": bar, "limit": c[1]}
        if c[0]:
            params["after"] = int(c[0])
        return okx("/api/v5/market/candles", params)

    results = list(OKX_POOL.map(fetch, chunks)) if len(chunks) > 1 else [fetch(chunks[0])]
    seen = {}
    for rows in results:
        for b in _okx_rows(rows, perp):
            seen[b["time"]] = b
    bars = sorted(seen.values(), key=lambda b: b["time"])
    if end:
        bars = [b for b in bars if b["time"] < end]
    # OKX-paar jonger dan het venster? Dan is er (bij OKX) niets ouder.
    complete = bool(results[-1]) and len(results[-1]) >= chunks[-1][1]
    return bars[-limit:], complete or got < limit


def okx_history(inst, iv, before, limit):
    """Oudere OKX-candles (/history-candles, 100 per keer, streng gelimiteerd): alleen als andere bronnen het paar niet hebben."""
    bar, perp = OKX_BAR[iv], inst.endswith("-SWAP")
    bars, after = [], int(before) * 1000
    for _ in range(min(10, (limit + 99) // 100)):
        rows = okx("/api/v5/market/history-candles", {"instId": inst, "bar": bar, "limit": 100, "after": after})
        chunk = sorted(_okx_rows(rows, perp), key=lambda b: b["time"])
        if not chunk:
            return bars, False
        bars = chunk + bars
        after = chunk[0]["time"] * 1000
        if len(rows) < 100:
            return bars, False
    return bars[-limit:], True


def okx_day_ref(inst, day):
    """Slot van de laatste gesloten dagcandle (00:00 UTC). Verandert de hele dag niet meer."""
    def load():
        for r in okx("/api/v5/market/candles", {"instId": inst, "bar": "1Dutc", "limit": 3}):  # nieuwste eerst
            if int(r[0]) < day * 1000:
                if r[8] != "1":  # vlak na middernacht nog niet afgesloten: straks opnieuw
                    raise SourceError("dagcandle nog niet gesloten")
                return float(r[4])
        return None  # vandaag pas genoteerd
    return cache.get(("okx-dayref", inst, day), 86400, load, fail_ttl=10)


def okx_quotes(insts):
    def load():
        out = {}
        for t in ("SPOT", "SWAP"):
            for r in okx("/api/v5/market/tickers", {"instType": t}):
                out[r["instId"]] = r
        return out
    allt = cache.get("okx-tickers", 4, load)
    out = {}
    insts = [i for i in insts if allt.get(i)]
    day = int(time.time()) // 86400 * 86400
    refs = dict(zip(insts, OKX_POOL.map(lambda i: _safe(okx_day_ref, i, day), insts)))
    for inst in insts:
        r = allt[inst]
        last = float(r["last"])
        out[f"OKX:{inst}"] = {"last": last, "ref": float(r["open24h"]) or None, "open": True,
                              "dayRef": refs[inst], "dayT": day,  # vorige dagslot (dag = 00:00 UTC, als TradingView)
                              "dayOpen": float(r.get("sodUtc0") or 0) or None,  # terugval als het slot ontbreekt
                              "high": float(r["high24h"]), "low": float(r["low24h"]),
                              "vol": float(r["volCcy24h"]) * (last if inst.endswith("-SWAP") else 1)}
    return out


# ---------------------------------------------------------------- oudere crypto-historie
# OKX heeft vaak maar een paar jaar. Daarvoor vullen we aan met Binance (vanaf 2017) en dan Bitstamp (BTC/USD vanaf 2011).

BINANCE_API = os.environ.get("BINANCE_API", "https://api.binance.com").rstrip("/")
BITSTAMP_API = os.environ.get("BITSTAMP_API", "https://www.bitstamp.net").rstrip("/")
BITSTAMP_STEP = {"1m": 60, "3m": 180, "5m": 300, "15m": 900, "30m": 1800, "1h": 3600, "2h": 7200, "4h": 14400,
                 "6h": 21600, "12h": 43200, "1d": 86400, "3d": 259200}
USD_LIKE = ("USDT", "USDC", "USD", "FDUSD", "DAI")


def _inst_parts(inst):
    s_ = okx_instruments().get(inst) or {}
    parts = inst.split("-")
    return s_.get("base") or parts[0], s_.get("quote") or parts[1]


def binance_history(inst, iv, before, limit):
    base, quote = _inst_parts(inst)
    candidates = [base + quote] + ([base + "USDT"] if quote in USD_LIKE and quote != "USDT" else [])
    for sym in candidates:
        try:
            raw = http_json(f"{BINANCE_API}/api/v3/klines?" + urllib.parse.urlencode(
                {"symbol": sym, "interval": iv, "endTime": int(before) * 1000 - 1, "limit": min(limit, 1000)}), 10, "Binance")
        except SourceError:
            continue
        bars = [{"time": k[0] // 1000, "open": float(k[1]), "high": float(k[2]), "low": float(k[3]),
                 "close": float(k[4]), "volume": float(k[5])} for k in raw]
        if bars:
            return bars, len(raw) >= min(limit, 1000)
    return [], False


def _bitstamp_fetch(pair, step, end, limit):
    data = http_json(f"{BITSTAMP_API}/api/v2/ohlc/{pair}/?" + urllib.parse.urlencode(
        {"step": step, "limit": min(limit, 1000), "end": int(end) - 1}), 10, "Bitstamp")
    rows = ((data.get("data") or {}).get("ohlc")) or []
    return [{"time": int(r["timestamp"]), "open": float(r["open"]), "high": float(r["high"]), "low": float(r["low"]),
             "close": float(r["close"]), "volume": float(r["volume"])} for r in rows if int(r["timestamp"]) < end]


def bitstamp_history(inst, iv, before, limit):
    base, quote = _inst_parts(inst)
    pair = (base + ("usd" if quote in USD_LIKE else quote)).lower()
    try:
        if iv in BITSTAMP_STEP:
            bars = _bitstamp_fetch(pair, BITSTAMP_STEP[iv], before, limit)
            return bars, len(bars) >= min(limit, 1000) - 1
        if iv not in ("1w", "1M"):
            return [], False
        # week/maand: opbouwen uit dagcandles
        days, end = [], before
        need = limit * (7 if iv == "1w" else 31)
        while len(days) < need:
            chunk = _bitstamp_fetch(pair, 86400, end, 1000)
            if not chunk:
                break
            days = chunk + days
            end = chunk[0]["time"]
            if len(chunk) < 999:
                break
    except SourceError:
        return [], False
    out = {}
    for b in days:
        d = datetime.fromtimestamp(b["time"], timezone.utc)
        if iv == "1w":
            key = int((d - timedelta(days=d.weekday())).replace(hour=0, minute=0, second=0).timestamp())
        else:
            key = int(d.replace(day=1, hour=0, minute=0, second=0).timestamp())
        o = out.get(key)
        if o is None:
            out[key] = dict(b, time=key)
        else:
            o["high"] = max(o["high"], b["high"]); o["low"] = min(o["low"], b["low"])
            o["close"] = b["close"]; o["volume"] += b["volume"]
    bars = [out[k] for k in sorted(out) if k < before]
    return bars[-limit:], len(bars) > limit


def crypto_history(inst, iv, before, limit):
    """Candles van vóór 'before' uit Binance, en als die op is uit Bitstamp."""
    bars, more = binance_history(inst, iv, before, limit)
    if not more and len(bars) < limit:
        older, more = bitstamp_history(inst, iv, bars[0]["time"] if bars else before, limit - len(bars))
        bars = older + bars
    return bars, more


# Vooraf laden (met --preload erven de gunicorn-workers dit van de master).
try:
    okx_instruments()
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


def yahoo_day(sym):
    """Dagcandle van vandaag (of de laatste handelsdag) inclusief meta."""
    return cache.get(("yday", sym), 10, lambda: yahoo_chart(sym, {"range": "1d", "interval": "1d"}))


def yahoo_meta(sym):
    return yahoo_day(sym)["meta"]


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
    res = yahoo_day(sym)
    meta = res["meta"]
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


# ---------------------------------------------------------------- alpaca (aandelen, officiële API met gratis key)

ALPACA_TF = {"1m": "1Min", "3m": "3Min", "5m": "5Min", "15m": "15Min", "30m": "30Min", "1h": "1Hour", "2h": "2Hour",
             "4h": "4Hour", "6h": "6Hour", "8h": "8Hour", "12h": "12Hour", "1d": "1Day", "1w": "1Week", "1M": "1Month"}
ALPACA_INTERVALS = [i for i in INTERVAL_SEC if i in ALPACA_TF]


def alpaca(path, params=None, base=None, timeout=15, creds=None):
    key, secret, _feed = creds or alpaca_creds()
    url = f"{base or ALPACA_DATA}{path}" + (f"?{urllib.parse.urlencode(params)}" if params else "")
    return http_json(url, timeout, "Alpaca", {"APCA-API-KEY-ID": key, "APCA-API-SECRET-KEY": secret})


def feed():
    return alpaca_creds()[2]


def iso(t):
    return datetime.fromtimestamp(t, timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def from_iso(s):
    return int(datetime.fromisoformat(s.replace("Z", "+00:00")).timestamp())


def alpaca_assets():
    def load():
        rows = alpaca("/v2/assets", {"status": "active", "asset_class": "us_equity"}, base=ALPACA_TRADING, timeout=40)
        return {a["symbol"]: {"name": a.get("name") or a["symbol"], "exchange": a.get("exchange") or ""}
                for a in rows if a.get("tradable") and ID_RE.match("STOCK:" + a["symbol"])}
    return cache.get("alpaca-assets", 12 * 3600, load)


def alpaca_clock():
    return cache.get("alpaca-clock", 30, lambda: alpaca("/v2/clock", base=ALPACA_TRADING))


def alpaca_info(sym):
    a = alpaca_assets().get(sym)
    if not a:
        raise SourceError(f"Onbekend aandeel {sym}", 404)
    snap = alpaca_snapshots([sym]).get(sym) or {}
    last = ((snap.get("latestTrade") or {}).get("p")) or 10
    return {
        "id": f"STOCK:{sym}", "source": "stock", "symbol": sym, "display": sym, "name": a["name"],
        "exchange": a["exchange"], "type": "aandeel", "currency": "USD",
        "precision": 2 if last >= 1 else 4, "intervals": ALPACA_INTERVALS, "live": "poll",
        "timezone": "America/New_York",
    }


def alpaca_klines(sym, iv, end=None, since=None, limit=1000):
    params = {"timeframe": ALPACA_TF[iv], "feed": feed(), "adjustment": "split"}
    if since:
        params.update(start=iso(since), sort="asc", limit=10000)
    else:
        params.update(start="2015-01-01T00:00:00Z", sort="desc", limit=limit)
        if end:
            params["end"] = iso(end - 1)
    path = f"/v2/stocks/{urllib.parse.quote(sym, safe='')}/bars"
    sip_ok = time.time() - 20 * 60  # gratis plan: SIP mag zolang de data >15 min oud is
    if not since and end and end < sip_ok:
        params["feed"] = "sip"  # oudere pagina's: SIP gaat terug tot 2016, IEX pas tot medio 2020
    data = alpaca(path, params)
    raw = data.get("bars") or []
    more = bool(data.get("next_page_token")) or len(raw) >= limit
    if not since and not more and params["feed"] == "iex":
        # IEX is op: vul aan met SIP-historie van vóór de eerste IEX-candle.
        first = from_iso(raw[-1]["t"]) if raw else min(end or sip_ok, sip_ok)
        try:
            older = alpaca(path, {**params, "feed": "sip", "end": iso(min(first, sip_ok) - 1),
                                  "limit": limit - len(raw)})
            older = [b for b in (older.get("bars") or []) if from_iso(b["t"]) < first]
            raw += older
            more = len(older) >= limit - len(raw) + len(older)
        except SourceError:
            pass
    bars = [{"time": from_iso(b["t"]), "open": b["o"], "high": b["h"], "low": b["l"], "close": b["c"], "volume": b["v"]}
            for b in raw]
    bars.sort(key=lambda b: b["time"])
    dedup = []
    for b in bars:
        if not dedup or b["time"] > dedup[-1]["time"]:
            dedup.append(b)
    return dedup, more


def alpaca_snapshots(syms):
    key = ("asnap", ",".join(sorted(syms)))
    return cache.get(key, 4, lambda: alpaca("/v2/stocks/snapshots", {"symbols": ",".join(syms), "feed": feed()}))


def alpaca_ref(sn):
    """Slot van de vorige handelsdag. Vóór de opening is dailyBar nog die van de vorige sessie; is er dan al
    gehandeld, dan is dát slot de referentie en niet dat van een dag eerder."""
    trade, day, prev = sn.get("latestTrade") or {}, sn.get("dailyBar") or {}, sn.get("prevDailyBar") or {}
    ny = lambda b: datetime.fromtimestamp(from_iso(b["t"][:19] + "Z"), ZoneInfo("America/New_York")).date()
    if trade.get("t") and day.get("t") and ny(trade) > ny(day):
        return day.get("c")
    return prev.get("c")


def alpaca_quotes(syms):
    snaps = alpaca_snapshots(syms)
    try:
        is_open = bool(alpaca_clock().get("is_open"))
    except SourceError:
        is_open = None
    out = {}
    for sym, sn in snaps.items():
        if not sn:
            continue
        last = (sn.get("latestTrade") or {}).get("p") or (sn.get("dailyBar") or {}).get("c")
        out[f"STOCK:{sym}"] = {"last": last, "ref": alpaca_ref(sn), "open": is_open,
                               "high": (sn.get("dailyBar") or {}).get("h"), "low": (sn.get("dailyBar") or {}).get("l")}
    return out


def alpaca_search(q):
    try:
        assets = alpaca_assets()
    except SourceError:
        return []
    qu = q.upper()
    exact, starts, name = [], [], []
    for sym, a in assets.items():
        if sym == qu:
            exact.append(sym)
        elif sym.startswith(qu):
            starts.append(sym)
        elif len(q) >= 3 and q.lower() in a["name"].lower():
            name.append(sym)
    starts.sort(key=lambda s: (len(s), s))
    name.sort(key=lambda s: (len(s), s))
    return [{"id": f"STOCK:{s}", "display": s, "name": assets[s]["name"], "exchange": assets[s]["exchange"],
             "type": "aandeel"} for s in (exact + starts + name)[:15]]


# ---------------------------------------------------------------- sparcero (Europese beurzen, 15 min vertraagd, gratis key)

# achtervoegsel (zoals Yahoo) -> (MIC, naam, tijdzone, begin handel in seconden na middernacht)
SPARCERO_EXCH = {
    ".DE": ("XETR", "Xetra", "Europe/Berlin", 9 * 3600), ".F": ("XFRA", "Frankfurt", "Europe/Berlin", 8 * 3600),
    ".PA": ("XPAR", "Euronext Paris", "Europe/Paris", 9 * 3600),
    ".AS": ("XAMS", "Euronext Amsterdam", "Europe/Amsterdam", 9 * 3600),
    ".BR": ("XBRU", "Euronext Brussel", "Europe/Brussels", 9 * 3600),
    ".LS": ("XLIS", "Euronext Lissabon", "Europe/Lisbon", 8 * 3600),
    ".IR": ("XDUB", "Euronext Dublin", "Europe/Dublin", 8 * 3600),
    ".MI": ("XMIL", "Euronext Milaan", "Europe/Rome", 9 * 3600), ".OL": ("XOSL", "Oslo", "Europe/Oslo", 9 * 3600),
    ".MC": ("BMEX", "Madrid", "Europe/Madrid", 9 * 3600), ".L": ("XLON", "Londen", "Europe/London", 8 * 3600),
    ".VI": ("XWBO", "Wenen", "Europe/Vienna", 9 * 3600), ".CO": ("XCSE", "Kopenhagen", "Europe/Copenhagen", 9 * 3600),
    ".ST": ("XSTO", "Stockholm", "Europe/Stockholm", 9 * 3600), ".HE": ("XHEL", "Helsinki", "Europe/Helsinki", 10 * 3600),
}
# interval -> (interval bij Sparcero, venster per verzoek in dagen); dag en langer haalt de hele geschiedenis op
SPARCERO_IV = {"1m": ("1m", 5), "3m": ("1m", 7), "5m": ("5m", 20), "15m": ("15m", 60), "30m": ("30m", 90),
               "1h": ("1h", 200), "2h": ("1h", 400), "4h": ("1h", 700), "6h": ("1h", 700), "8h": ("1h", 700),
               "12h": ("1h", 700), "1d": ("1d", 0), "3d": ("1d", 0), "1w": ("1d", 0), "1M": ("1d", 0)}
SPARCERO_START = 1756684800  # 2025-09-01: eerder heeft geen enkele beurs data
SPARCERO_TTL = 20  # de data is toch 15 min oud


def sparcero(path, params=None, base=None, key=None, timeout=12):
    url = (base or SPARCERO_API) + path + (f"?{urllib.parse.urlencode(params)}" if params else "")
    return http_req(url, {"Authorization": f"Bearer {key or svc_creds('sparcero').get('sparcero_key', '')}",
                          "User-Agent": "CandleView/1.0"}, "Sparcero", timeout)


def sparcero_split(sym):
    base, dot, suf = sym.rpartition(".")
    return (base, dot + suf) if base and dot + suf in SPARCERO_EXCH else (sym, None)


def sparcero_for(sym):
    return sparcero_split(sym)[1] is not None and bool(svc_creds("sparcero").get("sparcero_key"))


def sparcero_inst(sym):
    """VOW3.DE -> {isin, mic, name, currency}. Verandert zelden: een dag bewaren."""
    def load():
        base, suf = sparcero_split(sym)
        mic = SPARCERO_EXCH[suf][0]
        ticker = base.replace("-", " ")  # MAERSK-B.CO heet daar MAERSK B
        data = sparcero(f"/ticker/{urllib.parse.quote(ticker, safe='')}", {"mic": mic}, base=SPARCERO_MAPPER)
        rows = [r for r in data.get("tickers") or [] if r.get("isin") and (r.get("ticker") or ticker).upper() == ticker]
        own = [r for r in rows if r.get("origin") == "exchange"]  # lijst van de beurs zelf gaat voor
        if len({r["isin"] for r in rows}) > 1 and own:
            rows = own
        if not rows:
            raise SourceError(f"Sparcero kent {sym} niet", 404)
        if len({r["isin"] for r in rows}) > 1:
            raise SourceError(f"Sparcero: {sym} is niet eenduidig", 404)
        return {"isin": rows[0]["isin"], "mic": mic, "name": rows[0].get("name") or sym,
                "currency": rows[0].get("currency") or ""}
    return cache.get(("spinst", sym), 86400, load)


def sparcero_series(insts, iv, ttl=SPARCERO_TTL, **period):
    """Candles per (mic, isin); bij meer valuta's de valuta van de notering, anders de drukste reeks."""
    pairs = ",".join(sorted({f"{i['mic']}:{i['isin']}" for i in insts}))
    params = {"pairs": pairs, "interval": iv, "fields": "o,h,l,c,v", **period}
    data = cache.get(("spcan", tuple(sorted(params.items()))), ttl, lambda: sparcero("/cgi/candles/", params))
    want = {(i["mic"], i["isin"]): i["currency"] for i in insts}
    best = {}
    for s in data.get("series") or []:
        k = (s.get("operatingVenue"), s.get("isin"))
        rank = (s.get("currency") == want.get(k), len(s.get("candles") or []))
        if k not in best or rank > best[k][0]:
            best[k] = (rank, [c for c in s.get("candles") or [] if None not in c[1:5]])
    return {k: v[1] for k, v in best.items()}


def sparcero_info(sym):
    inst = sparcero_inst(sym)
    _mic, exch, tz, _reg = SPARCERO_EXCH[sparcero_split(sym)[1]]
    last = (_safe(sparcero_quotes, [sym]) or {}).get(f"STOCK:{sym}", {}).get("last") or 10
    return {
        "id": f"STOCK:{sym}", "source": "stock", "symbol": sym, "display": sym, "name": inst["name"], "exchange": exch,
        "type": "aandeel", "currency": inst["currency"], "precision": 4 if last < 1 else 3 if last < 10 else 2,
        "intervals": YAHOO_INTERVALS, "live": "poll", "timezone": tz, "delay": 15,
    }


def sparcero_klines(sym, iv, end=None, since=None, limit=1000):
    inst = sparcero_inst(sym)
    _mic, _exch, tzname, reg = SPARCERO_EXCH[sparcero_split(sym)[1]]
    tz = ZoneInfo(tzname)
    siv, window = SPARCERO_IV[iv]
    now = time.time()
    day = lambda t: datetime.fromtimestamp(t, timezone.utc).strftime("%Y-%m-%d")

    def fetch(p1, p2):
        old = p2 < now - 2 * 86400
        period = {"from": day(p1)} if p2 >= now else {"from": day(p1), "to": day(p2)}
        rows = sparcero_series([inst], siv, 3600 if old else SPARCERO_TTL, **period).get((inst["mic"], inst["isin"]), [])
        raw = [(c[0], *c[1:5], c[5] or 0) for c in rows]
        if iv in ("1w", "1M"):
            return _calendar_bucket(raw, iv)
        return yahoo_bucket(raw, iv, tz, reg)

    if since:
        return [b for b in fetch(max(since, SPARCERO_START), now) if b["time"] >= since], True
    p2 = min(end or now, now)
    if not window:
        bars = [b for b in fetch(SPARCERO_START, now) if not end or b["time"] < end]
        return bars[-limit:], len(bars) > limit
    bars, p1 = [], p2
    for _ in range(4):
        if p2 <= SPARCERO_START:
            break
        p1 = max(p2 - window * 86400, SPARCERO_START)
        # vanaf middernacht (UTC) loopt het verzoek over hele dagen, dus geen halve candles aan de rand
        bars = [b for b in fetch(p1, p2) if not end or b["time"] < end]
        if bars:
            break
        p2 = p1
    more = p1 > SPARCERO_START
    if len(bars) > limit:
        bars, more = bars[-limit:], True
    return bars, more


def _calendar_bucket(raw, iv):
    """Dagcandles samenvoegen tot weken (vanaf maandag) of maanden."""
    out = {}
    for t, o, h, l, c, v in raw:
        d = datetime.fromtimestamp(t, timezone.utc).replace(hour=0, minute=0, second=0, microsecond=0)
        d = d - timedelta(days=d.weekday()) if iv == "1w" else d.replace(day=1)
        k = int(d.timestamp())
        b = out.get(k)
        if b is None:
            out[k] = {"time": k, "open": o, "high": h, "low": l, "close": c, "volume": v}
        else:
            b.update(high=max(b["high"], h), low=min(b["low"], l), close=c, volume=b["volume"] + v)
    return [out[k] for k in sorted(out)]


def sparcero_ref(d, t):
    """Slot van de vorige handelsdag; is de dagcandle van vandaag er nog niet, dan is dat de laatste candle."""
    if d and t and int(t) // 86400 > d[-1][0] // 86400:
        return d[-1][4]
    return d[-2][4] if len(d) > 1 else None


def sparcero_quotes(syms):
    insts = {}
    for sym in syms:
        i = _safe(sparcero_inst, sym)
        if i:
            insts[sym] = i
    if not insts:
        return {}
    days = sparcero_series(list(insts.values()), "1d", range="5d")
    pairs = ",".join(sorted({f"{i['mic']}:{i['isin']}" for i in insts.values()}))
    try:
        lasts = cache.get(("splast", pairs), SPARCERO_TTL, lambda: sparcero("/cgi/last-prices/", {"pairs": pairs}))
    except SourceError:
        lasts = {}
    out = {}
    for sym, i in insts.items():
        d = days.get((i["mic"], i["isin"])) or []
        lp = ((lasts.get(i["isin"]) or {}).get(i["mic"]) or {}).get(i["currency"]) or {}
        last = lp.get("p") or (d[-1][4] if d else None)
        if last is None:
            continue
        q = {"last": float(last), "open": hours_open(sym), "src": "sparcero"}
        if d:
            q.update(high=d[-1][2], low=d[-1][3], vol=d[-1][5])
        ref = sparcero_ref(d, lp.get("t"))
        if ref:
            q["ref"] = ref
        out[f"STOCK:{sym}"] = q
    return out


def sparcero_search(q):
    """Zoeken op ticker: VOW3.DE precies, of VOW3 op de grootste beurzen."""
    if not svc_creds("sparcero").get("sparcero_key"):
        return []
    qu = q.strip().upper().replace(" ", "-")
    syms = [qu] if sparcero_split(qu)[1] else [qu + s for s in (".DE", ".PA", ".AS", ".BR")]
    syms = [s for s in syms if len(qu) >= 2 and ID_RE.match(f"STOCK:{s}")]
    if not syms:
        return []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as ex:
        found = list(ex.map(lambda s: _safe(sparcero_inst, s), syms))
    return [{"id": f"STOCK:{s}", "display": s, "name": i["name"], "exchange": SPARCERO_EXCH[sparcero_split(s)[1]][1],
             "type": "aandeel"} for s, i in zip(syms, found) if i]


# ---------------------------------------------------------------- generic

def alpaca_for(sym):
    """Alpaca kent alleen Amerikaanse aandelen; RR.L, ASML.AS enz. gaan via Sparcero (met key) of Yahoo."""
    return use_alpaca() and "." not in sym and not sym.startswith("^")


def stock_intervals(sym=""):
    return ALPACA_INTERVALS if alpaca_for(sym) else YAHOO_INTERVALS


def stock_fn(sym, alp, spa, yah):
    return alp if alpaca_for(sym) else spa if sparcero_for(sym) else yah


def info_for(sid):
    _sid, src, sym = parse_id(sid)
    if src == "OKX":
        return okx_info(sym)
    return stock_fn(sym, alpaca_info, sparcero_info, yahoo_info)(sym)


def klines_for(sid, iv, end, since, limit):
    _sid, src, sym = parse_id(sid)
    allowed = OKX_INTERVALS if src == "OKX" else stock_intervals(sym)
    if iv not in allowed:
        fail("Interval niet beschikbaar voor deze bron")
    fn = okx_klines if src == "OKX" else stock_fn(sym, alpaca_klines, sparcero_klines, yahoo_klines)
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
    if src == "OKX" and not err and len(bars) < limit:
        # Ouder dan OKX' recente venster: Binance, dan Bitstamp; OKX-historie alleen als die het paar niet hebben.
        before = bars[0]["time"] if bars else (end or int(time.time()) + 1)
        want = limit - len(bars)
        try:
            older, more = crypto_history(sym, iv, before, want)
            if not older:
                older, more = okx_history(sym, iv, before, want)
        except SourceError:
            older, more = [], False
        if older:
            cache_store(sid, iv, older)
        bars = older + bars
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

# ---------------------------------------------------------------- accounts: Trading 212 + OKX (alleen lezen)

T212_BASE = {"live": "https://live.trading212.com", "demo": "https://demo.trading212.com"}
OKX_REGIONS = {"global": "https://www.okx.com", "eea": "https://eea.okx.com", "us": "https://us.okx.com"}
_svc = {}


def svc_creds(svc, refresh=False):
    """Opgeslagen keys van een dienst als dict (10 s gecachet per worker)."""
    keys = {"t212": T212_KEYS, "okx": OKXK_KEYS, "sparcero": SPARCERO_KEYS}[svc]
    hit = _svc.get(svc)
    if refresh or not hit or time.time() - hit[0] > 10:
        conn = connect()
        rows = {r["key"]: json.loads(r["value"]) for r in conn.execute(
            f"SELECT key, value FROM settings WHERE key IN ({','.join('?' * len(keys))})", keys)}
        conn.close()
        hit = _svc[svc] = (time.time(), rows)
    return hit[1]


def save_settings(pairs):
    conn = db()
    for k, v in pairs:
        conn.execute("INSERT INTO settings(key, value) VALUES (?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value",
                     (k, json.dumps(v)))
    conn.commit()


def hint(key):
    return (key[:4] + "…" + key[-3:]) if key and len(key) > 10 else ("•••" if key else "")


def http_req(url, headers, what, timeout=12):
    """Zoals http_json, maar met de status erbij (Trading 212/OKX geven bruikbare foutteksten)."""
    try:
        resp = session().get(url, timeout=timeout, headers={"User-Agent": UA, "Accept": "application/json", **headers})
    except requests.RequestException as e:
        raise SourceError(f"{what} onbereikbaar: {e}")
    try:
        body = resp.json()
    except ValueError:
        body = None
    if resp.status_code >= 400:
        msg = ""
        if isinstance(body, dict):
            msg = body.get("msg") or body.get("message") or body.get("code") or ""
        msg = msg or {401: "key ongeldig", 403: "key mist rechten", 429: "te veel verzoeken"}.get(resp.status_code, "")
        raise SourceError(f"{what}: HTTP {resp.status_code}{' ' + str(msg) if msg else ''}", resp.status_code if resp.status_code in (401, 403, 429) else 502)
    return body


# --- Trading 212

def t212_get(path, c):
    key, secret = c.get("t212_key", ""), c.get("t212_secret", "")
    auth = "Basic " + base64.b64encode(f"{key}:{secret}".encode()).decode() if secret else key  # zonder secret: oude key-stijl
    return http_req(T212_BASE.get(c.get("t212_env"), T212_BASE["live"]) + path, {"Authorization": auth}, "Trading 212")


T212_EXCH = {"l": ".L", "d": ".DE", "a": ".AS", "p": ".PA"}  # kleine letter achter het symbool = beurs


def t212_chart_id(ticker):
    """AAPL_US_EQ -> STOCK:AAPL, VUSAl_EQ -> STOCK:VUSA.L; onbekende beurs -> None (wel tonen, geen grafiek)."""
    t = (ticker or "").strip()
    if not t.endswith("_EQ"):
        return None
    base = t[:-3]
    if base.endswith("_US"):
        sym = base[:-3].replace("_", "-").upper()
    elif base and base[-1].islower() and base[-1] in T212_EXCH:
        sym = base[:-1].upper() + T212_EXCH[base[-1]]
    else:
        return None
    return f"STOCK:{sym}" if ID_RE.match(f"STOCK:{sym}") else None


def t212_positions(c):
    try:
        rows = t212_get("/api/v0/equity/positions", c)
        legacy = False
    except SourceError as e:
        if e.status not in (404, 502):
            raise
        rows = t212_get("/api/v0/equity/portfolio", c)  # oudere API-versie
        legacy = True
    out = []
    for r in rows or []:
        inst = r.get("instrument") or {}
        ticker = inst.get("ticker") or r.get("ticker") or ""
        qty = float(r.get("quantity") or 0)
        if not qty:
            continue
        wi = r.get("walletImpact") or {}
        pnl = wi.get("unrealizedProfitLoss") if not legacy else r.get("ppl")
        name = inst.get("name") or ticker
        sid = t212_chart_id(ticker)
        out.append({
            "broker": "t212", "ticker": ticker, "id": sid,
            "display": (sid.split(":", 1)[1] if sid else ticker.split("_")[0]), "name": name,
            "side": "short" if qty < 0 else "spot", "kind": "aandeel", "qty": abs(qty),
            "avg": r.get("averagePricePaid", r.get("averagePrice")), "price": r.get("currentPrice"),
            "ccy": inst.get("currency") or "", "pnl": pnl, "pnlCcy": wi.get("currency") or "",
            "value": wi.get("currentValue"),
        })
    return out


# --- OKX (eigen account; ondertekende verzoeken)

def okx_priv(path, c, params=None, base=None):
    q = path + (f"?{urllib.parse.urlencode(params)}" if params else "")
    now = datetime.now(timezone.utc)
    ts = now.strftime("%Y-%m-%dT%H:%M:%S.") + f"{now.microsecond // 1000:03d}Z"
    sign = base64.b64encode(hmac.new(c["okx_secret"].encode(), f"{ts}GET{q}".encode(), hashlib.sha256).digest()).decode()
    headers = {"OK-ACCESS-KEY": c["okx_key"], "OK-ACCESS-SIGN": sign, "OK-ACCESS-TIMESTAMP": ts,
               "OK-ACCESS-PASSPHRASE": c["okx_pass"]}
    if c.get("okx_demo"):
        headers["x-simulated-trading"] = "1"
    data = http_req((base or OKX_REGIONS.get(c.get("okx_region"), OKX_API)) + q, headers, "OKX")
    if str(data.get("code")) != "0":
        code = str(data.get("code"))
        raise SourceError(f"OKX: {data.get('msg') or code} (code {code})", 401 if code.startswith("501") else 502)
    return data.get("data") or []


STABLE = {"USDT", "USDC", "USD", "EUR", "DAI", "FDUSD", "TUSD", "USDG", "PYUSD"}


def _num(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return None


def okx_portfolio(c):
    insts = okx_instruments()
    bal = okx_priv("/api/v5/account/balance", c)
    pos = okx_priv("/api/v5/account/positions", c)
    out = []
    for d in (bal[0].get("details") if bal else []) or []:
        ccy, eq, usd = d.get("ccy"), _num(d.get("eq")), _num(d.get("eqUsd"))
        if not ccy or ccy in STABLE or not eq or (usd is not None and usd < 1):
            continue
        sid = next((f"OKX:{ccy}-{q}" for q in ("USDT", "USDC") if f"{ccy}-{q}" in insts), None)
        out.append({"broker": "okx", "ticker": ccy, "id": sid, "display": ccy, "name": f"{ccy} spot",
                    "side": "spot" if eq > 0 else "short", "kind": "spot", "qty": abs(eq),
                    "avg": _num(d.get("accAvgPx") or d.get("openAvgPx")), "price": None, "ccy": "USD",
                    "pnl": _num(d.get("spotUpl")), "pnlCcy": "USD", "value": usd})
    for p in pos or []:
        size = _num(p.get("pos"))
        if not size:
            continue
        inst = p.get("instId", "")
        side = p.get("posSide")
        if side not in ("long", "short"):
            side = "long" if size > 0 else "short"
        kind = {"SWAP": "perp", "FUTURES": "future", "MARGIN": "margin", "OPTION": "optie"}.get(p.get("instType"), p.get("instType", "").lower())
        lev = _num(p.get("lever"))
        out.append({"broker": "okx", "ticker": inst, "id": f"OKX:{inst}" if inst in insts else None,
                    "display": inst.replace("-SWAP", "").replace("-", "/"), "name": f"{kind}" + (f" {lev:g}x" if lev else ""),
                    "side": side, "kind": kind, "qty": abs(size), "lever": lev,
                    "avg": _num(p.get("avgPx")), "price": _num(p.get("markPx") or p.get("last")), "ccy": p.get("ccy") or "",
                    "pnl": _num(p.get("upl")), "pnlCcy": p.get("ccy") or "", "value": _num(p.get("notionalUsd")),
                    "liq": _num(p.get("liqPx"))})
    return out


def portfolio_cached(svc, fn, c):
    return cache.get(f"pf-{svc}-{hint(c.get(svc + '_key', ''))}", 15, lambda: fn(c), fail_ttl=20)


@app.get("/api/portfolio")
def api_portfolio():
    t = svc_creds("t212")
    o = svc_creds("okx")
    jobs = {}
    if t.get("t212_key"):
        jobs["t212"] = (t212_positions, t)
    if o.get("okx_key"):
        jobs["okx"] = (okx_portfolio, o)
    items, errors = [], {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as ex:
        futs = {svc: ex.submit(portfolio_cached, svc, fn, c) for svc, (fn, c) in jobs.items()}
        for svc, f in futs.items():
            try:
                items += f.result()
            except SourceError as e:
                errors[svc] = str(e)
    return jsonify(items=items, errors=errors, configured=sorted(jobs))


@app.put("/api/config/<svc>")
def config_put_svc(svc):
    data = request.get_json(silent=True) or {}
    if svc == "alpaca":
        return config_put()
    if svc == "t212":
        old = svc_creds("t212", refresh=True)
        c = {"t212_key": (data.get("key") or "").strip() or old.get("t212_key", ""),
             "t212_secret": (data.get("secret") or "").strip() or old.get("t212_secret", ""),
             "t212_env": data.get("env") if data.get("env") in T212_BASE else old.get("t212_env", "live")}
        if not c["t212_key"]:
            fail("Vul de API key in")
        try:
            n = len(t212_positions(c))
        except SourceError as e:
            fail(f"Trading 212 weigert deze key ({str(e).split(': ', 1)[-1]})", 400)
        save_settings(c.items())
        svc_creds("t212", refresh=True)
        return jsonify(ok=True, msg=f"Trading 212 werkt: {n} positie(s) gevonden")
    if svc == "sparcero":
        key = (data.get("key") or "").strip() or svc_creds("sparcero", refresh=True).get("sparcero_key", "")
        if not key:
            fail("Vul de API key in")
        if len(key) > 300 or not key.isascii() or not key.isprintable():
            fail("Dit lijkt geen geldige key")
        try:  # beide API's testen: koersen en ticker -> ISIN
            n = len(sparcero("/cgi/exchange-list/", key=key))
            sparcero("/ticker/VOW3", {"mic": "XETR"}, base=SPARCERO_MAPPER, key=key)
        except SourceError as e:
            fail(f"Sparcero weigert deze key ({str(e).split(': ', 1)[-1]})", 400)
        save_settings([("sparcero_key", key)])
        svc_creds("sparcero", refresh=True)
        cache.data.clear()
        return jsonify(ok=True, msg=f"Sparcero werkt: {n} beurzen")
    if svc == "okx":
        old = svc_creds("okx", refresh=True)
        c = {"okx_key": (data.get("key") or "").strip() or old.get("okx_key", ""),
             "okx_secret": (data.get("secret") or "").strip() or old.get("okx_secret", ""),
             "okx_pass": (data.get("passphrase") or "") or old.get("okx_pass", ""),
             "okx_demo": bool(data.get("demo")) if "demo" in data else bool(old.get("okx_demo"))}
        if not (c["okx_key"] and c["okx_secret"] and c["okx_pass"]):
            fail("Vul API key, secret en passphrase in")
        # Welke OKX-omgeving? Een EEA-account (NL) werkt alleen via eea.okx.com: proberen tot er één werkt.
        want = data.get("region") if data.get("region") in OKX_REGIONS else "auto"
        tries = [want] if want != "auto" else ["eea", "global", "us"]
        errs = []
        for region in tries:
            try:
                okx_priv("/api/v5/account/balance", c, base=OKX_REGIONS[region])
                c["okx_region"] = region
                break
            except SourceError as e:
                errs.append(f"{region.upper()}: {str(e).split(': ', 1)[-1]}")
        else:
            fail("OKX weigert deze key. " + " · ".join(errs), 400)
        try:
            n = len(okx_portfolio(c))
        except SourceError as e:
            fail(f"OKX-key werkt, maar posities lezen lukt niet: {e}", 400)
        save_settings(c.items())
        svc_creds("okx", refresh=True)
        return jsonify(ok=True, msg=f"OKX ({c['okx_region'].upper()}) werkt: {n} positie(s)/saldo('s) gevonden")
    abort(404)


@app.delete("/api/config/<svc>")
def config_delete_svc(svc):
    keys = {"alpaca": ALPACA_KEYS, "t212": T212_KEYS, "okx": OKXK_KEYS, "sparcero": SPARCERO_KEYS}.get(svc)
    if not keys:
        abort(404)
    conn = db()
    conn.execute(f"DELETE FROM settings WHERE key IN ({','.join('?' * len(keys))})", keys)
    conn.commit()
    if svc == "alpaca":
        alpaca_creds(refresh=True)
    else:
        svc_creds(svc, refresh=True)
    cache.data.clear()
    return config_get()


@app.get("/")
def index():
    return render_template("index.html", ws_base=OKX_WS)


@app.get("/healthz")
def healthz():
    return "ok"


# ---------------------------------------------------------------- api

@app.get("/api/search")
def api_search():
    q = re.sub(r"[^A-Za-z0-9.^=\- ]", "", request.args.get("q", "")).strip()[:30]
    if not q:
        return jsonify([])
    qn = q.upper().replace(" ", "").replace("-", "").replace("/", "")
    crypto_exact, crypto = [], []
    try:
        insts = okx_instruments()
    except SourceError:
        insts = {}
    quote_rank = {"USDC": 0, "USDT": 1, "EUR": 2, "BTC": 3, "ETH": 4}
    want_perp = "PERP" in qn or "SWAP" in qn
    qn = qn.replace("PERP", "").replace("SWAP", "")
    for inst, s_ in insts.items():
        flat = s_["base"] + s_["quote"]
        if flat == qn:
            crypto_exact.append((inst, s_))
        elif flat.startswith(qn) or s_["base"] == qn:
            crypto.append((inst, s_))
    rank = lambda x: (x[1]["base"] != qn, (x[1]["type"] == "SWAP") != want_perp, quote_rank.get(x[1]["quote"], 9), x[0])
    crypto_exact.sort(key=rank)
    crypto.sort(key=rank)

    def c(inst, s_):
        perp = s_["type"] == "SWAP"
        return {"id": f"OKX:{inst}", "display": f"{s_['base']}/{s_['quote']}" + (" perp" if perp else ""),
                "name": f"{s_['base']} / {s_['quote']}" + (" perpetual swap" if perp else " spot"),
                "exchange": "OKX", "type": "perp" if perp else "crypto"}

    stocks = (alpaca_search(q) if use_alpaca() else yahoo_search(q))
    have = {s["id"] for s in stocks}
    stocks += [s for s in sparcero_search(q) if s["id"] not in have]
    stock_exact = [s for s in stocks if s["display"].upper() in (qn, q.strip().upper())]
    stock_rest = [s for s in stocks if s not in stock_exact]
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
    bsyms = [i.split(":", 1)[1] for i in ids if i.startswith("OKX:")]
    ssyms = [i.split(":", 1)[1] for i in ids if i.startswith("STOCK:")]
    asyms = [x for x in ssyms if alpaca_for(x)]
    esyms = [x for x in ssyms if x not in asyms and sparcero_for(x)]
    ysyms = [x for x in ssyms if x not in asyms and x not in esyms]
    if bsyms:
        try:
            out.update(okx_quotes(bsyms))
        except SourceError:
            pass
    if asyms:
        try:
            out.update(alpaca_quotes(asyms))
        except SourceError:
            pass
    if esyms:
        try:
            out.update(sparcero_quotes(esyms))
        except SourceError:
            pass
    if ysyms:
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
            for sym, res in zip(ysyms, ex.map(lambda s: _safe(yahoo_quote, s), ysyms)):
                if res:
                    out[f"STOCK:{sym}"] = res
    for sym in ssyms:  # geen (of geen bruikbare) koers, bv. Yahoo 429: open/dicht uit de beursuren
        q = out.setdefault(f"STOCK:{sym}", {})
        if q.get("open") is None:
            q["open"] = hours_open(sym)
    return jsonify(out)


# Gewone handelsuren per beurs (achtervoegsel zoals Yahoo); feestdagen niet meegerekend.
EXCH_HOURS = {
    "": ("America/New_York", (9, 30), (16, 0)), ".L": ("Europe/London", (8, 0), (16, 30)),
    ".DE": ("Europe/Berlin", (9, 0), (17, 30)), ".F": ("Europe/Berlin", (8, 0), (22, 0)),
    ".PA": ("Europe/Paris", (9, 0), (17, 30)), ".AS": ("Europe/Amsterdam", (9, 0), (17, 30)),
    ".BR": ("Europe/Brussels", (9, 0), (17, 30)), ".MI": ("Europe/Rome", (9, 0), (17, 30)),
    ".MC": ("Europe/Madrid", (9, 0), (17, 30)), ".SW": ("Europe/Zurich", (9, 0), (17, 30)),
    ".TO": ("America/Toronto", (9, 30), (16, 0)), ".VI": ("Europe/Vienna", (9, 0), (17, 30)),
    ".LS": ("Europe/Lisbon", (8, 0), (16, 30)), ".IR": ("Europe/Dublin", (8, 0), (16, 30)),
    ".OL": ("Europe/Oslo", (9, 0), (16, 20)), ".CO": ("Europe/Copenhagen", (9, 0), (17, 0)),
    ".ST": ("Europe/Stockholm", (9, 0), (17, 30)), ".HE": ("Europe/Helsinki", (10, 0), (18, 30)),
}


def hours_open(sym):
    suf = "" if sym.startswith("^") or "." not in sym else sym[sym.rindex("."):]
    h = EXCH_HOURS.get(suf)
    if not h:
        return None
    now = datetime.now(ZoneInfo(h[0]))
    if now.weekday() >= 5:
        return False
    return h[1] <= (now.hour, now.minute) < h[2]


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
        if r["key"] in SECRET_KEYS:
            continue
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
        if isinstance(k, str) and 0 < len(k) <= 64 and k != "initialized" and k not in SECRET_KEYS:
            conn.execute("INSERT INTO settings(key, value) VALUES (?,?) "
                         "ON CONFLICT(key) DO UPDATE SET value=excluded.value", (k, json.dumps(v)))
    conn.commit()
    return jsonify(ok=True)


@app.get("/api/config")
def config_get():
    key, secret, fd = alpaca_creds(refresh=True)
    t, o = svc_creds("t212", refresh=True), svc_creds("okx", refresh=True)
    sp = svc_creds("sparcero", refresh=True).get("sparcero_key", "")
    stored = {r["key"] for r in db().execute("SELECT key FROM settings WHERE key IN (?,?,?)", ALPACA_KEYS)}
    return jsonify(
        stocks="alpaca" if key and secret else "yahoo",
        alpaca={"configured": bool(key and secret), "key_hint": (key[:4] + "…" + key[-3:]) if key else "",
                "feed": fd, "source": "web" if "alpaca_key_id" in stored else ("env" if key else "")},
        sparcero={"configured": bool(sp), "key_hint": hint(sp)},
        t212={"configured": bool(t.get("t212_key")), "key_hint": hint(t.get("t212_key", "")),
              "has_secret": bool(t.get("t212_secret")), "env": t.get("t212_env", "live")},
        okx={"configured": bool(o.get("okx_key")), "key_hint": hint(o.get("okx_key", "")),
             "region": o.get("okx_region", ""), "demo": bool(o.get("okx_demo"))},
    )


@app.put("/api/config")
def config_put():
    data = request.get_json(silent=True) or {}
    old_key, old_secret, old_feed = alpaca_creds(refresh=True)
    key = (data.get("alpaca_key_id") or "").strip() or old_key
    secret = (data.get("alpaca_secret") or "").strip() or old_secret
    fd = data.get("alpaca_feed") if data.get("alpaca_feed") in ("iex", "sip") else old_feed
    if not key or not secret:
        fail("Vul zowel de Key ID als het Secret in")
    if len(key) > 100 or len(secret) > 200:
        fail("Key te lang")
    # eerst testen, dan pas opslaan
    try:
        clock = alpaca("/v2/clock", base=ALPACA_TRADING, creds=(key, secret, fd), timeout=10)
        alpaca("/v2/stocks/snapshots", {"symbols": "AAPL", "feed": fd}, creds=(key, secret, fd), timeout=10)
    except SourceError as e:
        fail(f"Alpaca weigert deze keys: {e}", 400)
    conn = db()
    for k, v in (("alpaca_key_id", key), ("alpaca_secret", secret), ("alpaca_feed", fd)):
        conn.execute("INSERT INTO settings(key, value) VALUES (?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value",
                     (k, json.dumps(v)))
    conn.commit()
    alpaca_creds(refresh=True)
    cache.data.clear()
    return jsonify(ok=True, market_open=bool(clock.get("is_open")))


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=8000, debug=True)
