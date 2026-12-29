import { THREE, U, NOISE, Pool } from './common.js';
import { Heights, Ground } from './ground.js';
import { Buildings } from './buildings.js';
import { Trees } from './trees.js';
import { Props, Tracks } from './props.js';
import { Parked } from './parked.js';
import { Vehicles } from './vehicles.js';
import * as G from './grid.js';
const $ = i => document.getElementById(i), P = new URLSearchParams(location.search), store = { get: k => { try { return localStorage.getItem(k); } catch { return null; } }, set: (k, v) => { try { localStorage.setItem(k, v); } catch { } } };
const cv = $('c');
let gl; try { gl = new THREE.WebGLRenderer({ canvas: cv, antialias: true, powerPreference: 'high-performance' }); } catch { $('lt').textContent = 'Deze browser kan geen 3D (WebGL2) tonen.'; throw new Error('geen WebGL2'); }
gl.shadowMap.enabled = true; gl.shadowMap.type = THREE.PCFShadowMap; gl.toneMapping = THREE.ACESFilmicToneMapping; gl.toneMappingExposure = 1; gl.info.autoReset = true;
const scene = new THREE.Scene(), cam = new THREE.PerspectiveCamera(62, 1, .3, 45000); cam.rotation.order = 'YXZ'; scene.fog = new THREE.FogExp2(0xb8cbd8, .00009);
const hemi = new THREE.HemisphereLight(0xbfd6ee, 0x6a6350, 1), sun = new THREE.DirectionalLight(0xffffff, 3); sun.castShadow = true; scene.add(hemi, sun, sun.target); sun.shadow.bias = -.0004; sun.shadow.normalBias = .12;
const dome = new THREE.Mesh(new THREE.SphereGeometry(1, 32, 20), new THREE.ShaderMaterial({ side: THREE.BackSide, depthWrite: false, depthTest: false, fog: false, uniforms: { ...U }, vertexShader: 'varying vec3 d;void main(){d=position;vec4 p=projectionMatrix*vec4(mat3(viewMatrix)*position*100.,1.);gl_Position=p.xyww;}',
  fragmentShader: `varying vec3 d;uniform vec3 uSkyTop,uSkyHor,uSunDir,uSunCol;uniform float uTime,uNight;${NOISE}
  void main(){vec3 v=normalize(d);float t=pow(clamp(v.y,0.,1.),.45);vec3 c=mix(uSkyHor,uSkyTop,t);float s=max(dot(v,uSunDir),0.);c+=uSunCol*(smoothstep(.99965,.99985,s)*14.+pow(s,900.)*1.2+pow(s,28.)*.12)*(1.-uNight);
  if(v.y>.015){vec2 p=v.xz/(v.y+.12)*1.5+uTime*.0012;float n=fbm(p*1.3),m=fbm(p*3.9+7.);float a=smoothstep(.50,.82,n*.72+m*.34)*smoothstep(.015,.22,v.y);vec3 k=mix(uSkyHor*1.05,uSunCol*.55+uSkyHor*.55,smoothstep(.35,.8,m))*(1.-.92*uNight);c=mix(c,k,a*.8);
   if(uNight>.4){vec2 g=v.xz/(v.y+.3)*150.;c+=step(.9965,h21(floor(g)))*smoothstep(.4,1.,uNight)*(1.-a)*.6*smoothstep(.5,.1,length(fract(g)-.5));}}
  gl_FragColor=vec4(c,1.);\n#include <tonemapping_fragment>\n#include <colorspace_fragment>\n}` })); dome.frustumCulled = false; dome.renderOrder = -10; scene.add(dome);

const pool = new Pool(Math.min(6, Math.max(2, (navigator.hardwareConcurrency || 4) - 2))), H = new Heights(), ground = new Ground(scene, H, pool), bld = new Buildings(scene, pool), trees = new Trees(scene, H, gl), props = new Props(scene, H), tracks = new Tracks(scene, H), veh = new Vehicles(scene, H, props), parked = new Parked(scene, H);
ground.onBgt = b => { props.add(b); }; ground.onStreet = b => parked.add(b); ground.onDrop = b => { parked.drop(b); tracks.drop(b); props.drop(b); };

