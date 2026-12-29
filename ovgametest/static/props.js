import { THREE, U, patch } from './common.js';
import { MATFN } from './ground.js';
import * as G from './grid.js';
// Bruggen, lantaarns, hekken, heggen en straatmeubilair (BGT); spoor en bovenleiding
const lam = (c, o = {}) => new THREE.MeshLambertMaterial({ color: c, ...o });
const merge = L => { const P = [], N = [], C = []; for (const [g, c, m] of L) { let q = g.index ? g.toNonIndexed() : g; if (m) q = q.clone().applyMatrix4(m); P.push(...q.attributes.position.array); N.push(...q.attributes.normal.array); const k = new THREE.Color(c); for (let i = 0; i < q.attributes.position.count; i++) C.push(k.r, k.g, k.b); } const o = new THREE.BufferGeometry(); o.setAttribute('position', new THREE.Float32BufferAttribute(P, 3)); o.setAttribute('normal', new THREE.Float32BufferAttribute(N, 3)); o.setAttribute('color', new THREE.Float32BufferAttribute(C, 3)); return o; };
const box = (w, h, d, x = 0, y = 0, z = 0) => new THREE.BoxGeometry(w, h, d).translate(x, y, z), cyl = (r0, r1, h, x = 0, y = 0, z = 0, n = 8) => new THREE.CylinderGeometry(r1, r0, h, n).translate(x, y + h / 2, z);
const SHAPE = {
  lamp: merge([[cyl(.075, .05, 6.2), 0x6b7072], [box(.9, .05, .06, .42, 6.2, 0), 0x6b7072], [box(.62, .09, .22, .8, 6.2, 0), 0x4a4e50]]),
  licht: merge([[cyl(.07, .06, 3.3), 0x3a3d3f], [box(.3, .95, .26, .12, 2.9, 0), 0x111213], [box(.03, .2, .2, .285, 3.22, 0), 0x5a0b08], [box(.03, .2, .2, .285, 2.9, 0), 0x5a4008], [box(.03, .2, .2, .285, 2.58, 0), 0x0ad068]]),
  paal: merge([[cyl(.055, .055, 1.0), 0x5a5550]]), bak: merge([[cyl(.24, .26, .95, 0, 0, 0, 10), 0x2c4034], [cyl(.27, .2, .12, 0, .95, 0, 10), 0x1a2620]]),
  bank: merge([[box(1.8, .06, .45, 0, .45, 0), 0x6d4d2d], [box(1.8, .4, .05, 0, .72, -.22), 0x6d4d2d], [box(.06, .45, .4, -.75, .22, 0), 0x333333], [box(.06, .45, .4, .75, .22, 0), 0x333333]]),
  kast: merge([[box(1.1, 1.25, .45, 0, .62, 0), 0x7f8780]]), mast: merge([[cyl(.16, .1, 8), 0x7b8083]]),
  abri: merge([[box(3.6, .1, 1.5, 0, 2.45, 0), 0x2b2e30], [box(3.5, 2.1, .04, 0, 1.3, -.68), 0x7f9aa3], [box(.07, 2.4, .07, -1.7, 1.2, .6), 0x2b2e30], [box(.07, 2.4, .07, 1.7, 1.2, .6), 0x2b2e30], [box(1.6, .06, .35, 0, .5, -.45), 0x6d4d2d]]),
};
const vc = new THREE.MeshLambertMaterial({ vertexColors: true });
const glow = new THREE.MeshBasicMaterial({ color: 0xffd9a0 }); const HEAD = box(.5, .03, .18, .82, 6.14, 0);
const deckMat = patch(new THREE.MeshLambertMaterial({ side: THREE.DoubleSide }), 'dek', { vHead: 'attribute float aM;flat varying float vM;varying vec3 vL;', vBody: 'vM=aM;vL=position;', fHead: 'flat varying float vM;varying vec3 vL;' + MATFN,
  fColor: 'float gl;int id=int(vM+.5);diffuseColor.rgb=id>=254?vec3(.34,.335,.32)*(.8+.3*vn(vL.xz*.8+vL.y)):surf(id,vL.xz,vec3(.17,.165,.16),gl);' });
