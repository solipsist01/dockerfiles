/* CandleView frontend. Grafiek: TradingView Lightweight Charts (Apache 2.0); tekenlaag, watchlist en live data: eigen code. */
(() => {
'use strict';

const LWC = window.LightweightCharts;
const $ = (s, el = document) => el.querySelector(s);
const $$ = (s, el = document) => [...el.querySelectorAll(s)];

const UP = '#2ebd85', DOWN = '#f6465d', ACCENT = '#f0b429';
const IV_SEC = { '1s': 1, '1m': 60, '3m': 180, '5m': 300, '15m': 900, '30m': 1800, '1h': 3600, '2h': 7200, '4h': 14400,
  '6h': 21600, '8h': 28800, '12h': 43200, '1d': 86400, '3d': 259200, '1w': 604800, '1M': 2592000 };
const IV_LABEL = { '1d': '1D', '3d': '3D', '1w': '1W', '1M': '1M' };
const FAV_IV = ['1m', '5m', '15m', '30m', '1h', '4h', '1d', '1w'];
const FIB_LEVELS = [
  [0, '#8a93a6'], [0.236, '#f6465d'], [0.382, '#ff9f1a'], [0.5, '#2ebd85'], [0.618, '#14b8a6'],
  [0.786, '#22b8e6'], [1, '#8a93a6'], [1.618, '#4c8dff'], [2.618, '#f6465d'],
];
const COLORS = ['#f0b429', '#4c8dff', '#2ebd85', '#f6465d', '#b37feb', '#e6e9ef'];
const INDICATORS = [
  { key: 'vol', name: 'Volume' },
  { key: 'ema21', name: 'EMA 21', type: 'ema', len: 21, color: '#f0b429' },
  { key: 'ema50', name: 'EMA 50', type: 'ema', len: 50, color: '#4c8dff' },
  { key: 'ema200', name: 'EMA 200', type: 'ema', len: 200, color: '#b37feb' },
  { key: 'sma20', name: 'SMA 20', type: 'sma', len: 20, color: '#22b8e6' },
];

// kleuren van de grafiek en tekenlaag; de rest van de pagina volgt de CSS-variabelen
const THEMES = {
  dark: { bg: '#0b0e14', text: '#7c8699', grid: 'rgba(42, 50, 66, 0.32)', border: '#1f2633', cross: 'rgba(160, 170, 190, 0.45)', crossBg: '#2a3242',
    chip: 'rgba(11,14,20,0.82)', onColor: '#0b0e14', entry: '#8a93a6', entryHi: '#c9d1de', tint: {} },
  light: { bg: '#ffffff', text: '#566074', grid: 'rgba(120, 135, 160, 0.18)', border: '#dfe3ea', cross: 'rgba(70, 82, 105, 0.55)', crossBg: '#3a4458',
    chip: 'rgba(255,255,255,0.88)', onColor: '#ffffff', entry: '#6b7487', entryHi: '#171c26',
    // zelfde kleur, maar donker genoeg op wit; opgeslagen tekeningen houden hun eigen kleur
    tint: { '#f0b429': '#a86c00', '#4c8dff': '#2563d9', '#2ebd85': '#0a8a5e', '#f6465d': '#d42843', '#b37feb': '#8544cf', '#e6e9ef': '#2a3242',
      '#22b8e6': '#0b7fa6', '#ff9f1a': '#b85f00', '#14b8a6': '#0b8074', '#8a93a6': '#5f6980' } },
};
let THEME = document.documentElement.dataset.theme === 'light' ? 'light' : 'dark';
const T = () => THEMES[THEME];
const tint = c => T().tint[c] || c;

const mouse = { x: -1, y: -1, in: false };
const S = {
  info: null, iv: '1h', bars: [], more: true, loadingOlder: false, token: 0,
  settings: {}, watch: [], quotes: {},
  drawings: [], sel: null, tool: 'cursor', draft: null, drag: null, hover: null,
  magnet: false, hide: false, autoIv: true, history: [], inds: { vol: true, ema21: true, ema50: true, ema200: false, sma20: false },
};

// ------------------------------------------------------------------ helpers

async function api(path, opts = {}) {
  const init = { method: opts.method || 'GET', headers: {} };
  if (opts.body !== undefined) { init.body = JSON.stringify(opts.body); init.headers['Content-Type'] = 'application/json'; }
  const r = await fetch(path, init);
  let data = null;
  try { data = await r.json(); } catch (_) { /* leeg */ }
  if (!r.ok) throw new Error((data && data.error) || `HTTP ${r.status}`);
  return data;
}

let toastTimer;
function toast(msg, err = false) {
  const t = $('#toast');
  t.textContent = msg; t.classList.toggle('err', err); t.classList.remove('hidden');
  clearTimeout(toastTimer); toastTimer = setTimeout(() => t.classList.add('hidden'), err ? 5000 : 2500);
}

const nfCache = {};
function fmt(n, p) {
  if (n == null || !isFinite(n)) return '—';
  const k = p;
  nfCache[k] = nfCache[k] || new Intl.NumberFormat('nl-NL', { minimumFractionDigits: p, maximumFractionDigits: p });
  return nfCache[k].format(n);
}
const prec = () => (S.info ? S.info.precision : 2);
const fmtP = n => fmt(n, prec());
function autoPrec(n) { const a = Math.abs(n); return a >= 1000 ? 2 : a >= 1 ? Math.min(4, Math.max(2, 2)) : a >= 0.01 ? 4 : 6; }
const compact = new Intl.NumberFormat('nl-NL', { notation: 'compact', maximumFractionDigits: 2 });
function fmtVol(v) { return v == null ? '—' : compact.format(v); }
function pct(a, b) { return b ? (a - b) / b * 100 : 0; }
function fmtPct(x) { return (x >= 0 ? '+' : '') + fmt(x, 2) + '%'; }
function debounce(fn, ms) { let t; return (...a) => { clearTimeout(t); t = setTimeout(() => fn(...a), ms); }; }
const uid = () => Math.random().toString(36).slice(2, 10);
const ivSec = () => IV_SEC[S.iv];

const dtf = {};
function dfmt(opts) { const k = JSON.stringify(opts); return dtf[k] || (dtf[k] = new Intl.DateTimeFormat('nl-NL', opts)); }
function fmtTime(t) {
  const d = new Date(t * 1000);
  if (ivSec() >= 86400) return dfmt({ weekday: 'short', day: 'numeric', month: 'short', year: '2-digit' }).format(d);
  if (ivSec() < 60) return dfmt({ weekday: 'short', day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit', second: '2-digit' }).format(d);
  return dfmt({ weekday: 'short', day: 'numeric', month: 'short', year: '2-digit', hour: '2-digit', minute: '2-digit' }).format(d);
}
function tickFmt(t, type) {
  const d = new Date(t * 1000);
  switch (type) {
    case 0: return String(d.getFullYear());
    case 1: return dfmt({ month: 'short' }).format(d).replace('.', '');
    case 2: return dfmt({ day: 'numeric', month: 'short' }).format(d).replace('.', '');
    case 3: return dfmt({ hour: '2-digit', minute: '2-digit' }).format(d);
    default: return dfmt({ hour: '2-digit', minute: '2-digit', second: '2-digit' }).format(d);
  }
}
function fmtDur(sec) {
  const d = Math.floor(sec / 86400), h = Math.floor(sec % 86400 / 3600), m = Math.floor(sec % 3600 / 60);
  if (d) return `${d}d ${h}u`;
  if (h) return `${h}u ${m}m`;
  return `${m}m`;
}
function hueOf(s) { let h = 0; for (const c of s) h = (h * 31 + c.charCodeAt(0)) % 360; return h; }

// ------------------------------------------------------------------ chart

const chartEl = $('#chart');
const chart = LWC.createChart(chartEl, {
  autoSize: true,
  layout: { background: { type: 'solid', color: T().bg }, textColor: T().text, fontSize: 11.5,
    fontFamily: 'Inter, ui-sans-serif, system-ui, -apple-system, Segoe UI, Roboto, sans-serif', attributionLogo: false },
  grid: { vertLines: { color: T().grid }, horzLines: { color: T().grid } },
  crosshair: {
    mode: LWC.CrosshairMode.Normal,
    vertLine: { color: T().cross, labelBackgroundColor: T().crossBg, width: 1, style: 3 },
    horzLine: { color: T().cross, labelBackgroundColor: T().crossBg, width: 1, style: 3 },
  },
  rightPriceScale: { borderColor: T().border, scaleMargins: { top: 0.1, bottom: 0.2 } },
  timeScale: { borderColor: T().border, timeVisible: true, secondsVisible: false, rightOffset: 12, barSpacing: 8,
    minBarSpacing: 0.15, tickMarkFormatter: tickFmt },
  localization: { locale: 'nl-NL', timeFormatter: fmtTime },
  kineticScroll: { mouse: false, touch: true },
  // muiswiel doen we zelf: altijd zoomen rond de candle onder de muis
  handleScale: { mouseWheel: false, pinch: true, axisPressedMouseMove: true },
  handleScroll: { mouseWheel: false, pressedMouseMove: true, horzTouchDrag: true, vertTouchDrag: true }, // vertTouchDrag ook nodig voor slepen op de prijsas
});
const candles = chart.addSeries(LWC.CandlestickSeries, {
  upColor: UP, downColor: DOWN, borderUpColor: UP, borderDownColor: DOWN, wickUpColor: UP, wickDownColor: DOWN,
  priceLineStyle: 2,
});
const volume = chart.addSeries(LWC.HistogramSeries, {
  priceScaleId: 'vol', priceFormat: { type: 'volume' }, lastValueVisible: false, priceLineVisible: false,
});
chart.priceScale('vol').applyOptions({ scaleMargins: { top: 0.84, bottom: 0 } });
const lines = {};
for (const ind of INDICATORS.filter(i => i.type)) {
  lines[ind.key] = chart.addSeries(LWC.LineSeries, {
    color: tint(ind.color), lineWidth: 1, priceLineVisible: false, lastValueVisible: false,
    crosshairMarkerVisible: false, visible: false,
  });
}
let indValues = {};

let dirtyFrom = -1;
const ohlc = b => ({ time: b.time, open: b.open, high: b.high, low: b.low, close: b.close });
const volBar = b => ({ time: b.time, value: b.volume, color: b.close >= b.open ? 'rgba(46,189,133,0.32)' : 'rgba(246,70,93,0.32)' });

function computeInd(ind) {
  const out = new Array(S.bars.length);
  const n = ind.len;
  if (ind.type === 'ema') {
    const k = 2 / (n + 1); let e = null, sum = 0;
    S.bars.forEach((b, i) => {
      if (i < n) { sum += b.close; if (i === n - 1) e = sum / n; } else e = b.close * k + e * (1 - k);
      out[i] = e;
    });
  } else {
    let sum = 0;
    S.bars.forEach((b, i) => { sum += b.close; if (i >= n) sum -= S.bars[i - n].close; out[i] = i >= n - 1 ? sum / n : null; });
  }
  return out;
}
function indPoint(ind, i) {
  const arr = indValues[ind.key];
  const b = S.bars[i];
  if (ind.type === 'ema') {
    const n = ind.len, k = 2 / (n + 1);
    if (i < n - 1) arr[i] = null;
    else if (i === n - 1) { let s = 0; for (let j = 0; j < n; j++) s += S.bars[j].close; arr[i] = s / n; }
    else arr[i] = b.close * k + arr[i - 1] * (1 - k);
  } else {
    if (i < ind.len - 1) arr[i] = null;
    else { let s = 0; for (let j = i - ind.len + 1; j <= i; j++) s += S.bars[j].close; arr[i] = s / ind.len; }
  }
  return arr[i] == null ? { time: b.time } : { time: b.time, value: arr[i] };
}

function setAllData(keepRange) {
  const range = keepRange ? curRange() : null;
  dirtyFrom = -1; // alles wordt hieronder opnieuw gezet; oude indexen kloppen niet meer na vooraan toevoegen
  // LWC eist oplopende, unieke tijden; anders raakt de grafiek blijvend in de war.
  for (let i = 1; i < S.bars.length; i++) if (S.bars[i].time <= S.bars[i - 1].time) {
    console.warn('candles niet op volgorde, gesorteerd');
    const m = new Map(); for (const b of S.bars) m.set(b.time, b);
    S.bars = [...m.values()].sort((a, b) => a.time - b.time); break;
  }
  candles.setData(S.bars.map(ohlc)); // kopieën: de grafiek mag onze objecten niet aanpassen
  volume.setData(S.inds.vol ? S.bars.map(volBar) : []);
  for (const ind of INDICATORS.filter(i => i.type)) {
    const on = !!S.inds[ind.key];
    lines[ind.key].applyOptions({ visible: on });
    if (on) {
      indValues[ind.key] = computeInd(ind);
      lines[ind.key].setData(S.bars.map((b, i) => indValues[ind.key][i] == null ? { time: b.time } : { time: b.time, value: indValues[ind.key][i] }));
    } else { lines[ind.key].setData([]); delete indValues[ind.key]; }
  }
  if (range && keepRange.shift != null) setRangeStable(range.from + keepRange.shift, range.to + keepRange.shift);
  renderLegend();
  needDraw = true;
}

// ---------------------------------------------------------------- live updates

// Ontbreken er candles tussen de laatste en de nieuwe (standby, verbinding weg)? Dan niet aanplakken maar opnieuw ophalen,
// anders tekent de nieuwe candle direct naast de oude, alsof er niets gebeurd is.
// Max één keer per minuut: bij een stil paar (1m zonder trades) is een gat gewoon echt en tekenen we door.
function hasGap(t, last) { return S.info && S.info.live === 'ws' && S.iv !== '1M' && t >= last.time + 2 * ivSec() && Date.now() - resyncAt > 60000; }
function applyBar(bar) {
  const n = S.bars.length;
  if (!n || S.resyncing) return;
  const last = S.bars[n - 1];
  if (hasGap(bar.time, last)) { resync('gat in live candles'); return; }
  if (bar.time === last.time) { S.bars[n - 1] = bar; markDirty(n - 1); }
  else if (bar.time > last.time) { S.bars.push(bar); markDirty(n); }
  else {
    const i = findBar(bar.time);
    if (i >= 0 && S.bars[i].time === bar.time) { S.bars[i] = bar; markDirty(i); }
  }
}
function markDirty(i) { dirtyFrom = dirtyFrom < 0 ? i : Math.min(dirtyFrom, i); }
function flushLive() {
  if (dirtyFrom < 0) return;
  const from = dirtyFrom; dirtyFrom = -1;
  try {
    for (let i = from; i < S.bars.length; i++) {
      const b = S.bars[i];
      candles.update(ohlc(b));
      if (S.inds.vol) volume.update(volBar(b));
      for (const ind of INDICATORS.filter(x => x.type && S.inds[x.key])) lines[ind.key].update(indPoint(ind, i));
    }
  } catch (e) { setAllData(); }
  if (hoverBar == null) renderLegend();
  renderQuoteHead();
}
function onTrade(price, qty, tSec) {
  const n = S.bars.length;
  if (!n || S.resyncing) return;
  const last = S.bars[n - 1];
  const sec = ivSec();
  if (tSec < last.time) return;
  if (hasGap(tSec, last)) { resync('gat in trades'); return; }
  if (S.iv === '1M' || tSec < last.time + sec) {
    last.close = price; if (price > last.high) last.high = price; if (price < last.low) last.low = price;
    last.volume += qty; markDirty(n - 1);
  } else {
    const t = last.time + Math.floor((tSec - last.time) / sec) * sec;
    S.bars.push({ time: t, open: price, high: price, low: price, close: price, volume: qty }); markDirty(n);
  }
}

const live = { socks: [], timer: null, retry: 0, key: '', inst: null, channel: null };
function setLiveState(cls, text) { const el = $('#liveState'); el.className = 'live ' + cls; $('span', el).textContent = text; }

// OKX-websocket met abonnementen en ping (OKX sluit na 30 s stilte).
function okxSocket(path, args, onData, onOpen, onClose) {
  const ws = new WebSocket(`${CV.wsBase}/ws/v5/${path}`);
  let ping = null;
  ws.onopen = () => {
    ws.send(JSON.stringify({ op: 'subscribe', args }));
    ping = setInterval(() => { if (ws.readyState === 1) ws.send('ping'); }, 20000);
    onOpen && onOpen();
  };
  ws.onmessage = ev => {
    if (ev.data === 'pong') return;
    const m = JSON.parse(ev.data);
    if (m.data && m.arg) onData(m.arg, m.data);
  };
  ws.onclose = () => { clearInterval(ping); onClose && onClose(); };
  ws.onerror = () => {};
  return ws;
}
function closeSock(ws) { if (!ws) return; ws.onclose = null; ws.onmessage = null; try { ws.close(); } catch (_) { /* al dicht */ } }

// Websockets blijven open zolang we op hetzelfde instrument zitten; bij een ander interval wisselen we alleen
// het candle-abonnement (OKX staat maar een paar nieuwe verbindingen per seconde toe).
function closeLiveSockets() { live.socks.forEach(closeSock); live.socks = []; live.inst = null; live.channel = null; }
function stopLive(keepSockets) {
  live.key = '';
  clearTimeout(live.timer); live.timer = null;
  if (!keepSockets) closeLiveSockets();
}
function startLive() {
  stopLive(true);
  const info = S.info; if (!info) return;
  const key = `${info.id}|${S.iv}|${S.token}`;
  live.key = key;
  if (info.live === 'ws') connectWs(key, false);
  else { closeLiveSockets(); if (info.live === 'poll') pollLoop(key); else setLiveState('', 'geen live'); }
}
function connectWs(key, catchUp) {
  const inst = S.info.instId, perp = inst.endsWith('-SWAP');
  const channel = 'candle' + S.info.barMap[S.iv];
  const [cws, tws] = live.socks;
  if (live.inst === inst && cws && tws && cws.readyState <= 1 && tws.readyState <= 1) {
    if (live.channel !== channel) {
      if (cws.readyState === 1) {
        if (live.channel) cws.send(JSON.stringify({ op: 'unsubscribe', args: [{ channel: live.channel, instId: inst }] }));
        cws.send(JSON.stringify({ op: 'subscribe', args: [{ channel, instId: inst }] }));
      }
      live.channel = channel; // bij een socket die nog verbindt abonneert onopen op live.channel
    }
    if (cws.readyState === 1 && tws.readyState === 1) setLiveState('on', 'live');
    return;
  }
  closeLiveSockets();
  live.inst = inst; live.channel = channel;
  setLiveState('wait', 'verbinden…');
  let opened = 0, failed = false;
  const onOpen = async () => {
    if (++opened < 2 || live.inst !== inst) return;
    live.retry = 0; setLiveState('on', 'live');
    if (catchUp && live.key) await catchUpBars(live.key);
  };
  const onClose = () => {
    if (failed || live.inst !== inst) return;
    failed = true;
    closeLiveSockets();
    setLiveState('off', 'opnieuw verbinden…');
    live.retry = Math.min(live.retry + 1, 6);
    const k = live.key;
    live.timer = setTimeout(() => { if (live.key && live.key === k) connectWs(k, true); }, 1000 * live.retry);
  };
  const mk = (path, firstArgs, onMsg) => {
    const ws = new WebSocket(`${CV.wsBase}/ws/v5/${path}`);
    let ping = null;
    ws.onopen = () => {
      ws.send(JSON.stringify({ op: 'subscribe', args: firstArgs() }));
      ping = setInterval(() => { if (ws.readyState === 1) ws.send('ping'); }, 20000);
      onOpen();
    };
    ws.onmessage = ev => { if (ev.data === 'pong') return; const m = JSON.parse(ev.data); if (m.data && m.arg) onMsg(m.arg, m.data); };
    ws.onclose = () => { clearInterval(ping); onClose(); };
    ws.onerror = () => {};
    return ws;
  };
  const candleWs = mk('business', () => [{ channel: live.channel, instId: inst }], (arg, data) => {
    if (!live.key || arg.channel !== live.channel || arg.instId !== inst) return; // oud abonnement
    for (const r of data) applyBar({ time: Math.floor(+r[0] / 1000), open: +r[1], high: +r[2], low: +r[3], close: +r[4], volume: +(perp ? r[6] : r[5]) });
  });
  const tradeWs = mk('public', () => [{ channel: 'trades', instId: inst }], (arg, data) => {
    if (!live.key || arg.instId !== inst) return;
    for (const t of data) onTrade(+t.px, perp ? 0 : +t.sz, Math.floor(+t.ts / 1000));
  });
  live.socks = [candleWs, tradeWs];
}
async function catchUpBars(key) {
  if (!S.bars.length) return;
  try {
    const r = await api(`/api/klines?id=${encodeURIComponent(S.info.id)}&interval=${S.iv}&since=${S.bars[S.bars.length - 1].time}`);
    if (live.key !== key) return;
    r.bars.forEach(applyBar);
  } catch (_) { /* volgende keer */ }
}
function pollLoop(key) {
  const tick = async () => {
    if (live.key !== key) return;
    let delay = 5000;
    if (document.hidden) delay = 20000;
    else {
      try {
        await catchUpBars(key);
        const q = S.quotes[S.info.id];
        if (q && q.open === false) { delay = 60000; setLiveState('poll', 'beurs dicht'); }
        else if (S.info.delay) { delay = 20000; setLiveState('poll', `${S.info.delay} min vertraagd`); }
        else setLiveState('poll', 'elke 5 s');
      } catch (_) { setLiveState('off', 'fout'); }
    }
    if (live.key === key) live.timer = setTimeout(tick, delay);
  };
  setLiveState('poll', S.info && S.info.delay ? `${S.info.delay} min vertraagd` : 'elke 5 s');
  live.timer = setTimeout(tick, 5000);
}
document.addEventListener('visibilitychange', () => {
  if (!document.hidden && S.info && S.info.live === 'poll' && live.key) { clearTimeout(live.timer); pollLoop(live.key); }
});

// ---------------------------------------------------------------- loading

function showMsg(html) { const m = $('#chartMsg'); if (html) { m.innerHTML = html; m.classList.remove('hidden'); } else m.classList.add('hidden'); }

// Candles per symbool+interval in het geheugen: terugwisselen is direct, alleen het nieuwste stuk wordt bijgehaald.
const barCache = new Map(), infoCache = new Map();
function cachePut(id, iv, bars, more) {
  const k = id + '|' + iv; barCache.delete(k);
  barCache.set(k, { bars, more, at: Date.now() });
  while (barCache.size > 48) barCache.delete(barCache.keys().next().value);
}
function rememberCurrent() { if (S.info && S.bars.length) cachePut(S.info.id, S.iv, S.bars, S.more); }
async function getInfo(id) {
  const c = infoCache.get(id);
  if (c && Date.now() - c.at < 10 * 60 * 1000) return c.info;
  const info = await api(`/api/info?id=${encodeURIComponent(id)}`);
  infoCache.set(id, { info, at: Date.now() });
  return info;
}

async function loadSymbol(id, iv, opts = {}) {
  const token = ++S.token;
  rememberCurrent();
  stopLive(true);
  let info;
  if (!infoCache.has(id)) showMsg('<span class="spinner"></span>Laden…');
  try { info = await getInfo(id); }
  catch (e) { if (token === S.token) { showMsg(''); toast(`${id}: ${e.message}`, true); } return; }
  if (token !== S.token) return;
  if (!info.intervals.includes(iv)) iv = info.intervals.includes('1h') ? '1h' : info.intervals[0];
  const changedSym = !S.info || S.info.id !== info.id;
  S.info = info; S.iv = iv;
  candles.applyOptions({ priceFormat: { type: 'price', precision: info.precision, minMove: Math.pow(10, -info.precision) } });
  chart.applyOptions({ timeScale: { secondsVisible: iv === '1s' } });
  renderHeader();
  if (changedSym) {
    S.sel = null; S.history = [];
    S.drawings = [];
    api(`/api/drawings?id=${encodeURIComponent(id)}`).then(d => { if (token === S.token || (S.info && S.info.id === id)) { S.drawings = d; needDraw = true; } }).catch(() => {});
  }
  const cached = barCache.get(id + '|' + iv);
  // vers genoeg om alleen bij te werken? (catch-up levert max ~300 candles)
  const fresh = cached && (Date.now() - cached.at) / 1000 < IV_SEC[iv] * 250;
  let res = null, bars, more;
  if (cached) {
    bars = cached.bars; more = cached.more;
  } else {
    if (!opts.anchor) showMsg('<span class="spinner"></span>Laden…');
    try { res = await api(`/api/klines?id=${encodeURIComponent(id)}&interval=${iv}&limit=1000`); }
    catch (e) {
      if (token !== S.token) return;
      S.bars = []; setAllData(); showMsg(`Kon data niet laden: ${escapeHtml(e.message)}`); return;
    }
    if (token !== S.token) return;
    bars = res.bars; more = res.more;
  }
  // Bij auto-zoom: eerst de historie ophalen die links in beeld komt, dan pas in één keer tonen.
  if (opts.anchor && bars.length) {
    const leftT = opts.anchor.t - (opts.anchor.x / opts.anchor.sp) * IV_SEC[iv];
    for (let i = 0; i < 6 && bars[0].time > leftT && more; i++) {
      try {
        const r = await api(`/api/klines?id=${encodeURIComponent(id)}&interval=${iv}&end=${bars[0].time}&limit=1000`);
        if (token !== S.token) return;
        const older = r.bars.filter(b => b.time < bars[0].time);
        more = r.more && older.length > 0;
        bars = older.concat(bars);
      } catch (_) { break; }
    }
  }
  S.bars = bars; S.more = more;
  S.loadingOlder = true; // geen automatisch bijladen zolang we de view nog neerzetten
  setAllData();
  if (changedSym || !opts.keepView) chart.priceScale('right').applyOptions({ autoScale: true }); // auto-zoom houdt je eigen prijsbereik
  renderAutoScale();
  if (opts.anchor && S.bars.length) await applyAnchor(token, opts.anchor);
  else if (changedSym || !opts.keepView) chart.timeScale().scrollToRealTime();
  if (token !== S.token) return;
  S.loadingOlder = false;
  { const r = curRange(); if (r && r.from < 80) loadOlder(); }
  showMsg(S.bars.length ? '' : 'Geen data voor dit interval');
  if (res && res.cached) toast('Bron onbereikbaar: candles uit de eigen cache', true);
  renderDrawBar();
  renderWatchlist();
  if (PF.configured.length) renderPortfolio();
  saveSettings({ symbol: id, interval: iv });
  startLive();
  connectTickerWs();
  if (!S.quotes[id] || info.source === 'stock') refreshQuotes();
  if (cached && fresh) catchUpBars(live.key);
  else if (cached) refreshFull(token);
  prefetch(id, token);
}
async function refreshFull(token) {
  try {
    const r = await api(`/api/klines?id=${encodeURIComponent(S.info.id)}&interval=${S.iv}&limit=1000`);
    if (token !== S.token || !r.bars.length) return;
    // Samenvoegen, niet vervangen: oudere historie (en het beeld) blijft staan.
    const t0 = r.bars[0].time;
    let keep = S.bars.filter(b => b.time < t0);
    // Sluit de oude historie niet aan (te lang weg geweest)? Dan alleen de verse candles.
    if (keep.length && t0 - keep[keep.length - 1].time > 2 * ivSec()) keep = [];
    if (!keep.length) S.more = r.more;
    const r0 = curRange(), atEnd = !r0 || r0.to >= S.bars.length - 3;
    S.bars = keep.concat(r.bars);
    if (atEnd) { setAllData(); chart.timeScale().scrollToRealTime(); } else setAllData({ shift: 0 });
  } catch (_) { /* we houden de cache */ }
}
// Na standby / weggeweest / gat in de live data: nieuwste candles opnieuw ophalen en live opnieuw verbinden.
let resyncAt = 0;
async function resync(why) {
  if (S.resyncing || !S.info || !S.bars.length || Date.now() - resyncAt < 3000) return;
  S.resyncing = true; resyncAt = Date.now();
  const token = S.token;
  console.info('candleview: opnieuw synchroniseren:', why);
  try {
    if (S.info.live === 'ws') { closeLiveSockets(); setLiveState('wait', 'bijwerken…'); }
    await refreshFull(token);
  } finally { S.resyncing = false; }
  if (token === S.token) { startLive(); refreshQuotes(); }
}
let hiddenAt = 0, lastTick = Date.now();
document.addEventListener('visibilitychange', () => {
  if (document.hidden) { hiddenAt = Date.now(); return; }
  if (hiddenAt && Date.now() - hiddenAt > 20000) resync('terug op de pagina');
});
window.addEventListener('online', () => resync('weer online'));
window.addEventListener('pageshow', e => { if (e.persisted) resync('pagina uit cache hersteld'); });
// Standby zonder visibilitychange (laptop dicht met tab zichtbaar): timers lopen dan niet, dus een gat in de tijd.
setInterval(() => { const now = Date.now(); if (now - lastTick > 30000 && !document.hidden) resync('tijdsprong (standby)'); lastTick = now; }, 5000);
// Favoriete intervallen van dit symbool alvast ophalen, één voor één.
async function prefetch(id, token) {
  await new Promise(r => setTimeout(r, 400));
  const info = infoCache.get(id) && infoCache.get(id).info; if (!info) return;
  for (const iv of FAV_IV) {
    if (!S.info || S.info.id !== id) return;
    if (!info.intervals.includes(iv) || iv === S.iv) continue;
    const c = barCache.get(id + '|' + iv);
    if (c && (Date.now() - c.at) / 1000 < IV_SEC[iv] * 100) continue;
    try {
      const r = await api(`/api/klines?id=${encodeURIComponent(id)}&interval=${iv}&limit=1000`);
      if (S.info && S.info.id === id && S.iv === iv) continue; // inmiddels zelf geladen
      cachePut(id, iv, r.bars, r.more);
    } catch (_) { return; }
  }
  void token;
}

async function loadOlder(force) {
  if (S.loadingOlder) { if (!force) return; while (S.loadingOlder) await new Promise(r => setTimeout(r, 50)); }
  if (!S.more || !S.bars.length || !S.info) return;
  S.loadingOlder = true;
  const token = S.token, first = S.bars[0].time;
  try {
    const r = await api(`/api/klines?id=${encodeURIComponent(S.info.id)}&interval=${S.iv}&end=${first}&limit=500`);
    // Niet vooraan toevoegen terwijl de grafiek een nieuw bereik nog moet toepassen (LWC raakt dan in de war).
    for (let i = 0; i < 20 && pendingRange && token === S.token; i++) await nextFrames();
    if (token !== S.token || !S.bars.length || S.bars[0].time !== first) return; // lijst intussen vervangen
    const older = r.bars.filter(b => b.time < first);
    S.more = r.more && older.length > 0;
    if (older.length) { S.bars = older.concat(S.bars); setAllData({ shift: older.length }); }
  } catch (e) { toast(`Oudere candles: ${e.message}`, true); S.more = false; }
  finally { if (token === S.token) S.loadingOlder = false; }
}
// Auto-interval: bij uitzoomen naar een groter interval, bij inzoomen terug. Het zichtbare tijdvak blijft gelijk.
const AUTO_CHAIN = ['1m', '5m', '15m', '30m', '1h', '2h', '4h', '12h', '1d', '3d', '1w', '1M'];
const AUTO_OUT = 2.5, AUTO_IN = 22; // px per candle (verschil > grootste stap 5x, dus geen heen-en-weer)
let autoBusy = false, autoCool = 0;
function timeAtLogical(l) {
  const b = S.bars, n = b.length, sec = ivSec();
  if (l <= 0) return b[0].time + l * sec;
  if (l >= n - 1) return b[n - 1].time + (l - n + 1) * sec;
  const i = Math.floor(l); return b[i].time + (l - i) * (b[i + 1].time - b[i].time);
}
// Telefoon: vingers bijhouden. LWC rekent een pinch vanaf het begin van het gebaar; wisselen we midden in het gebaar van
// interval, dan schiet het door. Dus pas wisselen bij loslaten, met het midden tussen de vingers als anker.
const touchPts = new Map(); let autoPending = false;
let touchMidX = null;
function touchMid() { let x = 0; for (const v of touchPts.values()) x += v.x; x /= touchPts.size; mouse.x = touchMidX = x; mouse.in = true; }
function touchAt(e) { const r = chartEl.getBoundingClientRect(); return { x: e.clientX - r.left, y: e.clientY - r.top }; }
chartEl.addEventListener('pointerdown', e => { if (e.pointerType === 'touch') touchPts.set(e.pointerId, touchAt(e)); }, true);
chartEl.addEventListener('pointermove', e => { if (e.pointerType === 'touch' && touchPts.has(e.pointerId)) { touchPts.set(e.pointerId, touchAt(e)); if (touchPts.size > 1) touchMid(); } }, true);
const touchEnd = e => {
  if (e.pointerType !== 'touch' || !touchPts.has(e.pointerId)) return;
  if (touchPts.size > 1) touchMid();
  touchPts.delete(e.pointerId);
  if (touchPts.size < 2) endVPinch();
  if (!touchPts.size && autoPending) { autoPending = false; if (touchMidX != null) { mouse.x = touchMidX; mouse.in = true; } checkAutoIv(curRange()); }
};
window.addEventListener('pointerup', touchEnd, true); window.addEventListener('pointercancel', touchEnd, true);
document.addEventListener('gesturestart', e => e.preventDefault()); // iOS Safari: niet de hele pagina zoomen
function checkAutoIv(r) {
  if (touchPts.size > 1) { autoPending = true; return; }
  if (!S.autoIv || autoBusy || !S.info || S.bars.length < 2 || Date.now() < autoCool || !r) return;
  const span = r.to - r.from; if (span <= 0) return;
  const sp = chart.timeScale().width() / span;
  const chain = AUTO_CHAIN.filter(iv => S.info.intervals.includes(iv));
  const i = chain.indexOf(S.iv); if (i < 0) return;
  const target = sp < AUTO_OUT && i < chain.length - 1 ? chain[i + 1] : sp > AUTO_IN && i > 0 ? chain[i - 1] : null;
  if (!target) return;
  // De muis dicteert: de tijd onder de cursor blijft onder de cursor staan.
  const g = geom(); if (!g) return;
  const x = mouse.in && mouse.x >= 0 && mouse.x <= g.w ? mouse.x : g.w * 0.85;
  // niet voorbij 'nu' ankeren (een lopende week/maand-candle reikt in de toekomst)
  const tNow = Math.min(Date.now() / 1000, S.bars[S.bars.length - 1].time + ivSec());
  const anchor = { t: Math.min(timeAtLogical((x - g.x0) / g.sp), tNow), x, sp: g.sp * IV_SEC[target] / IV_SEC[S.iv] };
  autoBusy = true;
  loadSymbol(S.info.id, target, { keepView: true, anchor }).finally(() => {
    autoBusy = false; autoCool = Date.now() + 250;
    setTimeout(() => checkAutoIv(curRange()), 270); // ver uitgezoomd (pinch)? dan nog een stap
  });
}
async function applyAnchor(token, a) {
  const ts = chart.timeScale(), w = ts.width();
  const lc = timeToLogical(a.t); if (lc == null) return;
  let from = lc - a.x / a.sp;
  setRange(from, from + w / a.sp);
  // De grafiek past dit pas bij de volgende frame toe; meet daarna en corrigeer tot de ankertijd onder de cursor ligt.
  for (let i = 0; i < 3; i++) {
    await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
    if (token !== S.token) return;
    const g = geom(); if (!g) return;
    const dx = g.x0 + timeToLogical(a.t) * g.sp - a.x;
    if (Math.abs(dx) < 0.5) return;
    const r = curRange(); if (!r) return;
    setRange(r.from + dx / g.sp, r.to + dx / g.sp);
  }
}

// Na in-/uitzoomen met een eigen (handmatig) prijsbereik: als de candles daarin een dun streepje zijn geworden of
// helemaal buiten beeld staan, de prijsschaal weer automatisch passend maken. Bewust uitrekken blijft staan.
let lastSpan = 0, refitTimer = 0;
function refitIfLost() {
  refitTimer = 0;
  const ps = chart.priceScale('right');
  if (ps.options().autoScale || !S.bars.length) return;
  if (pan || vpinch || touchPts.size) { refitTimer = setTimeout(refitIfLost, 200); return; }
  const pr = ps.getVisibleRange(), r = chart.timeScale().getVisibleLogicalRange(); if (!pr || !r) return;
  const i0 = Math.max(0, Math.ceil(r.from)), i1 = Math.min(S.bars.length - 1, Math.floor(r.to));
  if (i1 < i0) return;
  let lo = Infinity, hi = -Infinity;
  for (let i = i0; i <= i1; i++) { const b = S.bars[i]; if (b.low < lo) lo = b.low; if (b.high > hi) hi = b.high; }
  const span = pr.to - pr.from; if (!(span > 0)) return;
  if ((hi - lo) / span < 0.3 || hi < pr.from || lo > pr.to) { ps.applyOptions({ autoScale: true }); renderAutoScale(); }
}
chart.timeScale().subscribeVisibleLogicalRangeChange(r => {
  needDraw = true;
  if (r) {
    const span = r.to - r.from;
    if (lastSpan && Math.abs(span - lastSpan) > lastSpan * 0.01) { clearTimeout(refitTimer); refitTimer = setTimeout(refitIfLost, 180); }
    lastSpan = span;
  }
  checkAutoIv(r);
  if (r && r.from < 80) loadOlder();
});

// ---------------------------------------------------------------- header / legend

function ivLabel(iv) { return IV_LABEL[iv] || iv; }

function renderHeader() {
  const info = S.info;
  $('#symDisplay').textContent = info ? info.display : '…';
  const wrap = $('#intervals'); wrap.innerHTML = '';
  const auto = document.createElement('button');
  auto.className = 'auto' + (S.autoIv ? ' on' : ''); auto.dataset.auto = '1'; auto.textContent = 'Auto';
  auto.title = 'Auto-interval: bij uit-/inzoomen automatisch naar een groter/kleiner interval';
  wrap.appendChild(auto);
  for (const iv of FAV_IV) {
    const b = document.createElement('button');
    b.textContent = ivLabel(iv); b.dataset.iv = iv;
    b.disabled = !!info && !info.intervals.includes(iv);
    b.classList.toggle('active', iv === S.iv);
    if (!['1h', '1d', '15m', '4h'].includes(iv)) b.classList.add('fav-extra');
    wrap.appendChild(b);
  }
  const dd = document.createElement('div'); dd.className = 'dropdown'; dd.id = 'ivDrop';
  const more = !FAV_IV.includes(S.iv);
  dd.innerHTML = `<button class="tb-btn ${more ? 'active' : ''}" style="${more ? 'color:var(--accent)' : ''}">${more ? ivLabel(S.iv) : '⋯'}</button><div class="menu ivmenu"></div>`;
  const menu = $('.menu', dd);
  for (const iv of Object.keys(IV_SEC)) {
    const b = document.createElement('button'); b.textContent = ivLabel(iv); b.dataset.iv = iv;
    b.disabled = !!info && !info.intervals.includes(iv); b.classList.toggle('active', iv === S.iv);
    menu.appendChild(b);
  }
  wrap.appendChild(dd);
  $('#lgSym').textContent = info ? info.display : '';
  $('#lgIv').textContent = '· ' + ivLabel(S.iv);
  $('#lgEx').textContent = info ? '· ' + (info.exchange || '') + (info.delay ? ` · ${info.delay} min vertraagd · Data by Sparcero` : '') : '';
  renderMarketBadge();
  renderQuoteHead();
  renderTvLink();
}

// Link naar hetzelfde symbool bij TradingView. Beurscodes gecontroleerd op tradingview.com (dec 2026).
const TV_EXCH = { '.DE': 'XETR', '.F': 'FWB', '.PA': 'EURONEXT', '.AS': 'EURONEXT', '.BR': 'EURONEXT', '.LS': 'EURONEXT', '.IR': 'EURONEXT',
  '.MI': 'MIL', '.OL': 'OSL', '.MC': 'BME', '.L': 'LSE', '.VI': 'VIE', '.CO': 'OMXCOP', '.ST': 'OMXSTO', '.HE': 'OMXHEX', '.SW': 'SIX', '.TO': 'TSX' };
const TV_US = { NASDAQ: 'NASDAQ', NYSE: 'NYSE', AMEX: 'AMEX', ARCA: 'AMEX' };
const TV_INDEX = { '^GSPC': 'SPX', '^NDX': 'NASDAQ:NDX', '^DJI': 'DJ:DJI', '^VIX': 'TVC:VIX', '^GDAXI': 'XETR:DAX', '^AEX': 'EURONEXT:AEX' };
function tvSymbol(info) {
  if (!info) return null;
  const s = info.symbol;
  if (info.source === 'okx') { const [base, quote, perp] = s.split('-'); return `OKX:${base}${quote}${perp ? '.P' : ''}`; }
  if (s.startsWith('^')) return TV_INDEX[s] || null;
  const dot = s.lastIndexOf('.'), suf = dot > 0 ? s.slice(dot) : '', ex = TV_EXCH[suf];
  if (ex) return `${ex}:${s.slice(0, dot).replace('-', ex.startsWith('OMX') ? '_' : '.')}`; // MAERSK-B.CO -> MAERSK_B
  const us = TV_US[info.exchange];
  if (us) return `${us}:${s}`;
  return suf ? null : s; // zonder beurs zoekt TradingView zelf; onbekende beurs: gewoon de voorpagina
}
function renderTvLink() {
  const a = $('#tvCredit'), sym = tvSymbol(S.info);
  a.href = 'https://www.tradingview.com/' + (sym ? `chart/?symbol=${encodeURIComponent(sym)}` : '');
  a.title = (sym ? `${S.info.display} openen op TradingView` : 'TradingView') + ' · grafiek gemaakt met Lightweight Charts';
}
$('#intervals').addEventListener('click', e => {
  const b = e.target.closest('button'); if (!b) return;
  if (b.dataset.auto) { S.autoIv = !S.autoIv; b.classList.toggle('on', S.autoIv); saveSettings({ autoIv: S.autoIv }); toast(S.autoIv ? 'Auto-interval aan: zoom uit voor grotere candles' : 'Auto-interval uit'); return; }
  if (b.dataset.iv) { closeMenus(); if (b.dataset.iv !== S.iv && S.info) loadSymbol(S.info.id, b.dataset.iv, { keepView: true }); return; }
  const dd = b.closest('.dropdown'); if (dd) { const open = !dd.classList.contains('open'); closeMenus(); dd.classList.toggle('open', open); e.stopPropagation(); }
});
function closeMenus() { $$('.dropdown.open').forEach(d => d.classList.remove('open')); }
document.addEventListener('click', e => { if (!e.target.closest('.dropdown')) closeMenus(); });

function renderMarketBadge() {
  const el = $('#lgMarket');
  const q = S.info && S.quotes[S.info.id];
  if (!S.info || S.info.source !== 'stock' || !q) { el.className = 'mstate hidden'; return; }
  el.className = 'mstate ' + (q.open ? 'open' : 'closed');
  el.textContent = q.open ? 'beurs open' : 'beurs gesloten';
}

function renderQuoteHead() {
  const n = S.bars.length;
  if (!S.info || !n) { $('#qhPrice').textContent = ''; $('#qhChg').textContent = ''; return; }
  const last = S.bars[n - 1].close;
  const q = S.quotes[S.info.id];
  const ref = q && q.ref;
  $('#qhPrice').textContent = fmtP(last);
  const ch = $('#qhChg');
  if (ref) { const p = pct(last, ref); ch.textContent = fmtPct(p) + (S.info.source === 'okx' ? ' 24u' : ''); ch.className = 'qh-chg ' + (p >= 0 ? 'up' : 'down'); }
  else ch.textContent = '';
  document.title = `${S.info.display} ${fmtP(last)} · CandleView`;
}

let hoverBar = null;
chart.subscribeCrosshairMove(p => {
  hoverBar = null;
  if (p && p.time !== undefined) {
    const i = findBar(p.time);
    if (i >= 0 && S.bars[i].time === p.time) hoverBar = i;
  }
  renderLegend();
});
function renderLegend() {
  const n = S.bars.length;
  const i = hoverBar != null && hoverBar < n ? hoverBar : n - 1;
  const el = $('#lgOhlc');
  if (i < 0) { el.innerHTML = ''; $('#lgInds').innerHTML = ''; return; }
  const b = S.bars[i];
  const prev = i > 0 ? S.bars[i - 1].close : b.open;
  const cls = b.close >= b.open ? 'up' : 'down';
  const ch = b.close - prev, chp = pct(b.close, prev);
  el.innerHTML = `<span>O <em class="${cls}">${fmtP(b.open)}</em></span><span>H <em class="${cls}">${fmtP(b.high)}</em></span>` +
    `<span>L <em class="${cls}">${fmtP(b.low)}</em></span><span>C <em class="${cls}">${fmtP(b.close)}</em></span>` +
    `<span class="${ch >= 0 ? 'up' : 'down'}">${ch >= 0 ? '+' : ''}${fmtP(ch)} (${fmtPct(chp)})</span>` +
    (S.inds.vol ? `<span>Vol <em>${fmtVol(b.volume)}</em></span>` : '');
  const parts = [];
  for (const ind of INDICATORS.filter(x => x.type && S.inds[x.key])) {
    const v = indValues[ind.key] && indValues[ind.key][i];
    parts.push(`<span style="color:${tint(ind.color)}">${ind.name} ${v == null ? '—' : fmtP(v)}</span>`);
  }
  $('#lgInds').innerHTML = parts.join('');
}

// indicators menu
function renderIndMenu() {
  const m = $('#indMenu');
  m.innerHTML = '<h6>Indicatoren</h6>' + INDICATORS.map(ind =>
    `<label><input type="checkbox" data-ind="${ind.key}" ${S.inds[ind.key] ? 'checked' : ''}>` +
    `<span class="sw" style="background:${tint(ind.color) || 'linear-gradient(90deg,' + UP + ',' + DOWN + ')'}"></span>${ind.name}</label>`).join('');
}
$('#indBtn').addEventListener('click', e => { e.stopPropagation(); const dd = $('#indDrop'); const o = !dd.classList.contains('open'); closeMenus(); dd.classList.toggle('open', o); });
$('#indMenu').addEventListener('change', e => {
  const k = e.target.dataset.ind; if (!k) return;
  S.inds[k] = e.target.checked; setAllData(); saveSettings({ indicators: S.inds });
});

// ---------------------------------------------------------------- licht/donker

function showThemeBtn() {
  const to = THEME === 'light' ? 'Donker' : 'Licht';
  $$('[data-theme-toggle]').forEach(b => {
    const s = $('span', b); if (s) s.textContent = to;
    b.title = `Naar ${to.toLowerCase()} thema`; b.setAttribute('aria-label', b.title);
  });
  $('meta[name="theme-color"]').content = T().bg;
}
function setTheme(name) {
  THEME = name === 'light' ? 'light' : 'dark';
  document.documentElement.dataset.theme = THEME;
  const t = T(), cross = { color: t.cross, labelBackgroundColor: t.crossBg };
  chart.applyOptions({
    layout: { background: { type: 'solid', color: t.bg }, textColor: t.text },
    grid: { vertLines: { color: t.grid }, horzLines: { color: t.grid } },
    crosshair: { vertLine: cross, horzLine: cross },
    rightPriceScale: { borderColor: t.border }, timeScale: { borderColor: t.border },
  });
  for (const ind of INDICATORS.filter(i => i.type)) lines[ind.key].applyOptions({ color: tint(ind.color) });
  showThemeBtn(); renderIndMenu(); renderLegend(); renderDrawBar(); needDraw = true;
}
$$('[data-theme-toggle]').forEach(b => b.addEventListener('click', () => {
  setTheme(THEME === 'light' ? 'dark' : 'light');
  try { localStorage.setItem('cv-theme', THEME); } catch (_) { /* privémodus: geldt dan tot herladen */ }
}));
addEventListener('storage', e => { if (e.key === 'cv-theme') setTheme(e.newValue); }); // andere tabbladen gaan mee
showThemeBtn();

// ---------------------------------------------------------------- zoom

$('#zoomBar').addEventListener('click', e => {
  const b = e.target.closest('button'); if (!b) return;
  zoom(b.dataset.zoom);
});
// Muiswiel: zoomen met de candle onder de cursor als vast punt; horizontaal wiel / Shift = schuiven.
chartEl.addEventListener('wheel', e => {
  const g = curGeom(); if (!g || !S.bars.length) return;
  const p = rel(e); if (p.x > g.w) return; // boven de prijsschaal: niets
  e.preventDefault(); e.stopPropagation();
  const unit = e.deltaMode === 1 ? 16 : e.deltaMode === 2 ? 400 : 1;
  const ts = chart.timeScale();
  const r = curRange(); if (!r) return;
  let dx = e.deltaX * unit, dy = e.deltaY * unit;
  if (e.shiftKey && !dx) { dx = dy; dy = 0; }
  if (Math.abs(dx) > Math.abs(dy) && !e.ctrlKey) { // schuiven
    const dl = dx / g.sp;
    setRange(r.from + dl, r.to + dl);
    return;
  }
  const factor = Math.exp(-dy * (e.ctrlKey ? 0.01 : 0.0015));
  const sp = Math.min(60, Math.max(0.15, g.sp * factor));
  if (sp === g.sp) return;
  // x(l) = x0 + l*sp. Het punt onder de muis (lc) houdt zijn x; de rand-offset van het bereik blijft zoals de grafiek hem hanteert.
  const lc = (p.x - g.x0) / g.sp;
  const x0n = p.x - lc * sp;
  const off = g.x0 + r.from * g.sp; // x van 'from' (meestal ~0)
  const from = (off - x0n) / sp;
  setRange(from, from + (r.to - r.from) * g.sp / sp);
}, { passive: false, capture: true });

function zoom(what) {
  const ts = chart.timeScale();
  if (what === 'in' || what === 'out') {
    const r = ts.getVisibleLogicalRange(); if (!r) return;
    const f = what === 'in' ? 0.7 : 1 / 0.7;
    const right = r.to, span = (r.to - r.from) * f;
    ts.setVisibleLogicalRange({ from: right - span, to: right });
  } else if (what === 'fit') ts.fitContent();
  else if (what === 'now') ts.scrollToRealTime();
  else if (what === 'auto') { const ps = chart.priceScale('right'); ps.applyOptions({ autoScale: !ps.options().autoScale }); }
  renderAutoScale();
}

// ---------------------------------------------------------------- settings

const pendingSettings = {};
const flushSettings = debounce(() => { const b = { ...pendingSettings }; for (const k in pendingSettings) delete pendingSettings[k]; api('/api/settings', { method: 'PUT', body: b }).catch(() => {}); }, 500);
function saveSettings(obj) { Object.assign(pendingSettings, obj); flushSettings(); }

// ---------------------------------------------------------------- watchlist

async function loadWatchlist() {
  try { S.watch = await api('/api/watchlist'); } catch (e) { toast('Watchlist: ' + e.message, true); S.watch = []; }
  renderWatchlist();
  refreshQuotes();
  connectTickerWs();
}
function wlIcon(w) {
  const label = (w.source === 'okx' ? (w.display.split('/')[0]) : w.symbol).replace('^', '').slice(0, 4);
  const h = hueOf(label);
  return `<span class="wl-ic" style="background:hsl(${h} 70% 62%)">${escapeHtml(label.slice(0, 3))}</span>`;
}
// Groen = markt open, grijs = dicht; crypto is altijd open. Onbekend: leeg rondje.
function mktDot(id) {
  if (!id) return '<span class="mkt-dot none"></span>';
  const q = S.quotes[id];
  const open = id.startsWith('OKX:') ? true : q ? q.open : undefined;
  const cls = open === true ? 'on' : open === false ? 'off' : 'unk';
  const tip = open === true ? (id.startsWith('OKX:') ? 'Crypto: altijd open' : 'Beurs open') : open === false ? 'Beurs gesloten' : 'Status onbekend';
  return `<span class="mkt-dot ${cls}" title="${tip}"></span>`;
}
// Verandering: percentage, en op de telefoon ook het bedrag ervoor.
function chgHtml(q, precision) {
  const p = pct(q.last, q.ref), d = q.last - q.ref;
  return `<span class="${p >= 0 ? 'up' : 'down'}"><i class="wl-abs">${d >= 0 ? '+' : '−'}${fmt(Math.abs(d), precision)}</i>${fmtPct(p)}</span>`;
}
// Bronvermelding die Sparcero vraagt, zodra er koersen van hen in beeld zijn.
function renderCredit() { $('#srcCredit').classList.toggle('hidden', !Object.values(S.quotes).some(q => q.src === 'sparcero')); }
function renderWatchlist() {
  const ul = $('#wlList');
  ul.innerHTML = S.watch.map(w => {
    const q = S.quotes[w.id];
    const p = q && q.ref ? pct(q.last, q.ref) : null;
    const precision = w.precision != null ? w.precision : 2;
    return `<li data-id="${escapeHtml(w.id)}" draggable="true" class="${S.info && S.info.id === w.id ? 'active' : ''}">` +
      mktDot(w.id) + wlIcon(w) +
      `<div class="wl-name"><b>${escapeHtml(w.display)}</b><small>${escapeHtml(w.source === 'okx' ? (w.type === 'perp' ? 'OKX · perpetual' : 'OKX · spot') : w.name)}</small></div>` +
      `<div class="wl-last">${q && q.last != null ? fmt(q.last, precision) : '—'}</div>` +
      `<div class="wl-chg">${p == null ? '' : chgHtml(q, precision)}</div>` +
      `<button class="wl-del" title="Verwijderen"><svg viewBox="0 0 24 24"><path d="M6 6l12 12M18 6 6 18"/></svg></button></li>`;
  }).join('') || '<li style="cursor:default;color:var(--muted);display:block">Leeg. Klik + om iets toe te voegen.</li>';
  renderWlFoot();
}
function updateWlRow(id) {
  const li = $(`#wlList li[data-id="${CSS.escape(id)}"]`); if (!li) return;
  const w = S.watch.find(x => x.id === id); const q = S.quotes[id]; if (!w || !q) return;
  const dot = $('.mkt-dot', li); if (dot) dot.outerHTML = mktDot(id);
  if (q.last == null) return;
  const lastEl = $('.wl-last', li);
  const old = parseFloat(lastEl.dataset.v);
  lastEl.textContent = fmt(q.last, w.precision != null ? w.precision : 2);
  if (!isNaN(old) && old !== q.last) {
    lastEl.classList.remove('flash-up', 'flash-down');
    void lastEl.offsetWidth;
    lastEl.classList.add(q.last > old ? 'flash-up' : 'flash-down');
    setTimeout(() => lastEl.classList.remove('flash-up', 'flash-down'), 350);
  }
  lastEl.dataset.v = q.last;
  if (q.ref) $('.wl-chg', li).innerHTML = chgHtml(q, w.precision != null ? w.precision : 2);
}
function renderWlFoot() {
  const f = $('#wlFoot'); const info = S.info;
  if (!info) { f.innerHTML = ''; return; }
  const q = S.quotes[info.id];
  f.innerHTML = `<h4>${escapeHtml(info.display)}</h4><div>${escapeHtml(info.name)}${info.exchange ? ' · ' + escapeHtml(info.exchange) : ''}</div>` +
    (q ? `<div class="row"><span>${info.source === 'okx' ? '24u open' : 'Vorig slot'}</span><span>${fmt(q.ref, info.precision)}</span></div>` +
      (q.high != null ? `<div class="row"><span>24u hoog / laag</span><span>${fmt(q.high, info.precision)} / ${fmt(q.low, info.precision)}</span></div>` : '') +
      (q.vol != null ? `<div class="row"><span>24u volume</span><span>${fmtVol(q.vol)} ${escapeHtml(info.currency || '')}</span></div>` : '') : '');
}
$('#wlList').addEventListener('click', async e => {
  const li = e.target.closest('li[data-id]'); if (!li) return;
  const id = li.dataset.id;
  if (e.target.closest('.wl-del')) {
    e.stopPropagation();
    S.watch = S.watch.filter(w => w.id !== id); renderWatchlist(); connectTickerWs();
    try { await api(`/api/watchlist?id=${encodeURIComponent(id)}`, { method: 'DELETE' }); } catch (err) { toast(err.message, true); }
    return;
  }
  if ($('#watchlist').classList.contains('editing')) return;
  if (!S.info || S.info.id !== id) loadSymbol(id, S.iv);
  showChart();
});
// drag & drop sorteren
let dragId = null;
$('#wlList').addEventListener('dragstart', e => { const li = e.target.closest('li[data-id]'); if (!li) return; dragId = li.dataset.id; li.classList.add('dragging'); e.dataTransfer.effectAllowed = 'move'; });
$('#wlList').addEventListener('dragend', () => { dragId = null; $$('#wlList li').forEach(l => l.classList.remove('dragging', 'drop-before')); });
$('#wlList').addEventListener('dragover', e => {
  if (!dragId) return; e.preventDefault();
  $$('#wlList li').forEach(l => l.classList.remove('drop-before'));
  const li = e.target.closest('li[data-id]'); if (li && li.dataset.id !== dragId) li.classList.add('drop-before');
});
$('#wlList').addEventListener('drop', e => {
  e.preventDefault(); if (!dragId) return;
  const li = e.target.closest('li[data-id]');
  const moving = S.watch.find(w => w.id === dragId);
  S.watch = S.watch.filter(w => w.id !== dragId);
  let idx = li ? S.watch.findIndex(w => w.id === li.dataset.id) : S.watch.length;
  if (idx < 0) idx = S.watch.length;
  S.watch.splice(idx, 0, moving);
  renderWatchlist();
  api('/api/watchlist/order', { method: 'PUT', body: { ids: S.watch.map(w => w.id) } }).catch(err => toast(err.message, true));
});
$('#wlAdd').addEventListener('click', () => openSearch(''));
$('#wlEdit').addEventListener('click', () => $('#watchlist').classList.toggle('editing'));

// Telefoon: de lijst is het beginscherm, de grafiek ligt erboven als aparte stap in de geschiedenis.
// Zo brengt ook de terugknop of het veeggebaar van de telefoon je terug naar de lijst.
const PHONE = matchMedia('(max-width: 900px), (pointer: coarse) and (max-height: 500px)'); // zelfde als in style.css
function setView() { $('#app').classList.toggle('view-chart', !!(history.state && history.state.cvChart)); }
function showChart() {
  $('#watchlist').classList.remove('editing');
  if (!PHONE.matches || (history.state && history.state.cvChart)) return;
  history.pushState({ cvChart: true }, ''); setView();
}
window.addEventListener('popstate', () => { closeSearch(); closeConfig(); closeMenus(); setView(); });
$('#backBtn').addEventListener('click', () => history.back());
$('#mSearch').addEventListener('click', () => openSearch(''));
$('#searchClose').addEventListener('click', closeSearch);
$('#mCfg').addEventListener('click', () => openConfig());
setView();
$('#wlToggle').addEventListener('click', () => {
  const hidden = $('#app').classList.toggle('no-wl'); saveSettings({ watchlistHidden: hidden });
});

async function refreshQuotes() {
  const ids = S.watch.map(w => w.id);
  if (S.info && !ids.includes(S.info.id)) ids.push(S.info.id);
  if (!ids.length) return;
  try {
    const q = await api(`/api/quotes?ids=${encodeURIComponent(ids.join(','))}`);
    for (const [id, v] of Object.entries(q)) S.quotes[id] = { ...(S.quotes[id] || {}), ...v };
    S.watch.forEach(w => updateWlRow(w.id));
    renderCredit();
    if (PF.configured.length) renderPortfolio();
    renderMarketBadge(); renderQuoteHead(); renderWlFoot();
  } catch (_) { /* stil */ }
}
setInterval(() => {
  if (document.hidden) return;
  const hasYahoo = S.watch.some(w => w.source === 'stock') || (S.info && S.info.source === 'stock');
  if (hasYahoo || PF.items.some(it => it.id && refStale(it.id))) refreshQuotes();
  if (PF.items.length) refreshPfQuotes();
}, 15000);

const tick = { ws: null, key: '', timer: null };
function connectTickerWs() {
  const insts = [...new Set(S.watch.filter(w => w.source === 'okx' && !w.broken).map(w => w.instId)
    .concat(S.info && S.info.source === 'okx' ? [S.info.instId] : []))];
  const key = insts.sort().join(',');
  if (key === tick.key && tick.ws) return;
  tick.key = key;
  closeSock(tick.ws); tick.ws = null;
  clearTimeout(tick.timer);
  if (!insts.length) return;
  const ws = okxSocket('public', insts.map(instId => ({ channel: 'tickers', instId })), (arg, data) => {
    for (const d of data) {
      const id = 'OKX:' + d.instId, last = +d.last;
      const vol = +d.volCcy24h * (d.instId.endsWith('-SWAP') ? last : 1);
      S.quotes[id] = { ...(S.quotes[id] || {}), last, ref: +d.open24h, high: +d.high24h, low: +d.low24h, vol, open: true, dayOpen: +d.sodUtc0 || undefined };
      updateWlRow(id);
      if (PF.ids.has(id)) pfRenderSoon();
      if (S.info && S.info.id === id) { renderQuoteHead(); renderWlFoot(); }
    }
  }, null, () => {
    if (tick.ws !== ws) return;
    tick.ws = null; tick.key = '';
    tick.timer = setTimeout(() => { if (!tick.key) connectTickerWs(); }, 3000);
  });
  tick.ws = ws;
}

// ---------------------------------------------------------------- instellingen

// Elke dienst een eigen vlak: eigen status, eigen opslaan/testen en verwijderen. Secrets komen nooit terug naar de browser.
const SVC_LABEL = { t212: 'Trading 212', okx: 'OKX', alpaca: 'Alpaca', sparcero: 'Sparcero' };
function svcEl(svc) { return $(`#config .svc[data-svc="${svc}"]`); }
function svcField(svc, f) { return $(`[data-f="${f}"]`, svcEl(svc)); }
function svcState(svc, ok, text) {
  const el = $('.svc-state', svcEl(svc)); el.textContent = text; el.className = 'pill svc-state ' + (ok ? 'ok' : 'warn');
  svcEl(svc).classList.toggle('on', !!ok);
}
async function openConfig() {
  $('#config').classList.remove('hidden');
  $$('#config .svc-msg').forEach(m => { m.textContent = ''; m.classList.remove('err'); });
  $$('#config input').forEach(inp => { if (inp.type !== 'checkbox') inp.value = ''; });
  try {
    const c = await api('/api/config');
    const keep = '•••••••• opgeslagen (leeg laten = houden)';
    // Trading 212
    svcState('t212', c.t212.configured, c.t212.configured ? `gekoppeld · ${c.t212.env === 'demo' ? 'demo' : 'live'}` : 'niet gekoppeld');
    svcField('t212', 'key').placeholder = c.t212.configured ? `opgeslagen: ${c.t212.key_hint}` : 'plak hier je API key';
    svcField('t212', 'secret').placeholder = c.t212.has_secret ? keep : 'plak hier je API secret';
    svcField('t212', 'env').value = c.t212.env || 'live';
    $('.svc-del', svcEl('t212')).classList.toggle('hidden', !c.t212.configured);
    // OKX
    svcState('okx', c.okx.configured, c.okx.configured ? `gekoppeld · ${(c.okx.region || '').toUpperCase()}${c.okx.demo ? ' · demo' : ''}` : 'niet gekoppeld');
    svcField('okx', 'key').placeholder = c.okx.configured ? `opgeslagen: ${c.okx.key_hint}` : 'plak hier je API key';
    svcField('okx', 'secret').placeholder = c.okx.configured ? keep : 'secret key';
    svcField('okx', 'passphrase').placeholder = c.okx.configured ? keep : 'de passphrase die je bij OKX koos';
    svcField('okx', 'region').value = c.okx.region || 'auto';
    svcField('okx', 'demo').checked = !!c.okx.demo;
    $('.svc-del', svcEl('okx')).classList.toggle('hidden', !c.okx.configured);
    // Sparcero
    svcState('sparcero', c.sparcero.configured, c.sparcero.configured ? 'actief' : 'geen key: Yahoo-terugval');
    svcField('sparcero', 'key').placeholder = c.sparcero.configured ? `opgeslagen: ${c.sparcero.key_hint}` : 'plak hier je API key';
    $('.svc-del', svcEl('sparcero')).classList.toggle('hidden', !c.sparcero.configured);
    // Alpaca
    svcState('alpaca', c.alpaca.configured, c.alpaca.configured ? 'actief' : 'geen key: Yahoo-terugval');
    svcField('alpaca', 'key').placeholder = c.alpaca.key_hint ? `opgeslagen: ${c.alpaca.key_hint}${c.alpaca.source === 'env' ? ' (uit compose)' : ''}` : 'PK…';
    svcField('alpaca', 'secret').placeholder = c.alpaca.configured ? keep : '';
    svcField('alpaca', 'feed').value = c.alpaca.feed || 'iex';
    $('.svc-del', svcEl('alpaca')).classList.toggle('hidden', c.alpaca.source !== 'web');
  } catch (e) { toast(e.message, true); }
}
function closeConfig() { $('#config').classList.add('hidden'); }
function afterSvc(svc) {
  if (svc !== 'alpaca' && svc !== 'sparcero') { loadPortfolio(true); return; }
  infoCache.clear(); barCache.clear(); pfQuotesAt = 0;
  afterSourceChange(); refreshPfQuotes();
}
async function afterSourceChange() {
  await loadWatchlist();
  if (S.info && S.info.source === 'stock') loadSymbol(S.info.id, S.iv, { keepView: true });
}
async function saveSvc(svc) {
  const sec = svcEl(svc), btn = $('.svc-save', sec), msg = $('.svc-msg', sec);
  btn.disabled = true; msg.classList.remove('err'); msg.textContent = 'testen…';
  const v = f => { const el = svcField(svc, f); return el.type === 'checkbox' ? el.checked : el.value.trim(); };
  const body = svc === 'alpaca'
    ? { alpaca_key_id: v('key'), alpaca_secret: v('secret'), alpaca_feed: v('feed') }
    : svc === 'sparcero' ? { key: v('key') }
    : svc === 't212' ? { key: v('key'), secret: v('secret'), env: v('env') }
    : { key: v('key'), secret: v('secret'), passphrase: svcField('okx', 'passphrase').value, region: v('region'), demo: v('demo') };
  try {
    const r = await api(`/api/config/${svc}`, { method: 'PUT', body });
    toast(r.msg || `${SVC_LABEL[svc]} werkt${r.market_open ? ' (beurs open)' : ''}`);
    await openConfig();
    $('.svc-msg', sec).textContent = '✓ opgeslagen';
    afterSvc(svc);
  } catch (e) { msg.textContent = e.message; msg.classList.add('err'); }
  finally { btn.disabled = false; }
}
$('#cfgBtn').addEventListener('click', openConfig);
$('#cfgClose').addEventListener('click', closeConfig);
$('#config').addEventListener('mousedown', e => { if (e.target.id === 'config') closeConfig(); });
$('#config').addEventListener('keydown', e => {
  if (e.key === 'Escape') closeConfig();
  if (e.key === 'Enter' && e.target.tagName === 'INPUT' && e.target.type !== 'checkbox') saveSvc(e.target.closest('.svc').dataset.svc);
});
$('#config').addEventListener('click', async e => {
  const sec = e.target.closest('.svc'); if (!sec) return;
  const svc = sec.dataset.svc;
  if (e.target.closest('.svc-save')) saveSvc(svc);
  else if (e.target.closest('.svc-del')) {
    if (!confirm(`${SVC_LABEL[svc]}-keys verwijderen?`)) return;
    try {
      await api(`/api/config/${svc}`, { method: 'DELETE' }); toast(`${SVC_LABEL[svc]} ontkoppeld`); await openConfig();
      afterSvc(svc);
    } catch (err) { toast(err.message, true); }
  }
});

// ---------------------------------------------------------------- portfolio (Trading 212 + OKX)

const PF = { items: [], errors: {}, configured: [], timer: null, open: true, ids: new Set(), day: false };
let pfRenderTimer = 0; // live koersen (websocket) werken de portfolio hooguit eens per 2 s bij
function pfRenderSoon() { if (!pfRenderTimer) pfRenderTimer = setTimeout(() => { pfRenderTimer = 0; renderPortfolio(); }, 2000); }
// Percentages: t.o.v. de inleg (totaal) en t.o.v. het slot van de vorige dag (vandaag).
const dirOf = it => it.side === 'short' ? -1 : 1;
function costOf(it) { return it.value == null || it.pnl == null ? null : Math.abs(it.value) - dirOf(it) * it.pnl; } // inleg = waarde ∓ winst
function totalPct(it) { const c = costOf(it); return c > 0 ? it.pnl / c * 100 : null; }
// Slot van de vorige dag: aandelen de vorige handelsdag, crypto de laatste gesloten dagcandle (00:00 UTC).
// Net na middernacht is het crypto-slot nog van een dag te vroeg; dan even de dagopening, tot de server het nieuwe slot geeft.
const utcDay = () => Math.floor(Date.now() / 86400000) * 86400;
const refStale = id => id.startsWith('OKX:') && !!S.quotes[id] && S.quotes[id].dayT !== utcDay();
function dayRef(it) {
  const q = it.id && S.quotes[it.id]; if (!q) return null;
  if (!it.id.startsWith('OKX:')) return q.ref || null;
  return (!refStale(it.id) && q.dayRef) || q.dayOpen || null;
}
function dayPct(it) { const r = dayRef(it), q = S.quotes[it.id]; return r && q.last ? dirOf(it) * pct(q.last, r) : null; }
// Dollars en stablecoins tellen samen in de totaalregel.
const ccyGroup = c => (['USD', 'USDT', 'USDC'].includes(c) ? 'USD' : c || '?');
// Twee kolommen: bedrag en procent. De knop bovenin kiest of dat 'totaal' of 'vandaag' is.
function pfCells(amount, pctVal, ccy, tip) {
  const c = v => v > 0 ? 'up' : v < 0 ? 'down' : '', t = escapeHtml(tip);
  return `<div class="pf-pnl ${c(amount)}" title="${t}">${amount == null ? '—' : fmtMoney(amount, ccy)}</div>` +
    `<div class="pf-pnl" title="${t}">${pctVal == null ? '—' : `<span class="pf-chip ${c(pctVal)}">${fmtPct(pctVal)}</span>`}</div>`;
}
// Winst/verlies vandaag: verandering sinds het slot van de vorige dag.
function dayPnl(it) {
  const r = dayRef(it), q = S.quotes[it.id];
  if (!r || !q.last || it.value == null) return null;
  return dirOf(it) * Math.abs(it.value) * (q.last - r) / q.last;
}
function fmtNum(x, d) { return x == null || isNaN(x) ? '—' : Number(x).toLocaleString('nl-NL', { maximumFractionDigits: d }); }
function fmtQty(x) { return x == null ? '' : fmtNum(x, x >= 100 ? 0 : x >= 1 ? 4 : 8); }
const CCY_SIGN = { USD: '$', EUR: '€', GBP: '£' };
function fmtMoney(x, ccy) {
  if (x == null || isNaN(x)) return '—';
  const sign = x > 0 ? '+' : x < 0 ? '−' : '';
  const n = Number(Math.abs(x)).toLocaleString('nl-NL', { minimumFractionDigits: 2, maximumFractionDigits: 2 });
  return CCY_SIGN[ccy] ? `${sign}${CCY_SIGN[ccy]}${n}` : `${sign}${n}${ccy ? ' ' + ccy : ''}`;
}
async function loadPortfolio(force) {
  clearTimeout(PF.timer);
  try {
    const r = await api('/api/portfolio' + (force ? '?t=' + Date.now() : ''));
    PF.items = r.items; PF.errors = r.errors || {}; PF.configured = r.configured || [];
    PF.ids = new Set(PF.items.map(it => it.id).filter(Boolean));
  } catch (e) { PF.errors = { app: e.message }; }
  renderPortfolio();
  refreshPfQuotes();
  PF.timer = setTimeout(loadPortfolio, document.hidden ? 120000 : 30000);
}
// Open/dicht voor posities die niet in de watchlist staan: los verzoek, zodat trage bronnen de watchlist niet ophouden.
let pfQuotesBusy = false, pfQuotesAt = 0;
async function refreshPfQuotes() {
  const known = new Set(S.watch.map(w => w.id)); if (S.info) known.add(S.info.id);
  const ids = [...new Set(PF.items.map(it => it.id).filter(id => id && !known.has(id)))];
  if (!ids.length || pfQuotesBusy || Date.now() - pfQuotesAt < 14000 && ids.every(id => S.quotes[id])) return;
  pfQuotesBusy = true;
  try {
    const q = await api(`/api/quotes?ids=${encodeURIComponent(ids.join(','))}`);
    for (const [id, v] of Object.entries(q)) S.quotes[id] = { ...(S.quotes[id] || {}), ...v };
    pfQuotesAt = Date.now(); renderCredit();
    renderPortfolio();
  } catch (_) { /* stil */ } finally { pfQuotesBusy = false; }
}
function renderPortfolio() {
  sideTab();
  if (!PF.configured.length) return;
  // per broker, dan grootste waarde eerst
  const items = [...PF.items].sort((a, b) => (a.broker > b.broker ? 1 : a.broker < b.broker ? -1 : 0) || (Math.abs(b.value || 0) - Math.abs(a.value || 0)));
  let html = '';
  for (const [svc, err] of Object.entries(PF.errors)) html += `<li class="pf-err">${escapeHtml(SVC_LABEL[svc] || svc)}: ${escapeHtml(err)}</li>`;
  if (items.length) html += `<li class="pf-cols"><span></span><span></span><span></span>` +
    `<button data-sw title="${PF.day ? 'Sinds het slot van de vorige dag: aandelen de vorige handelsdag, crypto 00:00 UTC (01:00/02:00 NL)' : 'Sinds aankoop, procent t.o.v. je inleg'} · klik: ${PF.day ? 'totaal' : 'vandaag'}">` +
    `${PF.day ? 'Vandaag' : 'Totaal'} <i>⇄</i></button></li>`;
  const sums = new Map(); // per munt: totaal, vandaag, inleg, waarde bij het vorige slot
  html += items.map(it => {
    const dp = dayPnl(it), q = it.id && S.quotes[it.id];
    const dtip = dp == null ? 'Geen vorig slot bekend' : `Sinds vorig slot ${fmtNum(dayRef(it), dayRef(it) < 1 ? 6 : 2)} → ${fmtNum(q.last, q.last < 1 ? 6 : 2)}: ${fmtMoney(dp, it.pnlCcy)} (${fmtPct(dayPct(it))})`;
    const tp = totalPct(it), ttip = `Sinds aankoop: ${fmtMoney(it.pnl, it.pnlCcy)}` + (tp == null ? '' : ` (${fmtPct(tp)} op een inleg van ${fmtMoney(costOf(it), it.pnlCcy).replace(/^[+−]/, '')})`);
    const g = ccyGroup(it.pnlCcy), sm = sums.get(g) || { ccy: it.pnlCcy, pnl: 0, cost: 0, day: 0, open: 0, dayN: 0 };
    if (it.pnl != null && costOf(it) > 0) { sm.pnl += it.pnl; sm.cost += costOf(it); }
    if (dp != null) { sm.day += dp; sm.open += Math.abs(it.value) - dirOf(it) * dp; sm.dayN++; } // open = waarde bij het vorige slot
    if (g === 'USD') sm.ccy = 'USD';
    sums.set(g, sm);
    const sub = [it.kind !== it.side ? it.kind : '', it.qty != null ? fmtQty(it.qty) + (it.avg ? ' @ ' + fmtNum(it.avg, it.avg < 1 ? 6 : 2) : '') : ''].filter(Boolean).join(' · ');
    const active = S.info && it.id && S.info.id === it.id ? ' active' : '';
    return `<li data-id="${escapeHtml(it.id || '')}" class="${it.id ? '' : 'nochart'}${active}" title="${escapeHtml(it.name || '')}${it.id ? '' : ' (geen grafiek beschikbaar)'}">` +
      mktDot(it.id) + `<span class="pf-broker ${it.broker}">${it.broker === 't212' ? 'T212' : 'OKX'}</span>` +
      `<div class="wl-name"><b>${escapeHtml(it.display)} <span class="pf-side ${it.side}">${escapeHtml(String(it.side || 'long').toUpperCase())}</span></b><small>${escapeHtml(sub)}</small></div>` +
      (PF.day ? pfCells(dp, dayPct(it), it.pnlCcy, dtip) : pfCells(it.pnl, tp, it.pnlCcy, ttip)) + '</li>';
  }).join('');
  // totaalregel per munt (€, $ …)
  if (items.length) for (const sm of sums.values()) {
    const tp = sm.cost > 0 ? sm.pnl / sm.cost * 100 : null, dpp = sm.open > 0 && sm.dayN ? sm.day / sm.open * 100 : null;
    html += `<li class="pf-total"><span></span><span></span><div class="wl-name"><b>Totaal ${escapeHtml(CCY_SIGN[sm.ccy] || sm.ccy)}</b><small>inleg ${fmtMoney(sm.cost, sm.ccy).replace(/^[+−]/, '')}</small></div>` +
      (PF.day ? pfCells(sm.dayN ? sm.day : null, dpp, sm.ccy, 'Alle posities in deze munt samen, sinds het slot van de vorige dag') : pfCells(sm.pnl, tp, sm.ccy, 'Alle posities in deze munt samen, sinds aankoop')) + '</li>';
  }
  if (!items.length && !Object.keys(PF.errors).length) html += '<li class="pf-empty">Geen open posities</li>';
  $('#pfList').innerHTML = html;
  $('#pfSum').textContent = items.length ? String(items.length) : '';
}
$('#pfList').addEventListener('click', e => {
  if (e.target.closest('[data-sw]')) { PF.day = !PF.day; saveSettings({ pfDay: PF.day }); renderPortfolio(); return; } // totaal ⇄ vandaag
  const li = e.target.closest('li[data-id]'); if (!li || !li.dataset.id) return;
  if (!S.info || S.info.id !== li.dataset.id) loadSymbol(li.dataset.id, S.iv);
  showChart();
});
// Portfolio en watchlist als tabbladen; zonder gekoppelde broker alleen de watchlist.
let SIDE_TAB = 'pf';
function sideTab(t) {
  if (t) { SIDE_TAB = t; saveSettings({ sideTab: t }); }
  const aside = $('#watchlist'), hasPf = PF.configured.length > 0;
  aside.classList.toggle('no-pf', !hasPf);
  aside.dataset.tab = hasPf ? SIDE_TAB : 'wl';
}
document.querySelectorAll('.side-tab').forEach(b => b.addEventListener('click', () => sideTab(b.dataset.tab)));
$('#pfRefresh').addEventListener('click', () => loadPortfolio(true));
document.addEventListener('visibilitychange', () => { if (!document.hidden) loadPortfolio(); });

// ---------------------------------------------------------------- search

let searchSel = 0, searchResults = [], searchSeq = 0;
function openSearch(initial) {
  $('#search').classList.remove('hidden');
  const inp = $('#searchInput'); inp.value = initial || ''; inp.focus();
  runSearch();
}
function closeSearch() { $('#search').classList.add('hidden'); }
const runSearch = debounce(async () => {
  const q = $('#searchInput').value.trim();
  const seq = ++searchSeq;
  if (!q) { searchResults = []; renderSearch(q); return; }
  try { const r = await api(`/api/search?q=${encodeURIComponent(q)}`); if (seq !== searchSeq) return; searchResults = r; }
  catch (e) { if (seq !== searchSeq) return; searchResults = []; }
  searchSel = 0; renderSearch(q);
}, 180);
function renderSearch(q) {
  const ul = $('#searchList');
  if (!searchResults.length) {
    ul.innerHTML = `<li class="s-empty">${q ? 'Niets gevonden' : 'Typ een ticker: BTC, ETH/USDC, SOL, BTC perp, NVDA, MSTR, AAPL'}</li>`; return;
  }
  const inList = new Set(S.watch.map(w => w.id));
  ul.innerHTML = searchResults.map((r, i) => {
    const label = r.display.split('/')[0].replace('^', '').slice(0, 3);
    return `<li data-i="${i}" class="${i === searchSel ? 'sel' : ''}"><span class="wl-ic" style="background:hsl(${hueOf(label)} 70% 62%)">${escapeHtml(label)}</span>` +
      `<span class="s-sym">${escapeHtml(r.display)}</span><span class="s-name">${escapeHtml(r.name)}</span>` +
      `<span class="s-badge ${r.type === 'crypto' || r.type === 'perp' ? 'crypto' : ''}">${escapeHtml(r.type)} · ${escapeHtml(r.exchange)}</span>` +
      `<button class="s-add ${inList.has(r.id) ? 'in' : ''}" title="${inList.has(r.id) ? 'Staat in watchlist' : 'Aan watchlist toevoegen'}">` +
      (inList.has(r.id) ? '<svg viewBox="0 0 24 24"><path d="m5 12.5 4.5 4.5L19 7.5"/></svg>' : '<svg viewBox="0 0 24 24"><path d="M12 5v14M5 12h14"/></svg>') + '</button></li>';
  }).join('');
  const sel = $('li.sel', ul); if (sel) sel.scrollIntoView({ block: 'nearest' });
}
async function addToWatch(r) {
  if (S.watch.some(w => w.id === r.id)) return;
  try { S.watch = await api('/api/watchlist', { method: 'POST', body: { id: r.id } }); renderWatchlist(); refreshQuotes(); connectTickerWs(); toast(`${r.display} toegevoegd`); }
  catch (e) { toast(e.message, true); }
}
$('#searchInput').addEventListener('input', runSearch);
$('#searchInput').addEventListener('keydown', e => {
  if (e.key === 'ArrowDown') { searchSel = Math.min(searchSel + 1, searchResults.length - 1); renderSearch('x'); e.preventDefault(); }
  else if (e.key === 'ArrowUp') { searchSel = Math.max(searchSel - 1, 0); renderSearch('x'); e.preventDefault(); }
  else if (e.key === 'Escape') closeSearch();
  else if (e.key === 'Enter') {
    const r = searchResults[searchSel]; if (!r) return;
    if (e.shiftKey) { addToWatch(r).then(() => renderSearch('x')); return; }
    closeSearch(); loadSymbol(r.id, S.iv); showChart();
  }
});
$('#searchList').addEventListener('click', e => {
  const li = e.target.closest('li[data-i]'); if (!li) return;
  const r = searchResults[+li.dataset.i];
  if (e.target.closest('.s-add')) { addToWatch(r).then(() => renderSearch('x')); return; }
  closeSearch(); loadSymbol(r.id, S.iv); showChart();
});
$('#search').addEventListener('mousedown', e => { if (e.target.id === 'search') closeSearch(); });
$('#symbolBtn').addEventListener('click', () => openSearch(''));

function escapeHtml(s) { return String(s == null ? '' : s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c])); }

// ================================================================ tekenlaag

const overlay = $('#overlay');
const ctx = overlay.getContext('2d');
let needDraw = true, viewKey = '';

function findBar(t) { // index van de laatste bar met time <= t (of -1)
  const b = S.bars; let lo = 0, hi = b.length - 1, ans = -1;
  while (lo <= hi) { const m = (lo + hi) >> 1; if (b[m].time <= t) { ans = m; lo = m + 1; } else hi = m - 1; }
  return ans;
}
function timeToLogical(t) {
  const b = S.bars, n = b.length, sec = ivSec();
  if (!n) return null;
  if (t <= b[0].time) return (t - b[0].time) / sec;
  if (t >= b[n - 1].time) return n - 1 + (t - b[n - 1].time) / sec;
  const i = findBar(t);
  const span = b[i + 1].time - b[i].time;
  return i + Math.min(1, (t - b[i].time) / span);
}
function logicalToTime(l) {
  const b = S.bars, n = b.length, sec = ivSec();
  l = Math.round(l);
  if (l < 0) return b[0].time + l * sec;
  if (l >= n) return b[n - 1].time + (l - n + 1) * sec;
  return b[l].time;
}
function geom() {
  const ts = chart.timeScale();
  const x0 = ts.logicalToCoordinate(0), x1 = ts.logicalToCoordinate(1);
  if (x0 == null || x1 == null) return null;
  return { x0, sp: x1 - x0, w: ts.width(), h: chartEl.clientHeight - ts.height() };
}
// De grafiek past een nieuw bereik pas bij de volgende frame toe. Wat wij net instelden houden we zelf bij,
// zodat snelle wielstappen en het bijladen van oude candles niet op een verouderd bereik verder rekenen.
let pendingRange = null, pendingSeq = 0;
const nextFrames = () => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
function setRange(from, to) {
  pendingRange = { from, to }; const seq = ++pendingSeq;
  chart.timeScale().setVisibleLogicalRange(pendingRange);
  requestAnimationFrame(() => requestAnimationFrame(() => { if (seq === pendingSeq) pendingRange = null; }));
}
// Na setData past de grafiek het bereik soms een frame later nog aan; zet het dan nog eens, tenzij er intussen
// (bijv. door het muiswiel) al een nieuwer bereik is ingesteld.
function setRangeStable(from, to) {
  setRange(from, to); const seq = pendingSeq;
  const check = n => requestAnimationFrame(() => requestAnimationFrame(() => {
    if (seq !== pendingSeq) return;
    const r = chart.timeScale().getVisibleLogicalRange();
    if (r && (Math.abs(r.from - from) > 0.5 || Math.abs(r.to - to) > 0.5)) { setRange(from, to); if (n > 0) check(n - 1); }
  }));
  check(2);
}
function curRange() { return pendingRange || chart.timeScale().getVisibleLogicalRange(); }
function curGeom() {
  const g = geom(); if (!g || !pendingRange) return g;
  const r = chart.timeScale().getVisibleLogicalRange(); if (!r) return g;
  const off = g.x0 + r.from * g.sp, pxw = (r.to - r.from) * g.sp;
  const sp = pxw / (pendingRange.to - pendingRange.from);
  return { ...g, sp, x0: off - pendingRange.from * sp };
}

function xOfTime(g, t) { const l = timeToLogical(t); return l == null ? null : g.x0 + l * g.sp; }
function yOf(p) { return candles.priceToCoordinate(p); }
function priceAt(y) { return candles.coordinateToPrice(y); }
function pointAt(x, y, snap = S.magnet) {
  const g = geom(); if (!g) return null;
  const l = Math.round((x - g.x0) / g.sp);
  let price = priceAt(y);
  if (price == null) return null;
  if (snap && l >= 0 && l < S.bars.length) {
    const b = S.bars[l]; let best = null, bd = Infinity;
    for (const v of [b.open, b.high, b.low, b.close]) { const d = Math.abs(yOf(v) - y); if (d < bd) { bd = d; best = v; } }
    if (best != null && bd < 40) price = best;
  }
  return { t: logicalToTime(l), p: price };
}

function fibLevels(d) { return FIB_LEVELS.map(([lv, col]) => ({ lv, col: tint(col), price: d.p[1].p + (d.p[0].p - d.p[1].p) * lv })); }

function draw() {
  const g = geom();
  const dpr = window.devicePixelRatio || 1;
  const w = g ? g.w : 0, h = g ? Math.max(0, g.h) : 0;
  if (overlay.width !== Math.round(w * dpr) || overlay.height !== Math.round(h * dpr)) {
    overlay.width = Math.round(w * dpr); overlay.height = Math.round(h * dpr);
    overlay.style.width = w + 'px'; overlay.style.height = h + 'px';
  }
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.clearRect(0, 0, w, h);
  if (!g || !S.bars.length) return;
  ctx.save(); ctx.beginPath(); ctx.rect(0, 0, w, h); ctx.clip();
  const list = S.hide ? [] : S.drawings.slice();
  if (S.draft) list.push(S.draft);
  for (const d of list) {
    try { drawOne(g, d, d === S.draft || d.id === S.sel, d.id === S.hover); } catch (_) { /* punt buiten beeld */ }
  }
  ctx.restore();
}

function lineStyle(color, width = 1.5, dash = []) { ctx.strokeStyle = color; ctx.lineWidth = width; ctx.setLineDash(dash); }
function seg(x1, y1, x2, y2) { ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke(); }
function handle(x, y) {
  ctx.setLineDash([]); ctx.beginPath(); ctx.arc(x, y, 5, 0, Math.PI * 2);
  ctx.fillStyle = T().bg; ctx.fill(); ctx.lineWidth = 1.8; ctx.strokeStyle = tint(ACCENT); ctx.stroke();
}
function label(text, x, y, color, align = 'left', bg = null) {
  ctx.font = '11px Inter, ui-sans-serif, system-ui, sans-serif';
  ctx.textAlign = align; ctx.textBaseline = 'middle';
  if (bg) {
    const m = ctx.measureText(text).width + 10; const bx = align === 'right' ? x - m : align === 'center' ? x - m / 2 : x;
    ctx.fillStyle = bg; roundRect(bx, y - 9, m, 18, 4); ctx.fill();
    ctx.fillStyle = color; ctx.fillText(text, align === 'right' ? x - 5 : align === 'center' ? x : x + 5, y);
  } else { ctx.fillStyle = color; ctx.fillText(text, x, y); }
}
function roundRect(x, y, w, h, r) { ctx.beginPath(); ctx.moveTo(x + r, y); ctx.arcTo(x + w, y, x + w, y + h, r); ctx.arcTo(x + w, y + h, x, y + h, r); ctx.arcTo(x, y + h, x, y, r); ctx.arcTo(x, y, x + w, y, r); ctx.closePath(); }
function hexA(hex, a) { const n = parseInt(hex.slice(1), 16); return `rgba(${n >> 16 & 255},${n >> 8 & 255},${n & 255},${a})`; }

function pts(g, d) { return d.p.map(pt => ({ x: xOfTime(g, pt.t), y: yOf(pt.p) })); }

function posCalc(d) {
  const e = d.p[0].p, long = d.type === 'long';
  const riskAmt = (d.acct || 1000) * (d.risk || 1) / 100;
  const stopDist = Math.abs(e - d.sl), tpDist = Math.abs(d.tp - e);
  const qty = stopDist > 0 ? riskAmt / stopDist : 0;
  const notional = qty * e;
  return { e, long, riskAmt, qty, notional, lev: notional / (d.acct || 1000), rr: stopDist ? tpDist / stopDist : 0,
    tpPct: (d.tp - e) / e * 100, slPct: (d.sl - e) / e * 100, reward: qty * tpDist };
}
function fmtQty(q) { return fmt(q, q >= 100 ? 2 : q >= 1 ? 4 : 6); }
function baseUnit() { return S.info ? (S.info.source === 'okx' ? S.info.display.split('/')[0] : S.info.symbol) : ''; }
function quoteUnit() { return S.info ? (S.info.currency || '') : ''; }

function drawPosition(g, d, selected, hovered) {
  const c = posCalc(d);
  const x1 = xOfTime(g, d.p[0].t), x2 = xOfTime(g, d.p[1].t);
  const yE = yOf(c.e), yT = yOf(d.tp), yS = yOf(d.sl);
  if ([x1, x2, yE, yT, yS].some(v => v == null)) return;
  const xl = Math.min(x1, x2), w = Math.abs(x2 - x1);
  ctx.fillStyle = 'rgba(46,189,133,0.16)'; ctx.fillRect(xl, Math.min(yE, yT), w, Math.abs(yT - yE));
  ctx.fillStyle = 'rgba(246,70,93,0.16)'; ctx.fillRect(xl, Math.min(yE, yS), w, Math.abs(yS - yE));
  // open P&L: vanaf de entry tot de huidige prijs, zolang de positie 'loopt'
  const n = S.bars.length, last = n ? S.bars[n - 1] : null;
  let pnl = null, outcome = null;
  if (last && last.time >= d.p[0].t) {
    // welk niveau wordt na de entry het eerst geraakt? (zelfde candle: stop eerst, voorzichtig)
    let cur = last.close, tHit = last.time;
    const iStart = Math.max(0, findBar(d.p[0].t) + 1);
    for (let i = iStart; i < n && S.bars[i].time <= d.p[1].t; i++) {
      const b = S.bars[i];
      const slHit = c.long ? b.low <= d.sl : b.high >= d.sl, tpHit = c.long ? b.high >= d.tp : b.low <= d.tp;
      if (slHit) { outcome = 'stop'; cur = d.sl; tHit = b.time; break; }
      if (tpHit) { outcome = 'doel'; cur = d.tp; tHit = b.time; break; }
    }
    const yC = yOf(cur);
    const xNow = Math.min(Math.max(xOfTime(g, tHit), xl), xl + w);
    const win = c.long ? cur >= c.e : cur <= c.e;
    ctx.fillStyle = win ? 'rgba(46,189,133,0.28)' : 'rgba(246,70,93,0.28)';
    ctx.fillRect(xl, Math.min(yE, yC), xNow - xl, Math.abs(yC - yE));
    pnl = (c.long ? cur - c.e : c.e - cur) * c.qty;
  }
  lineStyle(selected || hovered ? T().entryHi : T().entry, 1.2); seg(xl, yE, xl + w, yE);
  lineStyle('rgba(46,189,133,0.9)', 1); seg(xl, yT, xl + w, yT);
  lineStyle('rgba(246,70,93,0.9)', 1); seg(xl, yS, xl + w, yS);
  const xm = xl + w / 2, show = selected || hovered;
  const up = (y1, y2) => y1 < y2;
  if (show) {
    const tpY = up(yT, yE) ? yT - 13 : yT + 13, slY = up(yS, yE) ? yS - 13 : yS + 13;
    label(`Doel ${fmtP(d.tp)} (${fmtPct(c.tpPct)}) · +${fmt(c.reward, 2)} ${quoteUnit()}`, xm, tpY, '#fff', 'center', 'rgba(32,140,98,0.95)');
    label(`Stop ${fmtP(d.sl)} (${fmtPct(c.slPct)}) · -${fmt(c.riskAmt, 2)} ${quoteUnit()}`, xm, slY, '#fff', 'center', 'rgba(196,52,72,0.95)');
  }
  let mid = `${c.long ? 'Long' : 'Short'} · R:R ${fmt(c.rr, 2)}`;
  if (show) mid += ` · ${fmtQty(c.qty)} ${baseUnit()} · ${fmt(c.notional, 0)} ${quoteUnit()} (${fmt(c.lev, 1)}x)`;
  if (pnl != null) mid += ` · ${outcome === 'doel' ? 'Doel geraakt ' : outcome === 'stop' ? 'Stop geraakt ' : 'P&L '}${pnl >= 0 ? '+' : ''}${fmt(pnl, 2)} (${fmt(pnl / c.riskAmt, 2)}R)`;
  label(mid, xm, yE, '#e6e9ef', 'center', 'rgba(42,50,66,0.95)');
  if (selected) { handle(xl, yE); handle(xl, yT); handle(xl, yS); handle(xl + w, yE); }
}

function drawOne(g, d, selected, hovered) {
  const c = tint(d.color || ACCENT);
  if (d.type === 'long' || d.type === 'short') return drawPosition(g, d, selected, hovered);
  const P = pts(g, d);
  const lw = hovered || selected ? 2 : 1.5;
  if (d.type === 'trend') {
    let [a, b] = P;
    let bx = b.x, by = b.y;
    if (d.extend && a.x !== b.x) { const k = (b.y - a.y) / (b.x - a.x); bx = b.x > a.x ? g.w : 0; by = a.y + k * (bx - a.x); }
    lineStyle(c, lw); seg(a.x, a.y, bx, by);
    if (selected) { handle(a.x, a.y); handle(b.x, b.y); }
  } else if (d.type === 'hline' || d.type === 'ray') {
    const y = P[0].y; const x = d.type === 'ray' ? P[0].x : 0;
    lineStyle(c, lw); seg(x, y, g.w, y);
    label(fmtP(d.p[0].p), g.w - 4, y, T().onColor, 'right', c);
    if (selected) handle(d.type === 'ray' ? P[0].x : Math.min(g.w - 90, Math.max(30, g.w / 2)), y);
  } else if (d.type === 'rect') {
    const [a, b] = P;
    ctx.fillStyle = hexA(c, 0.12); ctx.fillRect(Math.min(a.x, b.x), Math.min(a.y, b.y), Math.abs(b.x - a.x), Math.abs(b.y - a.y));
    lineStyle(c, lw); ctx.strokeRect(Math.min(a.x, b.x), Math.min(a.y, b.y), Math.abs(b.x - a.x), Math.abs(b.y - a.y));
    if (selected) { handle(a.x, a.y); handle(b.x, b.y); handle(a.x, b.y); handle(b.x, a.y); }
  } else if (d.type === 'fib') {
    const [a, b] = P;
    const xl = Math.min(a.x, b.x), xr = d.extend ? g.w : Math.max(a.x, b.x);
    const lvls = fibLevels(d).map(l => ({ ...l, y: yOf(l.price) }));
    for (let i = 0; i < lvls.length - 1; i++) {
      const l1 = lvls[i], l2 = lvls[i + 1];
      ctx.fillStyle = hexA(l2.col, 0.07); ctx.fillRect(xl, Math.min(l1.y, l2.y), xr - xl, Math.abs(l2.y - l1.y));
    }
    for (const l of lvls) {
      lineStyle(l.col, hovered || selected ? 1.6 : 1.2); seg(xl, l.y, xr, l.y);
      const txt = `${l.lv} (${fmtP(l.price)})`;
      if (xl > 130) label(txt, xl - 4, l.y, l.col, 'right', T().chip);
      else label(txt, xl + 4, l.y - 10, l.col, 'left', T().chip);
    }
    lineStyle(T().cross, 1, [4, 4]); seg(a.x, a.y, b.x, b.y); ctx.setLineDash([]);
    if (selected) { handle(a.x, a.y); handle(b.x, b.y); }
  } else if (d.type === 'measure') {
    const [a, b] = P;
    const up = d.p[1].p >= d.p[0].p;
    const col = tint(up ? UP : DOWN);
    ctx.fillStyle = hexA(col, 0.16);
    ctx.fillRect(Math.min(a.x, b.x), Math.min(a.y, b.y), Math.abs(b.x - a.x), Math.abs(b.y - a.y));
    lineStyle(col, 1.2); seg(a.x, (a.y + b.y) / 2, b.x, (a.y + b.y) / 2); seg((a.x + b.x) / 2, a.y, (a.x + b.x) / 2, b.y);
    const dp = d.p[1].p - d.p[0].p;
    const g2 = geom(); const bars = Math.round((timeToLogical(d.p[1].t) - timeToLogical(d.p[0].t)));
    const txt = `${dp >= 0 ? '+' : ''}${fmtP(dp)} (${fmtPct(pct(d.p[1].p, d.p[0].p))}) · ${bars} bars · ${fmtDur(Math.abs(d.p[1].t - d.p[0].t))}`;
    void g2;
    label(txt, (a.x + b.x) / 2, up ? Math.min(a.y, b.y) - 16 : Math.max(a.y, b.y) + 16, '#fff', 'center', col);
  }
}

// ---------------------------------------------------------------- hit-testing

function distSeg(px, py, x1, y1, x2, y2) {
  const dx = x2 - x1, dy = y2 - y1; const l2 = dx * dx + dy * dy;
  let t = l2 ? ((px - x1) * dx + (py - y1) * dy) / l2 : 0; t = Math.max(0, Math.min(1, t));
  return Math.hypot(px - (x1 + t * dx), py - (y1 + t * dy));
}
function handlesOf(g, d) {
  const P = pts(g, d);
  if (d.type === 'hline') return [];
  if (d.type === 'long' || d.type === 'short') {
    const x1 = Math.min(P[0].x, P[1].x), x2 = Math.max(P[0].x, P[1].x), yE = yOf(d.p[0].p);
    return [{ x: x1, y: yE, k: 'entry' }, { x: x1, y: yOf(d.tp), k: 'tp' }, { x: x1, y: yOf(d.sl), k: 'sl' }, { x: x2, y: yE, k: 'end' }];
  }
  if (d.type === 'rect') return [{ ...P[0], k: 0 }, { ...P[1], k: 1 }, { x: P[0].x, y: P[1].y, k: 'a' }, { x: P[1].x, y: P[0].y, k: 'b' }];
  return P.map((p, k) => ({ ...p, k }));
}
function hit(x, y) {
  const g = geom(); if (!g || S.hide) return null;
  const order = S.drawings.slice().reverse();
  const sel = S.drawings.find(d => d.id === S.sel);
  if (sel) { order.splice(order.indexOf(sel), 1); order.unshift(sel); }
  for (const d of order) {
    if (d.id === S.sel) for (const hnd of handlesOf(g, d)) if (Math.hypot(hnd.x - x, hnd.y - y) <= 8) return { d, handle: hnd.k };
    const P = pts(g, d);
    let hitIt = false;
    if (d.type === 'trend') {
      let bx = P[1].x, by = P[1].y;
      if (d.extend && P[0].x !== P[1].x) { const k = (P[1].y - P[0].y) / (P[1].x - P[0].x); bx = P[1].x > P[0].x ? g.w : 0; by = P[0].y + k * (bx - P[0].x); }
      hitIt = distSeg(x, y, P[0].x, P[0].y, bx, by) < 6;
    } else if (d.type === 'long' || d.type === 'short') {
      const x1 = Math.min(P[0].x, P[1].x), x2 = Math.max(P[0].x, P[1].x);
      const ys = [yOf(d.tp), yOf(d.sl)];
      hitIt = x >= x1 - 4 && x <= x2 + 4 && y >= Math.min(...ys) - 4 && y <= Math.max(...ys) + 4;
    } else if (d.type === 'hline') hitIt = Math.abs(y - P[0].y) < 6;
    else if (d.type === 'ray') hitIt = Math.abs(y - P[0].y) < 6 && x >= P[0].x - 6;
    else if (d.type === 'rect') {
      const x1 = Math.min(P[0].x, P[1].x), x2 = Math.max(P[0].x, P[1].x), y1 = Math.min(P[0].y, P[1].y), y2 = Math.max(P[0].y, P[1].y);
      hitIt = x >= x1 - 5 && x <= x2 + 5 && y >= y1 - 5 && y <= y2 + 5;
    } else if (d.type === 'fib') {
      const xl = Math.min(P[0].x, P[1].x) - 4, xr = (d.extend ? g.w : Math.max(P[0].x, P[1].x)) + 4;
      if (x >= xl && x <= xr) hitIt = fibLevels(d).some(l => Math.abs(yOf(l.price) - y) < 5);
      if (!hitIt) hitIt = distSeg(x, y, P[0].x, P[0].y, P[1].x, P[1].y) < 5;
    }
    if (hitIt) return { d, handle: null };
  }
  return null;
}

// ---------------------------------------------------------------- interactie

function rel(e) { const r = chartEl.getBoundingClientRect(); return { x: e.clientX - r.left, y: e.clientY - r.top }; }
function inPane(p) { const g = geom(); return g && p.x >= 0 && p.y >= 0 && p.x < g.w && p.y < g.h; }
let swallow = false;
function block(e) { e.preventDefault(); e.stopPropagation(); e.stopImmediatePropagation(); }

function snapshot() { S.history.push(JSON.stringify(S.drawings)); if (S.history.length > 60) S.history.shift(); }
const persist = debounce(() => {
  if (!S.info) return;
  const id = S.info.id;
  api(`/api/drawings?id=${encodeURIComponent(id)}`, { method: 'PUT', body: S.drawings.filter(d => !d.temp) }).catch(e => toast('Opslaan tekeningen: ' + e.message, true));
}, 400);
function changed() { needDraw = true; persist(); renderDrawBar(); }

function setTool(t) {
  S.tool = t; S.draft = null;
  $$('#tools [data-tool]').forEach(b => b.classList.toggle('active', b.dataset.tool === t));
  chartEl.dataset.cursor = t === 'cursor' ? '' : 'draw';
  needDraw = true;
}

chartEl.addEventListener('pointerdown', e => {
  swallow = false;
  if (e.button !== 0) return;
  const p = rel(e); if (!inPane(p) || !S.bars.length) return;

  // tweede klik van een klik-klik-tekening
  if (S.draft && S.draft.pending) {
    block(e); swallow = true;
    finishDraft(); return;
  }
  const tool = S.tool !== 'cursor' ? S.tool : (e.shiftKey ? 'measure' : null);
  if (tool) {
    block(e); swallow = true;
    if (S.measure && tool === 'measure') { S.measure = null; }
    const pt = pointAt(p.x, p.y); if (!pt) return;
    if (tool === 'long' || tool === 'short') {
      snapshot();
      const g = geom();
      const span = Math.abs(priceAt(0) - priceAt(g.h)) || pt.p * 0.02;
      const dist = span * 0.06, sgn = tool === 'long' ? 1 : -1;
      const l0 = Math.round((p.x - g.x0) / g.sp);
      const d = { id: uid(), type: tool, p: [pt, { t: logicalToTime(l0 + Math.max(12, Math.round(120 / g.sp))), p: pt.p }],
        tp: pt.p + sgn * 2 * dist, sl: pt.p - sgn * dist,
        acct: S.settings.posAcct || 1000, risk: S.settings.posRisk || 1 };
      S.drawings.push(d); S.sel = d.id; setTool('cursor'); changed(); return;
    }
    if (tool === 'hline' || tool === 'ray') {
      snapshot();
      const d = { id: uid(), type: tool, p: [pt], color: ACCENT };
      S.drawings.push(d); S.sel = d.id; setTool('cursor'); changed(); return;
    }
    S.draft = { id: 'draft', type: tool, p: [pt, { ...pt }], color: tool === 'fib' ? undefined : ACCENT, start: p, pending: false, measureTemp: tool === 'measure' };
    S.drag = { kind: 'draft' };
    S.sel = null; needDraw = true; renderDrawBar();
    return;
  }
  const h = hit(p.x, p.y);
  if (h) {
    block(e); swallow = true;
    S.sel = h.d.id; snapshot();
    const g = geom();
    S.drag = { kind: h.handle == null ? 'move' : 'handle', d: h.d, handle: h.handle, start: p,
      orig: h.d.p.map(pt => ({ l: timeToLogical(pt.t), p: pt.p })), origTp: h.d.tp, origSl: h.d.sl, g0: g, moved: false };
    needDraw = true; renderDrawBar();
  } else if (S.sel) { S.sel = null; needDraw = true; renderDrawBar(); }
  if (S.measureShown) { S.drawings = S.drawings.filter(d => d.type !== 'measure'); S.measureShown = false; needDraw = true; }
}, true);
for (const ev of ['mousedown', 'touchstart']) chartEl.addEventListener(ev, e => { if (swallow) block(e); }, { capture: true, passive: false });
// Slepen in de grafiek: ook omhoog/omlaag. LWC schuift de prijsas alleen mee als autoscale uit staat en beslist dat
// bij de eerste beweging; dus bij indrukken uitzetten en bij loslaten terugzetten als er nauwelijks verticaal gesleept is.
let pan = null;
chartEl.addEventListener('pointerdown', e => {
  if (e.pointerType === 'touch' && touchPts.size > 1) { // tweede vinger: geen slepen maar knijpen
    if (pan && pan.wasAuto) chart.priceScale('right').applyOptions({ autoScale: true });
    pan = null; startVPinch(); return;
  }
  pan = null;
  if (swallow || e.button !== 0) return;
  const p = rel(e); if (!inPane(p) || !S.bars.length) return;
  const ps = chart.priceScale('right');
  pan = { y: e.clientY, wasAuto: ps.options().autoScale };
  if (pan.wasAuto) ps.applyOptions({ autoScale: false });
}, true);
// Twee vingers boven elkaar: alleen de prijs (verticaal) schalen; LWC's eigen knijpen doet alleen de tijd.
let vpinch = null;
function startVPinch() {
  const [a, b] = [...touchPts.values()]; if (!a || !b) return;
  const dx = Math.abs(a.x - b.x), dy = Math.abs(a.y - b.y);
  if (dy < dx * 1.3 || dy < 30) return;
  const ps = chart.priceScale('right'), r = ps.getVisibleRange(); if (!r) return;
  const midY = (a.y + b.y) / 2, pMid = candles.coordinateToPrice(midY); if (pMid == null) return;
  vpinch = { d0: dy, span0: r.to - r.from, pMid };
  chart.applyOptions({ handleScale: { pinch: false }, handleScroll: { horzTouchDrag: false, vertTouchDrag: false } });
}
function endVPinch() {
  if (!vpinch) return;
  vpinch = null;
  chart.applyOptions({ handleScale: { pinch: true }, handleScroll: { horzTouchDrag: true, vertTouchDrag: true } });
  renderAutoScale();
}
chartEl.addEventListener('pointermove', e => {
  if (!vpinch || e.pointerType !== 'touch' || touchPts.size < 2) return;
  const [a, b] = [...touchPts.values()];
  const span = vpinch.span0 * vpinch.d0 / Math.max(Math.abs(a.y - b.y), 10);
  const g = geom(); if (!g) return;
  const m = chart.priceScale('right').options().scaleMargins || { top: 0, bottom: 0 };
  const inner = g.h * (1 - m.top - m.bottom), midY = (a.y + b.y) / 2;
  const to = vpinch.pMid + (midY - g.h * m.top) / inner * span; // prijs onder het midden van de vingers blijft staan
  chart.priceScale('right').setVisibleRange({ from: to - span, to });
}, true);
window.addEventListener('pointerup', () => setTimeout(renderAutoScale, 0)); // na slepen op de prijsas
window.addEventListener('pointerup', e => {
  if (!pan) return;
  const moved = Math.abs(e.clientY - pan.y);
  if (pan.wasAuto && moved < 6) chart.priceScale('right').applyOptions({ autoScale: true });
  pan = null; renderAutoScale();
});
chartEl.addEventListener('dblclick', () => setTimeout(renderAutoScale, 0)); // LWC: dubbelklik op de prijsas = autoscale terug
function renderAutoScale() { $('#zoomBar [data-zoom="auto"]').classList.toggle('active', !!chart.priceScale('right').options().autoScale); }

chartEl.addEventListener('pointerleave', e => { if (e.pointerType !== 'touch') mouse.in = false; }); // vinger optillen = ook 'leave'
window.addEventListener('pointermove', e => {
  const p = rel(e);
  if (touchPts.size < 2) { mouse.x = p.x; mouse.y = p.y; mouse.in = !!(e.target.closest && e.target.closest('#chart')); }
  if (S.drag) {
    const g = geom(); if (!g) return;
    if (S.drag.kind === 'draft' && S.draft) {
      const pt = pointAt(p.x, p.y); if (pt) S.draft.p[1] = pt;
      needDraw = true; return;
    }
    const d = S.drag.d;
    const pr = priceAt(p.y), pr0 = priceAt(S.drag.start.y);
    if (pr == null || pr0 == null) return;
    if (Math.hypot(p.x - S.drag.start.x, p.y - S.drag.start.y) > 2) S.drag.moved = true;
    if (S.drag.kind === 'move') {
      const dl = Math.round((p.x - S.drag.start.x) / g.sp), dp = pr - pr0;
      d.p = S.drag.orig.map(o => ({ t: logicalToTime(Math.round(o.l) + dl), p: o.p + dp }));
      if (S.drag.origTp != null) { d.tp = S.drag.origTp + dp; d.sl = S.drag.origSl + dp; }
    } else {
      const pt = pointAt(p.x, p.y); if (!pt) return;
      const k = S.drag.handle;
      if (d.type === 'long' || d.type === 'short') {
        if (k === 'entry') {
          const lEnd = timeToLogical(d.p[1].t), lNew = Math.round(timeToLogical(pt.t));
          d.p[0] = { t: pt.t, p: pt.p }; d.p[1] = { t: lNew >= lEnd ? logicalToTime(lNew + 1) : d.p[1].t, p: pt.p };
        } else if (k === 'tp') d.tp = pt.p;
        else if (k === 'sl') d.sl = pt.p;
        else if (k === 'end') { if (timeToLogical(pt.t) > timeToLogical(d.p[0].t)) d.p[1] = { t: pt.t, p: d.p[0].p }; }
        const e = d.p[0].p, eps = Math.abs(e) * 1e-5;
        if (d.type === 'long') { d.tp = Math.max(d.tp, e + eps); d.sl = Math.min(d.sl, e - eps); }
        else { d.tp = Math.min(d.tp, e - eps); d.sl = Math.max(d.sl, e + eps); }
      } else if (d.type === 'hline') d.p[0] = { t: d.p[0].t, p: pt.p };
      else if (k === 'a') { d.p[0] = { t: pt.t, p: d.p[0].p }; d.p[1] = { t: d.p[1].t, p: pt.p }; }
      else if (k === 'b') { d.p[1] = { t: pt.t, p: d.p[1].p }; d.p[0] = { t: d.p[0].t, p: pt.p }; }
      else d.p[k] = pt;
    }
    needDraw = true; return;
  }
  if (S.draft && S.draft.pending) { const pt = pointAt(p.x, p.y); if (pt) { S.draft.p[1] = pt; needDraw = true; } return; }
  if (e.target.closest && !e.target.closest('#chart')) { if (S.hover) { S.hover = null; needDraw = true; } return; }
  if (S.tool !== 'cursor') return;
  const h = inPane(p) ? hit(p.x, p.y) : null;
  const id = h ? h.d.id : null;
  if (id !== S.hover) { S.hover = id; needDraw = true; }
  chartEl.dataset.cursor = h ? (h.handle != null ? 'point' : 'move') : '';
});

window.addEventListener('pointerup', e => {
  if (!S.drag) return;
  const drag = S.drag; S.drag = null;
  if (drag.kind === 'draft' && S.draft) {
    const p = rel(e);
    if (Math.hypot(p.x - S.draft.start.x, p.y - S.draft.start.y) > 6) finishDraft();
    else S.draft.pending = true; // klik-klik modus: volgende klik zet het tweede punt
    return;
  }
  if (drag.moved) changed(); else S.history.pop();
});

function finishDraft() {
  const d = S.draft; S.draft = null;
  if (!d) return;
  if (d.type === 'measure') {
    S.drawings = S.drawings.filter(x => x.type !== 'measure');
    S.drawings.push({ id: uid(), type: 'measure', p: d.p, temp: true }); S.measureShown = true;
    setTool('cursor'); needDraw = true; return;
  }
  snapshot();
  const nd = { id: uid(), type: d.type, p: d.p };
  if (d.type !== 'fib') nd.color = d.color || ACCENT;
  S.drawings.push(nd); S.sel = nd.id; setTool('cursor'); changed();
}

$('#tools').addEventListener('click', e => {
  const b = e.target.closest('button'); if (!b) return;
  if (b.dataset.tool) setTool(b.dataset.tool === S.tool && b.dataset.tool !== 'cursor' ? 'cursor' : b.dataset.tool);
  else if (b.dataset.toggle === 'magnet') { S.magnet = !S.magnet; b.classList.toggle('active', S.magnet); saveSettings({ magnet: S.magnet }); }
  else if (b.dataset.toggle === 'hide') { S.hide = !S.hide; b.classList.toggle('active', S.hide); S.sel = null; renderDrawBar(); needDraw = true; }
  else if (b.dataset.action === 'undo') undo();
  else if (b.dataset.action === 'clear') {
    const n = S.drawings.filter(d => !d.temp).length;
    if (!n) return;
    if (!confirm(`Alle ${n} tekening(en) van ${S.info.display} wissen?`)) return;
    snapshot(); S.drawings = []; S.sel = null; changed();
  }
});
function undo() {
  const prev = S.history.pop(); if (prev == null) return;
  S.drawings = JSON.parse(prev); S.sel = null; changed();
}
function deleteSelected() {
  if (!S.sel) return;
  snapshot(); S.drawings = S.drawings.filter(d => d.id !== S.sel); S.sel = null; changed();
}

// zwevende balk voor de geselecteerde tekening
function renderDrawBar() {
  const bar = $('#drawBar');
  const d = S.drawings.find(x => x.id === S.sel);
  if (!d || d.temp) { bar.classList.add('hidden'); return; }
  const names = { trend: 'Trendlijn', hline: 'Horizontale lijn', ray: 'Straal', rect: 'Rechthoek', fib: 'Fibonacci', long: 'Long-positie', short: 'Short-positie' };
  let html = `<span style="color:var(--muted);font-size:12px;padding:0 6px">${names[d.type] || ''}</span><span class="dsep"></span>`;
  if (d.type === 'long' || d.type === 'short') {
    html += `<label class="dfield">Account<input type="number" min="1" step="any" data-f="acct" value="${d.acct || 1000}"><i>${escapeHtml(quoteUnit())}</i></label>` +
      `<label class="dfield">Risico<input type="number" min="0.01" step="0.1" data-f="risk" value="${d.risk || 1}"><i>%</i></label>` +
      `<span class="dsep"></span><button data-act="side" title="Long ⇄ short">⇅ ${d.type === 'long' ? 'Maak short' : 'Maak long'}</button>` +
      `<button class="order" disabled title="Orders plaatsen via OKX komt later">Order plaatsen</button>`;
  } else if (d.type !== 'fib') html += COLORS.map(c => `<span class="dot ${d.color === c ? 'active' : ''}" data-color="${c}" style="background:${tint(c)}"></span>`).join('') + '<span class="dsep"></span>';
  if (d.type === 'fib' || d.type === 'trend') html += `<button data-act="extend" class="${d.extend ? 'active' : ''}" title="Doortrekken naar rechts">Verleng →</button>`;
  if (d.type === 'fib') html += `<button data-act="flip" title="0 en 1 omwisselen">Omkeren ⇅</button>`;
  html += `<button data-act="del" class="del" title="Verwijderen (Del)"><svg viewBox="0 0 24 24"><path d="M4.5 7h15M9.5 7V4.5h5V7M6.5 7l1 13h9l1-13"/></svg></button>`;
  bar.innerHTML = html; bar.classList.remove('hidden');
}
$('#drawBar').addEventListener('pointerdown', e => e.stopPropagation());
$('#drawBar').addEventListener('change', e => {
  const f = e.target.dataset.f; if (!f) return;
  const d = S.drawings.find(x => x.id === S.sel); if (!d) return;
  const v = parseFloat(e.target.value); if (!(v > 0)) return;
  snapshot(); d[f] = v;
  S.settings[f === 'acct' ? 'posAcct' : 'posRisk'] = v; saveSettings({ [f === 'acct' ? 'posAcct' : 'posRisk']: v });
  changed();
});
$('#drawBar').addEventListener('click', e => {
  const d = S.drawings.find(x => x.id === S.sel); if (!d) return;
  const c = e.target.closest('[data-color]');
  if (c) { snapshot(); d.color = c.dataset.color; changed(); return; }
  const a = e.target.closest('[data-act]'); if (!a) return;
  if (a.dataset.act === 'del') deleteSelected();
  else if (a.dataset.act === 'extend') { snapshot(); d.extend = !d.extend; changed(); }
  else if (a.dataset.act === 'flip') { snapshot(); d.p = [d.p[1], d.p[0]]; changed(); }
  else if (a.dataset.act === 'side') {
    snapshot(); const e = d.p[0].p;
    d.type = d.type === 'long' ? 'short' : 'long'; d.tp = 2 * e - d.tp; d.sl = 2 * e - d.sl; changed();
  }
});

// ---------------------------------------------------------------- toetsenbord

document.addEventListener('keydown', e => {
  const typing = e.target.closest('input, textarea');
  if (!$('#search').classList.contains('hidden') || !$('#config').classList.contains('hidden') || typing) return;
  if (e.key === 'Escape') {
    if (S.draft || S.tool !== 'cursor') setTool('cursor');
    else if (S.sel) { S.sel = null; renderDrawBar(); }
    S.drawings = S.drawings.filter(d => d.type !== 'measure'); needDraw = true;
    closeMenus(); return;
  }
  if ((e.key === 'Delete' || e.key === 'Backspace') && S.sel) { deleteSelected(); e.preventDefault(); return; }
  if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'z') { undo(); e.preventDefault(); return; }
  if (e.altKey) {
    const map = { f: 'fib', t: 'trend', h: 'hline', j: 'ray', r: 'rect', m: 'measure', l: 'long', s: 'short' };
    const t = map[e.key.toLowerCase()] || map[(e.code || '').replace('Key', '').toLowerCase()];
    if (t) { setTool(t); e.preventDefault(); }
    return;
  }
  if (e.ctrlKey || e.metaKey) return;
  if (e.key === '+' || e.key === '=') { zoom('in'); return; }
  if (e.key === '-') { zoom('out'); return; }
  if (e.key === 'End') { zoom('now'); return; }
  if (/^[a-zA-Z0-9^]$/.test(e.key)) { openSearch(e.key); e.preventDefault(); }
});

// ---------------------------------------------------------------- render loop

window.__cv = { tvSymbol, resync, S, geom, hit, chart, candles, timeAtLogical, loadOlder, setAllData, live };

function frame() {
  flushLive();
  const g = geom();
  const key = g ? [g.x0.toFixed(2), g.sp.toFixed(4), g.w, g.h, yOf(S.bars.length ? S.bars[S.bars.length - 1].close : 0), S.bars.length].join('|') : '';
  if (key !== viewKey) { viewKey = key; needDraw = true; }
  if (needDraw) { needDraw = false; draw(); }
  requestAnimationFrame(frame);
}

// ---------------------------------------------------------------- start

(async function init() {
  try { S.settings = await api('/api/settings'); } catch (_) { S.settings = {}; }
  if (S.settings.indicators) Object.assign(S.inds, S.settings.indicators);
  if (S.settings.autoIv === false) S.autoIv = false;
  S.magnet = !!S.settings.magnet; $('[data-toggle="magnet"]').classList.toggle('active', S.magnet);
  if (S.settings.watchlistHidden) $('#app').classList.add('no-wl');
  renderIndMenu();
  renderHeader();
  requestAnimationFrame(frame);
  const wl = loadWatchlist();
  SIDE_TAB = S.settings.sideTab === 'wl' ? 'wl' : 'pf'; sideTab(); PF.day = S.settings.pfDay === true; loadPortfolio();
  const sym = S.settings.symbol || 'OKX:BTC-USDC';
  await loadSymbol(sym, S.settings.interval || '1h');
  await wl;
  renderWatchlist();
  connectTickerWs();
})();

})();
