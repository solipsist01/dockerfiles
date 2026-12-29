import { THREE, U, patch, MANY } from './common.js';
import * as G from './grid.js';
// Bomen: gemeten plek, hoogte en kroon. Dichtbij echte 3D-bomen, verder weg een vooraf getekend plaatje (kleur + normaal)
// van dezelfde boom, uit acht richtingen en twee kijkhoogtes.
const rnd = s => () => (s = Math.imul(s ^ s >>> 15, 0x2c1b3c6d) + 0x9e3779b9 | 0, ((s ^ s >>> 13) >>> 0) / 4294967296);
function leafTex(seed, needle) {
  const n = 256, c = document.createElement('canvas'); c.width = c.height = n; const g = c.getContext('2d'), r = rnd(seed);
  for (let i = 0; i < (needle ? 420 : 210); i++) {
    const a = r() * 6.283, d = Math.sqrt(r()) * 104, x = 128 + Math.cos(a) * d, y = 128 + Math.sin(a) * d, l = .55 + .5 * r();
    g.save(); g.translate(x, y); g.rotate(r() * 6.283); g.fillStyle = `rgb(${200 * l | 0},${205 * l | 0},${190 * l | 0})`; g.beginPath(); needle ? g.ellipse(0, 0, 13, 1.6, 0, 0, 7) : g.ellipse(0, 0, 11.5, 6.2, 0, 0, 7); g.fill(); g.restore();
  }
  const t = new THREE.CanvasTexture(c); t.colorSpace = THREE.SRGBColorSpace; t.anisotropy = 4; return t;
}
// soorten: [kroonvorm, onderkant kroon, straal t.o.v. hoogte 1, kleur, bladkaarten]
const KIND = [
  { n: 'rond', b: .22, r: .36, c: [.115, .185, .045], f: t => Math.sqrt(Math.max(0, 1 - (2 * t - .92) ** 2 * .95)), k: 190 },
  { n: 'ovaal', b: .2, r: .29, c: [.09, .16, .04], f: t => Math.sin(Math.PI * Math.min(1, t * .86 + .12)) ** .6, k: 180 },
  { n: 'breed', b: .3, r: .42, c: [.14, .2, .05], f: t => Math.sqrt(Math.max(0, 1 - (2 * t - 1) ** 2)), k: 200 },
  { n: 'den', b: .1, r: .27, c: [.085, .15, .062], f: t => (1 - t) ** .8 * .95 + .05, k: 300, needle: true },
];
function treeGeo(K, seed, dens = 1) {
  const r = rnd(seed), P = [], N = [], T = [], C = [], I = [];
  // stam en takken
  const seg = 6, tr = .016, tube = (a, b, ra, rb) => { const o = P.length / 3, d = new THREE.Vector3().subVectors(b, a).normalize(), u = new THREE.Vector3(Math.abs(d.y) > .9 ? 1 : 0, Math.abs(d.y) > .9 ? 0 : 1, 0).cross(d).normalize(), v = new THREE.Vector3().crossVectors(d, u);
    for (let i = 0; i <= seg; i++) { const q = i / seg * 6.283, x = u.clone().multiplyScalar(Math.cos(q)).addScaledVector(v, Math.sin(q)); for (const [p, R] of [[a, ra], [b, rb]]) { P.push(p.x + x.x * R, p.y + x.y * R, p.z + x.z * R); N.push(x.x, x.y, x.z); T.push(-1, 0); C.push(.10, .078, .058); } }
    for (let i = 0; i < seg; i++) { const k = o + i * 2; I.push(k, k + 2, k + 1, k + 1, k + 2, k + 3); } };
  const V = (x, y, z) => new THREE.Vector3(x, y, z); tube(V(0, -.02, 0), V(0, K.b + .3, 0), tr * 1.15, tr * .7); tube(V(0, K.b + .3, 0), V(0, .9, 0), tr * .7, tr * .15);
  if (!K.needle) for (let i = 0; i < 7; i++) { const a = r() * 6.283, y = K.b + r() * .3, l = K.r * (.5 + .3 * r()); tube(V(0, y, 0), V(Math.cos(a) * l, y + l * .7, Math.sin(a) * l), tr * .4, tr * .08); }
  // bladkaarten in de kroon, met normalen vanuit het midden: zachte, volle belichting
  const n = Math.round(K.k * dens), H = 1 - K.b;
  for (let i = 0; i < n; i++) {
    const t = K.needle ? 1 - Math.sqrt(1 - r() * .97) : (i + r()) / n, a = i * 2.39996 + r(), R = K.f(t) * K.r, q = Math.sqrt(.3 + .7 * r()), lump = .82 + .3 * Math.sin(a * 3 + t * 9 + seed);
    const c = V(Math.cos(a) * R * q * lump, K.b + t * H * .97, Math.sin(a) * R * q * lump), s = (K.needle ? .10 + .055 * (1 - t) : .105 + .05 * r()) * (K.r / .33) / Math.sqrt(dens);
    const nrm = V(c.x, (c.y - K.b - H * .42) * (K.r / (H * .5)), c.z).normalize(), f = nrm.clone().add(V(r() - .5, r() - .5, r() - .5).multiplyScalar(1.5)).normalize(), u = V(0, 1, 0).cross(f).normalize(), v = V(0, 0, 0).crossVectors(f, u);
    const o = P.length / 3, ao = .55 + .45 * Math.min(1, q * q * (.55 + .6 * t)), j = .86 + .28 * r();
    for (const [x, y] of [[-1, -1], [1, -1], [1, 1], [-1, 1]]) { const p = c.clone().addScaledVector(u, x * s).addScaledVector(v, y * s); P.push(p.x, p.y, p.z); N.push(nrm.x, nrm.y, nrm.z); T.push(x * .5 + .5, y * .5 + .5); C.push(K.c[0] * ao * j * (1 + .25 * (r() - .5)), K.c[1] * ao * j, K.c[2] * ao * j); }
    I.push(o, o + 1, o + 2, o, o + 2, o + 3);
  }
  const g = new THREE.BufferGeometry(); g.setAttribute('position', new THREE.Float32BufferAttribute(P, 3)); g.setAttribute('normal', new THREE.Float32BufferAttribute(N, 3)); g.setAttribute('uv', new THREE.Float32BufferAttribute(T, 2)); g.setAttribute('color', new THREE.Float32BufferAttribute(C, 3)); g.setIndex(I); return g;
}
const EL = [.1, .95];           // kijkhoogtes in de atlas (radialen)
const AZ = 8, PX = 256;
export class Trees {
  constructor(scene, heights, gl) {
    this.s = scene; this.h = heights; this.cells = new Map(); this.R = 1500; this.NEAR = 110; this.busy = 0; this.f = 0; this.count = 0;
    this.lt = [leafTex(5, false), leafTex(9, true)]; this.near = []; this.last = new THREE.Vector3(1e9, 0, 0);
    KIND.forEach((K, i) => { const geo = treeGeo(K, 31 + i * 17), cap = 900;
      const m = patch(new THREE.MeshLambertMaterial({ side: THREE.DoubleSide, vertexColors: true, alphaTest: .42 }), 'boom', { uniforms: { uLeaf: { value: this.lt[K.needle ? 1 : 0] } },
        vHead: 'varying vec2 vT;varying vec3 vWn;uniform float uTime;', vBody: 'vT=uv;{mat3 im=mat3(instanceMatrix);vWn=normalize(im*normal);float sw=uv.x<0.?0.:position.y*position.y;vec3 ip=instanceMatrix[3].xyz;transformed.xz+=vec2(sin(uTime*1.3+ip.x*.3+position.y*3.),cos(uTime*1.1+ip.z*.3+position.x*5.))*.006*sw;}',
        fHead: 'varying vec2 vT;varying vec3 vWn;uniform sampler2D uLeaf;', fColor: 'if(vT.x>=0.){vec4 L=texture2D(uLeaf,vT);diffuseColor.a=L.a;diffuseColor.rgb*=L.rgb*1.5;}',
        fNormal: 'normal=normalize((viewMatrix*vec4(normalize(vWn+uSunDir*.35),0.)).xyz);', fEmis: 'totalEmissiveRadiance+=diffuseColor.rgb*(uSkyTop*.5+uSunCol*.16)*(1.-uNight);if(vT.x>=0.)totalEmissiveRadiance+=diffuseColor.rgb*uSunCol*.22*pow(max(dot(normalize(vViewPosition),normalize((viewMatrix*vec4(-uSunDir,0.)).xyz)),0.),2.)*(1.-uNight);' });
      const me = new THREE.InstancedMesh(geo, m, cap); me.count = 0; me.frustumCulled = false; me.castShadow = true; me.receiveShadow = true; me.instanceColor = new THREE.InstancedBufferAttribute(new Float32Array(cap * 3).fill(1), 3);
      me.customDepthMaterial = new THREE.MeshDepthMaterial({ depthPacking: THREE.RGBADepthPacking, side: THREE.DoubleSide, map: this.lt[K.needle ? 1 : 0], alphaTest: .42 });
      this.s.add(me); this.near.push(me); });
    this.bake(gl);
    const Q = new THREE.PlaneGeometry(1, 1); this.quad = Q;
    this.im = patch(new THREE.MeshLambertMaterial({ alphaTest: .35 }), 'plaatje', { uniforms: { uCol: { value: this.rtC.texture }, uNrm: { value: this.rtN.texture } },
      vHead: `attribute vec4 iP;attribute vec4 iS;varying vec2 vT;varying vec3 vTint;varying vec2 vRot;uniform vec3 uCam;uniform float uNear;`,
      vBody: `{ vec3 base=iP.xyz;float h=iP.w,rad=iS.x,rot=iS.y,kind=iS.z;vec3 wb=(modelMatrix*vec4(base,1.)).xyz;vec3 c=wb+vec3(0.,h*.5,0.);vec3 d=uCam-c;float L=length(d);d/=L;
        float el=asin(clamp(d.y,-1.,1.));float row=el>.5?1.:0.;float e0=row>.5?${EL[1]}:${EL[0]};
        float az=atan(d.x,d.z)-rot;float col=mod(floor(az/6.283185*${AZ}.+.5),${AZ}.);
        vec3 r=normalize(cross(vec3(0.,1.,0.),d));vec3 u=cross(d,r);
        float s=L<uNear?0.:1.;float hh=.5*(h*cos(e0)+2.*rad*sin(e0))*1.08,hw=rad*1.32;
        transformed=base+vec3(0.,h*.5,0.)+(r*uv0q(uv).x*hw+u*uv0q(uv).y*hh)*s;
        vT=vec2((col+uv.x)/${AZ}.,(kind*2.+row+uv.y)/${KIND.length * 2}.);vTint=vec3(iS.w);float ra=rot+col*6.283185/${AZ}.;vRot=vec2(cos(rot),sin(rot)); }`,
      fHead: 'varying vec2 vT;varying vec3 vTint;varying vec2 vRot;uniform sampler2D uCol,uNrm;',
      fColor: 'vec4 L=texture2D(uCol,vT);diffuseColor.a=L.a;diffuseColor.rgb=L.rgb/max(L.a,.05)*vTint;',
      fNormal: 'vec3 tn=texture2D(uNrm,vT).xyz*2.-1.;tn=vec3(tn.x*vRot.x+tn.z*vRot.y,tn.y,-tn.x*vRot.y+tn.z*vRot.x);normal=normalize((viewMatrix*vec4(normalize(tn+uSunDir*.35),0.)).xyz);', fEmis: 'totalEmissiveRadiance+=diffuseColor.rgb*(uSkyTop*.5+uSunCol*.16)*(1.-uNight);' });
    const f0 = this.im.onBeforeCompile; this.im.onBeforeCompile = s => { f0(s); s.vertexShader = s.vertexShader.replace('attribute vec4 iP;', 'vec2 uv0q(vec2 u){return u*2.-1.;}\nattribute vec4 iP;'); };
  }
  bake(gl) {
    const W = PX * AZ, H = PX * KIND.length * 2, mk = () => new THREE.WebGLRenderTarget(W, H, { generateMipmaps: true, minFilter: THREE.LinearMipmapLinearFilter, magFilter: THREE.LinearFilter, samples: 4 });
    this.rtC = mk(); this.rtN = mk(); this.rtC.texture.anisotropy = 2; const sc = new THREE.Scene(), cam = new THREE.OrthographicCamera(-1, 1, 1, -1, -5, 5);
    const old = gl.getRenderTarget(), cc = gl.getClearColor(new THREE.Color()), ca = gl.getClearAlpha(), ac = gl.autoClear, tm = gl.toneMapping; gl.autoClear = false; gl.toneMapping = THREE.NoToneMapping;
    for (const [rt, mode] of [[this.rtC, 0], [this.rtN, 1]]) {
      gl.setRenderTarget(rt); gl.setClearColor(mode ? 0x80ff80 : 0x000000, 0); rt.viewport.set(0, 0, W, H); rt.scissorTest = false; gl.setRenderTarget(rt); gl.clear();
      KIND.forEach((K, i) => {
        const m = new THREE.ShaderMaterial({ side: THREE.DoubleSide, uniforms: { t: { value: this.lt[K.needle ? 1 : 0] } }, vertexShader: 'attribute vec3 color;varying vec2 a;varying vec3 c,n;void main(){a=uv;c=color;n=normal;gl_Position=projectionMatrix*modelViewMatrix*vec4(position,1.);}',
          fragmentShader: `uniform sampler2D t;varying vec2 a;varying vec3 c,n;void main(){vec4 L=a.x<0.?vec4(.667,.667,.667,1.):texture2D(t,a);if(L.a<.42)discard;gl_FragColor=${mode ? 'vec4(normalize(n)*.5+.5,1.)' : 'vec4(c*L.rgb*1.5,1.)'};}` });
        const me = new THREE.Mesh(this.near[i].geometry, m); me.frustumCulled = false; sc.add(me);
        for (let e = 0; e < 2; e++) for (let a = 0; a < AZ; a++) {
          const el = EL[e], az = a / AZ * 6.283185, hw = K.r * 1.32, hh = .5 * (Math.cos(el) + 2 * K.r * Math.sin(el)) * 1.08;
          cam.left = -hw; cam.right = hw; cam.top = hh; cam.bottom = -hh; cam.updateProjectionMatrix(); cam.position.set(Math.sin(az) * Math.cos(el), .5 + Math.sin(el), Math.cos(az) * Math.cos(el)); cam.lookAt(0, .5, 0); cam.updateMatrixWorld();
          rt.viewport.set(a * PX, (i * 2 + e) * PX, PX, PX); rt.scissor.copy(rt.viewport); rt.scissorTest = true; gl.setRenderTarget(rt); gl.render(sc, cam);
        }
        sc.remove(me); m.dispose();
      });
      rt.viewport.set(0, 0, W, H); rt.scissorTest = false;
    }
    gl.setRenderTarget(old); gl.setClearColor(cc, ca); gl.autoClear = ac; gl.toneMapping = tm;
  }
  async load(k, c, r) {
    const e = { c, r, n: 0 }; this.cells.set(k, e); this.busy++;
    try {
      const [b] = await Promise.all([fetch(`/api/objects/${c}/${r}`).then(q => q.ok ? q.arrayBuffer() : Promise.reject(q.status)), this.h.load(11, c, r).p]);
      if (this.cells.get(k) !== e) return;
      const o = 4 + new DataView(b).getUint32(0, true), T = new Uint16Array(b.slice(o)), n = T.length / 4, x0 = G.x0(11, c), z0 = G.z0(11, r);
      const iP = new Float32Array(n * 4), iS = new Float32Array(n * 4); let lo = 1e9, hi = -1e9;
      for (let i = 0; i < n; i++) {
        const x = T[i * 4] / 100, z = T[i * 4 + 1] / 100, h = T[i * 4 + 2] / 100, f = T[i * 4 + 3], R = (f & 0x3fff) / 100, q = G.hash(T[i * 4] * 31 + T[i * 4 + 1] * 7 + c), y = this.h.at(x0 + x, z0 + z);
        const kind = f & 0x8000 ? 3 : (f & 0x4000 && q > .93) ? 3 : Math.floor(q * 2.999);
        iP.set([x, y, z, h], i * 4); iS.set([Math.max(R, h * .2), q * 6.283 * 7 % 6.283, kind, .72 + .5 * G.hash(T[i * 4] * 13 + 5)], i * 4); if (y < lo) lo = y; if (y + h > hi) hi = y + h;
      }
      e.P = iP; e.S = iS; e.n = n; e.x = x0; e.z = z0; if (!n) return;
      const g = new THREE.InstancedBufferGeometry(); g.index = this.quad.index; g.setAttribute('position', this.quad.attributes.position); g.setAttribute('normal', this.quad.attributes.normal); g.setAttribute('uv', this.quad.attributes.uv);
      g.setAttribute('iP', new THREE.InstancedBufferAttribute(iP, 4)); g.setAttribute('iS', new THREE.InstancedBufferAttribute(iS, 4)); g.instanceCount = n;
      const s = G.size(11); g.boundingSphere = new THREE.Sphere(new THREE.Vector3(s / 2, (lo + hi) / 2, s / 2), Math.hypot(s * .72, (hi - lo) / 2 + 5)); g.boundingBox = new THREE.Box3(new THREE.Vector3(0, lo, 0), new THREE.Vector3(s, hi, s));
      const m = new THREE.Mesh(g, this.im); m.position.set(x0, 0, z0); m.updateMatrixWorld(); m.matrixAutoUpdate = false; e.m = m; this.s.add(m); this.last.x = 1e9;
    } catch (x) { setTimeout(() => this.cells.delete(k), 9000); } finally { this.busy--; }
  }
  update(cam) {
    const { x, y, z } = cam.position; this.f++; U.uNear.value = this.NEAR;
    if (this.f % 10 === 0) {
      const L = [], R = y - this.h.at(x, z) > 2500 ? 0 : this.R; for (let c = G.col(11, x - R); c <= G.col(11, x + R); c++) for (let r = G.row(11, z - R); r <= G.row(11, z + R); r++) { const d = Math.hypot(G.x0(11, c) + 215 - x, G.z0(11, r) + 215 - z); if (d < R + 250) L.push([d, c, r]); }
      L.sort((a, b) => a[0] - b[0]); for (const [, c, r] of L) { const k = `${c}/${r}`; if (!this.cells.has(k) && this.busy < (MANY ? 8 : this.calm ? 3 : 2)) this.load(k, c, r); }
      this.count = 0; for (const [k, e] of this.cells) { if (Math.hypot(G.x0(11, e.c) + 215 - x, G.z0(11, e.r) + 215 - z) > this.R + 900) { this.cells.delete(k); if (e.m) { this.s.remove(e.m); e.m.geometry.index = null; e.m.geometry.dispose(); } } else this.count += e.n; }
    }
    if (this.last.distanceToSquared(cam.position) > 16) this.fill(cam);
  }
  fill(cam) {
    this.last.copy(cam.position); const { x, y, z } = cam.position, N = this.NEAR + 6, M = new THREE.Matrix4(), q = new THREE.Quaternion(), up = new THREE.Vector3(0, 1, 0), p = new THREE.Vector3(), s = new THREE.Vector3(), n = [0, 0, 0, 0];
    for (const e of this.cells.values()) { if (!e.n || !e.P || x < e.x - N || x > e.x + 430 + N || z < e.z - N || z > e.z + 430 + N) continue;
      for (let i = 0; i < e.n; i++) { const X = e.P[i * 4] + e.x, Z = e.P[i * 4 + 2] + e.z, h = e.P[i * 4 + 3], Y = e.P[i * 4 + 1]; if ((X - x) ** 2 + (Z - z) ** 2 + (Y + h / 2 - y) ** 2 > N * N) continue;
        const k = e.S[i * 4 + 2], me = this.near[k]; if (n[k] >= me.instanceMatrix.count) continue; const R = e.S[i * 4] / KIND[k].r; M.compose(p.set(X, Y, Z), q.setFromAxisAngle(up, e.S[i * 4 + 1]), s.set(R, h, R)); me.setMatrixAt(n[k], M); me.instanceColor.array.fill(e.S[i * 4 + 3], n[k] * 3, n[k] * 3 + 3); n[k]++; } }
    this.near.forEach((me, k) => { me.count = n[k]; me.instanceMatrix.needsUpdate = true; me.instanceColor.needsUpdate = true; });
  }
}