const fenceMat = patch(new THREE.MeshLambertMaterial({ side: THREE.DoubleSide, transparent: true, depthWrite: false }), 'hek', { vHead: 'attribute vec2 aU;varying vec2 vU;varying vec3 vW2;', vBody: 'vU=aU;vW2=(modelMatrix*vec4(position,1.)).xyz;', fHead: 'varying vec2 vU;varying vec3 vW2;',
  fColor: 'float dd=distance(vW2,uCam);float f=fwidth(vU.x);float a=mix(step(fract(vU.x/.12),.16),.18,smoothstep(.03,.09,f));a=max(a,step(.94,vU.y)*.9);a=max(a,step(fract(vU.x/2.4),.02));diffuseColor=vec4(vec3(.10,.115,.11),a*(1.-smoothstep(90.,220.,dd)));' });
const wallMat = patch(new THREE.MeshLambertMaterial(), 'muur', { vHead: 'attribute vec2 aU;varying vec2 vU;', vBody: 'vU=aU;', fHead: 'varying vec2 vU;', fColor: 'vec2 q=vU/vec2(.22,.065);q.x+=.5*mod(floor(q.y),2.);float f=max(fwidth(q.x),fwidth(q.y));float j=max(step(.94,fract(q.x)),step(.86,fract(q.y)))*(1.-smoothstep(.3,.8,f));diffuseColor.rgb=mix(vec3(.24,.12,.085)*(.8+.4*h21(floor(q))),vec3(.35,.33,.3),j);' });
const hedgeMat = patch(new THREE.MeshLambertMaterial(), 'heg', { vHead: 'varying vec3 vL;', vBody: 'vL=position;', fHead: 'varying vec3 vL;', fColor: 'float a=vn(vL.xz*9.+vL.y*7.),b=vn(vL.xy*13.+vL.z*11.);diffuseColor.rgb=vec3(.055,.105,.03)*(.45+1.1*a*b+.4*a);' });

function strip(q, h, y0, half, lift = 0) {       // doos langs een lijn: twee zijden en de bovenkant
  const P = [], N = [], T = [], I = []; let run = 0;
  for (let i = 0; i + 3 < q.length; i += 2) {
    const ax = q[i], az = q[i + 1], bx = q[i + 2], bz = q[i + 3], L = Math.hypot(bx - ax, bz - az); if (L < .05) continue; const nx = -(bz - az) / L, nz = (bx - ax) / L, ya = y0(ax, az) + lift, yb = y0(bx, bz) + lift;
    const quad = (p, n, u) => { const o = P.length / 3; p.forEach((v, k) => { P.push(...v); N.push(...n); T.push(...u[k]); }); I.push(o, o + 1, o + 2, o, o + 2, o + 3); };
    if (!half) quad([[ax, ya, az], [bx, yb, bz], [bx, yb + h, bz], [ax, ya + h, az]], [nx, 0, nz], [[run, 0], [run + L, 0], [run + L, 1], [run, 1]]);
    else { for (const s of [1, -1]) { const p = [[ax + nx * half * s, ya - .3, az + nz * half * s], [bx + nx * half * s, yb - .3, bz + nz * half * s], [bx + nx * half * s, yb + h, bz + nz * half * s], [ax + nx * half * s, ya + h, az + nz * half * s]], u = [[run, 0], [run + L, 0], [run + L, h], [run, h]]; if (s > 0) { p.reverse(); u.reverse(); p.push(p.shift()); u.push(u.shift()); p.reverse(); u.reverse(); } if (s < 0) { p.reverse(); u.reverse(); } quad(p, [nx * s, 0, nz * s], u); }
      quad([[ax + nx * half, ya + h, az + nz * half], [bx + nx * half, yb + h, bz + nz * half], [bx - nx * half, yb + h, bz - nz * half], [ax - nx * half, ya + h, az - nz * half]], [0, 1, 0], [[run, 0], [run + L, 0], [run + L, .2], [run, .2]]); }
    run += L;
  }
  return [P, N, T, I];
}
const geoOf = L => { let n = 0, m = 0; for (const [p, , , i] of L) { n += p.length; m += i.length; } if (!n) return null; const P = new Float32Array(n), N = new Float32Array(n), T = new Float32Array(n / 3 * 2), I = new Uint32Array(m); let a = 0, b = 0; for (const [p, q, t, i] of L) { P.set(p, a); N.set(q, a); T.set(t, a / 3 * 2); for (let k = 0; k < i.length; k++) I[b + k] = i[k] + a / 3; a += p.length; b += i.length; } const g = new THREE.BufferGeometry(); g.setAttribute('position', new THREE.BufferAttribute(P, 3)); g.setAttribute('normal', new THREE.BufferAttribute(N, 3)); g.setAttribute('aU', new THREE.BufferAttribute(T, 2)); g.setIndex(new THREE.BufferAttribute(I, 1)); return g; };

