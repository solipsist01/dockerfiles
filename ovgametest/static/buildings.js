import { THREE, U, patch } from './common.js';
const VH = `attribute vec4 aA;attribute vec4 aB;attribute vec3 aC;attribute float aT;attribute vec2 aP;varying vec2 vP;varying vec4 vA;varying vec3 vC,vWp,vL,vNw;flat varying vec4 vB;flat varying float vT;`;
const FH = `varying vec2 vP;varying vec4 vA;varying vec3 vC,vWp,vL,vNw;flat varying vec4 vB;flat varying float vT;uniform sampler2D uPhoto;uniform float uW;
vec3 gEm=vec3(0.);vec3 gBump=vec3(0.);
float gF=.01;
float bx(float x,float a,float b){float f=gF;return smoothstep(a-f,a+f,x)*(1.-smoothstep(b-f,b+f,x));}
float line(float x,float w){float f=fwidth(x),d=min(fract(x),1.-fract(x));return mix(1.-smoothstep(w-f,w+f,d),2.*w,smoothstep(.3,1.,f));}
vec3 brick(vec3 b,vec2 p,float dist){
  if(dist>70.)return b;vec2 q=p/vec2(.22,.0625);q.x+=.5*mod(floor(q.y),2.);float f=max(fwidth(q.x),fwidth(q.y));float k=1.-smoothstep(.35,.9,f);
  float j=max(line(q.x,.03),line(q.y,.09));float t=h21(floor(q));return mix(b,mix(b*(.72+.5*t),vec3(.42,.40,.37),j*.8),k*.8);}
vec3 wallBase(float st,float s,float s2,vec3 rc){
  vec3 c;
  if(st<.5){c=s<.45?vec3(.22,.105,.075):s<.7?vec3(.165,.085,.066):s<.85?vec3(.33,.20,.12):vec3(.62,.59,.53);}
  else if(st<1.5){c=s<.35?vec3(.33,.18,.11):s<.6?vec3(.40,.28,.18):s<.8?vec3(.25,.12,.085):vec3(.46,.38,.28);}
  else if(st<2.5){c=s<.3?vec3(.22,.10,.075):s<.5?vec3(.13,.115,.11):s<.72?vec3(.43,.34,.25):s<.88?vec3(.58,.55,.50):vec3(.30,.17,.12);}
  else if(st<3.5){c=s<.3?vec3(.42,.42,.41):s<.5?vec3(.20,.21,.23):s<.75?vec3(.36,.29,.23):vec3(.55,.54,.52);}
  else{c=s<.35?vec3(.40,.42,.43):s<.55?vec3(.24,.27,.31):s<.8?vec3(.50,.49,.46):vec3(.30,.17,.13);}
  return c*(.9+.2*s2);}
`;
const FC = `
{ float dist=distance(vWp,uCam);vec3 V=normalize(uCam-vWp);float st=vB.x*255.,s=vB.y,s2=vB.z;vec3 col;
  vec2 p=vec2(vA.x,vA.y-10.);float w=vA.z,e=vA.w;gF=clamp(max(fwidth(p.x),fwidth(p.y)),.0005,1.2)*.75;
  if(vT<.5){ // gevel
    col=wallBase(st,s,s2,vC);
    if(st>4.5){ col=vec3(.42,.5,.5);float g=line(p.x/1.6,.03)+line(p.y/1.1,.03);col=mix(col,vec3(.8),clamp(g,0.,1.));gEm+=skyAt(reflect(-V,vNw))*.18;gEm+=vec3(1.,.62,.3)*uNight*.35*step(.8,s2);}
    else if(st>3.5){ // hal: damwandprofiel, strook ramen
      float r=line(p.x/.3,.18);col*=1.-.18*r*(1.-smoothstep(40.,140.,dist));
      float bay=5.4;float n=floor(p.x/bay);vec2 q=vec2(fract(p.x/bay)*bay,p.y);
      float strip=w>5.?bx(q.y,e-1.9,e-.9)*bx(q.x,.35,5.05)*step(4.,e)*step(.45,h21(vec2(n,s2*91.))):0.;
      float door=w>7.?bx(q.x,.9,4.5)*(1.-step(min(4.2,e-1.),p.y))*step(0.,p.y)*step(.72,h21(vec2(n,s2*37.))):0.;
      col=mix(col,vec3(.55,.56,.57)*(.85+.15*line(p.y/.5,.08)),door);
      col=mix(col,vec3(.02,.03,.04),strip);gEm+=skyAt(reflect(-V,vNw))*strip*.25;gEm+=strip*uNight*vec3(1.,.85,.6)*.7*step(.5,h21(vec2(n,3.)));
      col*=mix(.75,1.,smoothstep(0.,.5,p.y));
    } else {
      if(st<2.5)col=s>.85&&st<.5?col*(.93+.1*vn(p*3.)):brick(col,p,dist);else{float pl=line(p.x/1.8,.012)+line(p.y/(e/max(1.,floor(e/3.3+.5))),.008);col*=1.-.25*clamp(pl,0.,1.);}
      col*=.9+.16*fbm(p*.45+s2*40.);
      bool lone=vB.w*255.>.5; // hoger muurdeel (dakkapel, opbouw)
      float fh=st>2.5?3.4:st<.5?3.15:2.8;float nf=max(1.,floor((e+.35)/fh));fh=max(2.3,(e-.15)/nf);
      float bay=st>2.5?1.9:st<.5?1.75+.5*s2:2.55+.6*s2;float nb=floor((w-.5)/bay);
      if(nb>=1.&&e>2.1){
        float cw=(w-.4)/nb;vec2 g=vec2((p.x-.2)/cw,p.y/fh);vec2 id=floor(g);vec2 q=vec2((fract(g.x)-.5)*cw,fract(g.y)*fh);
        bool in_=id.x>=0.&&id.x<nb&&id.y>=0.&&id.y<nf&&p.y>0.;float r=h21(id+vec2(s2*511.,s*77.));bool ground=id.y<.5&&!lone;
        float ww=st>2.5?cw*.41:st<.5?.48+.1*s:min(cw*.36,.62+.5*step(.45,r)*step(.3,s));float y0=st>2.5?.75:st<.5?.62:.85,y1=fh-(st>2.5?.55:.42);
        bool door=ground&&st<2.5&&(nb<2.5?id.x<.5:mod(id.x+floor(s2*3.),3.)<.5)&&w<60.;
        if(ground&&st<1.5&&!door){y0=.55;ww=min(cw*.42,ww*1.35);}
        if(door){ww=.47;y0=.02;y1=min(2.35,fh-.3);}
        if(st>.5&&st<2.5&&!door&&!ground&&r>.93)ww=0.;
        if(in_&&ww>0.){
          float f=max(fwidth(q.x),fwidth(q.y));float fr=st>2.5?.05:.075;
          float outer=bx(q.x,-ww-fr,ww+fr)*bx(q.y,y0-fr,y1+fr),inner=bx(q.x,-ww,ww)*bx(q.y,y0,y1);
          vec3 frame=st>2.5?vec3(.08,.085,.09):s2<.72?vec3(.72,.71,.68):s2<.86?vec3(.05,.11,.08):vec3(.10,.10,.115);
          float sill=bx(q.x,-ww-.14,ww+.14)*bx(q.y,y0-fr-.09,y0-fr);col=mix(col,vec3(.33,.32,.30),sill*(door?0.:.9));
          if(st<.5&&!door)col=mix(col,vec3(.50,.46,.40),bx(q.x,-ww-.1,ww+.1)*bx(q.y,y1+fr,y1+fr+.16)*.8);
          col=mix(col,frame,outer);
          float mull=0.;if(!door&&ww>.55)mull=bx(q.x,-.03,.03);if(st<1.5&&!door&&y1-y0>1.1)mull=max(mull,bx(q.y,y1-.45,y1-.39));
          vec3 R=reflect(-V,vNw);float F=.06+.94*pow(1.-max(dot(vNw,V),0.),5.);
          // diepte in de kamer: gordijnen, vensterbank en een achterwand die meeschuift
          vec3 T=normalize(vec3(vNw.z,0.,-vNw.x));vec2 par=vec2(dot(-V,T),-V.y)/max(.25,dot(V,vNw));vec2 rm=q+par*.9;
          float cur=max(step(ww*(.62+.3*r),abs(rm.x)),step(.55,h21(id+9.))*step(y1-.35-.6*r,rm.y));vec3 room=mix(vec3(.035,.033,.03),vec3(.33,.31,.28)*(.6+.4*h21(id+5.)),cur*.6);
          float lit=step(st>2.5?.62:.5,fract(r*7.3+floor(uTime/900.)*.137*step(.5,r)));
          if(door){ vec3 dc=s2<.3?vec3(.05,.09,.06):s2<.55?vec3(.10,.03,.03):s2<.8?vec3(.055,.07,.11):vec3(.45,.43,.40);float gw=bx(q.x,-.27,.27)*bx(q.y,1.25,2.05);col=mix(col,mix(dc,vec3(.03),gw),inner);gEm+=inner*gw*(skyAt(R)*F+uNight*vec3(1.,.72,.42)*.6*lit);}
          else{float gl=inner*(1.-mull);col=mix(col,room,gl);vec3 sk=mix(skyAt(vec3(R.x,abs(R.y),R.z)),uSkyHor,.6);gEm+=gl*(sk*(F+.07)*(.7+.6*vn(vWp.xz*.13+vWp.y*.2))+uNight*lit*mix(vec3(1.,.58,.25),vec3(.95,.82,.62),st>2.5?.75:h21(id+2.))*(.22+.4*cur)*(.5+.7*h21(id+7.)));}
        }
      }
      col*=mix(.72,1.,smoothstep(-.1,.45,p.y)); // plint
    }
    gEm+=col*vec3(1.,.72,.42)*uNight*.32*exp(-max(p.y,0.)/4.5); // straatlicht op de gevel
  } else {
    vec3 ph=texture2D(uPhoto,vP).rgb,avg=pow(vC,vec3(2.2));
    if(vT<1.5){ // schuin dak: pannen
      float near=1.-smoothstep(60.,240.,dist);vec3 b=mix(ph,avg,.55*near);b=mix(b,dot(b,vec3(.333))*vec3(1.),0.);
      vec2 q=vec2(p.x/.30,p.y/.34);float f=max(fwidth(q.x),fwidth(q.y)),k=near*(1.-smoothstep(.3,.9,f));
      float rowS=fract(q.y),wave=.5+.5*cos(6.2832*q.x);float sh=mix(1.,.55+.45*smoothstep(0.,.22,rowS),k)*mix(1.,.74+.36*wave,k);
      col=b*sh*(1.+k*(h21(floor(q))-.5)*.28)*(.92+.16*fbm(p*.8));
      // zonnepanelen: donkerblauwe plekken in de foto, per paneel beslist
      vec2 pn=vec2(p.x/1.02,p.y/1.68);vec2 ci=floor(pn);vec2 dq=(ci+.5-pn)*vec2(1.02,1.68);vec3 T=normalize(vec3(vNw.z,0.,-vNw.x)+1e-5),S=cross(vNw,T);S*=sign(S.y+1e-6);
      vec3 o=T*dq.x+S*dq.y;vec3 c=textureLod(uPhoto,vP+o.xz/uW,0.).rgb;float lum=dot(c,vec3(.333)),al=dot(avg,vec3(.333));
      vec3 c2=textureLod(uPhoto,vP+(o+T*1.02).xz/uW,0.).rgb,c3=textureLod(uPhoto,vP+(o-T*1.02).xz/uW,0.).rgb;float l2=max(dot(c2,vec3(.333)),dot(c3,vec3(.333)));
      bool pan=al>.05&&lum<al*.5&&l2<al*.62&&c.b>c.r*1.06&&w>3.&&ci.x>=0.;
      if(pan&&near>.02){vec2 g=fract(pn);float fr=max(step(g.x,.03)+step(.97,g.x),step(g.y,.018)+step(.982,g.y));float ce=max(line(pn.x*6.,.03),line(pn.y*10.,.03));vec3 pc=mix(mix(vec3(.008,.012,.03),vec3(.03,.04,.07),ce*.5),vec3(.25),clamp(fr,0.,1.));col=mix(col,pc,near);vec3 R=reflect(-V,vNw);gEm+=near*skyAt(vec3(R.x,abs(R.y),R.z))*(.05+.6*pow(1.-max(dot(vNw,V),0.),4.));}
      if(st>4.5){col=vec3(.35,.44,.45);col=mix(col,vec3(.75),clamp(line(p.x/1.6,.03)+line(p.y/1.1,.03),0.,1.));gEm+=skyAt(reflect(-V,vNw))*.25;}
    } else { // plat dak: grind of bitumen
      float near=1.-smoothstep(50.,260.,dist);float g=step(.45,s2);
      vec3 b=mix(ph,avg,.35*near);float n=mix(.5,h21(floor(vL.xz*30.)),1.-smoothstep(.3,1.,fwidth(vL.x)*30.));
      col=b*mix(1.,mix(.92+.12*fbm(vL.xz*.7)-.12*line(vL.x,.012),.72+.5*n,g),near);
      if(st>4.5)col=vec3(.4,.48,.5);
    }
  }
  diffuseColor.rgb=col*(vT>.5?.84:1.);
}`;
export class Buildings {
  constructor(scene, pool) { this.s = scene; this.pool = pool; this.idx = null; this.t = new Map(); this.R = 2300; this.max = 14; this.busy = 0; this.n = 0;
    fetch('/api/bag.json').then(r => r.json()).then(j => { this.base = j.base; this.idx = j.tiles.map(t => ({ u: t[0], box: t.slice(1, 5), e0: t[5], c0: t[6], J: t[7], x0: t[1] - 161420, x1: t[3] - 161420, z0: 383770 - t[4], z1: 383770 - t[2] })); }).catch(e => console.error('3DBAG-index', e)); }
  update(cam) {
    if (!this.idx || (this.n++ % 15)) return;
    const { x, z } = cam.position, near = [];
    for (const t of this.idx) { const d = Math.hypot(Math.max(t.x0 - x, 0, x - t.x1), Math.max(t.z0 - z, 0, z - t.z1)); t.d = d; if (d < this.R) near.push(t); }
    near.sort((a, b) => a.d - b.d); near.length = Math.min(near.length, this.max); const keep = new Set(near);
    // wat in beeld is eerst
    const f = cam.getWorldDirection(new THREE.Vector3()), beh = t => t.d > 0 && ((t.x0 + t.x1) / 2 - x) * f.x + ((t.z0 + t.z1) / 2 - z) * f.z < 0 ? 600 : 0;
    for (const t of [...near].sort((a, b) => a.d + beh(a) - b.d - beh(b))) if (!this.t.has(t) && this.busy < 4) { this.busy++; const e = { g: null }; this.t.set(t, e);
      this.pool.run('bag', { url: this.base + t.u, e0: t.e0, c0: t.c0, J: t.J, box: t.box }, t.d / 1000).then(o => { if (o && this.t.get(t) === e) this.add(e, o); else o?.photo.close(); }).catch(err => { console.warn('3dbag', t.u, err); setTimeout(() => this.t.delete(t), 8000); }).finally(() => this.busy--); }
    for (const [t, e] of this.t) if (!keep.has(t) && t.d > this.R + 500) { this.t.delete(t); if (e.g) { this.s.remove(e.g); e.geo.dispose(); e.m.dispose(); e.px.dispose(); } }
    this.on = [...this.t.values()].filter(e => e.g).length; this.need = near.filter(t => !this.t.get(t)?.g).length;
  }
  add(e, o) {
    const at = { position: new THREE.BufferAttribute(o.pos, 3), aT4: new THREE.InterleavedBuffer(o.nor, 4), aA: new THREE.BufferAttribute(o.a, 4), aB: new THREE.BufferAttribute(o.b, 4, true), aC: new THREE.BufferAttribute(o.c, 4, true), aP: new THREE.BufferAttribute(o.uv, 2, true) };
    const px = new THREE.Texture(o.photo); px.colorSpace = THREE.SRGBColorSpace; px.flipY = false; px.anisotropy = 4; px.needsUpdate = true;
    const m = patch(new THREE.MeshLambertMaterial({ side: THREE.DoubleSide }), 'gebouw', { uniforms: { uPhoto: { value: px }, uW: { value: o.M } }, vHead: VH,
      vBody: 'vA=aA*.02;vB=aB;vC=aC;vT=floor(aT+.5);vP=aP;vL=position;vNw=normal;vWp=(modelMatrix*vec4(position,1.)).xyz;', fHead: FH, fColor: FC, fEmis: 'totalEmissiveRadiance+=gEm;' });
    const g = new THREE.Group(); g.position.set(o.cx, 0, o.cz); const geo = new THREE.BufferGeometry(), idx = new THREE.BufferAttribute(o.idx, 1);
    const N = new THREE.InterleavedBufferAttribute(at.aT4, 3, 0, true), T = new THREE.InterleavedBufferAttribute(at.aT4, 1, 3, false);
    for (const [s, n, ...b] of o.ranges) {
      const q = new THREE.BufferGeometry(); q.setAttribute('position', at.position); q.setAttribute('normal', N); q.setAttribute('aT', T); q.setAttribute('aA', at.aA); q.setAttribute('aB', at.aB); q.setAttribute('aC', at.aC); q.setAttribute('aP', at.aP); q.setIndex(idx); q.setDrawRange(s, n);
      q.boundingBox = new THREE.Box3(new THREE.Vector3(b[0], b[1], b[2]), new THREE.Vector3(b[3], b[4], b[5])); q.boundingSphere = q.boundingBox.getBoundingSphere(new THREE.Sphere());
      const me = new THREE.Mesh(q, m); me.castShadow = me.receiveShadow = true; me.userData.box = q.boundingBox; g.add(me);
    }
    g.updateMatrixWorld(true); g.traverse(k => k.matrixAutoUpdate = false); this.s.add(g); Object.assign(e, { g, m, px, geo: { dispose: () => g.children.forEach(k => k.geometry.dispose()) }, o: null });
  }
}
