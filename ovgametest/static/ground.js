import { THREE, U, patch, MANY } from './common.js';
import * as G from './grid.js';

// ---- hoogtes ----
export class Heights {
  constructor() { this.m = new Map(); }
  load(z, c, r) {
    const k = `${z}/${c}/${r}`; let e = this.m.get(k);
    if (!e) { e = { d: null, t: 0 }; this.m.set(k, e);
      e.p = fetch(`/api/height/${z}/${c}/${r}`).then(q => q.ok ? q.arrayBuffer() : Promise.reject(q.status)).then(b => { e.d = new Int16Array(b); return e.d; }).catch(() => { setTimeout(() => this.m.delete(k), 8000); return null; }); }
    e.t = performance.now(); return e;
  }
  at(x, z) {
    for (const l of [11, 8, 5]) {
      const c = G.col(l, x), r = G.row(l, z), e = this.m.get(`${l}/${c}/${r}`); if (!e || !e.d) continue;
      const s = G.size(l) / 128, fx = Math.min(127.999, Math.max(0, (x - G.x0(l, c)) / s)), fz = Math.min(127.999, Math.max(0, (z - G.z0(l, r)) / s)), i = fx | 0, j = fz | 0, u = fx - i, v = fz - j, d = e.d, o = j * 129 + i;
      return ((d[o] * (1 - u) + d[o + 1] * u) * (1 - v) + (d[o + 129] * (1 - u) + d[o + 130] * u) * v) / 100;
    }
    return 0;
  }
  trim() { if (this.m.size < 500) return; const l = [...this.m].filter(([k]) => k[0] === '1').sort((a, b) => a[1].t - b[1].t); for (const [k] of l.slice(0, this.m.size - 400)) this.m.delete(k); }
}

