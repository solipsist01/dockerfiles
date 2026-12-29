import { THREE, U, patch } from './common.js';
// Voertuigen van OV Game op hun echte dienstregeling
const V3 = THREE.Vector3, day0 = 86400;
const loader = new Map();

function build(buf) {
  const dv = new DataView(buf), hl = dv.getUint32(4, true), H = JSON.parse(new TextDecoder().decode(new Uint8Array(buf, 8, hl))), B = 8 + hl;
  const FM = { 1: THREE.RGBA_S3TC_DXT1_Format, 3: THREE.RGBA_S3TC_DXT3_Format };
  const tex = H.tex.map(t => { if (!t) return null; const m = t.m.map(([w, h, o, n]) => ({ data: new Uint8Array(buf, B + o, n), width: w, height: h })); const x = new THREE.CompressedTexture(m, m[0].width, m[0].height, FM[t.f] || THREE.RGBA_S3TC_DXT5_Format); x.colorSpace = THREE.SRGBColorSpace; x.wrapS = x.wrapT = THREE.RepeatWrapping; x.minFilter = m.length > 1 ? THREE.LinearMipmapLinearFilter : THREE.LinearFilter; x.magFilter = THREE.LinearFilter; x.anisotropy = 8; x.needsUpdate = true; return x; });
  const cars = H.cars.map(c => {
    const W = c.nodes.map(([n, p, m], i) => ({ n: n.toLowerCase(), p, l: new THREE.Matrix4().fromArray(m) })); W.forEach(n => { n.w = n.l.clone(); let p = n.p; while (p >= 0) { n.w.premultiply(W[p].l); p = W[p].p; } });
    const anim = i => { while (i >= 0) { const n = W[i].n; if (/^(wheel|wh0|axle|bogie_?wheel)/.test(n)) return [1, i]; if (/^doorswing/.test(n)) return [3, i]; if (/^door/.test(n)) return [2, i]; i = W[i].p; } return [0, -1]; };
    const groups = new Map(), leaf = new Map(), inv = new THREE.Matrix4(), v = new V3(), n3 = new THREE.Matrix3();
    for (const b of c.batches) {
      if (b.f & 8 && !(b.f & 16)) continue;                                   // eenvoudig interieur: wij hebben altijd het echte
      const [an, ai] = anim(b.n), k = [b.t, b.k, b.f & 39, b.r0, b.r1, b.c].join('|');
      let g = groups.get(k); if (!g) groups.set(k, g = { b, L: [], nv: 0, ni: 0 });
      g.L.push([b, an, ai]); g.nv += b.nv; g.ni += b.ni;
      if (an === 2 || an === 3) { let q = leaf.get(ai); if (!q) leaf.set(ai, q = new THREE.Box3()); const m = b.n >= 0 ? W[b.n].w : inv.identity(); for (const x of [0, 65534]) for (const y of [0, 65534]) for (const z of [0, 65534]) q.expandByPoint(v.set(b.lo[0] + b.sc[0] * x, b.lo[1] + b.sc[1] * y, b.lo[2] + b.sc[2] * z).applyMatrix4(m)); }
    }
    // schuifrichting: van de buurdeur af (twee bladen), anders naar achteren
    const lf = [...leaf].map(([i, q]) => ({ i, q, z: (q.min.z + q.max.z) / 2, x: (q.min.x + q.max.x) / 2, w: q.max.z - q.min.z }));
    for (const l of lf) { const nb = lf.filter(o => o !== l && o.x * l.x > 0 && Math.abs(o.z - l.z) < 1.8 && Math.abs(o.z - l.z) > .25).sort((a, b) => Math.abs(a.z - l.z) - Math.abs(b.z - l.z))[0]; l.d = nb ? Math.sign(l.z - nb.z) : 1; }
    const lz = new Map(lf.map(l => [l.i, l]));
    const out = [];
    for (const g of groups.values()) {
      const P = new Float32Array(g.nv * 3), N = new Int8Array(g.nv * 4), T = new Float32Array(g.nv * 2), A = new Float32Array(g.nv * 4), I = g.nv > 65535 ? new Uint32Array(g.ni) : new Uint16Array(g.ni); let o = 0, q = 0, an_ = false;
      for (const [b, an, ai] of g.L) {
        const p = new Uint16Array(buf, B + b.p, b.nv * 4), nn = new Int8Array(buf, B + b.m, b.nv * 4), t = new Float32Array(buf, B + b.u, b.nv * 2), ix = b.w === 2 ? new Uint16Array(buf, B + b.i, b.ni) : new Uint32Array(buf, B + b.i, b.ni), m = b.n >= 0 ? W[b.n].w : inv.identity(); n3.getNormalMatrix(m);
        let a = [0, 0, 0, 0]; if (an) { an_ = true; const e = W[ai].w.elements; if (an === 1) a = [1, e[13], e[14], 0]; else if (an === 2) { const l = lz.get(ai); a = [2, Math.sign(l.x) || 1, l.d * Math.min(1.1, l.w * .96), 0]; } else { const l = lz.get(ai); a = [3 + (e[12] || l.x) * .001, e[12], e[14], (W[ai].n[9] === 'n' ? -1 : 1)]; } }
        for (let i = 0; i < b.nv; i++) { v.set(b.lo[0] + b.sc[0] * p[i * 4], b.lo[1] + b.sc[1] * p[i * 4 + 1], b.lo[2] + b.sc[2] * p[i * 4 + 2]).applyMatrix4(m); P[(o + i) * 3] = v.x; P[(o + i) * 3 + 1] = v.y; P[(o + i) * 3 + 2] = v.z; v.set(nn[i * 4], nn[i * 4 + 1], nn[i * 4 + 2]).applyMatrix3(n3).normalize(); N[(o + i) * 4] = v.x * 127; N[(o + i) * 4 + 1] = v.y * 127; N[(o + i) * 4 + 2] = v.z * 127; T[(o + i) * 2] = t[i * 2]; T[(o + i) * 2 + 1] = t[i * 2 + 1]; A.set(a, (o + i) * 4); }
        for (let i = 0; i < b.ni; i++) I[q + i] = ix[i] + o; o += b.nv; q += b.ni;
      }
      const geo = new THREE.InstancedBufferGeometry(); geo.setAttribute('position', new THREE.BufferAttribute(P, 3)); geo.setAttribute('normal', new THREE.BufferAttribute(N, 4, true)); geo.setAttribute('uv', new THREE.BufferAttribute(T, 2)); geo.setAttribute('aAn', new THREE.BufferAttribute(A, 4)); geo.setIndex(new THREE.BufferAttribute(I, 1));
      out.push({ geo, b: g.b, tex: g.b.t >= 0 ? tex[g.b.t] : null });
    }
    // vloerhoogte in het gangpad: van boven recht naar beneden kijken
    const fl = [], zm = (c.front + c.back) / 2; for (const z of [-2, -1.4, -.8, -.2, .4, 1]) { let y = -1; for (const g of out) { if (g.b.k >= 2) continue; const P = g.geo.attributes.position.array, I = g.geo.index.array; for (let i = 0; i < I.length; i += 3) { const a = I[i] * 3, b = I[i + 1] * 3, d = I[i + 2] * 3, az = P[a + 2] - zm - z, bz = P[b + 2] - zm - z, dz = P[d + 2] - zm - z; if ((az > 0) === (bz > 0) && (az > 0) === (dz > 0)) continue; const ax = P[a], bx = P[b], dx = P[d], u = ax * bz - bx * az, v = bx * dz - dx * bz, w = dx * az - ax * dz; if ((u > 0) !== (v > 0) || (u > 0) !== (w > 0)) continue; const s = u + v + w; if (Math.abs(s) < 1e-6) continue; const h = (P[d + 1] * u + P[a + 1] * v + P[b + 1] * w) / s; if (h < 1.6 && h > y) y = h; } } if (y > .2) fl.push(y); }
    fl.sort((a, b) => a - b); const floor = fl.length ? fl[fl.length >> 1] : .36;
    return { floor, front: c.front, back: c.back, z0: c.z0, z1: c.z1, y: c.y, len: c.front - c.back, groups: out };
  });
  return { cars };
}

