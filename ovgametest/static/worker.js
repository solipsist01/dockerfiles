// Zwaar rekenwerk buiten de beeldlus: gebouwen (3DBAG), materiaalkaart en bruggen (BGT).
import { MeshoptDecoder } from './vendor/meshopt_decoder.module.js';
import earcut from './vendor/earcut.js';
import * as G from './grid.js';

const get = async (u, as = 'arrayBuffer') => {
  for (let i = 0; ; i++) {
    try {
      const r = await fetch(u);
      if (r.status === 404 || r.status === 400 || r.status === 204) return null;
      if (!r.ok) throw new Error(r.status);
      return await r[as]();
    } catch (e) { if (i >= 2) throw e; await new Promise(s => setTimeout(s, 600 * (i + 1))); }
  }
};

// ---------- gebouwen ----------
// Dakfoto's: van elk gebouw een uitsnede van de luchtfoto, samen in een vel. boxes: [x0,z0,x1,z1] (wereld) per gebouw.
async function roofSheet(boxes) {
  const cells = z => { const S = new Set(); for (const b of boxes) if (b) for (let c = G.col(z, b[0]); c <= G.col(z, b[2]); c++) for (let r = G.row(z, b[1]); r <= G.row(z, b[3]); r++) S.add(c + '/' + r); return S; };
  let z = 12, S = cells(z); while (S.size > 170 && z > 9) S = cells(--z);
  let m = G.size(z) / 256, W = 1024, rect;
  for (;;) {                                                       // plankjes: hoogste eerst
    const o = boxes.map((b, i) => b && [i, Math.min(W, Math.ceil((b[2] - b[0]) / m) + 4), Math.min(W, Math.ceil((b[3] - b[1]) / m) + 4)]).filter(Boolean).sort((p, q) => q[2] - p[2]); rect = []; let x = 0, y = 0, h = 0;
    for (const [i, w, k] of o) { if (x + w > W) { x = 0; y += h; h = 0; } if (!h) h = k; rect[i] = [x, y, w, k]; x += w; }
    if (y + h <= W) break; if (W < 2048) W = 2048; else m *= 1.3;
  }
  const cv = new OffscreenCanvas(W, W), g = cv.getContext('2d', { willReadFrequently: true }), T = new Map(), s = G.size(z); g.fillStyle = '#75716b'; g.fillRect(0, 0, W, W); g.imageSmoothingQuality = 'high';
  await Promise.all([...S].map(k => { const [c, r] = k.split('/').map(Number); return get(G.photoUrl(z, c, r), 'blob').then(b => b && createImageBitmap(b)).then(im => im && T.set(k, im)).catch(() => 0); }));
  boxes.forEach((b, i) => { if (!b) return; const [x, y, w, h] = rect[i]; g.save(); g.beginPath(); g.rect(x, y, w, h); g.clip(); const ox = b[0] - 2 * m, oz = b[1] - 2 * m;
    for (let c = G.col(z, ox); c <= G.col(z, b[2] + 2 * m); c++) for (let r = G.row(z, oz); r <= G.row(z, b[3] + 2 * m); r++) { const im = T.get(c + '/' + r); if (im) g.drawImage(im, x + (G.x0(z, c) - ox) / m, y + (G.z0(z, r) - oz) / m, s / m, s / m); } g.restore(); rect[i] = [x - ox / m, y - oz / m]; });
  T.forEach(i => i.close()); return { cv, W, m, rect, px: g.getImageData(0, 0, W, W).data };
}