export class Props {
  constructor(scene, heights) { this.s = scene; this.h = heights; this.m = new Map(); this.shrub = this.shrubGeo(); }
  shrubGeo() { const P = [], N = [], C = [], I = []; for (let i = 0; i < 26; i++) { const a = i * 2.4, t = (i + .5) / 26, r = .55 * Math.sqrt(1 - t * t * .8), c = [Math.cos(a) * r, .12 + t * .75, Math.sin(a) * r], s = .2, n = new THREE.Vector3(c[0], c[1] - .1, c[2]).normalize(), u = new THREE.Vector3(-Math.sin(a), .4, Math.cos(a)).normalize(), v = new THREE.Vector3().crossVectors(n, u).normalize(), o = P.length / 3; for (const [x, y] of [[-1, -.8], [.9, -1], [1, .7], [-.6, 1]]) { P.push(c[0] + (u.x * x + v.x * y) * s, c[1] + (u.y * x + v.y * y) * s, c[2] + (u.z * x + v.z * y) * s); N.push(n.x, n.y, n.z); const k = .5 + .6 * t; C.push(k, k, k); } I.push(o, o + 1, o + 2, o, o + 2, o + 3); } const g = new THREE.BufferGeometry(); g.setAttribute('position', new THREE.Float32BufferAttribute(P, 3)); g.setAttribute('normal', new THREE.Float32BufferAttribute(N, 3)); g.setAttribute('color', new THREE.Float32BufferAttribute(C, 3)); g.setIndex(I); return g; }
  deckAt(x, z) { return this.deck?.(x, z); }
  add(b) {
    const o = b.o, X = G.x0(12, b.c), Z = G.z0(12, b.r), g = new THREE.Group(); g.position.set(X, 0, Z); const gy = (x, z) => this.h.at(X + x, Z + z), M = new THREE.Matrix4(), q = new THREE.Quaternion(), up = new THREE.Vector3(0, 1, 0), p = new THREE.Vector3(), one = new THREE.Vector3(1, 1, 1);
    const dk = o.deck; if (dk.idx.length) { const d = new THREE.BufferGeometry(); d.setAttribute('position', new THREE.BufferAttribute(dk.pos, 3)); d.setAttribute('aM', new THREE.BufferAttribute(dk.mat, 1)); d.setIndex(new THREE.BufferAttribute(dk.idx, 1)); d.computeVertexNormals(); const N = d.attributes.normal; for (let i = 0; i < N.count; i++) if (N.getY(i) < -.3) N.setXYZ(i, -N.getX(i), -N.getY(i), -N.getZ(i)); const m = new THREE.Mesh(d, deckMat); m.castShadow = m.receiveShadow = true; g.add(m); b.deckGeo = d; }
    // dekhoogte op te vragen voor lantaarns en voertuigen: grof raster uit de driehoeken
    const DS = 2.5, DW = Math.ceil(G.size(12) / DS), dg = new Float32Array(DW * DW).fill(NaN); for (let i = 0; i < dk.pos.length; i += 3) if (dk.mat[i / 3] !== 254) { const c = Math.min(DW - 1, Math.max(0, dk.pos[i] / DS | 0)), r = Math.min(DW - 1, Math.max(0, dk.pos[i + 2] / DS | 0)); dg[r * DW + c] = dk.pos[i + 1]; } b.dg = dg;
    const lev = (x, z, l) => { if (l < 1) return gy(x, z); for (let R = 0; R < 4; R++) for (let i = -R; i <= R; i++) for (let j = -R; j <= R; j++) { const c = (x / DS | 0) + i, r = (z / DS | 0) + j; if (c >= 0 && r >= 0 && c < DW && r < DW) { const v = dg[r * DW + c]; if (v === v) return v; } } return gy(x, z); };
    const inst = (geo, mat, A, rot, sh = true) => { const n = A.length / 3; if (!n) return; const m = new THREE.InstancedMesh(geo, mat, n); for (let i = 0; i < n; i++) { M.compose(p.set(A[i * 3], lev(A[i * 3], A[i * 3 + 1], A[i * 3 + 2]), A[i * 3 + 1]), q.setFromAxisAngle(up, rot(i)), one); m.setMatrixAt(i, M); } m.castShadow = sh; m.receiveShadow = sh; g.add(m); m.computeBoundingSphere(); return m; };
    // lantaarn wijst naar de dichtstbijzijnde weg: zoek asfalt of klinkers in de materiaalkaart
    const at = (x, z) => { const c = x / G.size(12) * 1024 | 0, r = z / G.size(12) * 1024 | 0; return c < 0 || r < 0 || c > 1023 || r > 1023 ? 0 : o.mat[(r * 1024 + c) * 2]; };
    const face = (x, z) => { for (let R = .6; R < 7; R += .6) for (let a = 0; a < 16; a++) { const t = a / 16 * 6.283, m = at(x + Math.cos(t) * R, z - Math.sin(t) * R); if (m === 1 || m === 4) return t; } return G.hash(x * 10 | 0) * 6.28; };
    const L = o.pts.lamp, lr = []; for (let i = 0; i < L.length; i += 3) lr.push(face(L[i], L[i + 1])); inst(SHAPE.lamp, vc, L, i => lr[i]); const hd = inst(HEAD, glow, L, i => lr[i], false); if (hd) { hd.visible = false; b.head = hd; }
    for (const k of ['licht', 'paal', 'bak', 'bank', 'kast', 'mast', 'abri']) { const A = o.pts[k]; inst(SHAPE[k], vc, A, i => k === 'bank' || k === 'abri' ? face(A[i * 3], A[i * 3 + 1]) + Math.PI / 2 : face(A[i * 3], A[i * 3 + 1])); }
    const F = [], W = [], H = []; for (const [t, l, parts] of o.lines) for (const Q of parts) { if (t === 2) continue; const y = (x, z) => lev(x, z, l); (t === 1 ? F : W).push(t === 1 ? strip(Q, 1.15, y, 0) : strip(Q, .9, y, .1)); } for (const Q of o.hedge) H.push(strip(Q, 1.35, gy, .35));
    for (const [l, m] of [[F, fenceMat], [W, wallMat], [H, hedgeMat]]) { const ge = geoOf(l); if (ge) { const me = new THREE.Mesh(ge, m); me.castShadow = m !== fenceMat; me.receiveShadow = true; g.add(me); b.own = [...(b.own || []), ge]; } }
    // struiken in de plantvakken
    const S = [], st = 11; for (let r = 3; r < 1024; r += st) for (let c = 3; c < 1024; c += st) { const h = G.hash(r * 1024 + c + b.c * 7), cc = Math.min(1023, c + (h * 9 | 0)), rr = Math.min(1023, r + (h * 97 % 9 | 0)); if (o.mat[(rr * 1024 + cc) * 2] === 6) S.push(cc, rr, h); }
    const n = Math.min(S.length / 3, 2600); if (n) { const m = new THREE.InstancedMesh(this.shrub, shrubMat, n), k = G.size(12) / 1024, sc = new THREE.Vector3(), co = new THREE.Color(); const step = S.length / 3 / n; for (let i = 0; i < n; i++) { const a = Math.floor(i * step) * 3, x = S[a] * k, z = S[a + 1] * k, h = S[a + 2], s = .75 + h * .9; M.compose(p.set(x, gy(x, z) - .05, z), q.setFromAxisAngle(up, h * 40), sc.set(s, s * (.7 + h * .5), s)); m.setMatrixAt(i, M); m.setColorAt(i, co.setRGB(.06 + .05 * (h * 7 % 1), .115 + .05 * h, .03 + .02 * (h * 3 % 1))); } m.receiveShadow = true; m.castShadow = true; m.computeBoundingSphere(); g.add(m); }
    // tramspoor (en trein buiten het gebied van OV Game) uit de BGT
    if (o.tram.length) b.tram = o.tram.map(([t, l, Q]) => { const P = []; for (let i = 0; i < Q.length; i += 2) P.push([X + Q[i], lev(Q[i], Q[i + 1], l), Z + Q[i + 1]]); return [t, P]; });
    b.g = g; b.lev = lev; b.X = X; b.Z = Z; g.updateMatrixWorld(true); g.traverse(k => k.matrixAutoUpdate = false); this.s.add(g); this.m.set(`${b.c}/${b.r}`, b);
  }
  drop(b) { if (!b.g) return; this.s.remove(b.g); b.deckGeo?.dispose(); (b.own || []).forEach(g => g.dispose()); b.g.traverse(k => k.isInstancedMesh && k.dispose()); this.m.delete(`${b.c}/${b.r}`); }
  // rijhoogte: dek of grond, wat het dichtst bij de hoogte van de route ligt
  roadY(x, z, y) { const g = this.h.at(x, z), b = this.m.get(`${G.col(12, x)}/${G.row(12, z)}`); if (b) { const d = b.lev(x - b.X, z - b.Z, 1); if (Math.abs(d - y) < Math.abs(g - y) && Math.abs(d - y) < 4) return d + .04; } return Math.abs(g - y) < 3 ? g : y; }
  update(cam) { const n = U.uNight.value > .25; for (const b of this.m.values()) { if (b.head) b.head.visible = n; b.g.visible = Math.hypot(b.X + 107 - cam.position.x, b.Z + 107 - cam.position.z) < 900; } }
}
const shrubMat = new THREE.MeshLambertMaterial({ vertexColors: true, side: THREE.DoubleSide });

