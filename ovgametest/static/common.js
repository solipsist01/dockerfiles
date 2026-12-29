import * as THREE from './vendor/three.module.js';
export { THREE };
// gedeelde waarden voor alle eigen shaders
export const U = { uTime: { value: 0 }, uNight: { value: 0 }, uSunDir: { value: new THREE.Vector3(.4, .8, .3) }, uSkyTop: { value: new THREE.Color(.2, .4, .8) }, uSkyHor: { value: new THREE.Color(.7, .8, .9) }, uSunCol: { value: new THREE.Color(1, 1, 1) }, uCam: { value: new THREE.Vector3() }, uNear: { value: 130 }, uIn: { value: 0 } };
// via HTTP/2 kan er veel tegelijk; met HTTP/1.1 (zes verbindingen) mogen zware verzoeken de snelle niet ophouden
export const MANY = /^h[23]/.test(performance.getEntriesByType('navigation')[0]?.nextHopProtocol || '');
export const NOISE = `
float h11(float n){return fract(sin(n*127.1)*43758.5453);}
float h21(vec2 p){vec3 q=fract(vec3(p.xyx)*.1031);q+=dot(q,q.yzx+33.33);return fract((q.x+q.y)*q.z);}
vec2 h22(vec2 p){vec3 q=fract(vec3(p.xyx)*vec3(.1031,.1030,.0973));q+=dot(q,q.yzx+33.33);return fract((q.xx+q.yz)*q.zy);}
float vn(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),mix(h21(i+vec2(0,1)),h21(i+vec2(1,1)),f.x),f.y);}
float fbm(vec2 p){float a=0.,w=.5;for(int i=0;i<4;i++){a+=w*vn(p);p=p*2.03+17.1;w*=.5;}return a/.94;}
`;
export const SKYFN = `
uniform vec3 uSkyTop,uSkyHor,uSunDir,uSunCol;
vec3 skyAt(vec3 d){float t=pow(clamp(d.y,0.,1.),.45);return mix(uSkyHor,uSkyTop,t);}
`;
// alle materialen gaan langs dezelfde weg: three-belichting (schaduw, mist) met een eigen kleurfunctie
export function patch(mat, key, { uniforms = {}, vHead = '', vBody = '', fHead = '', fColor = '', fNormal = '', fEmis = '', fEnd = '' }) {
  mat.customProgramCacheKey = () => key;
  mat.onBeforeCompile = s => {
    Object.assign(s.uniforms, U, uniforms);
    s.vertexShader = s.vertexShader.replace('#include <common>', '#include <common>\n' + vHead).replace('#include <begin_vertex>', '#include <begin_vertex>\n' + vBody);
    s.fragmentShader = s.fragmentShader.replace('#include <common>', '#include <common>\nuniform float uTime,uNight;uniform vec3 uCam;\n' + NOISE + SKYFN + fHead)
      .replace('#include <color_fragment>', '#include <color_fragment>\n' + fColor)
      .replace('#include <normal_fragment_maps>', '#include <normal_fragment_maps>\n' + fNormal)
      .replace('#include <emissivemap_fragment>', '#include <emissivemap_fragment>\n' + fEmis)
      .replace('#include <opaque_fragment>', fEnd + '\n#include <opaque_fragment>');
  };
  return mat;
}
export class Pool {
  constructor(n) { this.w = []; this.q = []; this.cb = new Map(); this.id = 0;
    for (let i = 0; i < n; i++) { const w = new Worker(new URL('./worker.js', import.meta.url), { type: 'module' }); w.busy = 0; w.onmessage = e => { w.busy--; const c = this.cb.get(e.data.id); this.cb.delete(e.data.id); e.data.err ? c[1](new Error(e.data.err)) : c[0](e.data.ok); this.next(); }; this.w.push(w); } }
  run(job, args, prio = 0) { return new Promise((a, b) => { this.q.push([prio, job, args, a, b]); this.next(); }); }
  next() { while (this.q.length) { const w = this.w.reduce((a, b) => b.busy < a.busy ? b : a); if (w.busy >= 2) return; this.q.sort((a, b) => b[0] - a[0]); const [, job, args, a, b] = this.q.pop(); const id = ++this.id; this.cb.set(id, [a, b]); w.busy++; w.postMessage({ id, job, args }); } }
}