async function bag({ url, e0, c0, J, box }) {
  await MeshoptDecoder.ready;
  const cx = Math.round((box[0] + box[2]) / 2 - 161420), cz = Math.round(383770 - (box[1] + box[3]) / 2);
  const W = Math.max(box[2] - box[0], box[3] - box[1]) + 60;
  const ab = await get(url);
  if (!ab) return null;
  const dv = new DataView(ab), jl = dv.getUint32(12, true);
  const j = JSON.parse(new TextDecoder().decode(new Uint8Array(ab, 20, jl)));
  const bin = 28 + jl;
  const view = i => {
    const v = j.bufferViews[i], m = v.extensions?.EXT_meshopt_compression;
    if (!m) return new Uint8Array(ab, bin + (v.byteOffset || 0), v.byteLength).slice();
    const out = new Uint8Array(m.count * m.byteStride);
    MeshoptDecoder.decodeGltfBuffer(out, m.count, m.byteStride, new Uint8Array(ab, bin + (m.byteOffset || 0), m.byteLength), m.mode, m.filter);
    return out;
  };
  const props = j.extensions?.EXT_structural_metadata;
  const cls = props && Object.values(props.schema.classes)[0].properties, tab = props?.propertyTables[0].properties;
  const T = { INT32: Int32Array, FLOAT32: Float32Array, INT8: Int8Array, UINT8: Uint8Array, FLOAT64: Float64Array, INT16: Int16Array, UINT16: Uint16Array, UINT32: Uint32Array };
  const col = n => { if (!tab?.[n]) return null; const b = view(tab[n].values); return new T[cls[n].componentType](b.buffer); };
  const maai = col('b3_z_maaiveld'), jaar = col('oorspronkelijkbouwjaar'), opp = col('b3_opp_grond'), kas = col('b3_kas_warenhuis');

  const nodes = j.nodes.filter(n => n.mesh !== undefined);
  let total = [];
  for (const nd of nodes) for (const pr of j.meshes[nd.mesh].primitives) total.push([nd.matrix || [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1], pr]);
  // uitvoer (groeit)
  let cap = 0;
  for (const [, pr] of total) cap += j.accessors[pr.indices].count;
  const P = new Float32Array(cap * 3), N = new Int8Array(cap * 4), A = new Uint16Array(cap * 4), B = new Uint8Array(cap * 4), C = new Uint8Array(cap * 4), V2 = new Uint16Array(cap * 2); let photo = null;
  const parts = Array.from({ length: 16 }, () => []);
  let nv = 0;
  for (const [M, pr] of total) {
    const acc = i => { const a = j.accessors[i]; const b = view(a.bufferView); return [a, b, b.length / a.count]; };
    const [pa, pb, ps] = acc(pr.attributes.POSITION), [fa, fb, fs] = acc(pr.attributes._FEATURE_ID_0), [ia, ib] = acc(pr.indices);
    const pi = pa.componentType === 5122 ? new Int16Array(pb.buffer) : new Float32Array(pb.buffer), pst = ps / pi.BYTES_PER_ELEMENT;
    const scale = pa.componentType === 5122 && pa.normalized ? 1 / 32767 : 1;
    const fi = fa.componentType === 5123 ? new Uint16Array(fb.buffer) : fa.componentType === 5126 ? new Float32Array(fb.buffer) : new Uint32Array(fb.buffer), fst = fs / fi.BYTES_PER_ELEMENT;
    const ix = ia.componentType === 5125 ? new Uint32Array(ib.buffer) : new Uint16Array(ib.buffer), n = pa.count;
    const X = new Float32Array(n), Y = new Float32Array(n), Z = new Float32Array(n);
    for (let i = 0; i < n; i++) {
      const a = pi[i * pst] * scale, b = pi[i * pst + 1] * scale, c = pi[i * pst + 2] * scale;
      const gx = M[0] * a + M[4] * b + M[8] * c + M[12], gy = M[1] * a + M[5] * b + M[9] * c + M[13], gz = M[2] * a + M[6] * b + M[10] * c + M[14];
      const e = gx - e0[0], f = -gz - e0[1], g = gy - e0[2];
      X[i] = c0[0] + J[0] * e + J[1] * f + J[2] * g - 161420 - cx;
      Z[i] = 383770 - (c0[1] + J[3] * e + J[4] * f + J[5] * g) - cz;
      Y[i] = c0[2] + J[6] * e + J[7] * f + J[8] * g;
    }
    // per gebouw: laagste punt
    const nf = (props?.propertyTables[0].count || 0) + 1, low = new Float32Array(nf).fill(1e9), top = new Float32Array(nf).fill(-1e9), fx = new Float32Array(nf), fz = new Float32Array(nf), fn = new Uint32Array(nf);
    for (let i = 0; i < n; i++) { const f = fi[i * fst]; if (Y[i] < low[f]) low[f] = Y[i]; if (Y[i] > top[f]) top[f] = Y[i]; fx[f] += X[i]; fz[f] += Z[i]; fn[f]++; }
    const bb = Array(nf); for (let i = 0; i < n; i++) { const f = fi[i * fst], x = X[i] + cx, z = Z[i] + cz, b = bb[f] || (bb[f] = [x, z, x, z]); if (x < b[0]) b[0] = x; if (z < b[1]) b[1] = z; if (x > b[2]) b[2] = x; if (z > b[3]) b[3] = z; }
    for (let f = 0; f < nf; f++) if (!bb[f]) bb[f] = null;
    photo = await roofSheet(bb); const AT = photo.W, iu = (f, x) => photo.rect[f][0] + (x + cx) / photo.m, iv = (f, z) => photo.rect[f][1] + (z + cz) / photo.m;
    const nt = ix.length / 3, key = new Float64Array(nt), nx = new Float32Array(nt), ny = new Float32Array(nt), nz = new Float32Array(nt), ar = new Float32Array(nt);
    const groups = new Map();
    for (let t = 0; t < nt; t++) {
      const a = ix[t * 3], b = ix[t * 3 + 1], c = ix[t * 3 + 2];
      const ux = X[b] - X[a], uy = Y[b] - Y[a], uz = Z[b] - Z[a], vx = X[c] - X[a], vy = Y[c] - Y[a], vz = Z[c] - Z[a];
      let x = uy * vz - uz * vy, y = uz * vx - ux * vz, z = ux * vy - uy * vx; const l = Math.hypot(x, y, z);
      if (l < 1e-6) { key[t] = -1; continue; }
      x /= l; y /= l; z /= l; nx[t] = x; ny[t] = y; nz[t] = z; ar[t] = l / 2;
      if (y < -.5) { key[t] = -1; continue; }                      // vloer
      const f = fi[a * fst], wall = Math.abs(y) < .2;
      const an = Math.round((Math.atan2(z, x) + Math.PI) * 19.1), d = Math.round((y > .985 ? Y[a] - low[f] : x * (X[a] - fx[f] / fn[f]) + y * (Y[a] - low[f]) + z * (Z[a] - fz[f] / fn[f])) * (wall ? 4 : 2)) + 16000;   // afstand vanaf het gebouw zelf: anders wordt een miniem verschil in richting meters groot
      const k = (f * 128 + (y > .985 ? 127 : an)) * 65536 + (wall ? d & 32767 : 32768 + (d & 32767));
      key[t] = k;
      let g = groups.get(k);
      if (!g) {
        const h = Math.hypot(x, z) || 1;
        g = { f, wall, flat: y > .985, tx: z / h, tz: -x / h, u0: 1e9, u1: -1e9, y0: 1e9, y1: -1e9, a: 0, r: 0, g: 0, b: 0, n: 0, v: new Map() };
        if (g.flat) { g.tx = 1; g.tz = 0; }
        groups.set(k, g);
      }
      g.a += l / 2;
      for (const i of [a, b, c]) { const u = X[i] * g.tx + Z[i] * g.tz; if (u < g.u0) g.u0 = u; if (u > g.u1) g.u1 = u; if (Y[i] < g.y0) g.y0 = Y[i]; if (Y[i] > g.y1) g.y1 = Y[i]; }
      if (!wall) {
        // kleur uit de foto: zwaartepunt en drie punten halverwege
        const px = (X[a] + X[b] + X[c]) / 3, pz = (Z[a] + Z[b] + Z[c]) / 3, w = l / 2;
        for (const q of [-1, a, b, c]) {
          const sx = q < 0 ? px : (px + X[q]) / 2, sz = q < 0 ? pz : (pz + Z[q]) / 2;
          const o = (Math.min(AT - 1, Math.max(0, iv(f, sz) | 0)) * AT + Math.min(AT - 1, Math.max(0, iu(f, sx) | 0))) * 4;
          g.r += photo.px[o] * w; g.g += photo.px[o + 1] * w; g.b += photo.px[o + 2] * w; g.n += w;
        }
      }
    }
    for (const g of groups.values()) {
      const f = g.f, base = maai && isFinite(maai[f]) && Math.abs(maai[f] - low[f]) < 6 ? maai[f] : low[f];
      const w = g.u1 - g.u0, H = g.y1 - g.y0, yr = jaar ? jaar[f] : 1980, fp = opp ? opp[f] : 100, tall = top[f] - base;
      g.base = base;
      // topgevels: hoogte van de goot uit het oppervlak (rechthoek met driehoek erop)
      g.e = g.wall ? (g.a > w * H * .9 ? g.y1 - base : Math.max(2.4, Math.min(2 * g.a / Math.max(w, .1) - H, H) + g.y0 - base)) : H;
      // bouwstijl: 0 oud, 1 rijtjeshuis/flat, 2 modern, 3 kantoor/hoogbouw, 4 hal, 5 kas
      let st = yr < 1945 ? 0 : yr < 1992 ? 1 : 2;
      if (kas && kas[f] > 0) st = 5;
      else if (fp > 1600 && tall < 13 && yr > 1955) st = 4;
      else if (tall > 24 || (fp > 700 && yr > 1955)) st = 3;
      g.st = st;
      // buren in een rij krijgen dezelfde kleur: op 60 m vakken en bouwjaar
      const bx = Math.floor((fx[f] / fn[f] + cx) / 60), bz = Math.floor((fz[f] / fn[f] + cz) / 60);
      g.s = Math.floor(G.hash(bx * 7919 + bz * 104729 + yr * 31 + st) * 255); g.s2 = Math.floor(G.hash(f * 911 + cx) * 255);
      g.c = g.n ? [g.r / g.n, g.g / g.n, g.b / g.n] : [120, 110, 100];
    }
    for (let t = 0; t < nt; t++) {
      if (key[t] < 0) continue;
      const g = groups.get(key[t]), out = [];
      for (let q = 0; q < 3; q++) {
        const i = ix[t * 3 + q]; let o = g.v.get(i);
        if (o === undefined) {
          o = nv++; g.v.set(i, o);
          P[o * 3] = X[i]; P[o * 3 + 1] = Y[i]; P[o * 3 + 2] = Z[i];
          N[o * 4] = nx[t] * 127; N[o * 4 + 1] = ny[t] * 127; N[o * 4 + 2] = nz[t] * 127; N[o * 4 + 3] = g.wall ? 0 : g.flat ? 2 : 1;
          const u = X[i] * g.tx + Z[i] * g.tz - g.u0;
          const v = g.wall ? Y[i] - g.base : g.flat ? Z[i] + W / 2 : (Y[i] - g.y0) / Math.max(.15, Math.sqrt(1 - ny[t] * ny[t]));
          A[o * 4] = Math.min(65535, Math.max(0, u * 50)); A[o * 4 + 1] = Math.min(65535, Math.max(0, v * 50 + 500));
          A[o * 4 + 2] = Math.min(65535, (g.u1 - g.u0) * 50); A[o * 4 + 3] = Math.min(65535, Math.max(0, g.e * 50));
          B[o * 4] = g.st; B[o * 4 + 1] = g.s; B[o * 4 + 2] = g.s2; B[o * 4 + 3] = Math.min(255, g.y0 - g.base > 2.5 ? 1 : 0);
          C[o * 4] = g.c[0]; C[o * 4 + 1] = g.c[1]; C[o * 4 + 2] = g.c[2]; C[o * 4 + 3] = 255;
          V2[o * 2] = Math.min(65535, Math.max(0, iu(g.f, X[i]) / AT * 65535)); V2[o * 2 + 1] = Math.min(65535, Math.max(0, iv(g.f, Z[i]) / AT * 65535));
        }
        out.push(o);
      }
      const f = g.f, k = Math.min(3, Math.max(0, Math.floor((fx[f] / fn[f] / W + .5) * 4))) * 4 + Math.min(3, Math.max(0, Math.floor((fz[f] / fn[f] / W + .5) * 4)));
      const p = parts[k]; p.push(out[0], out[1], out[2]);
    }
  }
  const I = new Uint32Array(parts.reduce((a, p) => a + p.length, 0)), ranges = []; let o = 0;
  for (const p of parts) {
    if (!p.length) continue;
    I.set(p, o); let a = [1e9, 1e9, 1e9, -1e9, -1e9, -1e9];
    for (const i of p) for (let k = 0; k < 3; k++) { const v = P[i * 3 + k]; if (v < a[k]) a[k] = v; if (v > a[k + 3]) a[k + 3] = v; }
    ranges.push([o, p.length, ...a]); o += p.length;
  }
  const r = { cx, cz, W, uv: V2.slice(0, nv * 2), M: photo.W * photo.m, pos: P.slice(0, nv * 3), nor: N.slice(0, nv * 4), a: A.slice(0, nv * 4), b: B.slice(0, nv * 4), c: C.slice(0, nv * 4), idx: I, ranges, photo: photo.cv.transferToImageBitmap() };
  return [r, [r.pos.buffer, r.nor.buffer, r.a.buffer, r.b.buffer, r.c.buffer, r.uv.buffer, I.buffer, r.photo]];
}