// ---- kwaliteit ----
const Q = [{ px: .8, sh: 1024, R: 1100, max: 5, T: 700, K: 1.5, n: 60 }, { px: 1, sh: 2048, R: 2000, max: 10, T: 1300, K: 2, n: 100 }, { px: 1.6, sh: 4096, R: 3200, max: 18, T: 2200, K: 2.6, n: 150 }];
let shR = 130; function quality(i) { const q = Q[i]; gl.setPixelRatio(Math.min(devicePixelRatio || 1, 2) * (i === 0 ? q.px : 1) > q.px ? q.px : Math.min(devicePixelRatio || 1, q.px)); sun.shadow.mapSize.set(q.sh, q.sh); sun.shadow.map?.dispose(); sun.shadow.map = null; bld.R = q.R; bld.max = q.max; trees.R = q.T; trees.NEAR = q.n; ground.K = q.K; store.set('ovt-q', i); resize(); }
function resize() { const w = innerWidth, h = innerHeight; gl.setSize(w, h, false); cam.aspect = w / h; cam.updateProjectionMatrix(); } addEventListener('resize', resize);
$('ql').value = P.get('q') ?? store.get('ovt-q') ?? 1; $('ql').onchange = e => quality(+e.target.value); quality(+$('ql').value);

// ---- plek en camera ----
const PL = [['Eindhoven', 161395, 383600, 40, 20], ['Utrecht', 136010, 455700, 60, -20], ['Amsterdam', 121700, 487950, 60, 200], ['Den Bosch', 149000, 411400, 50, 0], ['Zwolle', 202750, 501900, 50, 150], ['Rotterdam', 91900, 437500, 80, 30], ['Boxtel', 151300, 399450, 45, 0], ['Veluwe', 186500, 463500, 60, 40], ['Maastricht', 176600, 317600, 70, -60]];
let yaw = 0, pitch = -.2, walk = false, vel = new THREE.Vector3(), ride = null, view = 'buiten', ry = .5, rp = -.12, rd = 26, wantH = null;
function go(x, y, h, deg, p = -.32) { leave(); cam.position.set(x - 161420, 400, 383770 - y); wantH = h; yaw = -(deg || 0) * Math.PI / 180; pitch = p; store.set('ovt-p', [x, y].map(Math.round).join()); }
for (const [n, x, y, h, a] of PL) { const b = document.createElement('button'); b.textContent = n; b.onclick = () => go(x, y, h, a); $('places').append(b); }
const start = P.get('at')?.split(',').map(Number); start ? go(start[0], start[1], start[2] ?? 40, start[3] ?? 0, start[4] !== undefined ? start[4] * Math.PI / 180 : -.3) : go(...PL[0].slice(1));