const VH = 'attribute vec4 aAn;attribute vec4 iSt;varying vec2 vT;varying vec3 vWn,vWp;varying float vSt;';
const VB = `vT=uv;{ float ty=floor(aAn.x+.02);vec3 nr=normal;
  if(ty==1.){float c=cos(iSt.x),s=sin(iSt.x);vec2 q=transformed.yz-aAn.yz;transformed.yz=aAn.yz+vec2(q.x*c-q.y*s,q.x*s+q.y*c);nr.yz=vec2(nr.y*c-nr.z*s,nr.y*s+nr.z*c);}
  else if(ty==2.){float o=aAn.y>0.?iSt.y:iSt.z;transformed.x+=aAn.y*.055*smoothstep(0.,.12,o);transformed.z+=aAn.z*o;}
  else if(ty>=3.){float o=(transformed.x>0.?iSt.y:iSt.z)*1.45*aAn.w;float c=cos(o),s=sin(o);vec2 q=transformed.xz-aAn.yz;transformed.xz=aAn.yz+vec2(q.x*c+q.y*s,-q.x*s+q.y*c);nr.xz=vec2(nr.x*c+nr.z*s,-nr.x*s+nr.z*c);}
  vSt=iSt.w;vWn=normalize(mat3(instanceMatrix)*nr);vWp=(modelMatrix*instanceMatrix*vec4(transformed,1.)).xyz; }`;