// ---------- vectortegels ----------
const td = new TextDecoder();
function mvt(u8, want) {
  const out = {}; let o = 0;
  const vi = () => { let r = 0, m = 1, c; do { c = u8[o++]; r += (c & 127) * m; m *= 128; } while (c > 127); return r; };
  const fields = (end, f) => { while (o < end) { const k = vi(), t = k & 7; if (t === 2) { const l = vi(), e = o + l; f(k >> 3, e, l); o = e; } else if (t === 0) f(k >> 3, vi()); else { f(k >> 3, o); o += t === 5 ? 4 : 8; } } };
  fields(u8.length, (f, end) => {
    if (f !== 3) return;
    let name; const keys = [], vals = [], feats = [];
    fields(end, (g, e, l) => {
      if (g === 1) name = td.decode(u8.subarray(o, e)); else if (g === 3) keys.push(td.decode(u8.subarray(o, e)));
      else if (g === 2) feats.push([o, e]);
      else if (g === 4) { let v = null; fields(e, (h, x, q) => { v = h === 1 ? td.decode(u8.subarray(o, x)) : h === 6 ? (x % 2 ? -(x + 1) / 2 : x / 2) : x; }); vals.push(v); }
    });
    if (!want.has(name)) return;
    const L = out[name] = [];
    for (const [s, e] of feats) {
      o = s; let type = 0; const p = {}, parts = [];
      fields(e, (g, x) => {
        if (g === 3) type = x;
        else if (g === 2) while (o < x) { const k = vi(); p[keys[k]] = vals[vi()]; }
        else if (g === 4) {
          let cx = 0, cy = 0, cur = null;
          while (o < x) { const c = vi(), op = c & 7, n = c >> 3; if (op === 7) continue;
            for (let i = 0; i < n; i++) { const a = vi(), b = vi(); cx += a % 2 ? -(a + 1) / 2 : a / 2; cy += b % 2 ? -(b + 1) / 2 : b / 2; if (op === 1) parts.push(cur = [cx, cy]); else cur.push(cx, cy); } }
        }
      });
      let lv = +(p.relatieve_hoogteligging || 0); if (lv > 1e18) lv = -1;
      L.push({ p, type, parts, lv });
    }
  });
  return out;
}