// ---- tijd ----
let off = 0; const setT = m => { const n = new Date(), c = n.getHours() * 60 + n.getMinutes() + n.getSeconds() / 60; off = (m - c) * 60; }; if (P.get('t')) { const [h, m] = P.get('t').split(':'); setT(+h * 60 + +m); }
$('tod').oninput = e => setT(+e.target.value); $('now').onclick = () => off = 0;
const clock = () => { const d = new Date(Date.now() + off * 1000); return { d, s: d.getHours() * 3600 + d.getMinutes() * 60 + d.getSeconds() + d.getMilliseconds() / 1000 }; };
const C = (r, g, b) => new THREE.Color(r, g, b), mix = (a, b, t) => a.clone().lerp(b, Math.min(1, Math.max(0, t)));
function light(s) {
  // zonnestand voor 52 graden noord, begin mei (declinatie 16), zomertijd
  const lat = 52.1 * Math.PI / 180, dec = 16 * Math.PI / 180, ha = (s / 3600 - 13.65) * 15 * Math.PI / 180, sy = Math.sin(lat) * Math.sin(dec) + Math.cos(lat) * Math.cos(dec) * Math.cos(ha), sx = -Math.cos(dec) * Math.sin(ha), sn = Math.cos(lat) * Math.sin(dec) - Math.sin(lat) * Math.cos(dec) * Math.cos(ha);
  const day = THREE.MathUtils.smoothstep(sy, -.1, .12), low = 1 - THREE.MathUtils.smoothstep(sy, .02, .38); U.uNight.value = 1 - day; U.uSunDir.value.set(sx, sy, -sn).normalize();
  const D = U.uSunDir.value.clone(); if (sy < .03) D.set(.35, .8, .4).normalize(); if (D.y < .09) D.y = .09, D.normalize();
  U.uSunCol.value.copy(mix(C(1, .95, .86), C(1, .56, .28), low)); U.uSkyTop.value.copy(mix(C(.004, .007, .018), mix(C(.075, .21, .56), C(.10, .20, .44), low), day)); U.uSkyHor.value.copy(mix(C(.018, .022, .036), mix(C(.46, .62, .80), C(.86, .54, .36), low * .85), day));
  sun.color.copy(sy < .03 ? C(.5, .6, .9) : U.uSunCol.value); sun.intensity = sy < .03 ? .35 : 3.25 * Math.min(1, (sy - .01) / .16); hemi.intensity = .55 - .49 * day + 1.55 * day; hemi.color.copy(mix(C(.35, .42, .7), C(.70, .83, 1), day)); hemi.groundColor.copy(C(.46, .44, .38)); scene.fog.color.copy(U.uSkyHor.value); scene.userData.sun = D;
}
function shadows() {
  const D = scene.userData.sun, a = Math.max(2, cam.position.y - H.at(cam.position.x, cam.position.z)); shR = Math.min(900, Math.max(ride && view !== 'buiten' ? 90 : 110, a * 2.6)); const f = new THREE.Vector3(0, 0, -1).applyQuaternion(cam.quaternion); f.y = 0; if (f.lengthSq() > .01) f.normalize(); const c = cam.position.clone().addScaledVector(f, shR * .6); c.y -= a;
  const t = shR * 2 / sun.shadow.mapSize.x, r = new THREE.Vector3(D.z, 0, -D.x).normalize(), u = new THREE.Vector3().crossVectors(D, r); const s = Math.round(c.dot(r) / t) * t - c.dot(r), q = Math.round(c.dot(u) / t) * t - c.dot(u); c.addScaledVector(r, s).addScaledVector(u, q);
  sun.target.position.copy(c); sun.position.copy(c).addScaledVector(D, shR + 260); const k = sun.shadow.camera; if (k.right !== shR) { k.left = k.bottom = -shR; k.right = k.top = shR; k.near = 1; k.far = shR * 2.2 + 600; k.updateProjectionMatrix(); } sun.shadow.normalBias = t * .9; sun.castShadow = U.uNight.value < .7; sun.target.updateMatrixWorld();
}