// ---- spoor ----
const bed = patch(new THREE.MeshLambertMaterial(), 'spoorbed', { vHead: 'attribute vec2 aU;varying vec2 vU;varying vec3 vL;', vBody: 'vU=aU;vL=position;', fHead: 'varying vec2 vU;varying vec3 vL;',
  fColor: 'float f=fwidth(vU.y);float s=abs(fract(vU.y/.6)-.5)*.6;float k=1.-smoothstep(.12-f,.12+f,s);k=mix(k,.4,smoothstep(.2,.7,f));k*=1.-smoothstep(1.27,1.31,abs(vU.x));float g=h21(floor(vL.xz*38.)),g2=vn(vL.xz*9.);vec3 b=vec3(.19,.165,.145)*(.4+.75*mix(.5,g,1.-smoothstep(.3,1.,f*38.))+.35*g2);float rust=1.-smoothstep(.1,.45,abs(abs(vU.x)-.75));b=mix(b,b*vec3(1.15,.8,.6),rust*.6);diffuseColor.rgb=mix(b,vec3(.33,.32,.30)*(.8+.3*g2),k);' });
const steel = lam(0x6e6259); const top = new THREE.MeshLambertMaterial({ color: 0xaab0b4 });
const wire = new THREE.LineBasicMaterial({ color: 0x2c2f31, transparent: true, opacity: .75 });
const MAST = merge([[box(.22, 7.2, .22, 0, 3.4, 0), 0x767d80], [box(3.1, .07, .07, 1.45, 6.4, 0), 0x767d80], [box(2.3, .05, .05, 1.2, 5.75, 0), 0x767d80], [cyl(.05, .05, .5, 2.9, 5.75, 0, 6), 0x5b3020]]);
export function track(lines, X, Z, tram) {
  // lines: [[x,y,z],...] met y = bovenkant spoorstaaf
  const BP = [], BN = [], BU = [], BI = [], RP = [], RN = [], RI = [];
  for (const L of lines) {
    let run = 0; const n = L.length; if (n < 2) continue; let po = -1, ro = -1;
    for (let i = 0; i < n; i++) {
      const a = L[Math.max(0, i - 1)], b = L[Math.min(n - 1, i + 1)], l = Math.hypot(b[0] - a[0], b[2] - a[2]) || 1, sx = -(b[2] - a[2]) / l, sz = (b[0] - a[0]) / l, [x, y, z] = L[i]; if (i) run += Math.hypot(x - L[i - 1][0], z - L[i - 1][2]);
      if (!tram) { const o = BP.length / 3; for (const [u, h, ny, nx] of [[-2.4, -1.2, .6, -.8], [-1.8, -.17, 1, 0], [1.8, -.17, 1, 0], [2.4, -1.2, .6, .8]]) { BP.push(x + sx * u - X, y + h, z + sz * u - Z); BN.push(sx * nx, ny, sz * nx); BU.push(u, run); } if (i) for (let k = 0; k < 3; k++) BI.push(po + k, o + k, po + k + 1, po + k + 1, o + k, o + k + 1); po = o; }
      const o = RP.length / 3, d = tram ? .03 : .17; for (const c of [-.7525, .7525]) for (const [u, h, nu, nh] of [[-.036, -d, -1, 0], [-.036, 0, -1, 0], [-.036, 0, 0, 1], [.036, 0, 0, 1], [.036, 0, 1, 0], [.036, -d, 1, 0]]) { RP.push(x + sx * (c + u) - X, y + h + (tram ? .015 : 0), z + sz * (c + u) - Z); RN.push(sx * nu, nh, sz * nu); }
      if (i) for (const k of [0, 2, 4, 6, 8, 10]) RI.push(ro + k, o + k, ro + k + 1, ro + k + 1, o + k, o + k + 1); ro = o;
    }
  }
  const mk = (P, N, I, m, T) => { const g = new THREE.BufferGeometry(); g.setAttribute('position', new THREE.Float32BufferAttribute(P, 3)); g.setAttribute('normal', new THREE.Float32BufferAttribute(N, 3)); if (T) g.setAttribute('aU', new THREE.Float32BufferAttribute(T, 2)); g.setIndex(I); const q = new THREE.Mesh(g, m); q.position.set(X, 0, Z); q.receiveShadow = true; return q; };
  const o = []; if (BI.length) o.push(mk(BP, BN, BI, bed, BU)); if (RI.length) o.push(mk(RP, RN, RI, tram ? top : railMat)); return o;
}
const railMat = patch(new THREE.MeshLambertMaterial({ side: THREE.DoubleSide }), 'staaf', { vHead: 'varying float vNy;', vBody: 'vNy=normal.y;', fHead: 'varying float vNy;', fColor: 'diffuseColor.rgb=vNy>.5?vec3(.42,.44,.46):vec3(.13,.075,.05);' });
top.side = THREE.DoubleSide; bed.side = THREE.DoubleSide;