export const M = { ASFALT: 1, FIETS: 2, STOEP: 3, KLINKER: 4, GRAS: 5, STRUIK: 6, ZAND: 7, WATER: 8, BALLAST: 9, BOS: 10, AKKER: 11, PAND: 12, HALF: 13, BETON: 14, HEIDE: 15, ERF: 16, SPOORWEG: 17 };
function matOf(layer, p) {
  const f = p.functie || '', v = p.fysiek_voorkomen || '', w = p.plus_fysiek_voorkomen || '';
  if (layer === 'wegdeel' || layer === 'ondersteunendwegdeel') {
    if (/spoorbaan/.test(f)) return M.BALLAST;
    if (/groen|gras/.test(v)) return M.GRAS;
    if (/onverhard|zand/.test(v)) return M.ZAND;
    if (/half/.test(v)) return M.HALF;
    if (/fietspad/.test(f)) return /open/.test(v) ? M.STOEP : M.FIETS;
    if (/voet|trap/.test(f)) return /open|^$/.test(v) ? M.STOEP : M.BETON;
    if (/beton/.test(w)) return M.BETON;
    if (/open/.test(v)) return M.KLINKER;
    return M.ASFALT;
  }
  if (layer === 'begroeidterreindeel') {
    if (/bos|houtwal/.test(v)) return M.BOS;
    if (/bouwland/.test(v)) return M.AKKER;
    if (/heide/.test(v)) return M.HEIDE;
    if (/struiken|planten|bodembed|heesters|boomteelt|fruit/.test(v + w) || (/groenvoorziening/.test(v) && /struik|heester|planten|bodembed/.test(w))) return M.STRUIK;
    return M.GRAS;
  }
  if (layer === 'onbegroeidterreindeel') {
    if (/erf/.test(v)) return M.ERF;
    if (/zand/.test(v)) return M.ZAND;
    if (/onverhard/.test(v)) return M.ZAND;
    if (/half/.test(v)) return M.HALF;
    if (/gesloten/.test(v)) return M.BETON;
    return M.STOEP;
  }
  if (layer === 'waterdeel') return M.WATER;
  if (layer === 'ondersteunendwaterdeel') return M.GRAS;
  if (layer === 'pand') return M.PAND;
  if (layer === 'kunstwerkdeel') return M.STOEP;
  return 0;
}