function material(b, tex) {
  const c = new THREE.Color().setRGB(b.c[0], b.c[1], b.c[2], THREE.SRGBColorSpace), base = { color: c, side: THREE.DoubleSide, alphaTest: b.k === 1 ? .45 : 0 }; if (b.k === 2) Object.assign(base, { transparent: true, opacity: 1, depthWrite: false }); if (b.k === 3) Object.assign(base, { transparent: true, blending: THREE.AdditiveBlending, depthWrite: false });
  const inn = b.f & 1 ? 1 : 0;
  return patch(new THREE.MeshLambertMaterial(base), `voertuig${b.k}${inn}${tex ? 1 : 0}_${b.k === 2 ? b.c[3].toFixed(2) : ''}`, { uniforms: { uT: { value: tex } }, vHead: VH, vBody: VB, fHead: 'varying vec2 vT;varying vec3 vWn,vWp;varying float vSt;uniform sampler2D uT;uniform float uIn;',
    fColor: (tex ? 'vec4 L=texture2D(uT,vT);diffuseColor*=L;' : '') + (b.k === 2 ? `diffuseColor.a=max(diffuseColor.a*${b.c[3].toFixed(2)},.16);` : b.k === 0 ? 'diffuseColor.a=1.;' : ''),
    // de draairichting van vlakken klopt niet overal in de modellen: de kant naar de kijker telt
    fNormal: 'normal=normalize((viewMatrix*vec4(vWn*(dot(vWn,uCam-vWp)<0.?-1.:1.),0.)).xyz);',
    fEmis: b.k === 3 ? 'totalEmissiveRadiance+=diffuseColor.rgb*(.4+uNight);' : inn ? 'totalEmissiveRadiance+=diffuseColor.rgb*(.42+.24*uNight);' :
      `{vec3 V=normalize(uCam-vWp),n=normalize(vWn);n*=dot(n,V)<0.?-1.:1.;float F=pow(1.-max(dot(n,V),0.),5.);vec3 R=reflect(-V,n);vec3 sk=R.y>0.?skyAt(R):uSkyHor*.35;totalEmissiveRadiance+=sk*${b.k === 2 ? '(.07+.8*F)' : '(.015+.3*F)'};${b.k === 2 ? 'diffuseColor.a=clamp(diffuseColor.a+F*.55,0.,1.);float cl=uIn*(1.-smoothstep(14.,20.,distance(uCam,vWp)));diffuseColor.a=mix(diffuseColor.a,min(diffuseColor.a,.06+.12*F),cl);totalEmissiveRadiance*=1.-.6*cl;' : ''}}` });
}
const CAP = 24;
class Model {
  constructor(name, scene) { this.name = name; this.s = scene; this.st = 0; this.cars = null; }
  load() {
    if (this.st) return; this.st = 1;
    loader.p = (loader.p || Promise.resolve()).then(async () => {
      try { const r = await fetch(`/api/model/${this.name}`); if (!r.ok) throw r.status; const d = build(await r.arrayBuffer());
        this.cars = d.cars.map(c => { const im = new THREE.InstancedBufferAttribute(new Float32Array(CAP * 16), 16), st = new THREE.InstancedBufferAttribute(new Float32Array(CAP * 4), 4); im.setUsage(THREE.DynamicDrawUsage); st.setUsage(THREE.DynamicDrawUsage);
          const me = c.groups.map(g => { g.geo.setAttribute('iSt', st); const m = new THREE.InstancedMesh(g.geo, material(g.b, g.tex), 0); m.instanceMatrix = im; m.count = 0; m.frustumCulled = false; m.visible = false; m.renderOrder = g.b.k >= 2 ? 5 : 0; m.userData.sh = g.b.k < 2 && !(g.b.f & 1) && g.b.r0 <= 0 && g.b.r1 > 15; m.receiveShadow = g.b.k < 2; m.userData.b = g.b; this.s.add(m); return m; }); return { ...c, im, st, me, n: 0, dist: 1e9 }; }); this.st = 2; } catch (e) { console.warn('model', this.name, e); this.st = 3; }
      await new Promise(r => setTimeout(r, 30)); });
  }
  begin() { if (this.cars) for (const c of this.cars) { c.n = 0; c.dist = 1e9; } }
  put(ci, M, st, dist) { const c = this.cars[ci]; if (c.n >= CAP) return; M.toArray(c.im.array, c.n * 16); c.st.array.set(st, c.n * 4); c.n++; c.dist = Math.min(c.dist, dist); }
  end(inside) { if (!this.cars) return; for (const c of this.cars) { if (c.n) { c.im.needsUpdate = c.st.needsUpdate = true; } for (const m of c.me) { const b = m.userData.b, d = c.dist, on = c.n > 0 && !(d > b.r1 * 1.5 + 12) && !(b.r0 > 0 && d <= b.r0 * 1.5 + 12) && !(b.k === 3 && !(b.f & 32) && U.uNight.value < .1); m.visible = on; m.count = on ? c.n : 0; m.castShadow = m.userData.sh && d < 140; } } }
}
const GAP = { flirt: 0, tramgvb: 1.15 };