export class Tracks {
  constructor(scene, heights) { this.s = scene; this.h = heights; this.c = new Map(); this.R = 1500; this.f = 0; this.busy = 0; }
  async load(k, c, r) {
    const e = { c, r, g: null, rail: false }; this.c.set(k, e); this.busy++;
    try {
      const b = await fetch(`/api/rails/${c}/${r}`).then(q => q.ok ? q.arrayBuffer() : Promise.reject(q.status)); if (this.c.get(k) !== e) return; e.done = true; if (!b.byteLength) return; e.rail = true;
      const v = new DataView(b), L = [], M = []; for (let o = 0; o < b.byteLength;) { const fl = v.getUint32(o, true), n = v.getUint32(o + 4, true), p = []; o += 8; for (let i = 0; i < n; i++, o += 12) p.push([v.getFloat32(o, true), v.getFloat32(o + 4, true), v.getFloat32(o + 8, true)]); L.push(p); if (!(fl & 1)) M.push(p); }
      const X = G.x0(11, c), Z = G.z0(11, r), g = new THREE.Group(); for (const m of track(L, X, Z, false)) g.add(m); this.wires(g, M, L, X, Z); g.updateMatrixWorld(true); e.g = g; this.s.add(g);
    } catch (x) { setTimeout(() => this.c.delete(k), 6000); } finally { this.busy--; }
  }
  wires(g, M, all, X, Z) {
    // bovenleiding: rijdraad en masten om de 55 m aan de kant zonder buurspoor
    const W = [], T = [], pts = all.flat(), grid = new Map(); for (const p of pts) { const k = `${p[0] / 8 | 0},${p[2] / 8 | 0}`; (grid.get(k) || grid.set(k, []).get(k)).push(p); }
    const free = (x, z, me) => { for (let i = -1; i < 2; i++) for (let j = -1; j < 2; j++) for (const p of grid.get(`${(x / 8 | 0) + i},${(z / 8 | 0) + j}`) || []) if (!me.has(p) && Math.hypot(p[0] - x, p[2] - z) < 3.2) return false; return true; };
    for (const L of M) { const me = new Set(L); let run = 0; for (let i = 1; i < L.length; i++) { const a = L[i - 1], b = L[i], l = Math.hypot(b[0] - a[0], b[2] - a[2]); if (l < .1) continue; W.push(a[0] - X, a[1] + 5.5, a[2] - Z, b[0] - X, b[1] + 5.5, b[2] - Z);
        const w0 = ((a[0] * .7 + a[2] * .7) % 55 + 55) % 55; const s0 = Math.floor(run / 55), s1 = Math.floor((run + l) / 55); run += l; if (s1 === s0 && !(i === 1 && w0 < 8)) continue; const dx = (b[0] - a[0]) / l, dz = (b[2] - a[2]) / l; for (const s of [1, -1]) { const x = b[0] - dz * s * 3, z = b[2] + dx * s * 3; if (free(x, z, me)) { T.push([x - X, b[1], z - Z, Math.atan2(-(b[2] - z), b[0] - x)]); break; } } } }
    if (W.length) { const q = new THREE.BufferGeometry(); q.setAttribute('position', new THREE.Float32BufferAttribute(W, 3)); const l = new THREE.LineSegments(q, wire); l.position.set(X, 0, Z); g.add(l); }
    if (T.length) { const m = new THREE.InstancedMesh(MAST, vc, T.length), K = new THREE.Matrix4(); T.forEach((t, i) => m.setMatrixAt(i, K.makeRotationY(t[3]).setPosition(t[0], t[1] - .7, t[2]))); m.position.set(X, 0, Z); m.castShadow = true; m.computeBoundingSphere(); g.add(m); }
  }
  // lijnen uit de BGT: trams altijd, treinspoor alleen waar OV Game geen spoor heeft
  bgt(b) { if (!b.tram || b.tg) return; const e = this.c.get(`${b.c >> 1}/${b.r >> 1}`); if (!e?.done) return; const g = new THREE.Group(), X = G.x0(12, b.c), Z = G.z0(12, b.r), dens = L => { const o = [L[0]]; for (let i = 1; i < L.length; i++) { const a = L[i - 1], c = L[i], n = Math.max(1, Math.ceil(Math.hypot(c[0] - a[0], c[2] - a[2]) / 7)); for (let k = 1; k <= n; k++) { const x = a[0] + (c[0] - a[0]) * k / n, z = a[2] + (c[2] - a[2]) * k / n, y = a[1] + (c[1] - a[1]) * k / n, h = this.h.at(x, z); o.push([x, Math.abs(h - y) < 1.2 ? h : y, z]); } } return o; };
    const T = b.tram.filter(t => t[0] === 1).map(t => dens(t[1])), R = e.rail ? [] : b.tram.filter(t => t[0] === 0).map(t => dens(t[1]).map(p => [p[0], p[1] + .3, p[2]])); for (const m of track(T, X, Z, true)) g.add(m); for (const m of track(R, X, Z, false)) g.add(m); g.updateMatrixWorld(true); b.tg = g; this.s.add(g); }
  update(cam, bgt) {
    if (this.f++ % 14) return; const { x, z } = cam.position, R = this.R, L = []; for (let c = G.col(11, x - R); c <= G.col(11, x + R); c++) for (let r = G.row(11, z - R); r <= G.row(11, z + R); r++) L.push([Math.hypot(G.x0(11, c) + 215 - x, G.z0(11, r) + 215 - z), c, r]); L.sort((a, b) => a[0] - b[0]);
    for (const [, c, r] of L) { const k = `${c}/${r}`; if (!this.c.has(k) && this.busy < 3) this.load(k, c, r); }
    for (const [k, e] of this.c) if (Math.hypot(G.x0(11, e.c) + 215 - x, G.z0(11, e.r) + 215 - z) > R + 900) { this.c.delete(k); if (e.g) { this.s.remove(e.g); e.g.traverse(m => { m.geometry && m.geometry !== MAST && m.geometry.dispose(); m.isInstancedMesh && m.dispose(); }); } }
    for (const b of bgt.values()) if (b.g) this.bgt(b);
  }
  drop(b) { if (b.tg) { this.s.remove(b.tg); b.tg.traverse(m => m.geometry?.dispose()); } }
}