const SZ = 1024;
function raster(buf, parts, id, sc) {
  // vlakvulling even-oneven, zonder tussentinten: elke pixel krijgt precies een materiaal
  let y0 = 1e9, y1 = -1e9; const E = [];
  for (const q of parts) for (let i = 0, n = q.length; i < n; i += 2) {
    const j = (i + 2) % n, ax = q[i] * sc, ay = q[i + 1] * sc, bx = q[j] * sc, by = q[j + 1] * sc;
    if (ay === by) continue;
    E.push(ay < by ? [ay, by, ax, (bx - ax) / (by - ay)] : [by, ay, bx, (ax - bx) / (ay - by)]);
    y0 = Math.min(y0, ay, by); y1 = Math.max(y1, ay, by);
  }
  E.sort((a, b) => a[0] - b[0]);
  const a = Math.max(0, Math.ceil(y0 - .5)), b = Math.min(SZ - 1, Math.floor(y1 - .5));
  let act = [], k = 0;
  for (let y = a; y <= b; y++) {
    const c = y + .5;
    while (k < E.length && E[k][0] <= c) act.push(E[k++]);
    act = act.filter(e => e[1] > c);
    const xs = act.map(e => e[2] + (c - e[0]) * e[3]).sort((p, q) => p - q);
    for (let i = 0; i + 1 < xs.length; i += 2) {
      const l = Math.max(0, Math.ceil(xs[i] - .5)), r = Math.min(SZ, Math.ceil(xs[i + 1] - .5));
      for (let x = l, o = (y * SZ + l) * 2; x < r; x++, o += 2) buf[o] = id;
    }
  }
}