export class Vehicles {
  constructor(scene, heights, props) {
    this.s = scene; this.h = heights; this.props = props; this.models = new Map(); this.act = []; this.tick = -1; this.byId = new Map(); this.DRAW = 1400; this.names = {};
    this.far = new THREE.InstancedMesh(new THREE.BoxGeometry(2.7, 2.6, 1).translate(0, 1.9, 0), new THREE.MeshLambertMaterial(), 600); this.far.count = 0; this.far.frustumCulled = false; this.far.setColorAt(0, new THREE.Color(1, 1, 1)); scene.add(this.far);
    const lampG = new THREE.CircleGeometry(.11, 10); this.lamp = new THREE.InstancedMesh(lampG, new THREE.MeshBasicMaterial({ side: THREE.DoubleSide, toneMapped: false }), 400); this.lamp.count = 0; this.lamp.frustumCulled = false; this.lamp.setColorAt(0, new THREE.Color(1, 1, 1)); scene.add(this.lamp);
    this.ready = this.load();
  }
  async load() {
    for (let i = 0; ; i++) { const r = await fetch('/api/net/net.json').catch(() => null); if (r?.ok) { this.net_ = await r.json(); break; } if (i > 40) throw new Error('geen dienstregeling'); await new Promise(s => setTimeout(s, 3000)); }
    this.P = new Float32Array(await (await fetch('/api/net/paths.bin')).arrayBuffer());
    // busritten naar halte-tijden
    const B = this.net_.buses; this.T = B.trips.map((t, i) => { const p = B.patterns[t[0]]; let a = t[3]; const s = [a]; for (let k = 4; k < t.length; k++) s.push(a += t[k]); return { i, p, day: t[1], dest: t[2].replace(/^(q[a-z]|ntv\d+) /, ''), t: s, a: s[0] - 60, b: a + 45 }; });
    for (const p of B.patterns) { p.n = p.stops.length; p.L = this.P[(p.path[0] + p.path[1] - 1) * 4 + 3]; }
    this.net = this.net_;
  }
  model(n) { let m = this.models.get(n); if (!m) this.models.set(n, m = new Model(n, this.s)); return m; }
  // plek op een pad (afstand -> punt), binair zoeken
  at(ref, d, out) {
    const P = this.P; let a = ref[0], b = a + ref[1] - 1; if (d <= P[a * 4 + 3]) b = a + 1; else if (d >= P[b * 4 + 3]) a = b - 1; else while (b - a > 1) { const m = a + b >> 1; if (P[m * 4 + 3] <= d) a = m; else b = m; }
    const o = a * 4, q = b * 4, t = (d - P[o + 3]) / Math.max(.001, P[q + 3] - P[o + 3]); return out.set(P[o] + (P[q] - P[o]) * t, P[o + 1] + (P[q + 1] - P[o + 1]) * Math.min(1, Math.max(0, t)), P[o + 2] + (P[q + 2] - P[o + 2]) * t);
  }
  static move(D, T, v0, v1, a, t) {                             // afgelegde weg na t seconden van een rit van D meter in T seconden
    if (t <= 0) return 0; if (t >= T) return D; const avg = D / T;
    if (v0 === 0 && v1 === 0) { const q = a * a * T * T - 4 * a * D; if (q <= 0) { const s = t / T; return D * s * s * (3 - 2 * s); } const v = (a * T - Math.sqrt(q)) / 2, ta = v / a; return t < ta ? a * t * t / 2 : t > T - ta ? D - a * (T - t) ** 2 / 2 : v * ta / 2 + v * (t - ta); }
    v0 = Math.min(v0, avg * 2.6); v1 = Math.min(v1, avg * 2.6); const s = t / T, h = s * s * (3 - 2 * s), m0 = v0 * T, m1 = v1 * T; return m0 * (s ** 3 - 2 * s * s + s) + D * h + m1 * (s ** 3 - s * s);
  }
  // stand van een trein: s = sec t.o.v. begin halfuur
  train(p, s) {
    const S = p.stops, n = S.length; if (s < S[0][3]) { const T = Math.max(20, S[0][3] - p.entry), D = S[0][2] - Math.min(p.half, S[0][2]); return s < p.entry ? null : { d: Math.min(p.half, S[0][2]) + Vehicles.move(D, T, D / T * 1.4, 0, .5, s - p.entry), k: 0, door: 0, v: 9 }; }
    let i = 0; while (i < n - 1 && s >= S[i + 1][3]) i++; const a = S[i];
    if (s <= a[4]) { const o = a[5] ? Math.max(0, Math.min(1, (s - a[3] - 3) / 3, (a[4] - s - 5) / 3)) : 0; return { d: a[2], k: i, door: o, v: 0, at: true }; }
    if (i === n - 1) return s < a[4] + 90 ? { d: a[2], k: i, door: s < a[4] + 60 ? 1 : 0, v: 0, at: true } : null;
    const b = S[i + 1], T = Math.max(1, b[3] - a[4]), D = b[2] - a[2], v = D / T, w = (x, y) => (x[2] > y[2] ? x[2] - y[2] : 0) / Math.max(1, x[3] - y[4]); const v0 = a[5] || !i ? 0 : (v + w(a, S[i - 1])) / 2, v1 = b[5] || i + 2 >= n ? 0 : (v + w(S[i + 2], b)) / 2, t = s - a[4]; const d = Vehicles.move(D, T, v0, v1, .55, t); return { d: a[2] + d, k: i + 1, door: 0, v: (Vehicles.move(D, T, v0, v1, .55, t + .5) - d) * 2 };
  }
  bus(tr, s) {
    const S = tr.p.stops, T = tr.t, n = T.length; if (s <= T[0]) return { d: S[0][1], k: 0, door: Math.max(0, Math.min(1, (T[0] - 4 - s) / 1.5)), v: 0, at: true };
    let i = 0; while (i < n - 1 && s >= T[i + 1]) i++; if (i === n - 1) return { d: S[n - 1][1], k: n - 1, door: Math.max(0, Math.min(1, s - T[i] + .5, (T[i] + 40 - s) / 1.5)), v: 0, at: true };
    const D = S[i + 1][1] - S[i][1], full = Math.max(4, T[i + 1] - T[i]), dw = Math.min(13, full * .28), R = full - dw, t = s - T[i];
    if (t >= R) return { d: S[i + 1][1], k: i + 1, door: Math.max(0, Math.min(1, (t - R - .8) / 1.4, (full - t - 1) / 1.4)), v: 0, at: true };
    const d = Vehicles.move(D, R, 0, 0, 1.0, t); return { d: S[i][1] + d, k: i + 1, door: 0, v: (Vehicles.move(D, R, 0, 0, 1, t + .5) - d) * 2 };
  }
  // welke ritten nu lopen (elke seconde opnieuw)
  refresh(sec, dow) {
    const L = [], day = d => d === 0 ? 2 : d === 6 ? 1 : 0;
    this.net.trains.forEach((p, pi) => { if (p.half === undefined) { const m = this.model(p.model); p.half = m.cars ? m.cars.reduce((a, c) => a + c.len, 0) / 2 : 60; }
      const last = p.stops.at(-1)[4] + 90; for (const o of [0, -day0]) for (let k = 11; k <= 49; k++) { if (p.hourly && (k % 2) !== (p.hourly === 1 ? 1 : 0)) continue; const s = sec - o - k * 1800; if (s >= p.entry && s <= last) L.push({ id: `t${pi}-${k}-${o}`, train: p, base: k * 1800 + o, model: p.model, num: p.num, dest: p.dest, kind: p.kind }); } });
    for (const t of this.T) for (const [o, d] of [[0, dow], [-day0, (dow + 6) % 7]]) if (t.day === day(d) && sec - o >= t.a && sec - o <= t.b) { const l = this.net.buses.lines[t.p.line], m = l.bus[t.i % l.bus.length]; L.push({ id: `b${t.i}-${o}`, bus: t, base: o, model: m, num: l.num, dest: t.dest, kind: m === 'tramgvb' ? 'Tram' : 'Bus' }); }
    const old = this.byId; this.byId = new Map(); this.act = L.map(v => { const q = old.get(v.id) || v; this.byId.set(v.id, q); return q; });
  }
  update(cam, sec, dow, ride, dt) {
    if (!this.net) return; const sg = Math.floor(sec); if (sg !== this.tick) { this.tick = sg; this.refresh(sec, dow); }
    for (const m of this.models.values()) m.begin();
    const p = new V3(), f = new V3(), b = new V3(), M = new THREE.Matrix4(), X = new V3(), Y = new V3(), Z = new V3(), col = new THREE.Color(); let far = 0, lamps = 0, near = 0, todo = [];
    for (const v of this.act) {
      const st = v.train ? this.train(v.train, sec - v.base) : this.bus(v.bus, sec - v.base); v.st = st; if (!st) { v.dist = 1e9; continue; }
      const ref = v.train ? v.train.path : v.bus.p.path; this.at(ref, st.d, p); v.x = p.x; v.y = p.y; v.z = p.z; const d = v.dist = Math.hypot(p.x - cam.position.x, p.z - cam.position.z);
      if (d > 5000 && v !== ride) continue; todo.push(v);
    }
    todo.sort((a, b) => a.dist - b.dist);
    for (const v of todo) {
      const st = v.st, ref = v.train ? v.train.path : v.bus.p.path, m = this.model(v.model), full = v.dist < this.DRAW || v === ride; if (full) m.load();
      const cars = m.cars, tr = !!v.train, art = !tr && cars && cars.length === 3 && v.model !== 'tramgvb', gap = art ? 1.6 : v.model === 'tramgvb' ? GAP.tramgvb : 0, k = cars ? (art ? [cars[0], cars[1]] : cars) : null;
      const tot = k ? k.reduce((a, c) => a + c.len, 0) + gap * (k.length - 1) : tr ? 110 : 12; if (tr && k) v.train.half = tot / 2; v.w = ((v.w || 0) + st.v * dt / .45) % 6.2832; v.len = tot;
      let pos = tot / 2, prev = null; const n = k ? k.length : 1; v.cars = [];
      for (let i = 0; i < n; i++) {
        const L = k ? k[i].len : tot, c = st.d + pos - L / 2, wb = tr ? L * .36 : L * .28; pos -= L + gap; this.at(ref, c + wb, f); this.at(ref, c - wb, b);
        if (!tr && v.dist < 900 && v.model !== 'tramgvb') { f.y = this.props.roadY(f.x, f.z, f.y); b.y = this.props.roadY(b.x, b.z, b.y); }
        Z.subVectors(f, b).normalize(); X.set(Z.z, 0, -Z.x).normalize(); Y.crossVectors(Z, X); p.addVectors(f, b).multiplyScalar(.5);
        const lastT = tr && i === n - 1 && n > 1; v.cars.push({ p: p.clone(), X: X.clone(), Y: Y.clone(), Z: Z.clone(), L, c: k?.[i] });
        if (full && cars) { M.makeBasis(lastT ? X.clone().negate() : X, Y, lastT ? Z.clone().negate() : Z).setPosition(p); const s = tr ? (v.train.stops[st.k]?.[6] ?? 0) : -1, oL = st.door * (s >= 0 ? 1 : 0), oR = st.door * (s <= 0 ? 1 : 0); m.put(i, M, [lastT ? -v.w : v.w, lastT ? oR : oL, lastT ? oL : oR, 0], v === ride ? 0 : Math.max(0, Math.hypot(p.x - cam.position.x, p.y - cam.position.y, p.z - cam.position.z) - L / 2)); near++; }
        else if (far < 600) { M.makeBasis(X, Y, Z.clone().multiplyScalar(L)).setPosition(p); this.far.setMatrixAt(far, M); this.far.setColorAt(far++, col.set(tr ? 0xe8b800 : v.kind === 'Tram' ? 0x3a6ab0 : 0xb9c4c8)); }
        if (art && full && cars && i === 0) prev = { p: p.clone(), Z: Z.clone() }; else if (art && full && cars && i === 1) { const j = prev.p.clone().addScaledVector(prev.Z, -(k[0].len / 2 + .8)), h = prev.Z.clone().add(Z).normalize(), x = new V3(h.z, 0, -h.x).normalize(); M.makeBasis(x, new V3().crossVectors(h, x), h).setPosition(j); m.put(2, M, [0, 0, 0, 0], v.dist); }
      }
      if (U.uNight.value > .15 && v.dist < 1500 && lamps < 396) for (const [i, s, c] of [[0, 1, 0xfff2d0], [n - 1, -1, 0xff1808]]) { const q = v.cars[i], z = (q.c ? Math.max(q.c.z1, q.L / 2) : q.L / 2) + .06; for (const x of [-.85, .85]) { M.makeBasis(q.X, q.Y, q.Z).setPosition(p.copy(q.p).addScaledVector(q.X, x).addScaledVector(q.Y, tr ? 1.35 : .75).addScaledVector(q.Z, z * s)); this.lamp.setMatrixAt(lamps, M); this.lamp.setColorAt(lamps++, col.set(c)); } }
    }
    this.far.count = far; this.lamp.count = lamps; for (const q of [this.far, this.lamp]) { q.instanceMatrix.needsUpdate = true; if (q.instanceColor) q.instanceColor.needsUpdate = true; }
    for (const m of this.models.values()) m.end(); this.nearN = near; this.list = todo;
  }
  next(v) { const st = v.st; if (!st) return null; if (v.train) { const S = v.train.stops, i = S.findIndex((s, j) => j >= st.k && s[5]); return i < 0 ? null : { n: S[i][0], t: v.base + (st.at && i === st.k ? S[i][4] : S[i][3]), dep: st.at && i === st.k, spoor: S[i][1] }; } const S = v.bus.p.stops; return { n: S[st.k][0], t: v.base + v.bus.t[st.k], dep: st.at && st.k < S.length - 1 }; }
}
