/* CandleView backtest-paneel op BTC: range trading (long onderkant, short bovenkant) en trend volgen (kanaal-uitbraak).
 * Rekenwerk in bt-engine.js; dit bestand haalt historie op, toont resultaten en tekent ranges/trades in de grafiek. */
(function () {
'use strict';
const cv = window.__cv, E = window.BTEngine;
if (!cv || !E) return;
const $ = (s, el = document) => el.querySelector(s);
const esc = cv.escapeHtml;

const MARKETS = [
  { id: 'OKX:BTC-USDT', label: 'BTC/USDT' },
  { id: 'OKX:BTC-USDC', label: 'BTC/USDC' },
  { id: 'OKX:BTC-USDT-SWAP', label: 'BTC/USDT perp' },
];
const IVS = { '15m': 900, '1h': 3600, '4h': 14400, '1d': 86400 };
const PERIODS = { '1y': ['1 jaar', 1], '2y': ['2 jaar', 2], '4y': ['4 jaar', 4], 'all': ['Alles (2017+)', 0] };
const ALL_FROM = Date.UTC(2017, 0, 1) / 1000;

// Velden van het formulier: [sleutel, label, type, opties/stap, uitleg]
const FIELDS = [
  ['entryLen', 'Kanaal-lengte (candles)', 'num', 1, 'Instap bij een slot boven het hoogste (short: onder het laagste) van zoveel vorige candles. Instap op de open van de volgende candle.'],
  ['maLen', 'Trendfilter: gemiddelde (candles)', 'num', 10, 'Alleen long boven en short onder dit gemiddelde. 0 = geen filter.'],
  ['trailAtr', 'Meelopende stop (× ATR)', 'num', 0.25, 'Stop op zoveel ATR van het hoogste punt sinds instap (short: laagste); ook de eerste stop. Het risico per trade geldt tot hier.'],
  ['entry', 'Instap', 'sel', [['edge', 'Op de rand (limiet)'], ['reclaim', 'Reclaim (prik + slot terug)']],
    'Rand: limietorder net binnen de onder-/bovenkant. Reclaim: pas instappen als een candle buiten de range prikt en weer binnen sluit.'],
  ['target', 'Doel', 'sel', [['opposite', 'Overkant van de range'], ['mid', 'Midden van de range']], 'Waar de winst genomen wordt.'],
  ['sides', 'Richting', 'sel', [['both', 'Long + short'], ['long', 'Alleen long'], ['short', 'Alleen short']], ''],
  ['risk', 'Risico per trade (%)', 'num', 0.1, 'Verlies bij de stop, als % van het kapitaal op dat moment.'],
  ['lookback', 'Range-lengte (candles)', 'num', 1, 'Over zoveel candles wordt de range gemeten; ook de minimale duur.'],
  ['minTouches', 'Min. aanrakingen per kant', 'num', 1, 'Aparte keren dat boven- én onderkant geraakt zijn.'],
  ['zone', 'Aanraakzone (% breedte)', 'pct', 1, 'Hoe dicht bij de rand telt als aanraking.'],
  ['minCross', 'Min. keren door het midden', 'num', 1, 'Filter tegen trends: de koers moet heen en weer gaan.'],
  ['minWidthAtr', 'Breedte min (× ATR)', 'num', 0.5, ''],
  ['maxWidthAtr', 'Breedte max (× ATR)', 'num', 0.5, ''],
  ['entryFrac', 'Instap binnen rand (% breedte)', 'pct', 1, 'Alleen bij instap op de rand.'],
  ['stopAtr', 'Stop buiten rand/lont (× ATR)', 'num', 0.1, ''],
  ['stopMode', 'Stop werkt op', 'sel', [['wick', 'Elke aanraking (lont)'], ['close', 'Slotkoers + noodstop']],
    'Slotkoers: alleen uit als een candle voorbij de stop sluit; lonten tellen niet. Een noodstop verderop vangt crashes op.'],
  ['hardAtr', 'Noodstop verder (× ATR)', 'num', 0.25, 'Alleen bij stop op slotkoers. Het risico per trade (1%) geldt tot deze noodstop.'],
  ['breakAtr', 'Range gebroken bij slot buiten (× ATR)', 'num', 0.1, 'Daarna wordt een nieuwe range gezocht.'],
  ['maxLev', 'Max. hefboom', 'num', 1, 'Positie wordt kleiner als 1% risico meer hefboom zou vragen.'],
  ['makerFee', 'Fee maker (%)', 'num', 0.01, 'Limietorders: instap op de rand en het doel.'],
  ['takerFee', 'Fee taker (%)', 'num', 0.01, 'Marktorders: reclaim-instap en de stop.'],
  ['slippage', 'Slippage op stops (%)', 'num', 0.01, ''],
];

const TREND_ONLY = new Set(['entryLen', 'maLen', 'trailAtr']);
const RANGE_ONLY = new Set(['entry', 'target', 'lookback', 'minTouches', 'zone', 'minCross', 'minWidthAtr', 'maxWidthAtr', 'entryFrac',
  'stopAtr', 'stopMode', 'hardAtr', 'breakAtr', 'makerFee']);
const STRATS = { range: 'range trading', trend: 'trend volgen' };
const SPLITS = { '': 'Geen controle', '2021': 'Controle vanaf 2021', '2022': 'Controle vanaf 2022', '2023': 'Controle vanaf 2023', '2024': 'Controle vanaf 2024' };
const BT = {
  open: false, show: true, market: 'OKX:BTC-USDT', iv: '4h', period: 'all', split: '2022', opt: null,
  params: { ...E.DEFAULTS }, data: new Map(), res: null, sel: -1, busy: false, token: 0,
};

// ---------------------------------------------------------------- opbouw
const panel = document.createElement('section');
panel.id = 'bt'; panel.className = 'bt hidden';
panel.innerHTML = `
  <div class="bt-head">
    <b class="bt-title"><svg viewBox="0 0 24 24"><path d="M9 3h6M10 3v6L4.5 19a1.5 1.5 0 0 0 1.3 2h12.4a1.5 1.5 0 0 0 1.3-2L14 9V3"/><path d="M7 15h10"/></svg>Backtest</b>
    <select id="btStrat">${Object.entries(STRATS).map(([k, v]) => `<option value="${k}">${v[0].toUpperCase() + v.slice(1)}</option>`).join('')}</select>
    <select id="btMarket">${MARKETS.map(m => `<option value="${m.id}">${m.label}</option>`).join('')}</select>
    <select id="btIv">${Object.keys(IVS).map(k => `<option value="${k}">${k}</option>`).join('')}</select>
    <select id="btPeriod">${Object.entries(PERIODS).map(([k, v]) => `<option value="${k}">${v[0]}</option>`).join('')}</select>
    <select id="btSplit" title="Out-of-sample: resultaten apart tonen vóór en ná deze datum. Optimaliseren kiest alleen op de periode ervóór.">${Object.entries(SPLITS).map(([k, v]) => `<option value="${k}">${v}</option>`).join('')}</select>
    <button class="btn primary" id="btRun">Start</button>
    <button class="btn ghost" id="btOpt" title="Probeert een reeks instellingen, kiest de beste op de periode vóór de controledatum en laat zien hoe die het daarna doet">Optimaliseer</button>
    <span class="bt-status" id="btStatus"></span>
    <span class="spacer"></span>
    <label class="chk"><input type="checkbox" id="btShow" checked> In grafiek</label>
    <button class="tb-btn icon" id="btClose" title="Sluiten"><svg viewBox="0 0 24 24"><path d="M6 6l12 12M18 6 6 18"/></svg></button>
  </div>
  <div class="bt-body">
    <div class="bt-params" id="btParams"></div>
    <div class="bt-res">
      <div class="bt-verdict" id="btVerdict">Kies instellingen en druk op <b>Start</b>.</div>
      <div class="bt-stats" id="btStats"></div>
      <div class="bt-opt hidden" id="btOptBox"></div>
      <canvas id="btEq"></canvas>
    </div>
    <div class="bt-trades"><table><thead><tr><th>#</th><th>Instap</th><th></th><th>In</th><th>Uit</th><th>Reden</th><th>R</th></tr></thead><tbody id="btTrades"></tbody></table></div>
  </div>`;
document.getElementById('app').appendChild(panel);

const btn = document.createElement('button');
btn.className = 'tb-btn'; btn.id = 'btBtn'; btn.title = 'Backtest op BTC: range trading of trend volgen';
btn.innerHTML = '<svg viewBox="0 0 24 24"><path d="M9 3h6M10 3v6L4.5 19a1.5 1.5 0 0 0 1.3 2h12.4a1.5 1.5 0 0 0 1.3-2L14 9V3"/><path d="M7 15h10"/></svg><span class="lbl">Backtest</span>';
$('#indDrop').after(btn);

function renderParams() {
  const trend = BT.params.strategy === 'trend';
  $('#btParams').innerHTML = FIELDS.filter(([k]) => trend ? !RANGE_ONLY.has(k) : !TREND_ONLY.has(k)).map(([k, label, type, opt, tip]) => {
    const v = BT.params[k];
    let input;
    if (type === 'sel') input = `<select data-k="${k}">${opt.map(([val, l]) => `<option value="${val}"${val === v ? ' selected' : ''}>${l}</option>`).join('')}</select>`;
    else if (type === 'pct') input = `<input data-k="${k}" data-pct="1" type="number" step="${opt}" value="${+(v * 100).toFixed(4)}">`;
    else input = `<input data-k="${k}" type="number" step="${opt}" value="${v}">`;
    return `<label title="${esc(tip)}"><span>${label}</span>${input}</label>`;
  }).join('') + '<button class="btn ghost" id="btReset">Standaardwaarden</button>';
  const dis = BT.params.entry !== 'edge';
  const ef = $('#btParams [data-k="entryFrac"]'); if (ef) ef.closest('label').classList.toggle('off', dis);
  const ha = $('#btParams [data-k="hardAtr"]'); if (ha) ha.closest('label').classList.toggle('off', BT.params.stopMode !== 'close');
}

function readParams() {
  for (const el of panel.querySelectorAll('#btParams [data-k]')) {
    const k = el.dataset.k;
    if (el.tagName === 'SELECT') BT.params[k] = el.value;
    else { const n = parseFloat(el.value); if (!isNaN(n)) BT.params[k] = el.dataset.pct ? n / 100 : n; }
  }
  BT.params.lookback = Math.max(5, Math.min(400, Math.round(BT.params.lookback)));
  BT.params.entryLen = Math.max(2, Math.min(400, Math.round(BT.params.entryLen)));
  BT.params.maLen = Math.max(0, Math.min(400, Math.round(BT.params.maLen)));
}

function persist() {
  const p = {};
  for (const k of [...FIELDS.map(f => f[0]), 'strategy']) if (BT.params[k] !== E.DEFAULTS[k]) p[k] = BT.params[k];
  cv.saveSettings({ bt: { open: BT.open, show: BT.show, market: BT.market, iv: BT.iv, period: BT.period, split: BT.split, params: p } });
}

function setOpen(on) {
  BT.open = on;
  panel.classList.toggle('hidden', !on);
  document.getElementById('app').classList.toggle('bt-open', on);
  btn.classList.toggle('active', on);
  cv.redraw(); persist();
}

// ---------------------------------------------------------------- data
function periodFrom() {
  const yrs = PERIODS[BT.period][1];
  let from = yrs ? Math.floor(Date.now() / 1000 - yrs * 365.25 * 86400) : ALL_FROM;
  if (BT.iv === '15m') from = Math.max(from, Math.floor(Date.now() / 1000 - 2 * 365.25 * 86400)); // 15m: max 2 jaar
  return from;
}

async function getData(token) {
  const key = BT.market + '|' + BT.iv, sec = IVS[BT.iv];
  const warm = Math.min(400, Math.max(BT.params.lookback, BT.params.entryLen, BT.params.maLen)) + 60;
  const from = periodFrom(), want = from - warm * sec; // + aanloop voor ATR/range/gemiddelde
  let d = BT.data.get(key);
  if (d && d.t.length && d.fromReq <= want) return d;
  const now = Date.now() / 1000;
  const acc = { t: [], o: [], h: [], l: [], c: [], v: [] };
  let end = d && d.t.length ? d.t[0] : null;
  if (d) for (const k of Object.keys(acc)) acc[k] = d[k];
  for (;;) {
    const r = await cv.api(`/api/history?id=${encodeURIComponent(BT.market)}&interval=${BT.iv}&from=${Math.max(0, want)}&pages=10${end ? '&end=' + end : ''}`);
    if (token !== BT.token) throw new Error('afgebroken');
    for (const k of Object.keys(acc)) acc[k] = r[k].concat(acc[k]);
    const first = acc.t[0];
    status(`<span class="spinner"></span>Historie laden… ${acc.t.length.toLocaleString('nl-NL')} candles, terug tot ${fmtDate(first)} (${Math.round(Math.min(1, (now - first) / (now - want)) * 100)}%)`);
    if (!r.more || !r.t.length) break;
    end = r.t[0];
  }
  acc.fromReq = want;
  BT.data.set(key, acc);
  return acc;
}

function splitT() { return BT.split ? Date.UTC(+BT.split, 0, 1) / 1000 : 0; }

// ---------------------------------------------------------------- draaien
let runTimer = 0;
async function run() {
  const token = ++BT.token;
  BT.busy = true; $('#btRun').disabled = true;
  try {
    const d = await getData(token);
    if (token !== BT.token) return;
    status('Rekenen…');
    await new Promise(r => setTimeout(r, 0));
    const t0 = performance.now();
    BT.res = E.run(d, { ...BT.params, from: periodFrom() });
    BT.res.market = BT.market; BT.res.iv = BT.iv; BT.res.data = d;
    BT.sel = -1;
    status(`${d.t.length.toLocaleString('nl-NL')} candles · ${Math.round(performance.now() - t0)} ms`);
    renderResult();
    cv.redraw();
  } catch (e) {
    if (token === BT.token) status(`<span class="down">Fout: ${esc(e.message)}</span>`);
  } finally {
    if (token === BT.token) { BT.busy = false; $('#btRun').disabled = false; }
  }
}
// Parameters wijzigen: direct opnieuw rekenen als de data er al is.
function rerunSoon() { clearTimeout(runTimer); runTimer = setTimeout(() => { if (BT.res) run(); }, 200); }

function status(html) { $('#btStatus').innerHTML = html; }

// ---------------------------------------------------------------- resultaat
const pct = (x, d = 1) => (x >= 0 ? '+' : '') + (x * 100).toLocaleString('nl-NL', { maximumFractionDigits: d, minimumFractionDigits: d }) + '%';
const num = (x, d = 2) => x.toLocaleString('nl-NL', { maximumFractionDigits: d, minimumFractionDigits: d });
const rfmt = x => (x >= 0 ? '+' : '') + num(x, 2) + 'R';
function fmtDate(t, time) {
  const o = { day: 'numeric', month: 'short', year: '2-digit' };
  if (time) Object.assign(o, { hour: '2-digit', minute: '2-digit' });
  return new Date(t * 1000).toLocaleString('nl-NL', o);
}

function renderResult() {
  const r = BT.res, s = r.stats;
  const good = s.avgR > 0.05 && s.profitFactor > 1.1, bad = s.avgR < 0;
  $('#btVerdict').className = 'bt-verdict ' + (s.n < 30 ? 'warn' : good ? 'good' : bad ? 'bad' : 'warn');
  const sp = splitT(), seg = sp > s.from && sp < s.to;
  const is = seg ? E.segment(r, r.data, 0, sp) : null, oos = seg ? E.segment(r, r.data, sp, Infinity) : null;
  $('#btVerdict').innerHTML = !s.n ? 'Geen trades met deze instellingen.'
    : `<b>${good ? 'Winstgevend' : bad ? 'Verliesgevend' : 'Ongeveer break-even'}</b> · gemiddeld <b>${rfmt(s.avgR)}</b> per trade over ${s.n} trades` +
      ` (${fmtDate(s.from)} – ${fmtDate(s.to)})` + (s.n < 30 ? ' · <b>weinig trades: niet betrouwbaar</b>' : '') +
      (seg ? `<br>Vóór ${BT.split}: <b class="${is.avgR > 0 ? 'up' : 'down'}">${rfmt(is.avgR)}</b> (${is.n} trades, ${pct(is.ret, 0)}) · ` +
        `vanaf ${BT.split}: <b class="${oos.avgR > 0 ? 'up' : 'down'}">${rfmt(oos.avgR)}</b> (${oos.n} trades, ${pct(oos.ret, 0)}, buy &amp; hold ${pct(oos.buyHold, 0)})` : '');
  const cell = (k, v, cls = '', tip = '') => `<div class="bt-stat" title="${esc(tip)}"><small>${k}</small><b class="${cls}">${v}</b></div>`;
  const sgn = x => x > 0 ? 'up' : x < 0 ? 'down' : '';
  $('#btStats').innerHTML = [
    cell('Rendement', pct(s.totalReturn), sgn(s.totalReturn), `Van ${num(r.params.capital, 0)} naar ${num(s.endCap, 0)}`),
    cell('Per jaar', pct(s.cagr), sgn(s.cagr), 'Samengesteld jaarrendement (CAGR)'),
    cell('Max. drawdown', pct(-s.maxDD), 'down', 'Grootste daling vanaf een top (per gesloten trade)'),
    cell('Trades', s.n, '', r.params.strategy === 'trend' ? `Gem. ${num(s.avgBars, 0)} candles in een trade` : `${s.rangesTraded} van ${s.ranges} ranges verhandeld`),
    cell('Winrate', pct(s.winrate, 0).replace('+', ''), '', `Long ${pct(s.long.winrate, 0).replace('+', '')} · short ${pct(s.short.winrate, 0).replace('+', '')}`),
    cell('Gem. R', rfmt(s.avgR), sgn(s.avgR), `Winst gem. ${rfmt(s.avgWinR)} · verlies gem. ${rfmt(s.avgLossR)}` + (r.params.strategy === 'trend' ? '' : ` · gepland R:R ${num(s.avgPlannedRR, 1)}`)),
    cell('Profit factor', isFinite(s.profitFactor) ? num(s.profitFactor) : '∞', s.profitFactor >= 1 ? 'up' : 'down', 'Bruto winst / bruto verlies'),
    cell('Verliesreeks', s.maxLossStreak, '', 'Langste reeks verliezers achter elkaar'),
    cell('Long', `${s.long.n} · ${rfmt(s.long.sumR)}`, sgn(s.long.sumR), 'Aantal · totaal R'),
    cell('Short', `${s.short.n} · ${rfmt(s.short.sumR)}`, sgn(s.short.sumR), 'Aantal · totaal R'),
    cell('Fees', num(s.fees, 0), '', 'Totaal betaalde fees (in dezelfde munt als het kapitaal)'),
    cell('Buy & hold', pct(s.buyHold, 0), sgn(s.buyHold), 'Ter vergelijking: BTC kopen en vasthouden over dezelfde periode'),
  ].join('');
  drawEquity();
  const rows = r.trades.map((t, i) => `<tr data-i="${i}" class="${t.pnl > 0 ? 'win' : 'loss'}${i === BT.sel ? ' sel' : ''}">` +
    `<td>${i + 1}</td><td>${fmtDate(t.entryT, true)}</td><td><span class="pf-side ${t.dir > 0 ? 'long' : 'short'}">${t.dir > 0 ? 'L' : 'S'}</span></td>` +
    `<td>${num(t.entry, 0)}</td><td>${num(t.exit, 0)}</td><td>${{ stop: t.path ? 'trail' : 'stop', close: 'slot', target: 'doel', end: 'open' }[t.why]}</td>` +
    `<td class="${t.r > 0 ? 'up' : 'down'}">${rfmt(t.r)}</td></tr>`);
  $('#btTrades').innerHTML = rows.reverse().join('') || '<tr><td colspan="7" class="muted">Geen trades</td></tr>';
}

function drawEquity() {
  const cvs = $('#btEq'), r = BT.res; if (!cvs || !r) return;
  const dpr = window.devicePixelRatio || 1, w = cvs.clientWidth, h = cvs.clientHeight;
  if (!w || !h) return;
  cvs.width = w * dpr; cvs.height = h * dpr;
  const g = cvs.getContext('2d'); g.setTransform(dpr, 0, 0, dpr, 0, 0); g.clearRect(0, 0, w, h);
  const eq = r.equity; if (eq.length < 2) return;
  const t0 = eq[0][0], t1 = r.stats.to || eq[eq.length - 1][0];
  let lo = Infinity, hi = -Infinity;
  for (const [, v] of eq) { lo = Math.min(lo, v); hi = Math.max(hi, v); }
  lo = Math.min(lo, r.params.capital); hi = Math.max(hi, r.params.capital);
  const pad = (hi - lo) * 0.08 || 1; lo -= pad; hi += pad;
  const X = t => 4 + (t - t0) / Math.max(1, t1 - t0) * (w - 8), Y = v => h - 14 - (v - lo) / (hi - lo) * (h - 22);
  g.strokeStyle = 'rgba(124,134,153,.35)'; g.setLineDash([3, 3]); g.beginPath(); g.moveTo(0, Y(r.params.capital)); g.lineTo(w, Y(r.params.capital)); g.stroke(); g.setLineDash([]);
  const end = eq[eq.length - 1][1], col = end >= r.params.capital ? '#2ebd85' : '#f6465d';
  g.beginPath(); g.moveTo(X(eq[0][0]), Y(eq[0][1]));
  for (const [t, v] of eq) g.lineTo(X(t), Y(v));
  g.strokeStyle = col; g.lineWidth = 1.5; g.stroke();
  g.lineTo(X(eq[eq.length - 1][0]), h - 14); g.lineTo(X(eq[0][0]), h - 14); g.closePath();
  g.fillStyle = col === '#2ebd85' ? 'rgba(46,189,133,.08)' : 'rgba(246,70,93,.08)'; g.fill();
  g.fillStyle = '#7c8699'; g.font = '10.5px Inter, system-ui, sans-serif';
  g.fillText(fmtDate(t0), 4, h - 2); g.textAlign = 'right'; g.fillText(fmtDate(t1), w - 4, h - 2);
  g.fillText('Equity (kapitaal ' + num(r.params.capital, 0) + ')', w - 4, 11);
  const sp = splitT();
  if (sp > t0 && sp < t1) {
    const xs = X(sp);
    g.strokeStyle = 'rgba(240,180,41,.7)'; g.setLineDash([3, 3]); g.beginPath(); g.moveTo(xs, 14); g.lineTo(xs, h - 14); g.stroke(); g.setLineDash([]);
    g.fillStyle = '#f0b429'; g.textAlign = 'left'; g.fillText('controle →', xs + 4, 24);
  }
}

// ---------------------------------------------------------------- optimaliseren (alleen op de periode vóór de controledatum)
const OPT_LABEL = { entryLen: 'kanaal', trailAtr: 'stop×ATR', maLen: 'gem.', entry: 'instap', stopAtr: 'stop×ATR', lookback: 'range', stopMode: 'stop op' };
const OPT_VAL = { edge: 'rand', reclaim: 'reclaim', wick: 'lont', close: 'slot' };
async function optimize() {
  if (!BT.split) { toastErr('Kies eerst een controledatum: optimaliseren zonder controle is precies hoe je jezelf voor de gek houdt.'); return; }
  const token = ++BT.token;
  $('#btOpt').disabled = true;
  try {
    const d = await getData(token);
    if (token !== BT.token) return;
    status('<span class="spinner"></span>Optimaliseren…');
    await new Promise(r => setTimeout(r, 30));
    const t0 = performance.now();
    const o = E.optimize(d, { ...BT.params, from: periodFrom() }, splitT());
    BT.opt = o;
    const best = o.rows[0];
    Object.assign(BT.params, best.params);
    renderParams(); persist();
    status(`${o.rows.length} combinaties · ${Math.round(performance.now() - t0)} ms`);
    renderOpt();
    await run();
  } finally { $('#btOpt').disabled = false; }
}
function toastErr(m) { cv.toast(m, true); }
function renderOpt() {
  const o = BT.opt, box = $('#btOptBox');
  if (!o) { box.classList.add('hidden'); return; }
  const pos = o.rows.filter(r => r.oos.avgR > 0).length;
  const fmtP = c => o.keys.map(k => `${OPT_LABEL[k] || k} ${OPT_VAL[c[k]] || c[k]}`).join(' · ');
  const cellR = x => `<td class="${x.avgR > 0 ? 'up' : 'down'}">${rfmt(x.avgR)} <small>(${x.n})</small></td>`;
  box.innerHTML = `<div class="bt-opt-head"><b>Optimalisatie</b><span>${pos} van ${o.rows.length} combinaties winstgevend vanaf ${BT.split}` +
    ` · beste vóór ${BT.split} is toegepast</span><button class="tb-btn icon" id="btOptClose" title="Sluiten"><svg viewBox="0 0 24 24"><path d="M6 6l12 12M18 6 6 18"/></svg></button></div>` +
    `<table><thead><tr><th>Instellingen</th><th>Vóór ${BT.split}</th><th>Vanaf ${BT.split}</th><th>Rend. vanaf</th></tr></thead><tbody>` +
    o.rows.slice(0, 8).map((r, i) => `<tr data-opt="${i}"><td>${esc(fmtP(r.params))}</td>${cellR(r.is)}${cellR(r.oos)}<td class="${r.oos.ret > 0 ? 'up' : 'down'}">${pct(r.oos.ret, 0)}</td></tr>`).join('') +
    `</tbody></table>`;
  box.classList.remove('hidden');
}

// ---------------------------------------------------------------- naar een trade springen
async function goTrade(i) {
  const r = BT.res, t = r && r.trades[i]; if (!t) return;
  BT.sel = i;
  panel.querySelectorAll('#btTrades tr.sel').forEach(tr => tr.classList.remove('sel'));
  const tr = panel.querySelector(`#btTrades tr[data-i="${i}"]`); if (tr) tr.classList.add('sel');
  const S = cv.S;
  if (!S.info || S.info.id !== r.market || S.iv !== r.iv) await cv.loadSymbol(r.market, r.iv, {});
  if (!S.info || S.info.id !== r.market || S.iv !== r.iv) return;
  const rg = r.ranges[t.range];
  const from = Math.min(t.entryT, rg ? rg.startT : t.entryT);
  if (S.bars.length && from < S.bars[0].time + 200 * IVS[r.iv]) {
    const d = BT.data.get(r.market + '|' + r.iv);
    if (d) {
      const lo = Math.max(0, lowerBound(d.t, from) - 600);
      const bars = [];
      for (let k = lo; k < d.t.length && d.t[k] < S.bars[0].time; k++) bars.push({ time: d.t[k], open: d.o[k], high: d.h[k], low: d.l[k], close: d.c[k], volume: d.v[k] });
      cv.prependBars(r.market, r.iv, bars);
      await new Promise(res => requestAnimationFrame(() => requestAnimationFrame(res)));
    }
  }
  const l0 = cv.timeToLogical(from), l1 = cv.timeToLogical(t.exitT);
  if (l0 == null || l1 == null) return;
  const span = Math.max(60, (l1 - l0) * 1.6);
  const mid = (l0 + l1) / 2;
  cv.setRange(mid - span / 2, mid + span / 2);
  cv.chart.priceScale('right').applyOptions({ autoScale: true });
  cv.redraw();
}
function lowerBound(a, x) { let lo = 0, hi = a.length; while (lo < hi) { const m = (lo + hi) >> 1; if (a[m] < x) lo = m + 1; else hi = m; } return lo; }

// ---------------------------------------------------------------- tekenen in de grafiek
cv.addOverlay((ctx, g) => {
  const r = BT.res, S = cv.S;
  if (!r || !BT.show || !BT.open || !S.info || S.info.id !== r.market || !S.bars.length) return;
  const w = g.w, h = g.h;
  const X = t => cv.xOfTime(g, t), Y = p => p == null ? null : cv.yOf(p);
  const lastT = S.bars[S.bars.length - 1].time;
  // ranges
  for (const rg of r.ranges) {
    const x1 = X(rg.startT), x2 = X(rg.endT != null ? rg.endT : lastT);
    if (x1 == null || x2 == null || x2 < -5 || x1 > w + 5) continue;
    const yT = Y(rg.top), yB = Y(rg.bot); if (yT == null || yB == null) continue;
    const xd = X(rg.detT);
    ctx.fillStyle = 'rgba(76,141,255,0.05)'; ctx.fillRect(x1, yT, x2 - x1, yB - yT);
    ctx.fillStyle = 'rgba(76,141,255,0.07)'; ctx.fillRect(xd, yT, x2 - xd, yB - yT); // vanaf herkenning: handelbaar
    ctx.strokeStyle = 'rgba(76,141,255,0.75)'; ctx.lineWidth = 1; ctx.setLineDash([]);
    ctx.beginPath(); ctx.moveTo(x1, yT); ctx.lineTo(x2, yT); ctx.moveTo(x1, yB); ctx.lineTo(x2, yB); ctx.stroke();
    ctx.strokeStyle = 'rgba(76,141,255,0.35)'; ctx.setLineDash([2, 3]);
    ctx.beginPath(); ctx.moveTo(xd, yT); ctx.lineTo(xd, yB); ctx.stroke(); ctx.setLineDash([]);
  }
  // trades
  r.trades.forEach((t, i) => {
    const x1 = X(t.entryT), x2 = Math.max(X(t.exitT), x1 + 3);
    if (x1 == null || x2 < -5 || x1 > w + 5) return;
    const ye = Y(t.entry), ys = Y(t.stop), yt = Y(t.target), yx = Y(t.exit);
    if (ye == null) return;
    const sel = i === BT.sel;
    const win = t.pnl > 0;
    if (t.path) { // trend: vlak van instap tot uitstap, meelopende stop als trap
      ctx.fillStyle = win ? `rgba(46,189,133,${sel ? 0.2 : 0.1})` : `rgba(246,70,93,${sel ? 0.2 : 0.1})`;
      ctx.fillRect(x1, Math.min(ye, yx), x2 - x1, Math.abs(yx - ye));
      ctx.strokeStyle = 'rgba(246,70,93,.85)'; ctx.lineWidth = 1; ctx.beginPath();
      let first = true, py = null;
      for (const [pt, pv] of t.path) {
        const px = X(pt), y = Y(pv); if (px == null || y == null) continue;
        if (first) { ctx.moveTo(px, y); first = false; } else { ctx.lineTo(px, py); ctx.lineTo(px, y); }
        py = y;
      }
      if (!first) { ctx.lineTo(x2, py); ctx.stroke(); }
    } else {
      ctx.fillStyle = `rgba(46,189,133,${sel ? 0.22 : 0.12})`; ctx.fillRect(x1, Math.min(ye, yt), x2 - x1, Math.abs(yt - ye));
      ctx.fillStyle = `rgba(246,70,93,${sel ? 0.22 : 0.12})`; ctx.fillRect(x1, Math.min(ye, ys), x2 - x1, Math.abs(ys - ye));
    }
    ctx.strokeStyle = win ? '#2ebd85' : '#f6465d'; ctx.lineWidth = sel ? 2 : 1.2; ctx.setLineDash([4, 3]);
    ctx.beginPath(); ctx.moveTo(x1, ye); ctx.lineTo(x2, yx); ctx.stroke(); ctx.setLineDash([]);
    // instap-driehoek
    const up = t.dir > 0, s = 5;
    ctx.fillStyle = up ? '#2ebd85' : '#f6465d';
    ctx.beginPath();
    if (up) { ctx.moveTo(x1, ye + 2); ctx.lineTo(x1 - s, ye + 2 + s * 1.6); ctx.lineTo(x1 + s, ye + 2 + s * 1.6); }
    else { ctx.moveTo(x1, ye - 2); ctx.lineTo(x1 - s, ye - 2 - s * 1.6); ctx.lineTo(x1 + s, ye - 2 - s * 1.6); }
    ctx.closePath(); ctx.fill();
    if (t.soft != null) { // stop op slotkoers: stippellijn; het rode vlak loopt door tot de noodstop
      const yso = Y(t.soft);
      if (yso != null) { ctx.strokeStyle = 'rgba(246,70,93,.9)'; ctx.lineWidth = 1; ctx.setLineDash([3, 3]); ctx.beginPath(); ctx.moveTo(x1, yso); ctx.lineTo(x2, yso); ctx.stroke(); ctx.setLineDash([]); }
    }
    ctx.beginPath(); ctx.arc(x2, yx, 3, 0, Math.PI * 2); ctx.fillStyle = win ? '#2ebd85' : '#f6465d'; ctx.fill();
    if (g.sp > 2.5 || sel) {
      ctx.font = '600 10.5px Inter, system-ui, sans-serif'; ctx.textAlign = 'left';
      const txt = rfmt(t.r); const tw = ctx.measureText(txt).width;
      ctx.fillStyle = 'rgba(11,14,20,.85)'; ctx.fillRect(x2 + 5, yx - 8, tw + 8, 16);
      ctx.fillStyle = win ? '#2ebd85' : '#f6465d'; ctx.fillText(txt, x2 + 9, yx + 4);
    }
  });
  void h;
});

// ---------------------------------------------------------------- events
btn.addEventListener('click', () => setOpen(!BT.open));
$('#btClose').addEventListener('click', () => setOpen(false));
$('#btRun').addEventListener('click', run);
$('#btOpt').addEventListener('click', optimize);
$('#btStrat').addEventListener('change', e => { BT.params.strategy = e.target.value; BT.opt = null; renderOpt(); renderParams(); persist(); if (BT.res) run(); });
$('#btSplit').addEventListener('change', e => { BT.split = e.target.value; BT.opt = null; renderOpt(); persist(); if (BT.res) { renderResult(); } });
$('#btShow').addEventListener('change', e => { BT.show = e.target.checked; cv.redraw(); persist(); });
for (const [id, k] of [['#btMarket', 'market'], ['#btIv', 'iv'], ['#btPeriod', 'period']]) {
  $(id).addEventListener('change', e => { BT[k] = e.target.value; persist(); if (BT.res) run(); });
}
panel.addEventListener('change', e => {
  const el = e.target.closest('#btParams [data-k]'); if (!el) return;
  readParams(); if (el.dataset.k === 'entry' || el.dataset.k === 'stopMode') renderParams();
  persist(); rerunSoon();
});
panel.addEventListener('click', e => {
  if (e.target.closest('#btReset')) { BT.params = { ...E.DEFAULTS, strategy: BT.params.strategy }; renderParams(); persist(); rerunSoon(); return; }
  if (e.target.closest('#btOptClose')) { BT.opt = null; renderOpt(); return; }
  const orow = e.target.closest('#btOptBox tr[data-opt]');
  if (orow && BT.opt) { Object.assign(BT.params, BT.opt.rows[+orow.dataset.opt].params); renderParams(); persist(); run(); return; }
  const tr = e.target.closest('#btTrades tr[data-i]'); if (tr) goTrade(+tr.dataset.i);
});
window.addEventListener('resize', () => { if (BT.open) drawEquity(); });

// Instellingen herstellen zodra die geladen zijn (app.js laadt ze bij het starten).
(async function restore() {
  for (let i = 0; i < 100 && !Object.keys(cv.S.settings || {}).length; i++) await new Promise(r => setTimeout(r, 50));
  const s = (cv.S.settings || {}).bt || {};
  if (MARKETS.some(m => m.id === s.market)) BT.market = s.market;
  if (IVS[s.iv]) BT.iv = s.iv;
  if (PERIODS[s.period]) BT.period = s.period;
  if (s.split != null && s.split in SPLITS) BT.split = s.split;
  BT.show = s.show !== false;
  Object.assign(BT.params, s.params || {});
  if (!STRATS[BT.params.strategy]) BT.params.strategy = 'range';
  $('#btMarket').value = BT.market; $('#btIv').value = BT.iv; $('#btPeriod').value = BT.period; $('#btShow').checked = BT.show;
  $('#btStrat').value = BT.params.strategy; $('#btSplit').value = BT.split;
  renderParams();
  if (s.open) setOpen(true);
})();

window.CVBacktest = BT;
})();