const WANT = new Set(['wegdeel', 'ondersteunendwegdeel', 'onbegroeidterreindeel', 'begroeidterreindeel', 'waterdeel', 'ondersteunendwaterdeel', 'pand', 'overbruggingsdeel', 'spoor', 'paal', 'scheiding', 'kunstwerkdeel', 'vegetatieobject', 'straatmeubilair', 'bak', 'kast', 'bord', 'mast']);
const clip = (q, ax, v, sgn) => {
  const out = [], n = q.length;
  for (let i = 0; i < n; i++) { const a = q[i], b = q[(i + 1) % n], da = (a[ax] - v) * sgn, db = (b[ax] - v) * sgn;
    if (da >= 0) out.push(a);
    if (da >= 0 !== db >= 0) { const t = da / (da - db); out.push([a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t]); } }
  return out;
};

async function bgt({ c, r }) {
  const c11 = c >> 1, r11 = r >> 1;
  const [ab, ob] = await Promise.all([get(G.bgtUrl(c, r)), get(`/api/objects/${c11}/${r11}`).catch(() => null)]);
  if (!ab) return null;
  const L = mvt(new Uint8Array(ab), WANT), buf = new Uint8Array(SZ * SZ * 2), sc = SZ / 4096, k = G.size(12) / 4096;
  const ORDER = ['onbegroeidterreindeel', 'begroeidterreindeel', 'ondersteunendwaterdeel', 'waterdeel', 'ondersteunendwegdeel', 'wegdeel', 'kunstwerkdeel', 'pand'];
  for (const n of ORDER) for (const f of L[n] || []) if (f.type === 3 && f.lv === 0) { const m = matOf(n, f.p); if (m) raster(buf, f.parts, m, sc); }
  // lantaarns: lichtplek in het tweede kanaal
  const pts = { lamp: [], paal: [], bak: [], bank: [], abri: [], kast: [], licht: [], mast: [], boom: [] };
  const add = (n, f) => { const p = f.parts[0]; if (f.type === 1 && f.lv >= 0 && p[0] >= 0 && p[0] < 4096 && p[1] >= 0 && p[1] < 4096) pts[n].push(p[0] * k, p[1] * k, f.lv); };
  for (const f of L.paal || []) add(/licht/.test(f.p.plus_type) ? 'lamp' : /verkeersregel/.test(f.p.plus_type) ? 'licht' : 'paal', f);
  for (const f of L.bak || []) add('bak', f);
  for (const f of L.kast || []) add('kast', f);
  for (const f of L.mast || []) add('mast', f);
  for (const f of L.straatmeubilair || []) if (/bank/.test(f.p.plus_type)) add('bank', f); else if (/abri/.test(f.p.plus_type)) add('abri', f);
  const R = 14 / k * sc;
  for (const f of L.paal || []) if (/licht/.test(f.p.plus_type)) {
    const px = f.parts[0][0] * sc, py = f.parts[0][1] * sc;
    for (let y = Math.max(0, Math.floor(py - R)); y < Math.min(SZ, py + R); y++) for (let x = Math.max(0, Math.floor(px - R)); x < Math.min(SZ, px + R); x++) {
      const d = ((x - px) ** 2 + (y - py) ** 2) / (R * R); if (d >= 1) continue;
      const o = (y * SZ + x) * 2 + 1; buf[o] = Math.min(255, buf[o] + 190 * (1 - d) ** 2);
    }
  }
  // heggen, muren, hekken
  const lines = [];
  for (const f of L.scheiding || []) if (f.lv >= 0 && f.type === 2) lines.push([/hek|raster/.test(f.p.type + f.p.plus_type) ? 1 : /kademuur|damwand/.test(f.p.type) ? 2 : 0, f.lv, f.parts.map(q => q.map(v => v * k))]);
  const hedge = [];
  for (const f of L.vegetatieobject || []) if (/haag/.test(f.p.plus_type || '')) { if (f.type === 2) hedge.push(...f.parts.map(q => q.map(v => v * k))); else if (f.type === 3) hedge.push(...f.parts.map(q => [...q, q[0], q[1]].map(v => v * k))); }
  const tram = [];
  for (const f of L.spoor || []) if (f.type === 2 && f.lv >= 0) for (const q of f.parts) tram.push([/trein/.test(f.p.functie) ? 0 : 1, f.lv, q.map(v => v * k)]);

  // bruggen: vlakken op niveau 1 en hoger, op de gemeten dekhoogte
  const deck = { pos: [], uv: [], mat: [], idx: [] };
  if (ob) {
    const D = new Int16Array(ob, 4, 257 * 257), s11 = G.size(11), offx = (c & 1) * G.size(12), offz = (r & 1) * G.size(12), st = s11 / 256;
    const H = (x, z) => { const fx = Math.min(255.999, Math.max(0, (x + offx) / st)), fz = Math.min(255.999, Math.max(0, (z + offz) / st)), i = fx | 0, j = fz | 0, u = fx - i, v = fz - j;
      let s = 0, w = 0; for (const [a, b, q] of [[i, j, (1 - u) * (1 - v)], [i + 1, j, u * (1 - v)], [i, j + 1, (1 - u) * v], [i + 1, j + 1, u * v]]) { const h = D[b * 257 + a]; if (h > -32768) { s += h * q; w += q; } } return w > .01 ? s / w / 100 : NaN; };
    const cell = 6.72;
    const poly = (parts, id, lift) => {
      let ri = [], cur = null;                                                   // ringen: buitenring (oppervlak > 0) met gaten
      for (const q of parts) { let a = 0; for (let i = 0, n = q.length; i < n; i += 2) { const j = (i + 2) % n; a += q[i] * q[j + 1] - q[j] * q[i + 1]; } if (a > 0 || !cur) ri.push(cur = [q]); else cur.push(q); }
      for (const rs of ri) {
        const flat = [], holes = []; rs.forEach((q, i) => { if (i) holes.push(flat.length / 2); for (const v of q) flat.push(v * k); });
        const tri = earcut(flat, holes);
        for (let t = 0; t < tri.length; t += 3) {
          const T = [0, 1, 2].map(i => [flat[tri[t + i] * 2], flat[tri[t + i] * 2 + 1]]);
          const bx = T.map(p => p[0]), bz = T.map(p => p[1]);
          for (let i = Math.floor(Math.min(...bx) / cell); i <= Math.floor(Math.max(...bx) / cell); i++) {
            let q = clip(clip(T, 0, i * cell, 1), 0, (i + 1) * cell, -1); if (q.length < 3) continue;
            for (let m = Math.floor(Math.min(...q.map(p => p[1])) / cell); m <= Math.floor(Math.max(...q.map(p => p[1])) / cell); m++) {
              const w = clip(clip(q, 1, m * cell, 1), 1, (m + 1) * cell, -1); if (w.length < 3) continue;
              const hs = w.map(p => H(p[0], p[1])); if (hs.some(isNaN)) continue;
              const o = deck.pos.length / 3; w.forEach((p, a) => { deck.pos.push(p[0], hs[a] + lift, p[1]); deck.mat.push(id); });
              for (let a = 1; a + 1 < w.length; a++) deck.idx.push(o, o + a + 1, o + a);
            }
          }
        }
        // zijkant langs elke rand
        if (id === 255) for (const q of rs) for (let i = 0, n = q.length; i < n; i += 2) {
          const j = (i + 2) % n, ax = q[i] * k, az = q[i + 1] * k, bx = q[j] * k, bz = q[j + 1] * k, L = Math.hypot(bx - ax, bz - az), m = Math.max(1, Math.ceil(L / 6));
          for (let s = 0; s < m; s++) {
            const p = [ax + (bx - ax) * s / m, az + (bz - az) * s / m], e = [ax + (bx - ax) * (s + 1) / m, az + (bz - az) * (s + 1) / m], h0 = H(...p), h1 = H(...e); if (isNaN(h0 + h1)) continue;
            const o = deck.pos.length / 3; deck.pos.push(p[0], h0 + .02, p[1], e[0], h1 + .02, e[1], e[0], h1 - .9, e[1], p[0], h0 - .9, p[1]); deck.mat.push(254, 254, 254, 254);
            deck.idx.push(o, o + 1, o + 2, o, o + 2, o + 3);
          }
        }
      }
    };
    for (const f of L.overbruggingsdeel || []) if (f.type === 3 && f.lv >= 0) poly(f.parts, 255, 0);
    for (const n of ORDER) if (n !== 'pand') for (const f of L[n] || []) if (f.type === 3 && f.lv >= 1) { const m = matOf(n, f.p); if (m) poly(f.parts, m, .04); }
  }
  const o = { c, r, mat: buf, pts, lines, hedge, tram, deck: { pos: new Float32Array(deck.pos), mat: new Float32Array(deck.mat), idx: new Uint32Array(deck.idx) } };
  return [o, [buf.buffer, o.deck.pos.buffer, o.deck.mat.buffer, o.deck.idx.buffer]];
}

const JOBS = { bag, bgt };
self.onmessage = async e => {
  const { id, job, args } = e.data;
  try { const r = await JOBS[job](args); r ? self.postMessage({ id, ok: r[0] }, r[1]) : self.postMessage({ id, ok: null }); }
  catch (err) { self.postMessage({ id, err: String(err && err.stack || err) }); }
};