// ---- grondmateriaal ----
export const MATFN = `
// herhaalpatroon dat op afstand vanzelf vlak wordt
float joint(float x,float w){float f=fwidth(x);float d=abs(fract(x)-.5);return mix(1.-smoothstep(.5-w-f,.5-w+f,d),1.-2.*w,smoothstep(.25,.9,f));}
float fadeN(vec2 p,float s){float f=max(fwidth(p.x),fwidth(p.y))*s;return 1.-smoothstep(.3,1.,f);}
vec3 surf(int id,vec2 p,vec3 ph,out float gl){
  gl=0.;float n1=vn(p*.35),n2=vn(p*2.3),n3=mix(.5,h21(floor(p*42.)),fadeN(p,42.)),n4=mix(.5,vn(p*11.),fadeN(p,11.));
  float lum=dot(ph,vec3(.3,.59,.11));
  if(id==1||id==0)return mix(vec3(.105,.108,.115),ph,.42)*(.82+.2*n1+.1*n2)*(.84+.32*n3);
  if(id==2)return mix(vec3(.30,.085,.06),ph,.25)*(.85+.18*n1+.12*n2)*(.85+.3*n3);
  if(id==3||id==14||id==16){vec2 q=p/(id==16?.4:.3);float j=joint(q.x+.5*floor(q.y),.03)*joint(q.y,.03);float t=mix(.5,h21(floor(vec2(q.x+.5*floor(q.y),q.y))),fadeN(q,1.));
    vec3 b=mix(id==16?vec3(.20,.17,.14):vec3(.30,.29,.27),ph,.5);return b*(.86+.2*t)*(.72+.28*j)*(.9+.2*n2);}
  if(id==4){vec2 q=p/vec2(.21,.105);float r=floor(q.y);vec2 w=vec2(q.x+.5*mod(r,2.),q.y);float j=joint(w.x,.045)*joint(w.y,.08);float t=mix(.5,h21(floor(w)),fadeN(w,1.));
    vec3 b=mix(mix(vec3(.23,.10,.075),vec3(.17,.12,.105),t),ph,.42);return b*(.8+.35*t)*(.62+.38*j)*(.88+.24*n1);}
  if(id==5||id==15){vec3 b=mix(vec3(.085,.15,.03),ph*vec3(.95,1.08,.8),.55);if(id==15)b=mix(b,vec3(.16,.10,.10),.5);return b*(.7+.35*n1+.25*n4)*(.72+.5*n3);}
  if(id==6)return mix(vec3(.055,.10,.03),ph,.4)*(.55+.6*n4)*(.7+.5*n3);
  if(id==7)return mix(vec3(.36,.29,.19),ph,.5)*(.85+.2*n1+.1*n4)*(.88+.2*n3);
  if(id==9){return mix(vec3(.21,.185,.165),ph,.3)*(.45+.6*n3+.35*n4);}
  if(id==10)return mix(vec3(.10,.075,.04),ph,.35)*(.6+.5*n4+.2*n1)*(.7+.5*n3);
  if(id==11)return ph*(.75+.3*n4)*(.8+.35*n3);
  if(id==12)return vec3(.16,.155,.15)*(.85+.3*n2);
  if(id==13)return mix(vec3(.30,.27,.22),ph,.45)*(.7+.35*n3+.2*n4);
  return ph;
}
`;
const GRIDS = new Map();
function gridIndex(n) {
  let g = GRIDS.get(n); if (g) return g;
  const I = [], w = n + 1;
  for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) { const a = j * w + i; I.push(a, a + w, a + 1, a + 1, a + w, a + w + 1); }
  // rand: rok naar beneden tegen naden
  const rim = []; for (let i = 0; i < n; i++) rim.push(i); for (let j = 0; j < n; j++) rim.push(j * w + n); for (let i = n; i > 0; i--) rim.push(n * w + i); for (let j = n; j > 0; j--) rim.push(j * w);
  const b = w * w, L = rim.length;
  for (let i = 0; i < L; i++) { const k = (i + 1) % L; I.push(rim[i], rim[k], b + i, rim[k], b + k, b + i); }
  g = { idx: new THREE.BufferAttribute(new Uint16Array(I), 1), rim }; GRIDS.set(n, g); return g;
}
const blank = new THREE.DataTexture(new Uint8Array([0, 0]), 1, 1, THREE.RGFormat); blank.needsUpdate = true;
// 1x1 zwart met rood 0: geen strepen, gemiddelde tint
const none = new THREE.DataTexture(new Uint8Array([0]), 1, 1, THREE.RedFormat); none.needsUpdate = true;
const half = new THREE.DataTexture(new Uint8Array([128]), 1, 1, THREE.RedFormat); half.needsUpdate = true;
const STREET = [1, 2, 3, 4, 14], PLAIN = [[108, 109, 112], [150, 88, 76], [150, 147, 141], [134, 112, 102], [150, 147, 141]];
const lin = v => { v /= 255; return v <= .04045 ? v / 12.92 : ((v + .055) / 1.055) ** 2.4; };
// antwoord van /api/street: auto's, kleur per soort wegdek, tint, parkeerterreinen en strepen
function unpack(b) {
  if (b.byteLength < 8) return null; const v = new DataView(b); if (v.getUint32(0, true) !== 0x31525453) return null; const n = v.getUint32(4, true), cars = []; let o = 8;
  for (let i = 0; i < n; i++, o += 12) cars.push({ x: v.getUint16(o, true) / 100, z: v.getUint16(o + 2, true) / 100, t: v.getUint16(o + 4, true) / 1e4, l: v.getUint8(o + 6) / 10, c: [lin(v.getUint8(o + 7)), lin(v.getUint8(o + 8)), lin(v.getUint8(o + 9))] });
  const T = new Uint8Array(b, o, 54); o += 56; const tab = STREET.map((m, i) => { const k = [T[m * 3], T[m * 3 + 1], T[m * 3 + 2]]; return new THREE.Vector3(...(k[0] + k[1] + k[2] ? k : PLAIN[i]).map(lin)); });
  const tone = new Uint8Array(b, o, 16384); o += 16384; const lot = new Uint8Array(b, o, 32768); o += 32768; return { cars, tab, tone, lot, S: new Uint8Array(b, o, 2048 * 2048) };
}
const HSRC = z => z >= 11 ? 11 : z >= 8 ? 8 : 5;

