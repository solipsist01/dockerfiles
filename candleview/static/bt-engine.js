/* CandleView backtest-kern. Twee strategieën:
 *  - 'range': ranges (steun/weerstand) herkennen en de onder-/bovenkant ervan handelen;
 *  - 'trend': trend volgen: uitbraak uit het N-candle-kanaal (met gemiddelde-filter), meelopende ATR-stop.
 *
 * Werkt zonder vooruit te kijken: een range wordt pas herkend na de slotkoers van candle i en er wordt vanaf
 * candle i+1 gehandeld. Binnen één candle weten we de volgorde van hoog en laag niet; daarom is de simulatie
 * pessimistisch: raakt een candle zowel stop als doel, dan telt de stop. Op de instap-candle zelf telt alleen de stop.
 *
 * bars: { t:[], o:[], h:[], l:[], c:[] } (oplopende tijden, seconden)
 * Te gebruiken in de browser (window.BTEngine) en in node (module.exports).
 */
(function (root) {
'use strict';

const DEFAULTS = {
  strategy: 'range',   // 'range' | 'trend'
  // trend volgen
  entryLen: 55,        // instap bij een slot boven het hoogste (onder het laagste) van de vorige N candles
  maLen: 200,          // alleen long boven / short onder het gemiddelde van zoveel candles (0 = uit)
  trailAtr: 3,         // meelopende stop: zoveel ATR onder het hoogste punt sinds instap (short: boven het laagste)
  // range trading
  lookback: 48,        // candles waarover een range gemeten wordt (minimale duur)
  minTouches: 2,       // minimaal aantal aparte aanrakingen van boven- én onderkant
  zone: 0.15,          // aanraakzone als deel van de rangebreedte
  minWidthAtr: 2,      // rangebreedte min/max in ATR
  maxWidthAtr: 12,
  minCross: 2,         // minimaal zo vaak door het midden (zijwaartse beweging, geen trend)
  entry: 'edge',       // 'edge' = limietorder bij de rand, 'reclaim' = na een prik buiten de range en slot weer binnen
  entryFrac: 0.10,     // edge: instap zo ver binnen de rand (deel van de breedte)
  target: 'opposite',  // 'opposite' = vlak voor de overkant, 'mid' = midden van de range
  stopAtr: 0.5,        // stop zo ver buiten de rand (edge) of de lont (reclaim), in ATR
  stopMode: 'wick',    // 'wick' = stop wordt intrabar geraakt; 'close' = pas uit bij een slot voorbij de stop (lonten tellen niet)
  hardAtr: 1.5,        // close-modus: noodstop nog zo ver voorbij de stop, in ATR; het risico (1%) geldt tot de noodstop
  breakAtr: 0.5,       // range is gebroken bij een slot zo ver buiten de rand, in ATR
  sides: 'both',       // 'both' | 'long' | 'short'
  risk: 1,             // % van het kapitaal per trade
  maxLev: 10,          // maximale hefboom (positie / kapitaal)
  makerFee: 0.02,      // % per kant: limietorders (edge-instap, doel)
  takerFee: 0.05,      // % per kant: marktorders (reclaim-instap, stop)
  slippage: 0.02,      // % extra op stops
  capital: 10000,
  atrLen: 14,
  from: 0,             // pas vanaf deze tijd handelen (ranges mogen eerder beginnen)
};

function atrSeries(b, n) {
  const len = b.c.length, out = new Float64Array(len);
  let a = 0;
  for (let i = 0; i < len; i++) {
    const tr = i === 0 ? b.h[0] - b.l[0]
      : Math.max(b.h[i] - b.l[i], Math.abs(b.h[i] - b.c[i - 1]), Math.abs(b.l[i] - b.c[i - 1]));
    a = i < n ? (a * i + tr) / (i + 1) : (a * (n - 1) + tr) / n; // Wilder
    out[i] = a;
  }
  return out;
}

// Aparte aanrakingen: na een aanraking moet de koers eerst weer uit de zone zijn geweest.
function touches(b, i0, i1, top, bot, zone) {
  let up = 0, dn = 0, inUp = false, inDn = false;
  for (let k = i0; k <= i1; k++) {
    if (b.h[k] >= top - zone) { if (!inUp) up++; inUp = true; } else inUp = false;
    if (b.l[k] <= bot + zone) { if (!inDn) dn++; inDn = true; } else inDn = false;
  }
  return [up, dn];
}

function midCrosses(b, i0, i1, mid) {
  let n = 0, s = 0;
  for (let k = i0; k <= i1; k++) {
    const d = b.c[k] > mid ? 1 : b.c[k] < mid ? -1 : 0;
    if (d && s && d !== s) n++;
    if (d) s = d;
  }
  return n;
}

function run(b, params) {
  const p = { ...DEFAULTS, ...params };
  return p.strategy === 'trend' ? runTrend(b, p) : runRange(b, p);
}

function firstTradeIdx(b, p, startIdx) {
  let i = -1;
  for (let k = 0; k < b.c.length && b.t[k] < p.from; k++) i = k;
  return Math.max(startIdx, i + 1);
}

// ---------------------------------------------------------------- trend volgen
function runTrend(b, p) {
  const n = b.c.length, N = Math.max(2, p.entryLen | 0), M = Math.max(0, p.maLen | 0);
  const atr = atrSeries(b, p.atrLen);
  const sma = new Float64Array(n);
  if (M) { let sum = 0; for (let i = 0; i < n; i++) { sum += b.c[i]; if (i >= M) sum -= b.c[i - M]; sma[i] = i >= M - 1 ? sum / M : NaN; } }
  const trades = [], equity = [];
  let cap = p.capital, peak = cap, maxDD = 0, pos = null, pending = null;
  const pct = x => x / 100, slip = pct(p.slippage), fee = pct(p.takerFee);
  const startIdx = Math.max(N, M, p.atrLen);
  const firstTrade = firstTradeIdx(b, p, startIdx);
  if (n) equity.push([b.t[Math.min(firstTrade, n - 1)], cap]);

  const close = (j, price, why) => {
    const gross = pos.dir * pos.qty * (price - pos.entry);
    const fees = pos.qty * pos.entry * fee + pos.qty * price * fee;
    const pnl = gross - fees;
    cap += pnl;
    trades.push({ ...pos, exitT: b.t[j], exitIdx: j, exit: price, why, pnl, fees, r: pnl / pos.riskAmt, capAfter: cap });
    equity.push([b.t[j], cap]);
    if (cap > peak) peak = cap;
    maxDD = Math.max(maxDD, (peak - cap) / peak);
    pos = null;
  };

  for (let j = startIdx; j < n; j++) {
    const o = b.o[j], h = b.h[j], l = b.l[j], c = b.c[j];
    // 1. signaal van de vorige slotkoers: instappen op de open van deze candle
    if (pending && !pos && cap > 0) {
      const d = pending.dir, entry = o * (1 + d * slip), stop = pending.stop;
      const dist = d * (entry - stop);
      if (dist > 0) {
        let qty = cap * pct(p.risk) / dist;
        qty = Math.min(qty, cap * p.maxLev / entry);
        pos = { dir: d, entryT: b.t[j], entryIdx: j, entry, stop, initStop: stop, target: null, rr: null, soft: null,
          qty, riskAmt: qty * dist, ext: entry, range: -1, capBefore: cap, path: [[b.t[j], stop]] };
      }
    }
    pending = null;
    // 2. stop (intrabar; gat over de stop heen = uit op de open)
    if (pos) {
      if (pos.dir > 0) { if (o <= pos.stop) close(j, o * (1 - slip), 'stop'); else if (l <= pos.stop) close(j, pos.stop * (1 - slip), 'stop'); }
      else { if (o >= pos.stop) close(j, o * (1 + slip), 'stop'); else if (h >= pos.stop) close(j, pos.stop * (1 + slip), 'stop'); }
    }
    // 3. op de slotkoers: stop laten meelopen (alleen in de goede richting)
    if (pos) {
      if (pos.dir > 0) { pos.ext = Math.max(pos.ext, h); const ns = pos.ext - p.trailAtr * atr[j]; if (ns > pos.stop) pos.stop = ns; }
      else { pos.ext = Math.min(pos.ext, l); const ns = pos.ext + p.trailAtr * atr[j]; if (ns < pos.stop) pos.stop = ns; }
      pos.path.push([b.t[j], pos.stop]);
    }
    // 4. nieuw signaal (uitbraak uit het kanaal van de vorige N candles)
    if (!pos && j >= firstTrade - 1 && j + 1 < n) {
      let hh = -Infinity, ll = Infinity;
      for (let k = j - N; k < j; k++) { if (b.h[k] > hh) hh = b.h[k]; if (b.l[k] < ll) ll = b.l[k]; }
      const up = !M || c > sma[j], dn = !M || c < sma[j];
      if (p.sides !== 'short' && c > hh && up) pending = { dir: 1, stop: c - p.trailAtr * atr[j] };
      else if (p.sides !== 'long' && c < ll && dn) pending = { dir: -1, stop: c + p.trailAtr * atr[j] };
    }
  }
  if (pos) close(n - 1, b.c[n - 1], 'end');
  return { params: p, ranges: [], trades, equity, stats: stats(trades, [], p, b, firstTrade, maxDD, cap) };
}

// ---------------------------------------------------------------- range trading
function runRange(b, p) {
  const n = b.c.length, N = Math.max(5, p.lookback | 0);
  const atr = atrSeries(b, p.atrLen);
  const ranges = [], trades = [];
  const equity = [];
  let cap = p.capital, peak = cap, maxDD = 0;
  let rng = null, lastBreak = -1;
  let pos = null;
  let armLong = false, armShort = false;
  const pct = x => x / 100;
  const startIdx = Math.max(N, p.atrLen);
  const firstTrade = firstTradeIdx(b, p, startIdx);
  if (n) equity.push([b.t[Math.min(firstTrade, n - 1)], cap]);

  const close = (j, price, why) => {
    const fee = why === 'target' ? pct(p.makerFee) : pct(p.takerFee); // stop, slot-stop en einde: marktorder
    const gross = pos.dir * pos.qty * (price - pos.entry);
    const fees = pos.qty * pos.entry * pos.feeIn + pos.qty * price * fee;
    const pnl = gross - fees;
    cap += pnl;
    const tr = { ...pos, exitT: b.t[j], exitIdx: j, exit: price, why, pnl, fees, r: pnl / pos.riskAmt, capAfter: cap };
    trades.push(tr);
    equity.push([b.t[j], cap]);
    if (cap > peak) peak = cap;
    maxDD = Math.max(maxDD, (peak - cap) / peak);
    if (pos.dir > 0) armLong = false; else armShort = false; // pas weer na terugkeer naar het midden
    pos = null;
  };

  const open = (j, dir, entry, stop, target, feeIn, rr) => {
    let soft = null;
    if (p.stopMode === 'close') { // stop op slotkoers + noodstop verderop
      soft = stop; stop = stop - dir * p.hardAtr * (rng ? rng.atr : 0);
      rr = Math.abs(target - entry) / Math.abs(entry - stop);
    }
    const dist = Math.abs(entry - stop);
    if (!(dist > 0) || cap <= 0) return false;
    const riskAmt = cap * pct(p.risk);
    let qty = riskAmt / dist;
    const maxQty = cap * p.maxLev / entry;
    if (qty > maxQty) qty = maxQty;
    pos = { dir, entryT: b.t[j], entryIdx: j, entry, stop, soft, target, qty, riskAmt: qty * dist, feeIn, range: ranges.length - 1, capBefore: cap, rr };
    return true;
  };

  // Slot-stop: sluit de candle voorbij de (zachte) stop, dan uit tegen de slotkoers.
  const closeCheck = j => {
    if (!pos || pos.soft == null) return;
    const c = b.c[j], slip = pct(p.slippage);
    if (pos.dir > 0 ? c < pos.soft : c > pos.soft) close(j, c * (1 - pos.dir * slip), 'close');
  };

  for (let j = startIdx; j < n; j++) {
    const o = b.o[j], h = b.h[j], l = b.l[j], c = b.c[j];
    const trading = j >= firstTrade;

    // 1. open positie afhandelen (stop eerst: pessimistisch)
    if (pos) {
      const slip = pct(p.slippage);
      if (pos.dir > 0) {
        if (o <= pos.stop) close(j, o * (1 - slip), 'stop');
        else if (o >= pos.target) close(j, o, 'target');
        else if (l <= pos.stop) close(j, pos.stop * (1 - slip), 'stop');
        else if (h >= pos.target) close(j, pos.target, 'target');
      } else {
        if (o >= pos.stop) close(j, o * (1 + slip), 'stop');
        else if (o <= pos.target) close(j, o, 'target');
        else if (h >= pos.stop) close(j, pos.stop * (1 + slip), 'stop');
        else if (l <= pos.target) close(j, pos.target, 'target');
      }
      closeCheck(j);
    }

    // 2. instappen binnen een actieve range
    const justClosed = trades.length && trades[trades.length - 1].exitIdx === j;
    if (!pos && !justClosed && rng && trading) {
      const { top, bot } = rng, w = top - bot, mid = (top + bot) / 2, a = rng.atr;
      const allowL = p.sides !== 'short' && armLong, allowS = p.sides !== 'long' && armShort;
      if (p.entry === 'edge') {
        const eL = bot + p.entryFrac * w, eS = top - p.entryFrac * w;
        const sL = bot - p.stopAtr * a, sS = top + p.stopAtr * a;
        const tL = p.target === 'mid' ? mid : top - p.entryFrac * w;
        const tS = p.target === 'mid' ? mid : bot + p.entryFrac * w;
        const hitL = allowL && l <= eL && o > sL && o < tL;
        const hitS = allowS && h >= eS && o < sS && o > tS;
        let side = 0;
        if (hitL && hitS) side = Math.abs(o - eL) <= Math.abs(o - eS) ? 1 : -1;
        else side = hitL ? 1 : hitS ? -1 : 0;
        if (side > 0) {
          const px = Math.min(o, eL);
          if (open(j, 1, px, sL, tL, pct(p.makerFee), (tL - px) / (px - sL))) {
            if (l <= pos.stop) close(j, pos.stop * (1 - pct(p.slippage)), 'stop'); else closeCheck(j);
          }
        } else if (side < 0) {
          const px = Math.max(o, eS);
          if (open(j, -1, px, sS, tS, pct(p.makerFee), (px - tS) / (sS - px))) {
            if (h >= pos.stop) close(j, pos.stop * (1 + pct(p.slippage)), 'stop'); else closeCheck(j);
          }
        }
      } else { // reclaim: prik onder/boven de rand, slot weer binnen (aan de goede kant van het midden)
        const tL = p.target === 'mid' ? mid : top - p.zone * w;
        const tS = p.target === 'mid' ? mid : bot + p.zone * w;
        if (allowL && l < bot && c > bot && c < mid) {
          const sL = l - p.stopAtr * a;
          open(j, 1, c, sL, tL, pct(p.takerFee), (tL - c) / (c - sL));
        } else if (allowS && h > top && c < top && c > mid) {
          const sS = h + p.stopAtr * a;
          open(j, -1, c, sS, tS, pct(p.takerFee), (c - tS) / (sS - c));
        }
      }
    }

    // 3. range bijhouden op de slotkoers van candle j
    if (rng) {
      const mid = (rng.top + rng.bot) / 2;
      if (c >= mid) armLong = true;   // na een long pas weer long als de koers het midden heeft gehaald
      if (c <= mid) armShort = true;
      if (c > rng.top + p.breakAtr * rng.atr || c < rng.bot - p.breakAtr * rng.atr) {
        rng.endT = b.t[j]; rng.endIdx = j; rng.broke = c > rng.top ? 'up' : 'down';
        rng = null; lastBreak = j;
      }
    }
    if (!rng && j - lastBreak >= N) {
      const i0 = j - N + 1;
      let top = -Infinity, bot = Infinity;
      for (let k = i0; k <= j; k++) { if (b.h[k] > top) top = b.h[k]; if (b.l[k] < bot) bot = b.l[k]; }
      const w = top - bot, a = atr[j];
      if (w >= p.minWidthAtr * a && w <= p.maxWidthAtr * a) {
        const zone = p.zone * w;
        const [up, dn] = touches(b, i0, j, top, bot, zone);
        if (up >= p.minTouches && dn >= p.minTouches && midCrosses(b, i0, j, (top + bot) / 2) >= p.minCross) {
          rng = { top, bot, atr: a, startT: b.t[i0], startIdx: i0, detT: b.t[j], detIdx: j, endT: null, endIdx: null, trades: 0 };
          ranges.push(rng);
          const m = (top + bot) / 2;
          armLong = c > bot + zone; armShort = c < top - zone; // niet instappen op de aanraking die hem net bevestigde
          if (c >= m) armLong = true;
          if (c <= m) armShort = true;
        }
      }
    }
  }
  if (pos) { // nog open aan het eind: tegen de laatste slotkoers sluiten (telt mee, gemarkeerd)
    close(n - 1, b.c[n - 1], 'end');
  }
  for (const tr of trades) if (tr.range >= 0) ranges[tr.range].trades++;
  return { params: p, ranges, trades, equity, stats: stats(trades, ranges, p, b, firstTrade, maxDD, cap) };
}

function sideStats(list) {
  const w = list.filter(t => t.pnl > 0).length;
  const sumR = list.reduce((s, t) => s + t.r, 0);
  return { n: list.length, wins: w, winrate: list.length ? w / list.length : 0, sumR, avgR: list.length ? sumR / list.length : 0 };
}

function stats(trades, ranges, p, b, firstTrade, maxDD, cap) {
  const n = b.c.length;
  const all = sideStats(trades);
  const gw = trades.filter(t => t.pnl > 0).reduce((s, t) => s + t.pnl, 0);
  const gl = -trades.filter(t => t.pnl <= 0).reduce((s, t) => s + t.pnl, 0);
  let streak = 0, maxLoss = 0;
  for (const t of trades) { if (t.pnl <= 0) { streak++; maxLoss = Math.max(maxLoss, streak); } else streak = 0; }
  const fi = Math.min(firstTrade, n - 1);
  const years = n ? (b.t[n - 1] - b.t[fi]) / (365.25 * 86400) : 0;
  const ret = cap / p.capital - 1;
  const winners = trades.filter(t => t.pnl > 0), losers = trades.filter(t => t.pnl <= 0);
  return {
    ...all,
    profitFactor: gl > 0 ? gw / gl : (gw > 0 ? Infinity : 0),
    totalReturn: ret,
    cagr: years > 0 && cap > 0 ? Math.pow(cap / p.capital, 1 / years) - 1 : 0,
    maxDD,
    maxLossStreak: maxLoss,
    avgWinR: winners.length ? winners.reduce((s, t) => s + t.r, 0) / winners.length : 0,
    avgLossR: losers.length ? losers.reduce((s, t) => s + t.r, 0) / losers.length : 0,
    avgPlannedRR: trades.length ? trades.reduce((s, t) => s + (t.rr || 0), 0) / trades.length : 0,
    fees: trades.reduce((s, t) => s + t.fees, 0),
    avgBars: trades.length ? trades.reduce((s, t) => s + (t.exitIdx - t.entryIdx), 0) / trades.length : 0,
    long: sideStats(trades.filter(t => t.dir > 0)),
    short: sideStats(trades.filter(t => t.dir < 0)),
    ranges: ranges.filter(r => r.endIdx == null || r.endIdx >= fi).length,
    rangesTraded: ranges.filter(r => r.trades > 0).length,
    buyHold: n ? b.c[n - 1] / b.c[fi] - 1 : 0,
    years, endCap: cap,
    from: n ? b.t[fi] : 0, to: n ? b.t[n - 1] : 0,
  };
}

// ---------------------------------------------------------------- deelperiodes en optimaliseren
// Resultaat van alleen de trades die in [from, to) instapten (rendement samengesteld via pnl/kapitaal vóór de trade).
function segment(res, b, from, to) {
  const list = res.trades.filter(t => t.entryT >= from && t.entryT < to);
  const s = sideStats(list);
  let eq = 1, peak = 1, dd = 0;
  for (const t of list) { eq *= 1 + t.pnl / t.capBefore; peak = Math.max(peak, eq); dd = Math.max(dd, (peak - eq) / peak); }
  const gw = list.filter(t => t.pnl > 0).reduce((a, t) => a + t.pnl / t.capBefore, 0);
  const gl = -list.filter(t => t.pnl <= 0).reduce((a, t) => a + t.pnl / t.capBefore, 0);
  const i0 = lowerBound(b.t, Math.max(from, res.stats.from)), i1 = Math.min(b.t.length - 1, lowerBound(b.t, to) - 1);
  const years = i1 > i0 ? (b.t[i1] - b.t[i0]) / (365.25 * 86400) : 0;
  return { ...s, ret: eq - 1, maxDD: dd, profitFactor: gl > 0 ? gw / gl : (gw > 0 ? Infinity : 0),
    cagr: years > 0 && eq > 0 ? Math.pow(eq, 1 / years) - 1 : 0, years,
    buyHold: i1 > i0 ? b.c[i1] / b.c[i0] - 1 : 0, from: i0 < b.t.length ? b.t[i0] : from, to: i1 >= 0 ? b.t[i1] : to };
}
function lowerBound(a, x) { let lo = 0, hi = a.length; while (lo < hi) { const m = (lo + hi) >> 1; if (a[m] < x) lo = m + 1; else hi = m; } return lo; }

const GRIDS = {
  trend: { entryLen: [20, 40, 55, 100], trailAtr: [2, 3, 4, 5], maLen: [0, 100, 200] },
  range: { entry: ['edge', 'reclaim'], stopAtr: [0.5, 1, 1.5], lookback: [48, 96], stopMode: ['wick', 'close'] },
};
// Alle combinaties draaien; kiezen gebeurt ALLEEN op de trades vóór 'split'. De periode erna is de controle.
function optimize(b, base, split, minTrades = 15) {
  const grid = GRIDS[base.strategy === 'trend' ? 'trend' : 'range'];
  const keys = Object.keys(grid);
  const combos = keys.reduce((acc, k) => acc.flatMap(c => grid[k].map(v => ({ ...c, [k]: v }))), [{}]);
  const rows = combos.map(c => {
    const res = run(b, { ...base, ...c });
    const is = segment(res, b, 0, split), oos = segment(res, b, split, Infinity);
    return { params: c, is, oos };
  });
  // score: gem. R op de in-sample-periode; te weinig trades telt niet mee
  rows.sort((x, y) => (y.is.n >= minTrades) - (x.is.n >= minTrades) || y.is.avgR - x.is.avgR);
  return { keys, rows };
}

const api = { run, DEFAULTS, atrSeries, segment, optimize, GRIDS };
if (typeof module !== 'undefined' && module.exports) module.exports = api;
else root.BTEngine = api;
})(typeof window !== 'undefined' ? window : globalThis);
