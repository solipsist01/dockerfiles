import { THREE, U, patch } from './common.js';
import * as G from './grid.js';
// Geparkeerde auto's: plek, richting en kleur uit de luchtfoto, eigen eenvoudige modellen. Voorkant op +z.
const PAINT = 0, GLASS = 1, BLACK = 2, HEAD = 3, REAR = 4, METAL = 5;
class Mesh3 {
  constructor() { this.P = []; this.N = []; this.K = []; }
  tri(a, b, c, k, out) {                          // out: punt binnenin, de voorkant wijst ervandaan
    const u = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], v = [c[0] - a[0], c[1] - a[1], c[2] - a[2]]; let n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]; const l = Math.hypot(...n); if (l < 1e-9) return; n = n.map(q => q / l);
    if (n[0] * (a[0] - out[0]) + n[1] * (a[1] - out[1]) + n[2] * (a[2] - out[2]) < 0) { [b, c] = [c, b]; n = n.map(q => -q); }
    this.P.push(...a, ...b, ...c); this.N.push(...n, ...n, ...n); this.K.push(k, k, k);
  }
  quad(a, b, c, d, k, out) { this.tri(a, b, c, k, out); this.tri(a, c, d, k, out); }
  // doorsneden aan elkaar; elke doorsnede is een halve omtrek van onder naar boven, gespiegeld
  loft(S, k, out) { for (let i = 0; i + 1 < S.length; i++) for (let j = 0; j + 1 < S[i].length; j++) for (const s of [1, -1]) { const f = p => [p[0] * s, p[1], p[2]]; this.quad(f(S[i][j]), f(S[i][j + 1]), f(S[i + 1][j + 1]), f(S[i + 1][j]), k, out); } }
  geo(smooth) {
    if (smooth) { const m = new Map(), key = i => `${this.P[i * 3].toFixed(3)},${this.P[i * 3 + 1].toFixed(3)},${this.P[i * 3 + 2].toFixed(3)},${this.K[i]}`; const N = this.N.slice(), n = this.K.length; for (let i = 0; i < n; i++) (m.get(key(i)) || m.set(key(i), []).get(key(i))).push(i);
      for (const l of m.values()) for (const i of l) { const s = [0, 0, 0]; for (const j of l) if (N[i * 3] * N[j * 3] + N[i * 3 + 1] * N[j * 3 + 1] + N[i * 3 + 2] * N[j * 3 + 2] > .6) for (let c = 0; c < 3; c++) s[c] += N[j * 3 + c]; const q = Math.hypot(...s) || 1; for (let c = 0; c < 3; c++) this.N[i * 3 + c] = s[c] / q; } }
    const g = new THREE.BufferGeometry(); g.setAttribute('position', new THREE.Float32BufferAttribute(this.P, 3)); g.setAttribute('normal', new THREE.Float32BufferAttribute(this.N, 3)); g.setAttribute('aK', new THREE.Float32BufferAttribute(this.K, 1)); return g;
  }
}
// maten in m; z van voor (+) naar achter (-): bumper, motorkap, voorruit, dak, achterruit, achterkant
const TYPES = {
  hatch: { L: 4.05, W: .88, H: 1.47, belt: .93, hood: .84, tail: .95, A: [.95, .12, -1.5, -1.9], ax: [1.27, -1.27], r: .315 },
  wagon: { L: 4.6, W: .91, H: 1.47, belt: .93, hood: .83, tail: .96, A: [.98, .1, -1.9, -2.2], ax: [1.4, -1.38], r: .325 },
  sedan: { L: 4.6, W: .91, H: 1.44, belt: .92, hood: .82, tail: 1.0, A: [.92, .02, -1.0, -1.72], ax: [1.4, -1.38], r: .325 },
  suv: { L: 4.4, W: .92, H: 1.63, belt: 1.03, hood: .98, tail: 1.04, A: [.98, .2, -1.72, -2.07], ax: [1.33, -1.32], r: .355 },
  van: { L: 5.15, W: .97, H: 1.95, belt: 1.12, hood: 1.08, tail: 1.12, A: [1.72, .85, -2.42, -2.54], ax: [1.62, -1.6], r: .34, van: true },
};
function build(T, lod) {
  const m = new Mesh3(), h = T.L / 2, W = T.W, y0 = .24, mid = [0, .6, 0];
  // onderbak: doorsnede op zes plaatsen, neus en achterkant iets ingetrokken en afgerond
  const sec = (z, w, top, lo) => [[w * .9, lo, z], [w, lo + .16, z], [w, top - .2, z], [w * .955, top - .05, z], [w * .8, top, z], [0, top + .02, z]];
  const S = [sec(h - .02, W * .8, T.hood - .2, y0 + .06), sec(h - .16, W * .94, T.hood - .1, y0), sec(h - .55, W, T.hood - .03, y0), sec(T.A[0] + .05, W, T.belt, y0), sec(T.A[3] + .02, W, T.tail - .02, y0), sec(-h + .1, W * .95, T.tail - .06, y0 + .02), sec(-h, W * .86, T.tail - .16, y0 + .1)];
  m.loft(S, PAINT, mid);
  for (const [q, s] of [[S[0], 1], [S[S.length - 1], -1]]) for (let j = 0; j + 1 < q.length; j++) for (const x of [1, -1]) m.tri([0, .55, q[0][2]], [q[j][0] * x, q[j][1], q[j][2]], [q[j + 1][0] * x, q[j + 1][1], q[j + 1][2]], PAINT, [0, .55, 0]);
  m.quad([W * .9, y0, h - .3], [-W * .9, y0, h - .3], [-W * .9, y0, -h + .3], [W * .9, y0, -h + .3], BLACK, [0, 1, 0]);
  // kap: van gordellijn naar dak
  const [a0, a1, a2, a3] = T.A, wb = W * .9, wr = W * (T.van ? .82 : .7), yb = T.belt - .03, yt = T.H, e = .012;
  const B = (z, w, y) => [w, y, z];
  const fb = B(a0, wb, yb), ft = B(a1, wr, yt - .03), rt = B(a2, wr, yt - .04), rb = B(a3, wb, T.tail - .04), X = p => [-p[0], p[1], p[2]], c = [0, 1.1, (a1 + a2) / 2];
  const top = [B(a1, wr * .8, yt), B((a1 + a2) / 2, wr * .82, yt + .025), B(a2, wr * .8, yt - .015)], rm = B((a1 + a2) / 2, wr, yt - .005);
  for (const f of [p => p, X]) { m.quad(f(fb), f(ft), f(rt), f(rb), PAINT, c); m.quad(f(ft), f(top[0]), f(top[1]), f(rm), PAINT, c); m.quad(f(rm), f(top[1]), f(top[2]), f(rt), PAINT, c); m.tri(f(ft), f(rm), f(rt), PAINT, c); }
  m.quad(top[0], X(top[0]), X(top[1]), top[1], PAINT, c); m.quad(top[1], X(top[1]), X(top[2]), top[2], PAINT, c);
  m.quad(fb, X(fb), X(ft), ft, PAINT, c); m.quad(ft, X(ft), X(top[0]), top[0], PAINT, c); m.quad(rb, X(rb), X(rt), rt, PAINT, c); m.quad(rt, X(rt), X(top[2]), top[2], PAINT, c);
  // ruiten: iets kleiner en net buiten het plaatwerk
  const on = (p, q, r, s, u, v) => [0, 1, 2].map(i => (p[i] * (1 - u) + q[i] * u) * (1 - v) + (s[i] * (1 - u) + r[i] * u) * v);
  const pane = (p, q, r, s, u0, u1, v0, v1, n, k = GLASS) => { const o = [[u0, v0], [u1, v0], [u1, v1], [u0, v1]].map(([u, v]) => on(p, q, r, s, u, v).map((x, i) => x + n[i] * e)); m.quad(...o, k, c); };
  const nx = Math.hypot(yt - yb, wb - wr), sn = [(yt - yb) / nx, (wb - wr) / nx, 0];
  for (const s of [1, -1]) { const f = p => [p[0] * s, p[1], p[2]], n = [sn[0] * s, sn[1], 0]; if (T.van) pane(f(fb), f(rb), f(rt), f(ft), .06, .3, .1, .84, n); else { pane(f(fb), f(rb), f(rt), f(ft), .07, .47, .08, .86, n); pane(f(fb), f(rb), f(rt), f(ft), .5, .93, .08, .86, n); } }
  pane(X(fb), fb, ft, X(ft), .06, .94, .06, .92, [0, .6, .8]); if (!T.van) pane(X(rb), rb, rt, X(rt), .08, .92, .2, .9, [0, .4, -.9]); else for (const u of [.08, .53]) pane(X(rb), rb, rt, X(rt), u, u + .39, .3, .85, [0, 0, -1]);
  if (lod) return m.geo(false);
  // lichten, grille, kentekens
  const zf = z => z + .012;
  for (const s of [1, -1]) {
    m.quad([s * W * .5, T.hood - .27, zf(h)], [s * W * .8, T.hood - .25, zf(h - .06)], [s * W * .84, T.hood - .15, zf(h - .12)], [s * W * .5, T.hood - .17, zf(h - .03)], HEAD, mid);
    const t0 = T.van ? .62 : T.tail - .36, t1 = T.van ? 1.2 : T.tail - .15; m.quad([s * W * .6, t0 + .08, -h - .012], [s * W * .87, t0 + .06, -h - .006], [s * W * .9, t1, -h + .05], [s * W * .62, t1, -h + .012], REAR, mid);
    m.quad([s * (W + .015), T.belt - .1, a0 - .25], [s * (W + .17), T.belt - .06, a0 - .28], [s * (W + .17), T.belt + .1, a0 - .28], [s * (W + .015), T.belt + .08, a0 - .25], BLACK, [s * W, T.belt, a0]); m.quad([s * (W + .015), T.belt - .1, a0 - .2], [s * (W + .17), T.belt - .06, a0 - .22], [s * (W + .17), T.belt + .1, a0 - .22], [s * (W + .015), T.belt + .08, a0 - .2], PAINT, [s * W, T.belt, a0 - 1]);
  }
  m.quad([-W * .45, .36, zf(h)], [W * .45, .36, zf(h)], [W * .45, .52, zf(h)], [-W * .45, .52, zf(h)], BLACK, mid);
  m.quad([-.26, .42, zf(h) + .01], [.26, .42, zf(h) + .01], [.26, .53, zf(h) + .01], [-.26, .53, zf(h) + .01], METAL, mid); m.quad([-.26, .5, -h - .02], [.26, .5, -h - .02], [.26, .61, -h - .02], [-.26, .61, -h - .02], METAL, mid);
  // wielkasten en wielen
  for (const z of T.ax) for (const s of [1, -1]) {
    const n = 14, disc = (r, x, k, y = T.r) => { for (let i = 0; i < n; i++) { const a = i / n * 6.2832, b = (i + 1) / n * 6.2832; m.tri([s * x, y, z], [s * x, Math.max(y0 * (k === BLACK && r > T.r ? 1 : 0), y + Math.sin(a) * r), z + Math.cos(a) * r], [s * x, Math.max(y0 * (k === BLACK && r > T.r ? 1 : 0), y + Math.sin(b) * r), z + Math.cos(b) * r], k, [0, y, z]); } };
    disc(T.r + .06, W + .004, BLACK); disc(T.r, W + .014, BLACK); disc(T.r * .66, W + .022, METAL); disc(T.r * .2, W + .028, BLACK);
    for (let i = 0; i < n; i++) { const a = i / n * 6.2832, b = (i + 1) / n * 6.2832, q = (t, x) => [s * x, T.r + Math.sin(t) * T.r, z + Math.cos(t) * T.r]; m.quad(q(a, W + .014), q(b, W + .014), q(b, W - .2), q(a, W - .2), BLACK, [s * (W - .1), T.r, z]); }
  }
  return m.geo(true);
}
const mat = patch(new THREE.MeshLambertMaterial(), 'auto', {
  vHead: 'attribute float aK;flat varying float vK;varying vec3 vWn,vWq,vLq;', vBody: '#ifdef USE_INSTANCING\nvK=aK;vLq=position;mat4 carM=modelMatrix*instanceMatrix;vWn=mat3(carM)*normal;vWq=(carM*vec4(position,1.)).xyz;\n#endif',
  fHead: 'flat varying float vK;varying vec3 vWn,vWq,vLq;float seam(float d){float f=fwidth(d);return (1.-smoothstep(.006,.006+f,abs(d)))*(1.-smoothstep(.006,.03,f));}',
  fColor: 'int k=int(vK+.5);if(k==0){float y=vLq.y,z=vLq.z;diffuseColor.rgb*=mix(1.,.12,1.-smoothstep(.33,.345,y));if(y>.36&&abs(vLq.x)>.6){float s=max(seam(z-.86+max(0.,y-.9)*1.3),max(seam(z+.08),seam(z+.98)));s=max(s,seam(y-.5)*.6);diffuseColor.rgb*=1.-.75*s;}}if(k==1)diffuseColor.rgb=vec3(.012,.014,.016);else if(k==2)diffuseColor.rgb=vec3(.014);else if(k==3)diffuseColor.rgb=vec3(.34,.36,.39);else if(k==4)diffuseColor.rgb=vec3(.32,.012,.012);else if(k==5)diffuseColor.rgb=vec3(.34,.34,.33);',
  fEmis: 'if(k!=2){vec3 V=normalize(uCam-vWq),n=normalize(vWn),R=reflect(-V,n);float F=(k==1?.06:.035)+(k==1?.6:.38)*pow(1.-max(dot(n,V),0.),4.);vec3 s=mix(vec3(.09,.09,.08)*(1.-uNight*.95),skyAt(R),smoothstep(-.05,.18,R.y));totalEmissiveRadiance+=s*F+uSunCol*pow(max(dot(R,uSunDir),0.),220.)*2.2*(1.-uNight);}',
});
const KIND = Object.keys(TYPES), GEO = {}; const geo = (k, l) => GEO[k + l] ??= build(TYPES[k], l);