export class Ground {
  constructor(scene, heights, pool) {
    this.s = scene; this.h = heights; this.pool = pool; this.t = new Map(); this.busy = 0; this.q = []; this.f = 0; this.K = 2.1; this.maxZ = 15; this.range = 32000; this.bgt = new Map(); this.onBgt = null; this.onDrop = null; this.onStreet = null; this.sb = 0; this.bgtR = 430; this.shown = 0;
  }
  tile(z, c, r) {
    const k = `${z}/${c}/${r}`; let t = this.t.get(k);
    if (!t) { t = { z, c, r, k, x: G.x0(z, c), y: G.z0(z, r), s: G.size(z), st: 0, mesh: null }; this.t.set(k, t); }
    t.f = this.f; return t;
  }
  want(t, p) { if (t.st === 0) { t.st = 1; this.q.push(t); } t.p = p; }
  async load(t) {
    this.busy++;
    try {
      const hz = HSRC(t.z), sh = t.z - hz;
      let e = this.h.load(hz, t.c >> sh, t.r >> sh);
      const im = fetch(G.photoUrl(t.z, t.c, t.r), { priority: t.p < 1000 ? 'high' : 'low' }).then(r => r.ok ? r.blob() : null).then(b => b && createImageBitmap(b)).catch(() => null);
      let d = await e.p, src = [hz, t.c >> sh, t.r >> sh];
      if (!d) { const l = hz === 11 ? 8 : 5, q = t.z - l; d = await this.h.load(l, t.c >> q, t.r >> q).p; src = [l, t.c >> q, t.r >> q]; }
      const bmp = await im;
      if (!d) { t.st = 0; return; }
      this.build(t, d, src, bmp); t.st = 2;
    } catch (e) { console.warn('grond', t.k, e); t.st = 3; setTimeout(() => t.st = 0, 5000); } finally { this.busy--; }
  }
  build(t, d, [hz, hc, hr], bmp) {
    const cell = G.size(hz) / 128, n = Math.max(4, Math.min(t.z >= 11 && t.z <= 12 ? 64 : 32, Math.round(t.s / cell))), g = gridIndex(n), w = n + 1, L = g.rim.length;
    const P = new Float32Array((w * w + L) * 3), N = new Float32Array((w * w + L) * 3), ox = (t.x - G.x0(hz, hc)) / cell, oz = (t.y - G.z0(hz, hr)) / cell, st = t.s / cell / n;
    const H = (x, z) => { x = Math.min(128, Math.max(0, x)); z = Math.min(128, Math.max(0, z)); const i = Math.min(127, x | 0), j = Math.min(127, z | 0), u = x - i, v = z - j, o = j * 129 + i; return ((d[o] * (1 - u) + d[o + 1] * u) * (1 - v) + (d[o + 129] * (1 - u) + d[o + 130] * u) * v) / 100; };
    let lo = 1e9, hi = -1e9;
    for (let j = 0, k = 0; j < w; j++) for (let i = 0; i < w; i++, k += 3) {
      const x = ox + i * st, z = oz + j * st, y = H(x, z); P[k] = i / n * t.s; P[k + 1] = y; P[k + 2] = j / n * t.s; if (y < lo) lo = y; if (y > hi) hi = y;
      const q = Math.max(1, st), dx = (H(x + q, z) - H(x - q, z)) / (2 * q * cell), dz = (H(x, z + q) - H(x, z - q)) / (2 * q * cell), l = 1 / Math.hypot(dx, 1, dz); N[k] = -dx * l; N[k + 1] = l; N[k + 2] = -dz * l;
    }
    const drop = Math.min(60, t.s * .03 + .5);
    for (let i = 0; i < L; i++) { const a = g.rim[i] * 3, b = (w * w + i) * 3; P[b] = P[a]; P[b + 1] = P[a + 1] - drop; P[b + 2] = P[a + 2]; N[b] = N[a]; N[b + 1] = N[a + 1]; N[b + 2] = N[a + 2]; }
    const geo = new THREE.BufferGeometry(); geo.setAttribute('position', new THREE.BufferAttribute(P, 3)); geo.setAttribute('normal', new THREE.BufferAttribute(N, 3)); geo.setIndex(g.idx);
    geo.boundingSphere = new THREE.Sphere(new THREE.Vector3(t.s / 2, (lo + hi) / 2, t.s / 2), Math.hypot(t.s * .72, (hi - lo) / 2 + drop)); geo.boundingBox = new THREE.Box3(new THREE.Vector3(0, lo, 0), new THREE.Vector3(t.s, hi, t.s));
    let tex = null;
    if (bmp) { tex = new THREE.Texture(bmp); tex.colorSpace = THREE.SRGBColorSpace; tex.flipY = false; tex.anisotropy = 8; tex.wrapS = tex.wrapT = THREE.ClampToEdgeWrapping; tex.needsUpdate = true; tex.onUpdate = () => { bmp.close(); tex.onUpdate = null; }; }
    t.u = { uPhoto: { value: tex || blank }, uHas: { value: tex ? 1 : 0 }, uSize: { value: t.s }, uMat: { value: blank }, uLine: { value: none }, uTone: { value: half }, uTab: { value: STREET.map(() => new THREE.Vector3()) }, uStr: { value: 0 }, uRect: { value: new THREE.Vector4(0, 0, 0, 0) }, uOff: { value: new THREE.Vector2(((t.x % 2150.4) + 2150.4) % 2150.4, ((t.y % 2150.4) + 2150.4) % 2150.4) } };
    const m = patch(new THREE.MeshLambertMaterial(), 'grond', {
      uniforms: t.u, vHead: 'varying vec2 vP;varying vec3 vWp;', vBody: 'vP=position.xz;vWp=(modelMatrix*vec4(position,1.)).xyz;',
      fHead: `varying vec2 vP;varying vec3 vWp;uniform sampler2D uPhoto;uniform highp sampler2D uMat;uniform sampler2D uLine,uTone;uniform vec3 uTab[5];uniform float uStr;uniform float uHas,uSize;uniform vec4 uRect;uniform vec2 uOff;float gLamp,gWater,gGlint;` + MATFN + `
bool street(int id){return id>=1&&id<=4||id==14;}
// wegdek helemaal zelf getekend: kleur uit de foto (zonder auto's en schaduw), niets van de foto zelf
vec3 own(int id,vec2 p,vec3 pb,float tn,out float gl){return surf(id,p,uStr>.5&&street(id)?uTab[id==14?4:id-1]*tn:pb,gl);}
`,
      fColor: `
        vec2 uv=vP/uSize;vec3 ph=uHas>.5?texture2D(uPhoto,uv).rgb:vec3(.12,.16,.08);vec3 pb=uHas>.5?textureLod(uPhoto,uv,3.6).rgb:ph;
        float dist=distance(vWp,uCam);vec3 col=ph;gLamp=0.;gWater=0.;gGlint=0.;
        if(uRect.z>0.){
          vec2 q=(vP+uRect.xy)*uRect.z*1024.-.5;ivec2 b=ivec2(floor(q));vec2 f=fract(q);
          float fw=max(fwidth(q.x),fwidth(q.y));f=mix(f,step(.5,f),0.);
          ivec2 mx=ivec2(1023);vec4 a0=texelFetch(uMat,clamp(b,ivec2(0),mx),0),a1=texelFetch(uMat,clamp(b+ivec2(1,0),ivec2(0),mx),0),a2=texelFetch(uMat,clamp(b+ivec2(0,1),ivec2(0),mx),0),a3=texelFetch(uMat,clamp(b+ivec2(1,1),ivec2(0),mx),0);
          vec4 w=vec4((1.-f.x)*(1.-f.y),f.x*(1.-f.y),(1.-f.x)*f.y,f.x*f.y);ivec4 id=ivec4(vec4(a0.r,a1.r,a2.r,a3.r)*255.+.5);
          gLamp=dot(vec4(a0.g,a1.g,a2.g,a3.g),w);
          vec2 p=vP+uOff;float gl;vec3 c;
          float tn=.8+.4*texture2D(uTone,q/1024.).r;
          if(id.x==id.y&&id.x==id.z&&id.x==id.w){c=own(id.x,p,pb,tn,gl);gWater=id.x==8?1.:0.;}
          else{c=own(id.x,p,pb,tn,gl)*w.x+own(id.y,p,pb,tn,gl)*w.y+own(id.z,p,pb,tn,gl)*w.z+own(id.w,p,pb,tn,gl)*w.w;gWater=dot(vec4(equal(id,ivec4(8))),w);}
          float near=1.-smoothstep(70.,260.,dist);
          // de foto houdt zijn vlekken en strepen; de eigen textuur geeft de scherpte dichtbij
          vec3 det=clamp(ph/max(pb,.02),.55,1.7);
          col=mix(ph,c*mix(vec3(1.),det,.55),near*(id.x==0?.35:.86));
          if(uStr>.5){
            float sw=dot(vec4(street(id.x),street(id.y),street(id.z),street(id.w)),w);
            if(sw>0.){
              float ln=smoothstep(.25,.6,texture2D(uLine,(q+.5)/1024.).r)*(.72+.28*smoothstep(.2,.55,vn(p*7.)*.6+vn(p*31.)*.4));
              vec3 r=mix(c,vec3(.56,.56,.53),ln);col=mix(col,r,sw*(1.-smoothstep(300.,430.,dist)));
            }
          }
          if(gWater>0.){
            vec3 V=normalize(uCam-vWp);float fd=1.-smoothstep(20.,400.,dist);vec2 wp=p*1.1+uTime*vec2(.25,.17);
            float e=.12,h0=fbm(wp),hx=fbm(wp+vec2(e,0)),hy=fbm(wp+vec2(0,e));vec3 n=normalize(vec3((h0-hx)*.55*fd,1.,(h0-hy)*.55*fd));
            vec3 R=reflect(-V,n);R.y=abs(R.y);float F=.03+.97*pow(1.-max(dot(n,V),0.),5.);
            vec3 deep=mix(vec3(.012,.026,.022),pb*.35,.5);col=mix(col,deep*(1.-F),gWater);gGlint=F*gWater;
            vGl=skyAt(R)*F*gWater+uSunCol*pow(max(dot(R,uSunDir),0.),260.)*6.*gWater*(1.-uNight);
          }
        }
        diffuseColor.rgb=col;`,
      fEmis: `totalEmissiveRadiance+=vGl;
        totalEmissiveRadiance+=diffuseColor.rgb*vec3(1.,.72,.42)*gLamp*uNight*2.6;`,
    });
    const f0 = m.onBeforeCompile; m.onBeforeCompile = s => { f0(s); s.fragmentShader = s.fragmentShader.replace('float gLamp,gWater,gGlint;', 'float gLamp,gWater,gGlint;vec3 vGl=vec3(0.);'); };
    const me = new THREE.Mesh(geo, m); me.position.set(t.x, 0, t.y); me.updateMatrixWorld(); me.matrixAutoUpdate = false; me.receiveShadow = true; me.visible = false; t.mesh = me; t.lo = lo; t.hi = hi; this.s.add(me);
    this.bind(t);
  }
  bind(t) {
    if (t.z < 12 || !t.u) return; const q = t.z - 12, c = t.c >> q, r = t.r >> q, b = this.bgt.get(`${c}/${r}`);
    if (b?.tex) { t.u.uMat.value = b.tex; t.u.uRect.value.set(t.x - G.x0(12, c), t.y - G.z0(12, r), 1 / G.size(12), 0); const s = b.str; t.u.uStr.value = s ? 1 : 0; t.u.uLine.value = s?.line || none; t.u.uTone.value = s?.tone || half; if (s) t.u.uTab.value = s.tab; } else { t.u.uMat.value = blank; t.u.uRect.value.z = 0; t.u.uStr.value = 0; t.u.uLine.value = none; t.u.uTone.value = half; }
  }
  rebind(b) { for (const t of this.t.values()) if (t.z >= 12 && t.mesh && (t.c >> t.z - 12) === b.c && (t.r >> t.z - 12) === b.r) this.bind(t); }
  async street(b) {
    b.sq = 1; this.sb++;
    try {
      const r = await fetch(`/api/street/${b.c}/${b.r}`); if (!r.ok) throw r.status; const s = unpack(await r.arrayBuffer()); if (!s || this.bgt.get(`${b.c}/${b.r}`) !== b) return;
      const M = b.o.mat; for (let i = 0; i < 262144; i++) if (s.lot[i >> 3] >> 7 - (i & 7) & 1) { const x = (i & 511) * 2, y = (i >> 9) * 2; for (const o of [y * 1024 + x, y * 1024 + x + 1, y * 1024 + x + 1024, y * 1024 + x + 1025]) { const m = M[o * 2]; if (m === 0 || m === 16 || m === 14) M[o * 2] = 1; } }
      b.tex.needsUpdate = true;
      const T = (d, n, mip) => { const x = new THREE.DataTexture(d, n, n, THREE.RedFormat); x.magFilter = THREE.LinearFilter; x.minFilter = mip ? THREE.LinearMipmapLinearFilter : THREE.LinearFilter; x.generateMipmaps = mip; x.anisotropy = mip ? 8 : 1; x.needsUpdate = true; return x; };
      const line = T(s.S.slice(), 2048, true); line.onUpdate = () => { line.image.data = null; line.onUpdate = null; };
      b.str = { tab: s.tab, line, tone: T(s.tone.slice(), 128, false) }; b.cars = s.cars; this.rebind(b); this.onStreet?.(b);
    } catch (e) { console.warn('straat', b.c, b.r, e); setTimeout(() => b.sq = 0, 15000); } finally { this.sb--; }
  }
  drop(t) { if (t.mesh) { this.s.remove(t.mesh); t.mesh.geometry.index = null; t.mesh.geometry.dispose(); t.mesh.material.dispose(); if (t.u.uPhoto.value !== blank) t.u.uPhoto.value.dispose(); } this.t.delete(t.k); }
  update(cam) {
    this.f++; const cx = cam.position.x, cz = cam.position.z, cy = cam.position.y;
    const near = this.h.load(11, G.col(11, cx), G.row(11, cz)); near.t = performance.now(); this.h.load(8, G.col(8, cx), G.row(8, cz));
    const gy = this.h.at(cx, cz), draw = [];
    // beeldvak, iets ruimer dan het scherm: wat erbuiten ligt hoeft nog niet scherp te zijn (PDOK geeft maar zes verbindingen)
    const F = this.fr ||= new THREE.Frustum(), pm = this.pc ||= new THREE.PerspectiveCamera(), bx = this.bx ||= new THREE.Box3(); pm.fov = Math.min(150, cam.fov * 1.25); pm.aspect = cam.aspect; pm.near = .1; pm.far = 60000; pm.updateProjectionMatrix(); F.setFromProjectionMatrix((this.pm ||= new THREE.Matrix4()).multiplyMatrices(pm.projectionMatrix, cam.matrixWorldInverse));
    const see = t => { bx.min.set(t.x, t.mesh ? t.lo : gy - 60 - t.s * .02, t.y); bx.max.set(t.x + t.s, t.mesh ? t.hi : gy + 60 + t.s * .02, t.y + t.s); return F.intersectsBox(bx); };
    const visit = t => {
      const dx = Math.max(t.x - cx, 0, cx - t.x - t.s), dz = Math.max(t.y - cz, 0, cz - t.y - t.s), d = Math.hypot(dx, dz, Math.max(0, cy - gy - 2) * .9);
      const v = t.v = d < 30 || see(t); this.want(t, d / t.s + (t.z < 9 ? -5 : 0) + (v ? 0 : 1000));
      if (t.z < this.maxZ && d < t.s * (t.z >= 13 ? this.K : this.K * .8)) {
        const k = [0, 1, 2, 3].map(i => this.tile(t.z + 1, t.c * 2 + (i & 1), t.r * 2 + (i >> 1)));
        const l = draw.length; for (const q of k) visit(q);
        if (k.every(q => q.ok || !q.v)) { t.ok = true; return; }
        draw.length = l;
      }
      t.ok = t.st === 2; if (t.ok) draw.push(t);
    };
    const R = this.range, z = 6;
    for (let c = G.col(z, cx - R); c <= G.col(z, cx + R); c++) for (let r = G.row(z, cz - R); r <= G.row(z, cz + R); r++) visit(this.tile(z, c, r));
    for (const t of this.on || []) if (t.mesh) t.mesh.visible = false;
    for (const t of draw) t.mesh.visible = true; this.on = draw; this.shown = draw.length;
    if (this.q.length) { this.q.sort((a, b) => b.p - a.p); while (this.q.length) { const t = this.q[this.q.length - 1]; if (this.busy >= (t.p < 1000 ? 14 : 4)) break; this.q.pop(); if (t.f < this.f - 60) { t.st = 0; continue; } this.load(t); } }
    this.todo = 0; for (const t of this.q) if (t.p < 1000) this.todo++;
    if (this.f % 90 === 0) { for (const t of [...this.t.values()]) if (t.f < this.f - 600 && t.st !== 1) this.drop(t); this.h.trim(); }
    // materiaalkaart en straatmeubilair rond de camera
    if (this.f % 12 === 1) {
      const B = this.bgtR, hi = cy - gy > 700, keep = new Set();
      if (!hi) for (let c = G.col(12, cx - B); c <= G.col(12, cx + B); c++) for (let r = G.row(12, cz - B); r <= G.row(12, cz + B); r++) {
        const k = `${c}/${r}`, s = G.size(12), d = Math.hypot(G.x0(12, c) + s / 2 - cx, G.z0(12, r) + s / 2 - cz); if (d > B + 150) continue; keep.add(k);
        if (!this.bgt.has(k)) { const b = { c, r, tex: null }; this.bgt.set(k, b);
          this.pool.run('bgt', { c, r }, d / 1000).then(async o => {
            if (!o || this.bgt.get(k) !== b) return;
            await this.h.load(11, c >> 1, r >> 1).p;
            const x = new THREE.DataTexture(o.mat, 1024, 1024, THREE.RGFormat); x.magFilter = x.minFilter = THREE.NearestFilter; x.needsUpdate = true; b.tex = x; b.o = o;
            this.rebind(b); this.onBgt?.(b);
          }).catch(e => { console.warn('bgt', k, e); setTimeout(() => this.bgt.delete(k), 6000); }); }
      }
      for (const [k, b] of this.bgt) if (!keep.has(k) && (hi || Math.hypot(G.x0(12, b.c) + 107 - cx, G.z0(12, b.r) + 107 - cz) > B + 330)) { this.bgt.delete(k); this.onDrop?.(b); if (b.tex) { this.rebind(b); b.tex.dispose(); b.str?.line.dispose(); b.str?.tone.dispose(); } }
      // auto's en strepen: dichtstbijzijnde vak eerst; wat achter je ligt later
      if (this.sb < (MANY ? 8 : this.todo > 60 ? 2 : 3)) { let n = null, nd = 1e9; for (const b of this.bgt.values()) if (b.tex && !b.sq) { const s = G.size(12), x = G.x0(12, b.c), z = G.z0(12, b.r); bx.min.set(x, gy - 20, z); bx.max.set(x + s, gy + 20, z + s); const d = Math.hypot(x + 107 - cx, z + 107 - cz) + (F.intersectsBox(bx) ? 0 : 300); if (d < nd) { nd = d; n = b; } } if (n) this.street(n); }
    }
  }
}