// ---- bediening ----
const keys = new Set(); addEventListener('keydown', e => { if (/INPUT|SELECT/.test(e.target.tagName) && e.target.type !== 'range') return; if (e.code === 'Escape') leave(); if (e.code === 'KeyF') setWalk(!walk); if (e.code === 'KeyC' && ride) setView({ buiten: 'cabine', cabine: 'binnen', binnen: 'buiten' }[view]); keys.add(e.code); if (/Arrow|Space/.test(e.code) && e.target === cv) e.preventDefault(); }); addEventListener('keyup', e => keys.delete(e.code)); addEventListener('blur', () => keys.clear());
const ptr = new Map(); let moved = 0, pinch = 0;
// links slepen: het punt onder de muis blijft onder de muis; rechts slepen: kijken. Lopend en in een voertuig kijk je met beide.
let grabH = 0, look = false, mid = null; const ray = new THREE.Vector3();
function onGround(x, y, out) { ray.set(x / innerWidth * 2 - 1, 1 - y / innerHeight * 2, .5).applyMatrix4(cam.projectionMatrixInverse).applyQuaternion(cam.quaternion).normalize(); ray.y = Math.min(ray.y, -.12); return out.copy(cam.position).addScaledVector(ray, Math.max(1.5, cam.position.y - grabH) / -ray.y); }
const gA = new THREE.Vector3(), gB = new THREE.Vector3();
function turn(dx, dy) { const k = .0032; if (ride) { ry -= dx * k; rp = Math.max(-1.4, Math.min(1.2, rp - dy * k)); } else { yaw -= dx * k; pitch = Math.max(-1.55, Math.min(1.5, pitch - dy * k)); } }
cv.addEventListener('contextmenu', e => e.preventDefault());
cv.addEventListener('pointerdown', e => { ptr.set(e.pointerId, [e.clientX, e.clientY]); moved = ptr.size > 1 ? 99 : 0; pinch = 0; mid = null; look = e.button !== 0 || walk || !!ride; grabH = H.at(cam.position.x, cam.position.z); for (let i = 0; i < 3; i++) { onGround(e.clientX, e.clientY, gA); grabH = Math.min(cam.position.y - 1.5, H.at(gA.x, gA.z)); } cv.setPointerCapture(e.pointerId); cv.focus({ preventScroll: true }); });
cv.addEventListener('pointermove', e => {
  const p = ptr.get(e.pointerId); if (!p) return; const [x, y] = p, dx = e.clientX - x, dy = e.clientY - y; ptr.set(e.pointerId, [e.clientX, e.clientY]); moved += Math.abs(dx) + Math.abs(dy);
  if (ptr.size === 2) { const [a, b] = [...ptr.values()], d = Math.hypot(a[0] - b[0], a[1] - b[1]), m = [(a[0] + b[0]) / 2, (a[1] + b[1]) / 2]; if (pinch) { dolly((d - pinch) * -3); turn(m[0] - mid[0], m[1] - mid[1]); } pinch = d; mid = m; return; }
  if (look) return turn(dx, dy);
  onGround(x, y, gA); onGround(e.clientX, e.clientY, gB); cam.position.x += gA.x - gB.x; cam.position.z += gA.z - gB.z; vel.set(0, 0, 0);
});
const up = e => { if (ptr.delete(e.pointerId) && moved < 6 && e.type === 'pointerup' && e.button === 0) pick(e); if (ptr.size < 2) pinch = 0; }; cv.addEventListener('pointerup', up); cv.addEventListener('pointercancel', up); cv.addEventListener('wheel', e => { e.preventDefault(); dolly(e.deltaY); }, { passive: false });
function dolly(d) { if (ride) { rd = Math.max(8, Math.min(220, rd * Math.exp(d * .001))); return; } const a = Math.max(3, cam.position.y - H.at(cam.position.x, cam.position.z)); cam.position.addScaledVector(new THREE.Vector3(0, 0, -1).applyQuaternion(cam.quaternion), -d * a * .0018); wantH = null; }
function pick(e) { let best = null, bd = 60; const v = new THREE.Vector3(); for (const q of veh.list || []) for (const c of q.cars || []) { v.copy(c.p); v.y += 1.8; v.project(cam); if (v.z > 1) continue; const d = Math.hypot((v.x + 1) / 2 * innerWidth - e.clientX, (1 - v.y) / 2 * innerHeight - e.clientY) + q.dist * .01; if (d < bd) { bd = d; best = q; } } if (best) board(best); }
function setWalk(w) { walk = w; wantH = null; $('walk').setAttribute('aria-pressed', w); if (w) { leave(); const p = cam.position, g = H.at(p.x, p.z); if (p.y - g > 12) { p.y = g + 1.7; pitch = -.05; } } } $('walk').onclick = () => setWalk(!walk);
function board(v) { ride = v; walk = false; $('walk').setAttribute('aria-pressed', false); $('ride').hidden = false; setView(view); } function leave() { if (!ride) return; ride = null; $('ride').hidden = true; yaw = Math.atan2(cam.matrixWorld.elements[8], cam.matrixWorld.elements[10]); pitch = -.15; } $('off').onclick = leave;
function setView(v) { view = v; if (v === 'buiten') { ry = .5; rp = -.3; rd = ride?.train ? 34 : 24; } else { ry = v === 'binnen' ? (ride?.train ? Math.PI * .9 : -.55) : 0; rp = 0; } document.querySelectorAll('[data-v]').forEach(b => b.classList.toggle('on', b.dataset.v === v)); } document.querySelectorAll('[data-v]').forEach(b => b.onclick = () => setView(b.dataset.v));
$('help').onclick = () => $('hd').showModal();
// zoeken bij PDOK
let sT; $('q').oninput = () => { clearTimeout(sT); sT = setTimeout(async () => { const t = $('q').value.trim(); if (t.length < 2) { $('res').hidden = true; return; } try { const j = await (await fetch('https://api.pdok.nl/bzk/locatieserver/search/v3_1/free?rows=6&fl=weergavenaam,centroide_rd,type&q=' + encodeURIComponent(t))).json(); $('res').replaceChildren(...j.response.docs.map(d => { const li = document.createElement('li'), b = document.createElement('button'); b.type = 'button'; b.textContent = d.weergavenaam; const [x, y] = d.centroide_rd.match(/[\d.]+/g).map(Number); b.onclick = () => { $('res').hidden = true; go(x, y - 90, 70, 0); }; li.append(b); return li; })); $('res').hidden = false; } catch { $('res').hidden = true; } }, 250); }; $('find').onsubmit = e => { e.preventDefault(); $('res').querySelector('button')?.click(); };