export class Parked {
  constructor(scene, heights) { this.s = scene; this.h = heights; this.m = new Set(); this.count = 0; }
  add(b) {
    if (!b.cars?.length) return; const X = G.x0(12, b.c), Z = G.z0(12, b.r), g = new THREE.Group(), by = {}; g.position.set(X, 0, Z);
    for (const c of b.cars) {
      const h = G.hash((c.x * 100 | 0) * 7919 + (c.z * 100 | 0)), hi = Math.max(...c.c), lo = Math.min(...c.c), grey = hi - lo < .06;
      const k = c.l > 5 ? (h < .6 && (hi > .32 || grey) ? 'van' : 'wagon') : h < .44 ? 'hatch' : h < .62 ? 'wagon' : h < .7 ? 'sedan' : 'suv'; (by[k] ||= []).push([c, h]);
    }
    const M = new THREE.Matrix4(), x = new THREE.Vector3(), y = new THREE.Vector3(), z = new THREE.Vector3(), co = new THREE.Color(); b.pk = { g, X, Z, near: [], far: [], n: b.cars.length };
    for (const k in by) {
      const A = by[k], T = TYPES[k], a = new THREE.InstancedMesh(geo(k, 0), mat, A.length), f = new THREE.InstancedMesh(geo(k, 1), mat, A.length);
      A.forEach(([c, h], i) => {
        const s = h * 97 % 1 < .5 ? 1 : -1, dx = Math.cos(c.t) * s, dz = Math.sin(c.t) * s, H = (u, v) => this.h.at(X + c.x + dx * u - dz * v, Z + c.z + dz * u + dx * v), F = H(1.3, 0), B = H(-1.3, 0), L = H(0, .8), R = H(0, -.8), lim = v => Math.max(-.16, Math.min(.16, v));
        z.set(dx, lim((F - B) / 2.6), dz).normalize(); x.set(-dz, lim((L - R) / 1.6), dx); y.crossVectors(z, x).normalize(); if (y.y < 0) y.negate(); x.crossVectors(y, z).normalize();
        M.makeBasis(x, y, z).setPosition(c.x, (F + B) / 2, c.z);
        // de foto is wat fletser dan lak: verzadiging iets op, grijzen echt grijs
        const m = (c.c[0] + c.c[1] + c.c[2]) / 3, q = Math.max(...c.c) - Math.min(...c.c), sat = q / (m + .02) < .35 ? .35 : 1.35, br = m > .4 ? 1.15 : m < .05 ? .6 : .9; co.setRGB(...c.c.map(v => Math.min(.6, Math.max(.006, (m + (v - m) * sat) * br))));
        a.setMatrixAt(i, M); f.setMatrixAt(i, M); a.setColorAt(i, co); f.setColorAt(i, co);
      });
      for (const q of [a, f]) { q.castShadow = q.receiveShadow = true; q.computeBoundingSphere(); g.add(q); } b.pk.near.push(a); b.pk.far.push(f);
    }
    g.updateMatrixWorld(true); g.traverse(q => q.matrixAutoUpdate = false); this.s.add(g); this.m.add(b.pk); this.count += b.pk.n;
  }
  update(cam) { for (const p of this.m) { const dx = Math.max(0, Math.abs(p.X + 107.5 - cam.position.x) - 107.5), dz = Math.max(0, Math.abs(p.Z + 107.5 - cam.position.z) - 107.5), d = Math.hypot(dx, dz, Math.max(0, cam.position.y - this.h.at(cam.position.x, cam.position.z))); const n = d < 75; for (const q of p.near) q.visible = n; for (const q of p.far) { q.visible = !n; q.castShadow = d < 260; } } }
  drop(b) { const p = b.pk; if (!p) return; this.s.remove(p.g); for (const q of [...p.near, ...p.far]) q.dispose(); this.m.delete(p); this.count -= p.n; b.pk = null; }
}