const hm = s => { s = ((s % 86400) + 86400) % 86400; return `${String(s / 3600 | 0).padStart(2, '0')}:${String((s % 3600) / 60 | 0).padStart(2, '0')}`; };
function panel(s) {
  const L = (veh.list || []).filter(v => v.st && v.dist < 4500).slice(0, 14); $('cnt').textContent = veh.act?.length ? `${veh.act.length} onderweg` : ''; const ul = $('list');
  while (ul.children.length < L.length) { const li = document.createElement('li'), b = document.createElement('button'); b.append(...['b', 'span', 'small'].map(t => document.createElement(t))); b.onclick = () => b.v && board(b.v); li.append(b); ul.append(li); } while (ul.children.length > Math.max(1, L.length)) ul.lastChild.remove();
  if (!L.length) { ul.textContent = veh.net ? 'Hier rijdt nu niets van ons.' : 'Dienstregeling laden…'; return; } if (!ul.firstElementChild) return panel(s); if (ul.firstChild.nodeType === 3) { ul.textContent = ''; return panel(s); }
  L.forEach((v, i) => { const b = ul.children[i].firstChild; b.v = v; const [n, d, m] = b.children; n.textContent = v.train ? v.num : v.kind === 'Tram' ? 'T' + v.num : v.num.split(' ')[0]; d.textContent = v.dest; m.textContent = v.dist < 1000 ? Math.round(v.dist / 10) * 10 + ' m' : (v.dist / 1000).toFixed(1) + ' km'; b.title = `${v.kind} ${v.num} naar ${v.dest}`; });
}
const sm = new THREE.Vector3(), tgt = new THREE.Vector3(), fw = new THREE.Vector3(), rt = new THREE.Vector3(); let last = performance.now(), fr = 0, ft = last, t0 = last, tp = 0, shown = false;
function frame(now) {
  requestAnimationFrame(frame); const dt = Math.min(.1, (now - last) / 1000); last = now; const c = clock(); U.uTime.value = now / 1000; light(c.s);
  veh.update(cam, c.s, c.d.getDay(), ride, dt);
  if (ride && (!veh.byId.has(ride.id) || !ride.st)) leave();
  if (ride && ride.cars?.length) {
    const q = ride.cars[0], z1 = q.c ? q.c.z1 : q.L / 2, mid = ride.cars[ride.cars.length >> 1]; const h = Math.atan2(q.Z.x, q.Z.z);
    if (view === 'buiten') { tgt.copy(q.p).addScaledVector(q.Z, -Math.min(q.L, 10) * .2); tgt.y += 2; const a = h + Math.PI + ry, d = rd, e = Math.max(.03, -rp + .1); cam.position.set(tgt.x + Math.sin(a) * Math.cos(e) * d, tgt.y + Math.sin(e) * d, tgt.z + Math.cos(a) * Math.cos(e) * d); cam.position.y = Math.max(cam.position.y, H.at(cam.position.x, cam.position.z) + 1.5); cam.lookAt(tgt); }
    else { const k = view === 'cabine' ? q : mid, tr = !!ride.train; cam.position.copy(k.p).addScaledVector(k.Y, view === 'cabine' ? (tr ? 2.75 : 2.05) : (tr ? 2.35 : (k.c?.floor ?? .36) + 1.62)); if (view === 'cabine') cam.position.addScaledVector(q.Z, z1 - (tr ? .15 : .5)); else cam.position.addScaledVector(k.X, tr ? .35 : 0).addScaledVector(k.Z, tr ? -1 : -1.4); cam.rotation.set(rp + Math.asin(k.Z.y), Math.atan2(k.Z.x, k.Z.z) + Math.PI + ry, 0); }
  } else {
    cam.rotation.set(pitch, yaw, 0); const gy = H.at(cam.position.x, cam.position.z), alt = cam.position.y - gy; if (wantH !== null) { if (H.m.size && H.at(cam.position.x, cam.position.z) !== undefined) cam.position.y = gy + wantH; }
    const sp = (walk ? 4.5 : Math.max(8, Math.min(1500, alt * .9))) * (keys.has('ShiftLeft') || keys.has('ShiftRight') ? 4 : 1); fw.set(-Math.sin(yaw), 0, -Math.cos(yaw)); rt.set(-fw.z, 0, fw.x); const k = (...a) => a.some(x => keys.has(x)) ? 1 : 0; tgt.set(0, 0, 0).addScaledVector(fw, k('KeyW', 'ArrowUp') - k('KeyS', 'ArrowDown')).addScaledVector(rt, k('KeyD', 'ArrowRight') - k('KeyA', 'ArrowLeft')); if (tgt.lengthSq()) tgt.normalize(); tgt.y = walk ? 0 : k('KeyE', 'Space') - k('KeyQ'); if (tgt.lengthSq()) { if (tgt.y) wantH = null; } vel.lerp(tgt.multiplyScalar(sp), 1 - Math.exp(-dt * 8)); cam.position.addScaledVector(vel, dt);
    const g2 = H.at(cam.position.x, cam.position.z); if (walk) { const y = props.roadY(cam.position.x, cam.position.z, cam.position.y - 1.7) + 1.7; cam.position.y += (y - cam.position.y) * Math.min(1, dt * 9); } else if (cam.position.y < g2 + 1.2) cam.position.y = g2 + 1.2;
  }
  cam.updateMatrixWorld(); U.uCam.value.copy(cam.position); U.uIn.value = ride && view !== 'buiten' ? 1 : 0; const alt = Math.max(1, cam.position.y - H.at(cam.position.x, cam.position.z)); const nr = Math.min(6, Math.max(.12, ride && view !== 'buiten' ? .08 : alt * .05)); if (Math.abs(cam.near - nr) > nr * .2) { cam.near = nr; cam.updateProjectionMatrix(); } scene.fog.density = .00011 / (1 + alt / 900);
  ground.update(cam); trees.calm = ground.todo < 200; bld.update(cam); trees.update(cam); props.update(cam); parked.update(cam); tracks.update(cam, ground.bgt); shadows(); gl.render(scene, cam);
  fr++; if (now - tp > 500) { tp = now; const f = Math.round(fr / Math.max(.001, (now - ft) / 1000)); fr = 0; ft = now; $('fps').textContent = `${f} b/s`; $('clk').textContent = hm(c.s); if (document.activeElement !== $('tod')) $('tod').value = c.s / 60 | 0; panel(c.s);
    if (ride) { const n = veh.next(ride); $('rt').textContent = `${ride.kind} ${ride.num} naar ${ride.dest}`; $('rs').textContent = n ? `${ride.st.at && n.dep ? 'Vertrek' : 'Volgende halte'}: ${n.n}${n.spoor > 0 ? ', spoor ' + n.spoor : ''} om ${hm(n.t)} · ${Math.round(ride.st.v * 3.6)} km/u` : 'Eindpunt'; }
    if (!shown) { const a = ground.shown > 8 ? 1 : ground.shown / 8, b = bld.idx ? (bld.on ? 1 : .3) : 0, p = (a + b) / 2; $('lb').style.width = p * 100 + '%'; $('lt').textContent = a < 1 ? 'Luchtfoto en hoogte laden…' : 'Gebouwen laden…'; if (p >= 1 || now - t0 > 25000) { shown = true; $('load').classList.add('off'); } } }
}
requestAnimationFrame(frame);
window.OV = { parked, cam, veh, ground, bld, trees, props, tracks, H, gl, scene, U, go, board, setView, get ride() { return ride; }, stats: () => ({ tris: gl.info.render.triangles, calls: gl.info.render.calls, ground: ground.shown, bld: bld.on, need: bld.need, trees: trees.count, bgt: [...ground.bgt.values()].filter(b => b.tex).length, q: ground.todo + ground.busy, rest: ground.q.length, str: [...ground.bgt.values()].filter(b => b.str).length, cars: parked.count, act: veh.act?.length, near: veh.nearN, prog: gl.info.programs.length }) };
