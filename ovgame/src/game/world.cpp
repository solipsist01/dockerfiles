#include "world.h"
#include "loading.h"
#include <chrono>
#include "zwolle.h"
#include "datastore.h"
#include <algorithm>
#include <unordered_map>
#include <map>
#include <queue>
#include <functional>
#include <cstdio>
#include <cstring>
#include <deque>
#include "../engine/dxt.h"
#include "../third_party/stb_image.h"

using namespace WorldFormat;

static const char* WORLD_VS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aN;
layout(location=2) in vec3 aC;
layout(location=3) in float aE;
uniform mat4 uViewProj;  // camera-relatief (camera in de oorsprong)
uniform mat4 uModel;     // translatie al min uOrigin (zie World::setModel)
uniform vec3 uOrigin;    // camerapositie: op 76 km van Eindhoven zijn floats te grof voor de projectie (z-fighting)
out vec3 vW; out vec3 vN; out vec3 vC; out float vE;
void main() {
    vec4 w = uModel * vec4(aPos, 1.0);
    vW = w.xyz + uOrigin; vN = mat3(uModel) * aN; vC = aC; vE = aE;
    gl_Position = uViewProj * w;
})";

static const char* WORLD_FS = R"(#version 330 core
in vec3 vW; in vec3 vN; in vec3 vC; in float vE;
uniform int uMode;                 // 0 = grond (materialen), 1 = objecten/gebouwen, 2 = voertuigen
uniform sampler2DArray uPhoto;     // luchtfoto's detailtegels (slots)
uniform sampler2DArray uGround;    // materiaalkaarten (slots)
uniform sampler2DArray uCoarse;    // luchtfoto's grove tegels (slots)
uniform sampler2D uLookup;         // per tegel: fotoslot+1, grondslot+1, grofslot+1
uniform sampler2D uSigns;          // tekstatlas voor borden
uniform sampler2D uBoards;         // dynamische bordenatlas (vertrekborden, binnenschermen)
uniform vec2 uGridOrigin;          // game-oorsprong t.o.v. de zuidwesthoek van het tegelraster (m)
uniform vec3 uSun, uCam, uFog, uSky, uSunCol;
uniform float uAmb;                // omgevingslicht (1 = middag, lager bij schemering)
uniform float uFogDist;
out vec4 oColor;

const float CELL = 500.0;
const float GROUND_PX = 2000.0;

// ---------- ruis ----------
float hash12(vec2 p) { vec3 p3 = fract(vec3(p.xyx) * 0.1031); p3 += dot(p3, p3.yzx + 33.33); return fract((p3.x + p3.y) * p3.z); }
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1, 0)), u.x), mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), u.x), u.y);
}
float fbm(vec2 p) { float s = 0.0, a = 0.5; for (int k = 0; k < 4; k++) { s += a * vnoise(p); p *= 2.03; a *= 0.5; } return s; }

// ---------- luchtfoto / materiaalkaart ----------
vec2 cellCoord(vec3 w) { return vec2(w.x + uGridOrigin.x, uGridOrigin.y - w.z) / CELL; }
vec4 slots(vec2 c) {
    ivec2 sz = textureSize(uLookup, 0);
    ivec2 ic = ivec2(floor(c));
    if (any(lessThan(ic, ivec2(0))) || any(greaterThanEqual(ic, sz))) return vec4(0.0);
    return texelFetch(uLookup, ic, 0);
}

vec3 photo(vec3 w) {
    vec2 c = cellCoord(w);
    vec4 s = slots(c);
    vec2 f = c - floor(c);
    vec2 gx = dFdx(c) * vec2(1.0, -1.0), gy = dFdy(c) * vec2(1.0, -1.0);
    vec2 uv = vec2(f.x, 1.0 - f.y);
    if (s.x > 0.5) return textureGrad(uPhoto, vec3(uv, s.x - 1.0), gx, gy).rgb;
    if (s.z > 0.5) return textureGrad(uCoarse, vec3(uv, s.z - 1.0), gx, gy).rgb;
    return vec3(0.36, 0.44, 0.30);
}

int groundId(vec3 w) {
    vec2 c = cellCoord(w);
    vec4 s = slots(c);
    if (s.y < 0.5) return 0;
    vec2 f = c - floor(c);
    ivec2 px = clamp(ivec2(vec2(f.x, 1.0 - f.y) * GROUND_PX), ivec2(0), ivec2(int(GROUND_PX) - 1));
    return int(texelFetch(uGround, ivec3(px, int(s.y - 1.0 + 0.5)), 0).r * 255.0 + 0.5);
}

// voegen tussen tegels/klinkers (1 = voeg), vervaagt op afstand tegen flikkeren
float joints(vec2 q, vec2 jw) {
    vec2 f = abs(fract(q) - 0.5);
    vec2 fw = fwidth(q);
    vec2 m = smoothstep(0.5 - jw - fw, 0.5 - jw + fw, f);
    return max(m.x, m.y) * (1.0 - smoothstep(0.2, 0.5, max(fw.x, fw.y)));
}
vec3 bricks(vec2 p, vec2 size, float offset, vec3 c1, vec3 c2, vec3 joint) {
    vec2 q = p / size;
    q.x += offset * mod(floor(q.y), 2.0);
    float fade = smoothstep(0.15, 0.5, max(fwidth(q).x, fwidth(q).y));
    vec3 c = mix(mix(c1, c2, hash12(floor(q))), (c1 + c2) * 0.5, fade);
    return mix(c, joint, joints(q, vec2(0.05, 0.09)) * 0.85);
}

vec3 groundColor(int id, vec3 w, vec3 ph) {
    vec2 p = w.xz;
    float n1 = fbm(p * 0.3), n3 = vnoise(p * 22.0);
    float fine = mix(0.92 + 0.16 * n3, 1.0, smoothstep(0.03, 0.1, fwidth(p.x)));
    if (id == 1) return vec3(0.25, 0.25, 0.255) * (0.82 + 0.3 * n1) * fine;                       // asfalt
    if (id == 2) { vec3 c = vec3(0.56, 0.56, 0.54) * (0.88 + 0.2 * n1); return mix(c, c * 0.65, joints(p / 3.0, vec2(0.004))); } // beton
    if (id == 3) return bricks(p, vec2(0.21, 0.105), 0.5, vec3(0.40, 0.38, 0.37), vec3(0.50, 0.47, 0.44), vec3(0.28)) * (0.9 + 0.2 * n1);
    if (id == 4) return bricks(p, vec2(0.30, 0.30), 0.0, vec3(0.58, 0.58, 0.56), vec3(0.66, 0.65, 0.63), vec3(0.42)) * (0.9 + 0.2 * n1);
    if (id == 5) return vec3(0.50, 0.19, 0.16) * (0.85 + 0.3 * n1) * fine;                        // rood fietspad
    if (id == 6) return mix(mix(vec3(0.25, 0.40, 0.15), vec3(0.36, 0.47, 0.19), n1) * (0.85 + 0.3 * n3), ph, 0.35);
    if (id == 7) return mix(vec3(0.15, 0.25, 0.10) * (0.7 + 0.6 * vnoise(p * 3.0)), ph, 0.4);
    if (id == 8) return vec3(0.09, 0.13, 0.14);
    if (id == 9) return vec3(0.40, 0.37, 0.34) * (0.7 + 0.5 * n3);                                // spoorballast
    if (id == 10) return vec3(0.58, 0.53, 0.45) * (0.8 + 0.35 * n3);                              // half verhard
    if (id == 11) return bricks(p, vec2(0.20, 0.10), 0.5, vec3(0.50, 0.49, 0.47), vec3(0.58, 0.56, 0.53), vec3(0.38)) * (0.9 + 0.2 * n1);
    if (id == 12) return bricks(p, vec2(0.21, 0.105), 0.5, vec3(0.30, 0.30, 0.31), vec3(0.38, 0.38, 0.39), vec3(0.21)) * (0.9 + 0.2 * n1);
    if (id == 13) return mix(vec3(0.70, 0.63, 0.50) * (0.85 + 0.25 * n1) * fine, ph, 0.4);       // zand
    if (id == 14) return bricks(p, vec2(0.21, 0.105), 0.5, vec3(0.48, 0.21, 0.17), vec3(0.57, 0.26, 0.20), vec3(0.30, 0.20, 0.18));
    return ph;
}

float fogAmount(float dist) { float t = dist / uFogDist; return clamp(1.0 - exp(-t * t), 0.0, 1.0); }

void main() {
    vec3 n = normalize(vN);
    vec3 toCam = uCam - vW;
    float dist = length(toCam);
    vec3 v = toCam / dist;
    if (dot(n, v) < 0.0 && uMode != 0) n = -n;   // dubbelzijdige belichting
    float diff = max(dot(n, uSun), 0.0);
    float hemi = 0.5 + 0.5 * n.y;
    vec3 ambient = mix(vec3(0.56, 0.57, 0.60), uSky * 0.85, 0.3) * (0.86 + 0.14 * hemi) * uAmb;
    vec3 sunCol = uSunCol;
    vec3 col;
    float fog = fogAmount(dist);

    if (uMode == 0) {
        vec3 ph = photo(vW);
        int id = groundId(vW);
        vec3 base = groundColor(id, vW, ph);
        if (id == 8) {   // water: lucht weerspiegelen
            float fres = 0.04 + 0.96 * pow(1.0 - max(v.y, 0.0), 5.0);
            base = mix(base, uSky * 0.9, fres * 0.8);
        }
        base = mix(base, ph, smoothstep(150.0, 450.0, dist) * 0.75 * float(id != 0));
        col = base * (id == 0 ? vec3(0.80 * uAmb) + sunCol * (0.30 * diff) : (ambient * 0.9 + sunCol * diff * 0.55));
    } else if (uMode == 1) {
        vec3 base = vC;
        if (vE > 6500.0 && vE < 7500.0) {
            // LCD-bord: licht zelf op (overdag iets minder fel dan het helderste wit, 's nachts goed leesbaar)
            vec3 t = texture(uBoards, vC.xy).rgb;
            oColor = vec4(mix(t * 1.05, uFog, fog * 0.85), 1.0);
            return;
        }
        if (vE > 4500.0 && vE < 9000.0) {
            vec3 t = texture(uSigns, vC.xy).rgb;
            oColor = vec4(mix(t * 0.95, uFog, fog), 1.0);
            return;
        }
        if (vE >= 10000.0) {
            // spoorbed: ballast met betonnen dwarsliggers (vC.x = afstand tot hartlijn)
            float along = vE - 10000.0;
            float lat = abs(vC.x);
            float nn = vnoise(vW.xz * 18.0);
            base = vec3(0.36, 0.33, 0.30) * (0.75 + 0.45 * nn);
            float q = fract(along / 0.6);
            float fw = fwidth(along / 0.6);
            float sl = smoothstep(0.0, fw, q) * (1.0 - smoothstep(0.38 - fw, 0.38, q));
            if (lat < 1.3) base = mix(base, vec3(0.58, 0.56, 0.53) * (0.9 + 0.1 * nn), sl * (1.0 - smoothstep(0.3, 0.8, fw)));
        } else if (vE < -5900.0 && vE > -6100.0) {
            oColor = vec4(mix(vC, uFog, fog), 1.0);   // lichtvlak: zelflichtend
            return;
        } else if (vE < -4900.0 && vE > -5100.0) {
            // glas: weerspiegeling + doorschijnend (transparante pass)
            vec3 r = reflect(-v, n);
            float fres = pow(1.0 - abs(dot(v, n)), 3.0);
            vec3 env = mix(vec3(0.35, 0.36, 0.36), uSky * 1.1, smoothstep(-0.1, 0.4, r.y));
            vec3 c = mix(vC, env, 0.25 + 0.6 * fres);
            float sp = pow(max(dot(r, uSun), 0.0), 150.0) * uSunCol.g;
            oColor = vec4(mix(c + sp, uFog, fog), 0.18 + 0.55 * fres);
            return;
        } else if (vE < -2999.0 && vE > -3100.0) {
            // hekwerk: spijlen
            vec2 t = normalize(vec2(-n.z, n.x) + vec2(1e-5));
            float s = dot(vW.xz, t) / 0.11;
            float fw = fwidth(s);
            float keep = mix(0.30, 0.14, smoothstep(0.2, 1.0, fw));
            if (fract(s) > keep) discard;
        } else if (vE < -6900.0 && vE > -7100.0) {
            // tegelwand (station Best): beige/bruin ruitpatroon, vC = basiskleur
            vec2 t = normalize(vec2(-n.z, n.x) + vec2(1e-5));
            vec2 q = vec2(dot(vW.xz, t), vW.y) / 0.30;
            float chk = mod(floor(q.x) + floor(q.y), 2.0);
            float band = step(0.5, fract(floor(q.y) / 6.0 + 0.01)) * 0.08;
            base = mix(vC, vC * vec3(0.78, 0.66, 0.55), chk * 0.6) * (0.95 + band);
            base = mix(base, vec3(0.45), joints(q, vec2(0.03)) * 0.5);
        } else if (vE < -8700.0 && vE > -8900.0) {
            oColor = vec4(mix(vC * (0.80 + 0.15 * uAmb), uFog, fog), 1.0);  // binnen (tunnel): egaal kunstlicht
            return;
        } else if (vE < -7900.0 && vE > -8100.0) {
            // mozaiek (tunnel Zwolle): tegeltjes van 2,5 cm, matglanzend, licht wisselend per tegel; vC = kleur van de laag
            vec2 t = normalize(vec2(-n.z, n.x) + vec2(1e-5));
            vec2 q = vec2(dot(vW.xz, t), vW.y) / 0.025;
            float fw = max(fwidth(q.x), fwidth(q.y));
            float var = (hash12(floor(q)) - 0.5) * 0.07 * (1.0 - smoothstep(0.3, 1.0, fw));
            base = vC * (1.0 + var);
            base = mix(base, base * 0.82, joints(q, vec2(0.08)) * (1.0 - smoothstep(0.2, 0.6, fw)));
            oColor = vec4(mix(base * (0.80 + 0.15 * uAmb), uFog, fog), 1.0);  // binnen: kunstlicht, geen zon
            return;
        } else if (vE < -8250.0 && vE > -8350.0) {
            // natuursteen (passage Eindhoven Centraal): stroken van 40 cm langs de passage, platen van wisselende lengte,
            // per plaat een eigen grijstint met fijne korrel; de stroken lopen dwars op de sporen (looprichting)
            vec2 p = vec2(vW.x * 0.21303 + vW.z * 0.97705, vW.x * 0.97705 - vW.z * 0.21303);
            float row = floor(p.y / 0.4);
            float off = hash12(vec2(row, 3.7)) * 2.0;
            float len = 0.6 + 0.6 * hash12(vec2(row, 9.1));
            float colx = floor((p.x + off) / len);
            vec2 q = vec2((p.x + off) / len, p.y / 0.4);
            float fw = max(fwidth(q.x), fwidth(q.y));
            float tone = hash12(vec2(colx, row));
            base = vC * (0.88 + 0.18 * tone) * (0.95 + 0.10 * vnoise(vW.xz * 23.0));
            base = mix(base, base * 0.55, joints(q, vec2(0.006 / len, 0.006 / 0.4) * 2.0) * (1.0 - smoothstep(0.1, 0.5, fw)));
            vec3 rr = reflect(-v, n);
            float gloss = pow(max(dot(rr, vec3(0.0, 1.0, 0.0)), 0.0), 6.0) * 0.06;
            oColor = vec4(mix(base * (0.80 + 0.15 * uAmb) + gloss, uFog, fog), 1.0);
            return;
        } else if (vE < -7550.0 && vE > -7650.0) {
            // klinkers 21 x 10,5 cm in halfsteens verband (perrons), langs de sporen gericht
            vec2 p = vec2(vW.x * 0.97705 - vW.z * 0.21303, vW.x * 0.21303 + vW.z * 0.97705);
            float row = floor(p.y / 0.105);
            vec2 q = vec2(p.x / 0.21 + 0.5 * mod(row, 2.0), p.y / 0.105);
            float fw = max(fwidth(q.x), fwidth(q.y));
            float var = (hash12(floor(q)) - 0.5) * 0.18 * (1.0 - smoothstep(0.3, 1.0, fw));
            base = vC * (1.0 + var) * (0.92 + 0.14 * vnoise(vW.xz * 31.0));
            base = mix(base, base * 0.6, joints(q, vec2(0.05, 0.1)) * (1.0 - smoothstep(0.15, 0.6, fw)));
        } else if (vE < -8400.0 && vE > -8600.0) {
            // tegelvloer 60 x 60 cm (natuursteen/beton), vC = basiskleur
            vec2 q = vW.xz / 0.6;
            float fw = max(fwidth(q.x), fwidth(q.y));
            float var = (hash12(floor(q)) - 0.5) * 0.06 + (vnoise(vW.xz * 9.0) - 0.5) * 0.05;
            base = vC * (1.0 + var);
            base = mix(base, base * 0.7, joints(q, vec2(0.012)) * (1.0 - smoothstep(0.1, 0.5, fw)));
            oColor = vec4(mix(base * (0.80 + 0.15 * uAmb), uFog, fog), 1.0);  // binnen: kunstlicht
            return;
        } else if (vE < -500.0 && vE > -1500.0 && n.y > 0.3) {
            base = mix(photo(vW) * 1.05, vC, 0.2);   // daken: luchtfoto
        } else if (vE > -500.0 && abs(n.y) < 0.4) {
            // procedurele ramen op gevels
            float h = vW.y - vE;
            vec2 t = normalize(vec2(-n.z, n.x) + vec2(1e-5));
            float s = dot(vW.xz, t) / 2.8;
            float vv = h / 3.1;
            float wx = fract(s), wy = fract(vv);
            float fw = max(fwidth(s), fwidth(vv));
            float mx = smoothstep(0.22 - fw, 0.22 + fw, wx) * (1.0 - smoothstep(0.78 - fw, 0.78 + fw, wx));
            float my = smoothstep(0.30 - fw, 0.30 + fw, wy) * (1.0 - smoothstep(0.85 - fw, 0.85 + fw, wy));
            float m = mx * my * step(0.6, h);
            m = mix(m, 0.28, smoothstep(0.25, 0.6, fw));
            vec3 glass = vec3(0.15, 0.18, 0.22) + uSky * 0.22 * (0.6 + 0.4 * wy);
            base = mix(base, glass, m);
        }
        vec3 light = ambient + sunCol * diff * 0.65;
        if (vE < -500.0 && vE > -1500.0 && n.y > 0.3) light = vec3(0.80 * uAmb) + sunCol * (0.30 * diff);
        col = base * light;
    } else {
        // voertuigen: lak, glas, rubber, lampen
        int mat = int(vE + 0.5);
        if (mat == 3) {
            col = vC;
        } else if (mat == 5) {
            // interieur: egaal kunstlicht (plafondverlichting), iets lichter bij de vloer-normaal omhoog
            col = vC * (0.62 + 0.30 * uAmb + 0.08 * hemi);
        } else {
            col = vC * (ambient + sunCol * diff * 0.7);
            vec3 r = reflect(-v, n);
            float fres = pow(1.0 - max(dot(v, n), 0.0), 4.0);
            vec3 env = mix(vec3(0.30, 0.30, 0.29), uSky * 1.05, smoothstep(-0.15, 0.25, r.y));
            float spec = pow(max(dot(r, uSun), 0.0), mat == 1 ? 120.0 : 260.0);  // lak: kleine, scherpe zonreflectie
            if (mat == 1) { col = mix(col, env, 0.10 + 0.65 * fres); col += sunCol * spec * 0.9; }
            else if (mat == 0 || mat == 4) { col = mix(col, env, 0.05 + 0.28 * fres); col += sunCol * spec * 0.45; }
        }
    }
    oColor = vec4(mix(col, uFog, fog), 1.0);
})";

template <typename T>
static bool readT(FILE* f, T& v) { return fread(&v, sizeof(T), 1, f) == 1; }

// ======================================================================
// Laadthread
// ======================================================================
struct TileLoad {
    int idx = -1;
    bool withGround = false, groundOnly = false, ok = false;
    int n = 0;
    std::vector<float> h;
    std::vector<Vertex> tv;
    std::vector<uint32_t> ti;
    std::vector<std::vector<Vertex>> mv[3];
    std::vector<std::vector<uint32_t>> mi[3];
    std::vector<std::vector<uint8_t>> photo;  // per mipniveau (detail: DXT1, grof: RGB)
    int photoSize = 0;
    std::vector<uint8_t> ground;               // GROUND_PX^2
};

struct Job { int idx; bool withGround, groundOnly; };

struct World::Shared {
    CRITICAL_SECTION cs;
    CONDITION_VARIABLE cv;
    std::deque<Job> jobs;
    std::vector<TileLoad*> done;
    int busy = 0;
    bool quit = false;
    World* world = nullptr;
    std::vector<HANDLE> threads;
};

static std::string tileName(int x, int y) { return std::to_string(x) + "_" + std::to_string(y); }

// Mipketen (RGB, vierkant) door 2x2 middelen
static std::vector<std::vector<uint8_t>> mipChain(const uint8_t* img, int size) {
    std::vector<std::vector<uint8_t>> lv;
    lv.emplace_back(img, img + (size_t)size * size * 3);
    int s = size;
    while (s > 1) {
        int ns = s / 2;
        const std::vector<uint8_t>& cur = lv.back();
        std::vector<uint8_t> nx((size_t)ns * ns * 3);
        for (int y = 0; y < ns; y++)
            for (int x = 0; x < ns; x++)
                for (int c = 0; c < 3; c++) {
                    int sum = cur[((size_t)(y * 2) * s + x * 2) * 3 + c] + cur[((size_t)(y * 2) * s + x * 2 + 1) * 3 + c] +
                              cur[((size_t)(y * 2 + 1) * s + x * 2) * 3 + c] + cur[((size_t)(y * 2 + 1) * s + x * 2 + 1) * 3 + c];
                    nx[((size_t)y * ns + x) * 3 + c] = (uint8_t)(sum / 4);
                }
        lv.push_back(std::move(nx));
        s = ns;
    }
    return lv;
}

unsigned long __stdcall World::threadMain(void* p) {
    Shared* sh = (Shared*)p;
    World* w = sh->world;
    for (;;) {
        EnterCriticalSection(&sh->cs);
        while (sh->jobs.empty() && !sh->quit) SleepConditionVariableCS(&sh->cv, &sh->cs, INFINITE);
        if (sh->quit) { LeaveCriticalSection(&sh->cs); return 0; }
        Job job = sh->jobs.front();
        sh->jobs.pop_front();
        sh->busy++;
        LeaveCriticalSection(&sh->cs);

        TileLoad* r = new TileLoad;
        r->idx = job.idx;
        r->withGround = job.withGround;
        r->groundOnly = job.groundOnly;
        const Tile& t = w->tiles_[job.idx];
        std::string base = tileName(t.x, t.y);
        std::string tp = DataStore::fetch("world/tiles/" + base + ".bin");  // met een server: downloaden (blokkeert deze laadthread)
        FILE* f = tp.empty() ? nullptr : fopen(tp.c_str(), "rb");
        if (f) {
            uint32_t magic = 0; int32_t ver = 0, tx, ty; uint8_t det; int32_t n;
            readT(f, magic); readT(f, ver); readT(f, tx); readT(f, ty); readT(f, det); readT(f, n);
            if (magic == TILE_MAGIC && ver == TILE_VERSION && n > 1 && n < 4096) {
                r->n = n;
                r->h.resize((size_t)n * n);
                fread(r->h.data(), 4, r->h.size(), f);
                const std::vector<float> h0 = w->trackShift_.empty() && w->cover_.empty() ? std::vector<float>() : r->h;  // terrein voor het verleggen
                w->shiftTerrain(t.x, t.y, n, r->h);
                uint32_t hb = 0;
                readT(f, hb);
                std::vector<uint8_t> holes(hb);
                if (hb) fread(holes.data(), 1, hb, f);
                for (int g = 0; g < 3; g++) {
                    uint32_t nc = 0;
                    readT(f, nc);
                    for (uint32_t c = 0; c < nc; c++) {
                        uint32_t nv = 0, ni = 0;
                        readT(f, nv); readT(f, ni);
                        if (job.groundOnly) { fseek(f, (long)(nv * sizeof(Vertex) + ni * 4), SEEK_CUR); continue; }
                        std::vector<Vertex> v(nv);
                        std::vector<uint32_t> ix(ni);
                        if (nv) fread(v.data(), sizeof(Vertex), nv, f);
                        if (ni) fread(ix.data(), 4, ni, f);
                        if (nv && ni) { r->mv[g].push_back(std::move(v)); r->mi[g].push_back(std::move(ix)); }
                    }
                }
                int32_t px = 0; uint32_t rb = 0;
                readT(f, px); readT(f, rb);
                if (job.withGround && px == GROUND_PX && rb) {
                    std::vector<uint8_t> rl(rb);
                    fread(rl.data(), 1, rb, f);
                    r->ground.assign((size_t)GROUND_PX * GROUND_PX, 0);
                    size_t o = 0;
                    for (size_t k = 0; k + 1 < rl.size() && o < r->ground.size(); k += 2) {
                        size_t cnt = std::min<size_t>(rl[k], r->ground.size() - o);
                        memset(&r->ground[o], rl[k + 1], cnt);
                        o += cnt;
                    }
                }
                r->ok = true;
                // bestrating en andere lage vlakken (BGT) schuiven mee met het terrein onder verlegd spoor
                if (!job.groundOnly && !h0.empty() && h0 != r->h) {
                    const float sp = (float)TILE / (n - 1);
                    auto at = [&](const std::vector<float>& H, float fx, float fy) {
                        int i = (int)fx, j = (int)fy;
                        float tx2 = fx - i, ty2 = fy - j;
                        return (H[(size_t)j * n + i] * (1 - tx2) + H[(size_t)j * n + i + 1] * tx2) * (1 - ty2) +
                               (H[(size_t)(j + 1) * n + i] * (1 - tx2) + H[(size_t)(j + 1) * n + i + 1] * tx2) * ty2;
                    };
                    for (int g = 0; g < 3; g++)
                        for (auto& vv : r->mv[g])
                            for (Vertex& vx : vv) {
                                float fx = clampf((float)((rdX(vx.px) - t.x) / sp), 0, n - 1.001f);
                                float fy = clampf((float)((t.y + TILE - rdY(vx.pz)) / sp), 0, n - 1.001f);
                                float a = at(h0, fx, fy), b2 = at(r->h, fx, fy);
                                if (a != b2 && vx.py - a < 0.6f && vx.py - a > -0.6f) vx.py += b2 - a;
                            }
                }
                // station Zwolle: BGT-vlakken in de trapgaten en de oude (platte) kappen weglaten; de eigen tunnel en
                // kappen staan in zwollestation.cpp
                if (!job.groundOnly && t.detail && Zwolle::isNear(t.x + TILE / 2.0, t.y + TILE / 2.0, TILE)) {
                    const float sp = (float)TILE / (n - 1);
                    auto terrainH = [&](double rx, double ry) {
                        float fx = (float)std::max(0.0, std::min((double)n - 1.001, (rx - t.x) / sp));
                        float fy = (float)std::max(0.0, std::min((double)n - 1.001, (t.y + TILE - ry) / sp));
                        int i = (int)fx, j = (int)fy;
                        float tx = fx - i, ty = fy - j;
                        auto H = [&](int a, int b2) { return r->h[(size_t)b2 * n + a]; };
                        return (H(i, j) * (1 - tx) + H(i + 1, j) * tx) * (1 - ty) + (H(i, j + 1) * (1 - tx) + H(i + 1, j + 1) * tx) * ty;
                    };
                    for (int g = 0; g < 3; g++)
                        for (size_t k = 0; k < r->mv[g].size(); k++) {
                            const std::vector<Vertex>& vv = r->mv[g][k];
                            std::vector<uint32_t>& ix = r->mi[g][k];
                            std::vector<uint32_t> keep;
                            keep.reserve(ix.size());
                            for (size_t q = 0; q + 2 < ix.size(); q += 3) {
                                const Vertex &a = vv[ix[q]], &b2 = vv[ix[q + 1]], &c = vv[ix[q + 2]];
                                float cx = (a.px + b2.px + c.px) / 3, cy = (a.py + b2.py + c.py) / 3, cz = (a.pz + b2.pz + c.pz) / 3;
                                const double trx[3] = {rdX(a.px), rdX(b2.px), rdX(c.px)}, tryy[3] = {rdY(a.pz), rdY(b2.pz), rdY(c.pz)};
                                if (Zwolle::cutTriangle(trx, tryy, cy - terrainH(rdX(cx), rdY(cz)))) continue;
                                keep.insert(keep.end(), {ix[q], ix[q + 1], ix[q + 2]});
                            }
                            ix.swap(keep);
                        }
                }
                if (!job.groundOnly) {
                    // ---- terreinmesh (met gaten en randschort) ----
                    const float sp = (float)TILE / (n - 1);
                    const bool detail = t.detail;
                    auto H = [&](int i, int j) { return r->h[(size_t)std::max(0, std::min(n - 1, j)) * n + std::max(0, std::min(n - 1, i))]; };
                    r->tv.reserve((size_t)n * n + 8 * n);
                    for (int j = 0; j < n; j++)
                        for (int i = 0; i < n; i++) {
                            Vertex vx;
                            vx.px = gameX(t.x + i * sp);
                            vx.pz = gameZ(t.y + TILE - j * sp);
                            vx.py = H(i, j) - (detail ? 0.0f : 0.4f);
                            Vec3 nn = normalize(Vec3(H(i - 1, j) - H(i + 1, j), 2 * sp, H(i, j - 1) - H(i, j + 1)));
                            vx.nx = nn.x; vx.ny = nn.y; vx.nz = nn.z;
                            vx.r = vx.g = vx.b = 1;
                            vx.extra = 0;
                            r->tv.push_back(vx);
                        }
                    const int Q = n - 1;
                    const bool zw = detail && Zwolle::isNear(t.x + TILE / 2.0, t.y + TILE / 2.0, TILE);  // station Zwolle: tunnelgaten
                    for (int j = 0; j < Q; j++)
                        for (int i = 0; i < Q; i++) {
                            size_t b = (size_t)j * Q + i;
                            if (!holes.empty() && b / 8 < holes.size() && (holes[b / 8] >> (b % 8) & 1)) continue;
                            if (zw && Zwolle::cut(t.x + (i + 0.5) * sp, t.y + TILE - (j + 0.5) * sp, 0.0f)) continue;
                            if (w->inBestHall((float)gameX(t.x + (i + 0.5) * sp), (float)gameZ(t.y + TILE - (j + 0.5) * sp))) continue;
                            if (!w->bestCut_.empty() && w->inBestCut((float)gameX(t.x + (i + 0.5) * sp), (float)gameZ(t.y + TILE - (j + 0.5) * sp), 1.1f)) continue;
                            uint32_t a = j * n + i, bb = a + 1, c = a + n, d = c + 1;
                            r->ti.insert(r->ti.end(), {a, c, bb, bb, c, d});
                        }
                    // randschort naar beneden waar de buur geen detailtegel is (geen kieren met grove tegels)
                    for (int side = 0; side < 4; side++) {
                        int nxT = t.x + (side == 0 ? -TILE : side == 1 ? TILE : 0), nyT = t.y + (side == 2 ? TILE : side == 3 ? -TILE : 0);
                        int ni = w->findTile(nxT + 1, nyT + 1);
                        if (detail && ni >= 0 && w->tiles_[ni].detail) continue;
                        for (int k = 0; k < Q; k++) {
                            int i0, j0, i1, j1;
                            if (side == 0) { i0 = 0; j0 = k; i1 = 0; j1 = k + 1; }
                            else if (side == 1) { i0 = Q; j0 = k; i1 = Q; j1 = k + 1; }
                            else if (side == 2) { i0 = k; j0 = 0; i1 = k + 1; j1 = 0; }
                            else { i0 = k; j0 = Q; i1 = k + 1; j1 = Q; }
                            uint32_t a = j0 * n + i0, b = j1 * n + i1;
                            Vertex va = r->tv[a], vb = r->tv[b];
                            va.py -= 4.0f; vb.py -= 4.0f;
                            uint32_t c = (uint32_t)r->tv.size();
                            r->tv.push_back(va);
                            r->tv.push_back(vb);
                            r->ti.insert(r->ti.end(), {a, b, c + 1, a, c + 1, c});
                        }
                    }
                    // ---- luchtfoto ----
                    std::string pp = DataStore::fetch(std::string(detail ? "raw/luchtfoto/" : "raw/luchtfoto_lo/") + base + ".jpg");
                    int iw = 0, ih = 0, comp;
                    unsigned char* img = pp.empty() ? nullptr : stbi_load(pp.c_str(), &iw, &ih, &comp, 3);
                    int want = detail ? 2048 : COARSE_PHOTO_PX;
                    if (img && iw == want && ih == want) {
                        auto lv = mipChain(img, iw);
                        r->photoSize = iw;
                        for (size_t l = 0; l < lv.size(); l++) {
                            int s = iw >> l;
                            if (detail) r->photo.push_back(Dxt::compress(lv[l].data(), s, s));
                            else r->photo.push_back(std::move(lv[l]));
                        }
                    }
                    if (img) stbi_image_free(img);
                }
            }
            fclose(f);
        }
        EnterCriticalSection(&sh->cs);
        sh->done.push_back(r);
        sh->busy--;
        LeaveCriticalSection(&sh->cs);
    }
}

// ======================================================================
World::~World() {
    if (!sh_) return;
    EnterCriticalSection(&sh_->cs);
    sh_->quit = true;
    sh_->jobs.clear();
    LeaveCriticalSection(&sh_->cs);
    WakeAllConditionVariable(&sh_->cv);
    for (HANDLE h : sh_->threads) { WaitForSingleObject(h, 5000); CloseHandle(h); }
}

int World::findTile(double rx, double ry) const {
    int x = (int)std::floor(rx / TILE) * TILE, y = (int)std::floor(ry / TILE) * TILE;
    auto it = tileIdx_.find(((int64_t)x << 32) | (uint32_t)y);
    return it == tileIdx_.end() ? -1 : it->second;
}

bool World::load(const std::string& dataDir, std::string& error) {
    dataDir_ = dataDir;
    std::string path = dataDir + "/world/world.bin";
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { error = "Kan " + path + " niet openen. Draai eerst convert.bat."; return false; }
    uint32_t magic = 0; int32_t version = 0;
    readT(f, magic);
    readT(f, version);
    if (magic != MAGIC || version != VERSION) { fclose(f); error = "world.bin heeft een verkeerde versie. Draai convert.bat opnieuw."; return false; }
    // laadscherm: voortgang = positie in het bestand (af en toe; Loading::tick tekent zelf niet vaker dan nodig)
    long fileSize = 0;
    if (fseek(f, 0, SEEK_END) == 0) { fileSize = ftell(f); fseek(f, 8, SEEK_SET); }
    unsigned ltc = 0;
    auto ltick = [&]() { if ((++ltc & 1023) == 0 && fileSize > 0) Loading::tick(0.3f * (float)ftell(f) / (float)fileSize); };

    uint32_t nt = 0;
    readT(f, nt);
    int minx = 1 << 30, miny = 1 << 30, maxx = -(1 << 30), maxy = -(1 << 30);
    for (uint32_t i = 0; i < nt; i++) {
        ltick();
        Tile t;
        int32_t x, y; uint8_t d;
        readT(f, x); readT(f, y); readT(f, d);
        t.x = x; t.y = y; t.detail = d != 0;
        tileIdx_[((int64_t)x << 32) | (uint32_t)y] = (int)tiles_.size();
        tiles_.push_back(t);
        minx = std::min(minx, x); miny = std::min(miny, y); maxx = std::max(maxx, x); maxy = std::max(maxy, y);
    }
    if (tiles_.empty()) { fclose(f); error = "world.bin bevat geen tegels."; return false; }
    gx0_ = minx; gy0_ = miny; gcols_ = (maxx - minx) / TILE + 1; grows_ = (maxy - miny) / TILE + 1;

    uint32_t nl = 0;
    readT(f, nl);
    for (uint32_t i = 0; i < nl; i++) {
        ltick();
        MapLine l;
        uint32_t np;
        readT(f, l.kind); readT(f, np);
        l.pts.resize(np);
        for (auto& p : l.pts) { readT(f, p.first); readT(f, p.second); }
        lines.push_back(std::move(l));
    }
    uint32_t npnt = 0;
    readT(f, npnt);
    for (uint32_t i = 0; i < npnt; i++) {
        ltick();
        MapPoint p;
        uint16_t len;
        readT(f, p.kind); readT(f, p.x); readT(f, p.z); readT(f, len);
        p.name.resize(len);
        if (len) fread(&p.name[0], 1, len, f);
        points.push_back(std::move(p));
    }
    uint32_t nb = 0;
    readT(f, nb);
    for (uint32_t i = 0; i < nb; i++) {
        ltick();
        BusBay b;
        readT(f, b.x); readT(f, b.z); readT(f, b.heading); readT(f, b.length);
        bays.push_back(b);
    }
    uint32_t nr = 0;
    readT(f, nr);
    for (uint32_t i = 0; i < nr; i++) {
        ltick();
        RailLine r;
        uint8_t svc; uint32_t np;
        readT(f, svc); readT(f, np);
        r.main = (svc & 1) == 0;
        r.tunnel = (svc & 2) != 0;
        r.sunken = (svc & 4) != 0;
        r.bridge = (svc & 8) != 0;
        r.steel = (svc & 16) != 0;
        r.pts.resize(np);
        for (auto& p : r.pts) { readT(f, p.x); readT(f, p.y); readT(f, p.z); readT(f, p.node); }
        rails.push_back(std::move(r));
    }
    uint32_t npl = 0;
    readT(f, npl);
    for (uint32_t i = 0; i < npl; i++) {
        ltick();
        OsmPlatform p;
        uint16_t len; uint32_t np;
        readT(f, len);
        p.name.resize(len);
        if (len) fread(&p.name[0], 1, len, f);
        readT(f, p.height); readT(f, np);
        p.pts.resize(np);
        for (auto& q : p.pts) { readT(f, q.first); readT(f, q.second); }
        platforms.push_back(std::move(p));
    }
    {
        auto t0 = std::chrono::steady_clock::now();
        auto lap = [&](const char* what, float frac) {
            auto t1 = std::chrono::steady_clock::now();
            printf("[wereld] %s %.2f s\n", what, std::chrono::duration<double>(t1 - t0).count());
            t0 = t1;
            Loading::tick(frac);
        };
        lap("inlezen", 0.3f);
        fixSteelBridges();
        lap("stalen bruggen", 0.32f);
        levelStationTracks();
        lap("spoor in stations vlak", 0.5f);
        alignStationTracks();
        lap("spoor langs perrons recht", 0.85f);
    }
    uint32_t nh = 0;
    readT(f, nh);
    for (uint32_t i = 0; i < nh; i++) {
        ltick();
        HallRing h;
        uint32_t np;
        readT(f, h.cut); readT(f, np);
        h.pts.resize(np);
        for (auto& q : h.pts) { readT(f, q.first); readT(f, q.second); }
        halls.push_back(std::move(h));
    }
    uint32_t nn = 0, ne = 0;
    readT(f, nn);
    roadNodes.resize(nn);
    for (auto& n : roadNodes) { readT(f, n.x); readT(f, n.y); readT(f, n.z); }
    readT(f, ne);
    for (uint32_t i = 0; i < ne; i++) {
        ltick();
        int32_t a, b; uint8_t ow, cls; float sp;
        readT(f, a); readT(f, b); readT(f, ow); readT(f, cls); readT(f, sp);
        roadEdges.push_back({a, b, ow != 0, cls, sp});
    }
    uint32_t nf = 0;
    readT(f, nf);
    for (uint32_t i = 0; i < nf; i++) {
        ltick();
        WorldFeature ft;
        uint32_t np;
        readT(f, ft.kind); readT(f, ft.a); readT(f, ft.b); readT(f, np);
        ft.pts.resize(np);
        for (auto& q : ft.pts) { readT(f, q.x); readT(f, q.y); readT(f, q.z); }
        features.push_back(std::move(ft));
    }
    coverBestTunnel();  // na de features: de stationshal van Best
    auto rstr = [&](std::string& s) {
        uint16_t len = 0;
        readT(f, len);
        s.resize(len);
        if (len) fread(&s[0], 1, len, f);
    };
    uint32_t nbr = 0;
    readT(f, nbr);
    for (uint32_t i = 0; i < nbr && i < 64; i++) {
        ltick();
        BusRoute r;
        uint32_t np = 0, ns = 0;
        rstr(r.ref);
        rstr(r.name);
        readT(f, np);
        r.pts.resize(np);
        for (auto& p : r.pts) { readT(f, p.x); readT(f, p.y); readT(f, p.z); readT(f, p.lim); }
        readT(f, ns);
        r.stops.resize(ns);
        for (auto& s : r.stops) { rstr(s.name); readT(f, s.x); readT(f, s.z); readT(f, s.s); readT(f, s.lat); readT(f, s.flags); }
        busRoutes.push_back(std::move(r));
    }
    fclose(f);

    // ---- textuur-arrays met vaste aantallen slots ----
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    photoLevels_ = 12;  // 2048 .. 1
    glGenTextures(1, &photoTex_);
    glBindTexture(GL_TEXTURE_2D_ARRAY, photoTex_);
    for (int l = 0, s = 2048; l < photoLevels_; l++, s = std::max(1, s / 2))
        glTexImage3D(GL_TEXTURE_2D_ARRAY, l, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, s, s, PHOTO_SLOTS, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, photoLevels_ - 1);
    glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, 8.0f);
    if (glGetError() != GL_NO_ERROR) { error = "Kan geen gecomprimeerde textuur-array maken (DXT1)."; return false; }

    glGenTextures(1, &groundTex_);
    glBindTexture(GL_TEXTURE_2D_ARRAY, groundTex_);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8, GROUND_PX, GROUND_PX, GROUND_SLOTS, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenTextures(1, &coarseTex_);
    glBindTexture(GL_TEXTURE_2D_ARRAY, coarseTex_);
    int clev = 0;
    for (int s = COARSE_PHOTO_PX; s >= 1; s /= 2, clev++)
        glTexImage3D(GL_TEXTURE_2D_ARRAY, clev, GL_RGB8, s, s, COARSE_SLOTS, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, clev - 1);

    lookup_.assign((size_t)gcols_ * grows_ * 4, 0.0f);
    glGenTextures(1, &lookupTex_);
    glBindTexture(GL_TEXTURE_2D, lookupTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, gcols_, grows_, 0, GL_RGBA, GL_FLOAT, lookup_.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGetError();

    for (int i = PHOTO_SLOTS - 1; i >= 0; i--) freePhoto_.push_back(i);
    for (int i = GROUND_SLOTS - 1; i >= 0; i--) freeGround_.push_back(i);
    for (int i = COARSE_SLOTS - 1; i >= 0; i--) freeCoarse_.push_back(i);

    prog_ = compileProgram(WORLD_VS, WORLD_FS, "world");
    uViewProj_ = glGetUniformLocation(prog_, "uViewProj");
    uModel_ = glGetUniformLocation(prog_, "uModel");
    uMode_ = glGetUniformLocation(prog_, "uMode");
    uPhoto_ = glGetUniformLocation(prog_, "uPhoto");
    uGround_ = glGetUniformLocation(prog_, "uGround");
    uCoarse_ = glGetUniformLocation(prog_, "uCoarse");
    uLookup_ = glGetUniformLocation(prog_, "uLookup");
    uSigns_ = glGetUniformLocation(prog_, "uSigns");
    uBoards_ = glGetUniformLocation(prog_, "uBoards");
    uGridOrigin_ = glGetUniformLocation(prog_, "uGridOrigin");
    uSun_ = glGetUniformLocation(prog_, "uSun");
    uCam_ = glGetUniformLocation(prog_, "uCam");
    uFog_ = glGetUniformLocation(prog_, "uFog");
    uSky_ = glGetUniformLocation(prog_, "uSky");
    uFogDist_ = glGetUniformLocation(prog_, "uFogDist");

    // laadthreads
    sh_ = new Shared;
    sh_->world = this;
    InitializeCriticalSection(&sh_->cs);
    InitializeConditionVariable(&sh_->cv);
    for (int i = 0; i < 3; i++) {
        HANDLE h = CreateThread(nullptr, 0, threadMain, sh_, 0, nullptr);
        if (h) sh_->threads.push_back(h);
    }
    if (sh_->threads.empty()) { error = "Kan geen laadthread starten."; return false; }
    return true;
}

// ---------- vlak spoor in stations ----------
// De spoorhoogte komt uit de AHN; onder perronkappen en waar treinen stonden zitten daar sprongen in van decimeters tot
// meters ("bergjes"). Per station (aangrenzende perrons op hetzelfde niveau) krijgt het spoor een vaste hoogte (de
// mediaan): langs de perrons vlak, daarna in 135 m vloeiend terug. Sporen op een ander niveau blijven erbuiten.
// Stalen vakwerkbruggen (Zaltbommel, Kuilenburg, Hedel, Hanzeboog): de DSM meet op en rond de brug water en vakwerk, en
// bij het landhoofd zakt het aansluitende spoor vaak weg. Brughoogte aan elk eind = de hoogste stand van het aansluitende
// spoor 30-120 m verderop; de brug rechtlijnig daartussen en de laatste 120 m van de aanbrug vloeiend erop aansluiten.
void World::fixSteelBridges() {
    std::unordered_map<int64_t, std::vector<std::pair<int, int>>> at;  // knoop -> (lijn, punt)
    for (int l = 0; l < (int)rails.size(); l++)
        for (int k = 0; k < (int)rails[l].pts.size(); k++)
            if (rails[l].pts[k].node) at[rails[l].pts[k].node].push_back({l, k});
    auto dist = [](const RailPoint& a, const RailPoint& b) { return std::hypot(a.x - b.x, a.z - b.z); };
    int fixed = 0;
    for (int l = 0; l < (int)rails.size(); l++) {
        RailLine& br = rails[l];
        if (!br.steel || br.pts.size() < 2) continue;
        float zEnd[2];
        struct App { int line, k, dir; };
        std::vector<App> apps[2];
        for (int e = 0; e < 2; e++) {
            const RailPoint& ep = e == 0 ? br.pts.front() : br.pts.back();
            zEnd[e] = ep.y;
            float best = -1e9f;
            auto it = at.find(ep.node);
            if (ep.node == 0 || it == at.end()) continue;
            for (auto [ol, ok] : it->second) {
                if (ol == l || rails[ol].steel) continue;
                const auto& P = rails[ol].pts;
                for (int dir : {-1, 1}) {
                    float d = 0;
                    bool any = false;
                    for (int k = ok + dir; k >= 0 && k < (int)P.size(); k += dir) {
                        d += dist(P[k], P[k - dir]);
                        if (d > 120) break;
                        if (d >= 30) { best = std::max(best, P[k].y); any = true; }
                    }
                    if (any) apps[e].push_back({ol, ok, dir});
                }
            }
            if (best > -1e8f) zEnd[e] = best;
        }
        // brug rechtlijnig
        float total = 0;
        for (size_t k = 1; k < br.pts.size(); k++) total += dist(br.pts[k], br.pts[k - 1]);
        float acc = 0;
        for (size_t k = 0; k < br.pts.size(); k++) {
            if (k) acc += dist(br.pts[k], br.pts[k - 1]);
            br.pts[k].y = zEnd[0] + (zEnd[1] - zEnd[0]) * (total > 0 ? acc / total : 0);
        }
        // aanbruggen: dip bij het landhoofd wegwerken (alleen omhoog)
        for (int e = 0; e < 2; e++)
            for (const App& a : apps[e]) {
                auto& P = rails[a.line].pts;
                float d = 0, zFar = zEnd[e];
                std::vector<std::pair<int, float>> span;
                for (int k = a.k; k >= 0 && k < (int)P.size(); k += a.dir) {
                    if (k != a.k) d += dist(P[k], P[k - a.dir]);
                    if (d > 120) break;
                    span.push_back({k, d});
                    zFar = P[k].y;
                }
                float dmax = span.empty() ? 1 : std::max(1.0f, span.back().second);
                for (auto [k, dd] : span) P[k].y = std::max(P[k].y, zEnd[e] + (zFar - zEnd[e]) * dd / dmax);
            }
        fixed++;
    }
    if (fixed) printf("Spoor: %d stalen bruggen rechtgetrokken\n", fixed);
}

void World::levelStationTracks() {
    struct Plat { std::vector<std::pair<float, float>> pts; float x0, x1, z0, z1, level; int group, osm; };
    std::vector<Plat> pl;
    auto addPlat = [&](const std::vector<std::pair<float, float>>& pts, int osm) {
        Plat p{pts, 1e9f, -1e9f, 1e9f, -1e9f, 0, -1, osm};
        for (auto& q : pts) { p.x0 = std::min(p.x0, q.first); p.x1 = std::max(p.x1, q.first); p.z0 = std::min(p.z0, q.second); p.z1 = std::max(p.z1, q.second); }
        if (std::hypot(p.x1 - p.x0, p.z1 - p.z0) > 520.0f) return;  // laadperrons langs een emplacement (700 m, op een helling)
        pl.push_back(std::move(p));
    };
    for (size_t k = 0; k < platforms.size(); k++)
        if (platforms[k].pts.size() >= 3) addPlat(platforms[k].pts, (int)k);
    {   // Eindhoven Centraal bouwt de game zelf (geen OSM-perrons in world.bin)
        std::vector<std::pair<float, float>> q;
        for (auto uv : {std::make_pair(-135.0f, -27.0f), std::make_pair(312.0f, -27.0f), std::make_pair(312.0f, 27.0f), std::make_pair(-135.0f, 27.0f)}) {
            float x, z;
            stationToGame(uv.first, uv.second, x, z);
            q.push_back({x, z});
        }
        addPlat(q, -1);
    }
    auto dist = [](const Plat& p, float x, float z) {
        bool in = false;
        float best = 1e18f;
        for (size_t k = 0, j = p.pts.size() - 1; k < p.pts.size(); j = k++) {
            float ax = p.pts[j].first, az = p.pts[j].second, bx = p.pts[k].first, bz = p.pts[k].second;
            if ((bz > z) != (az > z) && x < (ax - bx) * (z - bz) / (az - bz) + bx) in = !in;
            float dx = bx - ax, dz = bz - az, l2 = dx * dx + dz * dz;
            float t = l2 > 0 ? clampf(((x - ax) * dx + (z - az) * dz) / l2, 0, 1) : 0;
            float ex = x - ax - dx * t, ez = z - az - dz * t;
            best = std::min(best, ex * ex + ez * ez);
        }
        return in ? 0.0f : std::sqrt(best);
    };
    auto median = [](std::vector<float>& v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; };
    // punten per cel van 100 m
    const float C = 100.0f;
    auto key = [&](float x, float z) { return ((int64_t)(int)std::floor(x / C) << 32) ^ (int64_t)(uint32_t)(int)std::floor(z / C); };
    std::unordered_map<int64_t, std::vector<std::pair<int, int>>> cells;
    for (size_t l = 0; l < rails.size(); l++)
        for (size_t k = 0; k < rails[l].pts.size(); k++) cells[key(rails[l].pts[k].x, rails[l].pts[k].z)].push_back({(int)l, (int)k});
    auto around = [&](const Plat& p, float r, const std::function<void(int, int, float)>& fn) {
        for (float cx = std::floor((p.x0 - r) / C) * C; cx <= p.x1 + r; cx += C)
            for (float cz = std::floor((p.z0 - r) / C) * C; cz <= p.z1 + r; cz += C) {
                auto it = cells.find(key(cx + 1, cz + 1));
                if (it == cells.end()) continue;
                for (auto& lk : it->second) {
                    const RailPoint& q = rails[lk.first].pts[lk.second];
                    if (q.x < p.x0 - r || q.x > p.x1 + r || q.z < p.z0 - r || q.z > p.z1 + r) continue;
                    float d = dist(p, q.x, q.z);
                    if (d <= r) fn(lk.first, lk.second, d);
                }
            }
    };
    // hoogte per perron: mediaan van het spoor ernaast
    for (Plat& p : pl) {
        std::vector<float> ys;
        around(p, 5.0f, [&](int l, int k, float) { ys.push_back(rails[l].pts[k].y); });
        p.level = ys.size() >= 4 ? median(ys) : 1e9f;
    }
    // aangrenzende perrons op hetzelfde niveau = een station
    int groups = 0;
    for (size_t a = 0; a < pl.size(); a++) {
        if (pl[a].group >= 0 || pl[a].level > 1e8f) continue;
        int g = groups++;
        std::vector<size_t> todo{a};
        pl[a].group = g;
        while (!todo.empty()) {
            size_t c = todo.back();
            todo.pop_back();
            for (size_t b = 0; b < pl.size(); b++) {
                if (pl[b].group >= 0 || pl[b].level > 1e8f || std::fabs(pl[b].level - pl[a].level) > 0.6f) continue;
                float gx = std::max({pl[c].x0 - pl[b].x1, pl[b].x0 - pl[c].x1, 0.0f}), gz = std::max({pl[c].z0 - pl[b].z1, pl[b].z0 - pl[c].z1, 0.0f});
                if (std::hypot(gx, gz) < 40.0f) { pl[b].group = g; todo.push_back(b); }
            }
        }
    }
    std::vector<float> level(groups, 0);
    for (int g = 0; g < groups; g++) {
        std::vector<float> ys;
        for (Plat& p : pl)
            if (p.group == g) around(p, 5.0f, [&](int l, int k, float) { if (std::fabs(rails[l].pts[k].y - p.level) < 1.0f) ys.push_back(rails[l].pts[k].y); });
        level[g] = ys.empty() ? 1e9f : median(ys);
    }
    // knooppunten met sporen boven elkaar (Duivendrecht, Sloterdijk): niet aankomen, daar lopen niveaus door elkaar
    {
        std::vector<char> skip(groups, 0);
        for (Plat& p : pl)
            for (Plat& q : pl) {
                if (p.group < 0 || q.group < 0 || p.group == q.group || level[p.group] > 1e8f || level[q.group] > 1e8f) continue;
                float gx = std::max({p.x0 - q.x1, q.x0 - p.x1, 0.0f}), gz = std::max({p.z0 - q.z1, q.z0 - p.z1, 0.0f});
                if (std::hypot(gx, gz) < 150.0f && std::fabs(level[p.group] - level[q.group]) > 2.5f) skip[p.group] = skip[q.group] = 1;
            }
        // ook de overige groepen van zo'n knooppunt
        for (int it = 0; it < 3; it++)
            for (Plat& p : pl)
                for (Plat& q : pl) {
                    if (p.group < 0 || q.group < 0 || !skip[p.group] || skip[q.group]) continue;
                    float gx = std::max({p.x0 - q.x1, q.x0 - p.x1, 0.0f}), gz = std::max({p.z0 - q.z1, q.z0 - p.z1, 0.0f});
                    if (std::hypot(gx, gz) < 150.0f) skip[q.group] = 1;
                }
        for (int g = 0; g < groups; g++) if (skip[g] || levelSkip_.count(g)) level[g] = 1e9f;
    }
    // ankers: spoorpunten langs de perrons (tot 6 m) op het niveau van het station; de dichtstbijzijnde perrons tellen
    const float FLAT = 6.0f, FADE = 160.0f;
    std::vector<int> base(rails.size() + 1, 0);
    for (size_t l = 0; l < rails.size(); l++) base[l + 1] = base[l] + (int)rails[l].pts.size();
    const int N = base[rails.size()];
    std::vector<std::vector<float>> old(rails.size());
    std::vector<RailPoint*> P(N);
    for (size_t l = 0; l < rails.size(); l++)
        for (size_t k = 0; k < rails[l].pts.size(); k++) { old[l].push_back(rails[l].pts[k].y); P[base[l] + k] = &rails[l].pts[k]; }
    // punten die dezelfde plek zijn (gedeelde knoop, of lijneinden op elkaar) = een knoop in het net
    std::vector<int> id(N);
    {
        std::unordered_map<int64_t, int> byNode, byPos;
        for (int q = 0; q < N; q++) {
            id[q] = q;
            if (P[q]->node) { auto r = byNode.emplace(P[q]->node, q); id[q] = r.first->second; }
        }
        for (size_t l = 0; l < rails.size(); l++)
            for (int q : {base[l], base[l + 1] - 1}) {
                if (q < base[l]) continue;
                int64_t k = ((int64_t)std::lround(P[q]->x * 2) << 32) ^ (int64_t)(uint32_t)std::lround(P[q]->z * 2);
                auto r = byPos.emplace(k, id[q]);
                if (!r.second && std::fabs(P[r.first->second]->y - P[q]->y) < 1.5f) {
                    int from = id[q], to = id[r.first->second];
                    if (from != to && id[from] == from) id[from] = to;
                }
            }
        for (int q = 0; q < N; q++) while (id[q] != id[id[q]]) id[q] = id[id[q]];
    }
    std::vector<float> oy(N, 0);   // oude hoogte per knoop
    for (int q = N - 1; q >= 0; q--) oy[id[q]] = P[q]->y;
    std::vector<std::vector<std::pair<int, float>>> nb(N);
    for (size_t l = 0; l < rails.size(); l++)
        for (int q = base[l]; q + 1 < base[l + 1]; q++) {
            float len = std::hypot(P[q + 1]->x - P[q]->x, P[q + 1]->z - P[q]->z);
            if (id[q] == id[q + 1]) continue;
            nb[id[q]].push_back({id[q + 1], len});
            nb[id[q + 1]].push_back({id[q], len});
        }
    std::vector<float> ad(N, 1e9f);   // afstand tot de perrons
    std::vector<int> ag(N, -1);       // station waar het punt bij hoort
    for (int g = 0; g < groups; g++) {
        if (level[g] > 1e8f) continue;
        std::map<int, float> dmin;
        std::map<int, std::vector<float>> perLine;
        for (Plat& p : pl)
            if (p.group == g)
                around(p, FLAT, [&](int l, int k, float d) {
                    auto r = dmin.emplace(base[l] + k, d);
                    if (!r.second) r.first->second = std::min(r.first->second, d);
                    else perLine[l].push_back(std::fabs(old[l][k] - level[g]));
                });
        std::map<int, bool> member;
        for (auto& e : perLine) member[e.first] = median(e.second) < 1.2f;
        for (auto& e : dmin) {
            int l = (int)(std::upper_bound(base.begin(), base.end(), e.first) - base.begin()) - 1;
            if (!member[l]) continue;
            int n = id[e.first];
            if (e.second < ad[n]) { ad[n] = e.second; ag[n] = g; }
        }
    }
    // langs het net vanaf de ankers: afstand over de rails en de hoogte van het dichtstbijzijnde station
    std::vector<float> sd(N, 1e9f), ny = oy;
    {
        typedef std::pair<float, int> QE;
        std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
        for (int n = 0; n < N; n++)
            if (ag[n] >= 0) { sd[n] = 0; ny[n] = level[ag[n]]; pq.push({0, n}); }
        std::vector<int> sg = ag;
        while (!pq.empty()) {
            QE e = pq.top();
            pq.pop();
            if (e.first > sd[e.second]) continue;
            for (auto& m : nb[e.second]) {
                float d = e.first + m.second;
                if (d < sd[m.first] && d < FADE) { sd[m.first] = d; sg[m.first] = sg[e.second]; pq.push({d, m.first}); }
            }
        }
        for (int n = 0; n < N; n++) {
            if (sg[n] < 0 || ag[n] >= 0) continue;
            float t = sd[n] / FADE, w = 1 - t * t * (3 - 2 * t);
            ny[n] = oy[n] + (level[sg[n]] - oy[n]) * w;
        }
        // waar twee stations met een andere hoogte op elkaar aansluiten, of een lijn steil wegloopt: gladstrijken tot
        // hooguit 2,5% (alleen punten die verlegd zijn en niet langs een perron liggen)
        // alleen de punten die bij een station horen kunnen veranderen (sg en nb liggen vast): die vooraf verzamelen,
        // in dezelfde volgorde (zelfde uitkomst, maar niet 3000 keer over het hele net van ~1 miljoen punten)
        std::vector<int> act;
        for (int n = 0; n < N; n++)
            if (sg[n] >= 0 && !nb[n].empty()) act.push_back(n);
        // en alleen opnieuw bekijken als er iets veranderd is: een punt hangt af van zijn eigen hoogte, die van zijn buren,
        // ag/ad en de drempels it > 300 / it > 900. Zonder verandering geeft het dezelfde uitkomst (niets doen); 'dirty'
        // houdt bij welke punten opnieuw moeten. De volgorde blijft dezelfde, dus de uitkomst ook.
        std::vector<char> dirty(N, 1);
        for (int it = 0; it < 3000; it++) {
            if (it == 301 || it == 901) for (int n : act) dirty[n] = 1;
            if ((it & 31) == 0) Loading::tick();
            bool any = false;
            for (int n : act) {
                if (!dirty[n]) continue;
                dirty[n] = 0;
                bool steep = false;
                float sum = 0, sw = 0;
                for (auto& m : nb[n]) {
                    float len = std::max(0.5f, m.second);
                    if (std::fabs(ny[m.first] - ny[n]) / len > 0.025f) steep = true;
                    sum += ny[m.first] / len;
                    sw += 1 / len;
                }
                if (!steep) continue;
                if (ag[n] >= 0) {
                    // perronspoor blijft vlak, behalve als het anders niet past (wissels tussen perrons op een ander
                    // niveau): eerst de punten die niet direct aan een perron liggen loslaten, pas daarna de rest
                    if (it > 300 && (ad[n] > 2.3f || it > 900)) ag[n] = -1;
                    else continue;
                }
                float before = ny[n];
                ny[n] += (sum / sw - ny[n]) * 0.7f;
                dirty[n] = 1;  // bijgewerkt: volgende ronde opnieuw (net als zonder 'dirty', ook als er niets veranderde)
                if (ny[n] != before)
                    for (auto& m : nb[n]) dirty[m.first] = 1;
                any = true;
            }
            if (!any) break;
        }
    }
    int moved = 0;
    for (int q = 0; q < N; q++) {
        float y = ny[id[q]];
        if (std::fabs(y - P[q]->y) > 0.02f) moved++;
        if (sd[id[q]] < 1e8f) P[q]->y = y;
    }
    // vangnet: een station waar het spoor langs een perron niet vlakker is geworden, blijft zoals het was
    {
        size_t before = levelSkip_.size();
        for (Plat& p : pl) {
            if (p.group < 0 || level[p.group] > 1e8f) continue;
            float a0 = 1e9f, a1 = -1e9f, c0 = 1e9f, c1 = -1e9f;
            std::map<int, std::vector<float>> pd;
            around(p, 5.0f, [&](int l, int k, float) { pd[l].push_back(std::fabs(old[l][k] - level[p.group])); });
            around(p, p.osm < 0 ? 5.0f : 2.6f, [&](int l, int k, float) {
                if (median(pd[l]) > 1.2f) return;
                a0 = std::min(a0, old[l][k]); a1 = std::max(a1, old[l][k]);
                c0 = std::min(c0, rails[l].pts[k].y); c1 = std::max(c1, rails[l].pts[k].y);
            });
            if (c1 - c0 > 0.1f && c1 - c0 > (a1 - a0) * 0.3f) levelSkip_.insert(p.group);
        }
        if (levelSkip_.size() > before) {
            for (size_t l = 0; l < rails.size(); l++)
                for (size_t k = 0; k < rails[l].pts.size(); k++) rails[l].pts[k].y = old[l][k];
            levelStationTracks();
            return;
        }
    }
    for (Plat& p : pl)
        if (p.osm >= 0 && p.group >= 0 && level[p.group] < 1e8f) platforms[p.osm].height = level[p.group] + 0.80f;
    // voor het terrein: verlegde stukken om de 2 m
    for (size_t l = 0; l < rails.size(); l++) {
        auto& pts = rails[l].pts;
        for (size_t k = 0; k + 1 < pts.size(); k++) {
            float d0 = pts[k].y - old[l][k], d1 = pts[k + 1].y - old[l][k + 1];
            if (std::fabs(d0) < 0.02f && std::fabs(d1) < 0.02f) continue;
            float len = std::hypot(pts[k + 1].x - pts[k].x, pts[k + 1].z - pts[k].z);
            int n = std::max(1, (int)(len / 2));
            for (int q = 0; q <= n; q++) {
                float t = (float)q / n;
                TrackShift ts{pts[k].x + (pts[k + 1].x - pts[k].x) * t, pts[k].z + (pts[k + 1].z - pts[k].z) * t, pts[k].y + (pts[k + 1].y - pts[k].y) * t, d0 + (d1 - d0) * t};
                // in elke tegel die het punt (met 10 m rand) raakt
                int tx0 = (int)std::floor((rdX(ts.x) - 10) / TILE), tx1 = (int)std::floor((rdX(ts.x) + 10) / TILE);
                int ty0 = (int)std::floor((rdY(ts.z) - 10) / TILE), ty1 = (int)std::floor((rdY(ts.z) + 10) / TILE);
                for (int a = tx0; a <= tx1; a++)
                    for (int b = ty0; b <= ty1; b++) trackShift_[((int64_t)(a * TILE) << 32) | (uint32_t)(b * TILE)].push_back(ts);
            }
        }
    }
    if (getenv("OV_RAILCHECK")) {  // test: hoogteverschil van het spoor naast elk perron, voor en na
        int b0 = 0, b1 = 0, np = 0;
        for (Plat& p : pl) {
            if (p.group < 0 || level[p.group] > 1e8f) continue;
            float a0 = 1e9f, a1 = -1e9f, c0 = 1e9f, c1 = -1e9f;
            std::map<int, std::vector<float>> pd;
            around(p, 5.0f, [&](int l, int k, float) { pd[l].push_back(std::fabs(old[l][k] - level[p.group])); });
            around(p, 5.0f, [&](int l, int k, float) {
                if (median(pd[l]) > 1.2f || dist(p, rails[l].pts[k].x, rails[l].pts[k].z) > (p.osm < 0 ? 5.0f : 2.6f)) return;
                a0 = std::min(a0, old[l][k]); a1 = std::max(a1, old[l][k]);
                c0 = std::min(c0, rails[l].pts[k].y); c1 = std::max(c1, rails[l].pts[k].y);
            });
            np++; b0 += a1 - a0 > 0.1f; b1 += c1 - c0 > 0.1f;
            if (c1 - c0 > 0.1f || p.osm < 0) printf("  perron %d (%s) x %.0f z %.0f: was %.2f, nu %.2f (niveau %.2f)\n", p.osm, p.osm >= 0 ? platforms[p.osm].name.c_str() : "Eindhoven C", p.x0, p.z0, a1 - a0, c1 - c0, level[p.group]);
        }
        float steep = 0;
        for (size_t l = 0; l < rails.size(); l++)
            for (size_t k = 0; k + 1 < rails[l].pts.size(); k++) {
                auto &a = rails[l].pts[k], &b = rails[l].pts[k + 1];
                float len = std::hypot(b.x - a.x, b.z - a.z);
                if (len > 1 && (a.y != old[l][k] || b.y != old[l][k + 1])) {
                    float g1 = std::fabs(b.y - a.y) / len, g0 = std::fabs(old[l][k + 1] - old[l][k]) / len;
                    if (g1 > g0 + 0.01f) { if (g1 > 0.04f) printf("  steil %.1f%% (was %.1f%%) bij x %.0f z %.0f\n", g1 * 100, g0 * 100, a.x, a.z); steep = std::max(steep, g1); }
                }
            }
        printf("  perrons met >10 cm verschil: was %d, nu %d van %d; steilste nieuwe helling %.1f%%\n", b0, b1, np, steep * 100);
    }
    printf("Spoor in stations vlak: %d stations, %d spoorpunten verlegd\n", groups, moved);
}

// Spoor langs perrons op 1,65 m van de perronrand (de kaart heeft knikjes en afwijkingen tot een meter, waardoor treinen
// over de perronrand staken). Perrons zijn niet altijd recht (Eindhoven, Utrecht: aan het eind in een bocht): de rand
// volgt dan het spoor in korte stukjes. Die tellen ook mee, maar alleen waar het spoor evenwijdig aan dat stukje loopt
// (geen perronkoppen). Voorbij de perronkop loopt de verschuiving over 60 m langs het spoornet terug.
void World::alignStationTracks() {
    struct Edge { float ax, az, bx, bz, nx, nz, len, level, dmin, dmax; };
    std::vector<Edge> edges;
    auto addPoly = [&](const std::vector<std::pair<float, float>>& pts, float level, float dmin, float dmax) {
        if (pts.size() < 3) return;
        // omloop: normaal naar buiten
        float area = 0;
        for (size_t k = 0, j = pts.size() - 1; k < pts.size(); j = k++) area += pts[j].first * pts[k].second - pts[k].first * pts[j].second;
        for (size_t k = 0, j = pts.size() - 1; k < pts.size(); j = k++) {
            float ax = pts[j].first, az = pts[j].second, bx = pts[k].first, bz = pts[k].second;
            float len = std::hypot(bx - ax, bz - az);
            if (len < 3.0f || len > 600.0f) continue;  // perronranden; korte stukjes alleen evenwijdig aan het spoor (zie onder)
            float nx = (bz - az) / len, nz = -(bx - ax) / len;
            if (area < 0) { nx = -nx; nz = -nz; }
            edges.push_back({ax, az, bx, bz, nx, nz, len, level, dmin, dmax});
        }
    };
    for (const OsmPlatform& p : platforms) addPoly(p.pts, p.height - 0.80f, -0.3f, 2.8f);  // < 0,9 m alleen evenwijdig (zie onder)
    for (const EhvIsland& is : EHV_ISLANDS) {
        std::vector<std::pair<float, float>> q;
        for (auto uv : {std::make_pair(is.u0, is.v0), std::make_pair(is.u1, is.v0), std::make_pair(is.u1, is.v1), std::make_pair(is.u0, is.v1)}) {
            float x, z;
            stationToGame(uv.first, uv.second, x, z);
            q.push_back({x, z});
        }
        float yy = 0; int n = 0;
        for (auto& r : rails) for (auto& p : r.pts) { float u, v; gameToStation(p.x, p.z, u, v); if (std::fabs(u) < 40 && std::fabs(v) < 35) { yy += p.y; n++; } }
        addPoly(q, n ? yy / n : 19.6f, -3.0f, 5.0f);  // eigen rechte perrons: alles langs de rand recht (evenwijdig spoor)
    }
    // index van de randen per cel van 50 m
    const float C = 50.0f;
    auto key = [&](float x, float z) { return ((int64_t)(int)std::floor(x / C) << 32) ^ (int64_t)(uint32_t)(int)std::floor(z / C); };
    std::unordered_map<int64_t, std::vector<int>> grid;
    for (size_t e = 0; e < edges.size(); e++) {
        const Edge& E = edges[e];
        float x0 = std::min(E.ax, E.bx) - 4, x1 = std::max(E.ax, E.bx) + 4, z0 = std::min(E.az, E.bz) - 4, z1 = std::max(E.az, E.bz) + 4;
        for (float x = std::floor(x0 / C) * C; x <= x1; x += C)
            for (float z = std::floor(z0 / C) * C; z <= z1; z += C) grid[key(x + 1, z + 1)].push_back((int)e);
    }
    // knopen van het net (gedeelde OSM-knopen en lijneinden op dezelfde plek)
    std::vector<int> base(rails.size() + 1, 0);
    for (size_t l = 0; l < rails.size(); l++) base[l + 1] = base[l] + (int)rails[l].pts.size();
    const int N = base[rails.size()];
    std::vector<RailPoint*> P(N);
    for (size_t l = 0; l < rails.size(); l++)
        for (size_t k = 0; k < rails[l].pts.size(); k++) P[base[l] + k] = &rails[l].pts[k];
    std::vector<int> id(N);
    {
        std::unordered_map<int64_t, int> byNode, byPos;
        for (int q = 0; q < N; q++) {
            id[q] = q;
            if (P[q]->node) id[q] = byNode.emplace(P[q]->node, q).first->second;
        }
        for (size_t l = 0; l < rails.size(); l++)
            for (int q : {base[l], base[l + 1] - 1}) {
                if (q < base[l]) continue;
                int64_t k = ((int64_t)std::lround(P[q]->x * 2) << 32) ^ (int64_t)(uint32_t)std::lround(P[q]->z * 2);
                auto r = byPos.emplace(k, id[q]);
                if (!r.second && id[q] != r.first->second && id[id[q]] == id[q]) id[id[q]] = r.first->second;
            }
        for (int q = 0; q < N; q++) while (id[q] != id[id[q]]) id[q] = id[id[q]];
    }
    std::vector<std::vector<std::pair<int, float>>> nb(N);
    for (size_t l = 0; l < rails.size(); l++)
        for (int q = base[l]; q + 1 < base[l + 1]; q++) {
            if (id[q] == id[q + 1]) continue;
            float len = std::hypot(P[q + 1]->x - P[q]->x, P[q + 1]->z - P[q]->z);
            nb[id[q]].push_back({id[q + 1], len});
            nb[id[q + 1]].push_back({id[q], len});
        }
    // ankers: spoorpunten naast een perronrand (0,9 - 2,8 m, binnen de lengte van de rand, zelfde hoogte)
    std::vector<float> dx(N, 0), dz(N, 0), sd(N, 1e9f);
    typedef std::pair<float, int> QE;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
    int anchors = 0;
    float maxMove = 0;
    for (int q = 0; q < N; q++) {
        int n = id[q];
        if (sd[n] == 0) continue;
        const RailPoint& p = *P[q];
        // richting van het spoor hier (voor het verre bereik: alleen evenwijdig spoor, geen wisselstraten)
        int ql = (int)(std::upper_bound(base.begin(), base.end(), q) - base.begin()) - 1;
        int qa = std::max(base[ql], q - 1), qb = std::min(base[ql + 1] - 1, q + 1);
        float ddx = P[qb]->x - P[qa]->x, ddz = P[qb]->z - P[qa]->z, dl = std::hypot(ddx, ddz);
        auto it = grid.find(key(p.x, p.z));
        if (it == grid.end()) continue;
        float best = 1e9f, bx = 0, bz = 0;
        for (int e : it->second) {
            const Edge& E = edges[e];
            float tx = (E.bx - E.ax) / E.len, tz = (E.bz - E.az) / E.len;
            float t = (p.x - E.ax) * tx + (p.z - E.az) * tz;
            if (std::fabs(p.y - E.level) > 1.0f) continue;
            if (t < 0.5f || t > E.len - 0.5f) continue;
            float d = (p.x - E.ax) * E.nx + (p.z - E.az) * E.nz;  // afstand naar buiten
            if (d < E.dmin || d > E.dmax) continue;
            float skew = dl < 0.1f ? 1.0f : std::fabs((ddx * tz - ddz * tx) / dl);  // sinus van de hoek spoor - rand
            if (d > 2.8f && skew > 0.06f) continue;   // ver weg (eigen perrons Eindhoven): alleen evenwijdig spoor
            const bool own = E.dmin < -1.0f;  // eigen rechte perrons van Eindhoven Centraal
            if (d < (own ? 0.2f : 0.9f) && skew > (own ? 0.06f : 0.15f)) continue;  // (bijna) tegen/over de rand: alleen (bijna) evenwijdig spoor
            if (E.len < 25.0f && skew > 0.2f) continue;  // kort stuk (bocht, kop): alleen als het spoor er evenwijdig langs loopt
            // OSM: de dichtstbijzijnde rand telt (overlappende perronvlakken); eigen perrons: de rand die het best past
            float score = own ? std::fabs(d - 1.65f) : d;
            if (score < best) { best = score; bx = E.nx * (1.65f - d); bz = E.nz * (1.65f - d); }
        }
        if (best > 1e8f) continue;
        dx[n] = bx; dz[n] = bz; sd[n] = 0;
        pq.push({0, n});
        anchors++;
        maxMove = std::max(maxMove, std::hypot(bx, bz));
    }
    // vanaf de ankers langs het net uitlopen (60 m), met de verschuiving van het dichtstbijzijnde anker
    const float FADE = 60.0f;
    std::vector<int> src(N, -1);
    for (int n = 0; n < N; n++) if (sd[n] == 0) src[n] = n;
    while (!pq.empty()) {
        QE e = pq.top();
        pq.pop();
        if (e.first > sd[e.second]) continue;
        for (auto& m : nb[e.second]) {
            float d = e.first + m.second;
            if (d < sd[m.first] && d < FADE) { sd[m.first] = d; src[m.first] = src[e.second]; pq.push({d, m.first}); }
        }
    }
    // test: spoorpunten die over of te dicht (< 1,3 m: de trein steekt 1,4-1,5 m uit) langs een perron liggen
    auto tooClose = [&](const char* label) {
        if (!getenv("OV_RAILCHECK")) return;
        int bad = 0;
        float worst = 1e9f, wx = 0, wz = 0;
        for (const OsmPlatform& pf : platforms) {
            float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
            for (auto& q : pf.pts) { x0 = std::min(x0, q.first); x1 = std::max(x1, q.first); z0 = std::min(z0, q.second); z1 = std::max(z1, q.second); }
            for (int q = 0; q < N; q++) {
                const RailPoint& r = *P[q];
                if (r.x < x0 - 2 || r.x > x1 + 2 || r.z < z0 - 2 || r.z > z1 + 2 || std::fabs(r.y - (pf.height - 0.80f)) > 1.0f) continue;
                bool in = false;
                float best = 1e9f;
                for (size_t k = 0, j = pf.pts.size() - 1; k < pf.pts.size(); j = k++) {
                    float ax = pf.pts[j].first, az = pf.pts[j].second, bx = pf.pts[k].first, bz = pf.pts[k].second;
                    if ((bz > r.z) != (az > r.z) && r.x < (ax - bx) * (r.z - bz) / (az - bz) + bx) in = !in;
                    float ddx = bx - ax, ddz = bz - az, l2 = ddx * ddx + ddz * ddz;
                    float t = l2 > 0 ? clampf(((r.x - ax) * ddx + (r.z - az) * ddz) / l2, 0, 1) : 0;
                    best = std::min(best, std::hypot(r.x - ax - ddx * t, r.z - az - ddz * t));
                }
                float d = in ? -best : best;
                if (d < 1.3f) {
                    bad++;
                    if (d < worst) { worst = d; wx = r.x; wz = r.z; }
                    if (getenv("OV_RAILCHECK2")) printf("    dicht %s: %.2f m bij x %.1f z %.1f (perron %s)\n", label, d, r.x, r.z, pf.name.c_str());
                }
            }
        }
        printf("  %s: %d spoorpunten over/te dicht bij een perron (ergste %.2f m bij x %.0f z %.0f)\n", label, bad, worst, wx, wz);
    };
    tooClose("voor rechtleggen");
    std::vector<std::pair<float, float>> orig(N);
    for (int q = 0; q < N; q++) orig[q] = {P[q]->x, P[q]->z};
    int moved = 0;
    for (int q = 0; q < N; q++) {
        int n = id[q];
        if (src[n] < 0) continue;
        float t = sd[n] / FADE, w = sd[n] == 0 ? 1.0f : 1 - t * t * (3 - 2 * t);
        float mx = (sd[n] == 0 ? dx[n] : dx[src[n]]) * w, mz = (sd[n] == 0 ? dz[n] : dz[src[n]]) * w;
        if (std::fabs(mx) + std::fabs(mz) > 0.01f) moved++;
        P[q]->x += mx;
        P[q]->z += mz;
    }
    tooClose("na rechtleggen");
    if (const char* da = getenv("OV_DUMPAT")) {  // test: perrons en spoor rond een plek wegschrijven ("x z r bestand")
        float X = 0, Z = 0, R = 0;
        char fn[260] = {0};
        if (sscanf(da, "%f %f %f %259s", &X, &Z, &R, fn) == 4)
            if (FILE* o = fopen(fn, "w")) {
                for (const OsmPlatform& pf : platforms) {
                    bool nearP = false;
                    for (auto& q : pf.pts) nearP |= std::hypot(q.first - X, q.second - Z) < R;
                    if (!nearP) continue;
                    fprintf(o, "P %s|%.2f", pf.name.c_str(), pf.height);
                    for (auto& q : pf.pts) fprintf(o, " %.2f %.2f", q.first, q.second);
                    fprintf(o, "\n");
                }
                for (size_t l = 0; l < rails.size(); l++) {
                    bool any = false;
                    for (size_t k = 0; k < rails[l].pts.size() && !any; k++) {  // ook lange rechte stukken zonder knoop in de buurt
                        const auto& a = rails[l].pts[k];
                        const auto& b = rails[l].pts[k + 1 < rails[l].pts.size() ? k + 1 : k];
                        float ux = b.x - a.x, uz = b.z - a.z, uu = ux * ux + uz * uz;
                        float t = uu > 0 ? std::clamp(((X - a.x) * ux + (Z - a.z) * uz) / uu, 0.0f, 1.0f) : 0.0f;
                        any = std::hypot(a.x + t * ux - X, a.z + t * uz - Z) < R;
                    }
                    if (!any) continue;
                    fprintf(o, "R %zu", l);
                    for (size_t k = 0; k < rails[l].pts.size(); k++) fprintf(o, " %.2f %.2f %.2f %.2f %.2f", rails[l].pts[k].x, rails[l].pts[k].z, rails[l].pts[k].y, orig[base[l] + k].first, orig[base[l] + k].second);
                    fprintf(o, "\n");
                }
                fclose(o);
            }
    }
    if (getenv("OV_RAILCHECK")) {
        static const float TV[7] = {0, -30.68f, -11.73f, -7.23f, 7.99f, 12.94f, 30.37f};
        for (int t = 1; t <= 6; t++) {
            printf("  spoor %d:", t);
            for (auto& r : rails)
                for (auto& p : r.pts) {
                    float u, v;
                    gameToStation(p.x, p.z, u, v);
                    if (u > -160 && u < 330 && std::fabs(v - TV[t]) < 1.3f) printf(" %.0f:%.2f", u, v - TV[t]);
                }
            printf("\n");
        }
    }
    printf("Spoor langs perrons recht: %zu perronranden, %d ankers, %d punten verschoven (max %.2f m)\n", edges.size(), anchors, moved, maxMove);
}

// Station Best ligt in de Spoortunnel Best. De converter verlaagt het terrein onder elk OSM-perron tot net onder het
// perron (tegen terrein dat door perronkappen heen steekt), ook onder deze ondergrondse perrons: dan lag er een kuil tot
// op het spoor in het maaiveld, met zaagtandranden die als bergen in de tunnel staken. Hier gaat het maaiveld boven de
// tunnelsporen weer dicht (niet de laatste 9 m bij de tunnelmonden: daar begint de open bak).
void World::coverBestTunnel() {
    cover_.clear();
    float bx = 0, bz = 0;
    bool have = false;
    for (const MapPoint& p : points)
        if (p.kind == POINT_STATION && p.name == "Best") { bx = p.x; bz = p.z; have = true; }
    if (!have) return;
    int lines = 0, n = 0;
    for (const RailLine& r : rails) {
        if (!r.tunnel || r.pts.size() < 2) continue;
        bool nearBest = false;
        for (const RailPoint& p : r.pts)
            if (std::hypot(p.x - bx, p.z - bz) < 1500) { nearBest = true; break; }
        if (!nearBest) continue;
        lines++;
        float total = 0;
        for (size_t k = 1; k < r.pts.size(); k++) total += std::hypot(r.pts[k].x - r.pts[k - 1].x, r.pts[k].z - r.pts[k - 1].z);
        float acc = 0;
        for (size_t k = 0; k + 1 < r.pts.size(); k++) {
            const RailPoint &a = r.pts[k], &b = r.pts[k + 1];
            float len = std::hypot(b.x - a.x, b.z - a.z);
            int m = std::max(1, (int)(len / 2));
            for (int q = 0; q < m; q++) {
                float t = (float)q / m, s = acc + len * t;
                if (s < 9.0f || s > total - 9.0f) continue;
                TrackShift ts{a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t, a.y + (b.y - a.y) * t, 0};
                int tx0 = (int)std::floor((rdX(ts.x) - 10) / TILE), tx1 = (int)std::floor((rdX(ts.x) + 10) / TILE);
                int ty0 = (int)std::floor((rdY(ts.z) - 10) / TILE), ty1 = (int)std::floor((rdY(ts.z) + 10) / TILE);
                for (int ta = tx0; ta <= tx1; ta++)
                    for (int tb = ty0; tb <= ty1; tb++) cover_[((int64_t)(ta * TILE) << 32) | (uint32_t)(tb * TILE)].push_back(ts);
                n++;
            }
            acc += len;
        }
    }
    // perrons in de tunnel: ook hun buitenrand (zijperrons liggen tot 11 m van het spoor); per punt om de 2 m, alleen
    // waar het dichtstbijzijnde spoor een tunnelspoor is (het noordelijke stuk van de perrons ligt in de open bak)
    int pn = 0;
    std::vector<const RailLine*> nearRails;
    for (const RailLine& r : rails)
        for (const RailPoint& p : r.pts)
            if (std::hypot(p.x - bx, p.z - bz) < 1600) { nearRails.push_back(&r); break; }
    for (const OsmPlatform& pf : platforms) {
        if (pf.pts.size() < 3) continue;
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (auto& q : pf.pts) { x0 = std::min(x0, q.first); x1 = std::max(x1, q.first); z0 = std::min(z0, q.second); z1 = std::max(z1, q.second); }
        if (std::hypot((x0 + x1) / 2 - bx, (z0 + z1) / 2 - bz) > 1500) continue;
        for (float x = x0; x <= x1; x += 2.0f)
            for (float z = z0; z <= z1; z += 2.0f) {
                bool in = false;
                for (size_t k = 0, j = pf.pts.size() - 1; k < pf.pts.size(); j = k++)
                    if ((pf.pts[k].second > z) != (pf.pts[j].second > z) &&
                        x < (pf.pts[j].first - pf.pts[k].first) * (z - pf.pts[k].second) / (pf.pts[j].second - pf.pts[k].second) + pf.pts[k].first)
                        in = !in;
                if (!in) continue;
                float bd = 1e9f;
                bool tun = false;
                for (const RailLine* r : nearRails)
                    for (size_t k = 0; k < r->pts.size(); k++) {
                        float d = std::hypot(r->pts[k].x - x, r->pts[k].z - z);
                        if (d < bd) { bd = d; tun = r->tunnel && k >= 3 && k + 3 < r->pts.size(); }
                    }
                if (!tun || bd > 15) continue;
                TrackShift ts{x, z, pf.height - 0.80f, 0};
                int ta = (int)std::floor(rdX(x) / TILE), tb = (int)std::floor(rdY(z) / TILE);
                for (int a2 = ta - 1; a2 <= ta + 1; a2++)
                    for (int b2 = tb - 1; b2 <= tb + 1; b2++) cover_[((int64_t)(a2 * TILE) << 32) | (uint32_t)(b2 * TILE)].push_back(ts);
                pn++;
            }
    }
    // onder de stationshal juist geen maaiveld: daar zijn de trapgaten naar de perrons (in beeld is het terrein er al
    // weggesneden, maar heightAt telde het nog als grond: dan liep je op een onzichtbare vloer boven het trapgat)
    bestHall_.clear();
    for (const WorldFeature& f : features)
        if (f.kind == FEAT_STATION_HALL)
            for (const Vec3& q : f.pts) bestHall_.push_back({q.x, q.z});
    bestHallLow_ = 1e9f;
    for (const RailLine* r : nearRails)
        for (const RailPoint& p : r->pts)
            if (std::hypot(p.x - bx, p.z - bz) < 200) bestHallLow_ = std::min(bestHallLow_, p.y - 1.0f);
    if (!bestHall_.empty()) {
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (auto& q : bestHall_) { x0 = std::min(x0, q.first); x1 = std::max(x1, q.first); z0 = std::min(z0, q.second); z1 = std::max(z1, q.second); }
        bestHallBox_[0] = x0; bestHallBox_[1] = x1; bestHallBox_[2] = z0; bestHallBox_[3] = z1;
        int ta0 = (int)std::floor(rdX(x0) / TILE), ta1 = (int)std::floor(rdX(x1) / TILE), tb0 = (int)std::floor(rdY(z1) / TILE), tb1 = (int)std::floor(rdY(z0) / TILE);
        for (int a2 = ta0; a2 <= ta1; a2++)
            for (int b2 = tb0; b2 <= tb1; b2++) cover_[((int64_t)(a2 * TILE) << 32) | (uint32_t)(b2 * TILE)];  // tegel meenemen
    }
    printf("Tunnel Best: maaiveld dicht boven %d sporen (%d punten) en %d perronpunten\n", lines, n, pn);
}

void World::shiftTerrain(int tileX, int tileY, int n, std::vector<float>& h) const {
    if (n < 2) return;
    auto cv = cover_.find(((int64_t)tileX << 32) | (uint32_t)tileY);
    if (cv != cover_.end()) {
        // tunnel Best: terrein dat in het tunnelprofiel zakt (tot 6,4 m boven het spoor) weer dicht, tot 6,9 m
        const float sp = (float)TILE / (n - 1), R = 7.0f;
        for (const TrackShift& ts : cv->second) {
            float fx = (float)((rdX(ts.x) - tileX) / sp), fy = (float)((tileY + TILE - rdY(ts.z)) / sp);
            int r = (int)(R / sp) + 1;
            for (int j = std::max(0, (int)fy - r); j <= std::min(n - 1, (int)fy + r + 1); j++)
                for (int i = std::max(0, (int)fx - r); i <= std::min(n - 1, (int)fx + r + 1); i++) {
                    if (std::hypot(i - fx, j - fy) * sp > R) continue;
                    float& hh = h[(size_t)j * n + i];
                    if (hh < ts.y + 6.4f) hh = ts.y + 6.9f;
                }
        }
    }
    auto it = trackShift_.find(((int64_t)tileX << 32) | (uint32_t)tileY);
    if (it == trackShift_.end()) return;
    const float sp = (float)TILE / (n - 1), R = 9.0f;
    std::vector<float> bd((size_t)n * n, 1e9f), by((size_t)n * n, 0), bs((size_t)n * n, 0);
    for (const TrackShift& ts : it->second) {
        float fx = (float)((rdX(ts.x) - tileX) / sp), fy = (float)((tileY + TILE - rdY(ts.z)) / sp);
        int r = (int)(R / sp) + 1;
        for (int j = std::max(0, (int)fy - r); j <= std::min(n - 1, (int)fy + r + 1); j++)
            for (int i = std::max(0, (int)fx - r); i <= std::min(n - 1, (int)fx + r + 1); i++) {
                float d = std::hypot(i - fx, j - fy) * sp;
                size_t q = (size_t)j * n + i;
                if (d < bd[q]) { bd[q] = d; by[q] = ts.y; bs[q] = ts.dy; }
            }
    }
    for (size_t q = 0; q < h.size(); q++) {
        if (bd[q] > R) continue;
        float oldY = by[q] - bs[q];
        if (h[q] < std::min(oldY, by[q]) - 2.0f || h[q] > std::max(oldY, by[q]) + 4.0f) continue;  // onderdoorgang, gebouwdek
        float w = 1 - clampf((bd[q] - 5.5f) / (R - 5.5f), 0, 1);
        float want = h[q] + bs[q];
        if (bd[q] < 5.5f) want = clampf(want, by[q] - 0.8f, by[q] - 0.35f);  // niet door het ballastbed, geen kuil eronder
        h[q] += (want - h[q]) * w;
    }
}

// ---------- hoogte ----------
const World::HeightTile* World::heightTile(int idx) const {
    auto it = heights_.find(idx);
    if (it != heights_.end()) {
        lru_.remove(idx);
        lru_.push_front(idx);
        return &it->second;
    }
    const Tile& t = tiles_[idx];
    HeightTile ht;
    // hoofdthread: niet wachten op een download (dan tijdelijk geen hoogte, de tegel komt vanzelf binnen)
    std::string hp = DataStore::peek("world/tiles/" + tileName(t.x, t.y) + ".bin");
    if (hp.empty()) {
        static HeightTile none;
        return &none;
    }
    FILE* f = fopen(hp.c_str(), "rb");
    if (f) {
        uint32_t magic = 0; int32_t ver = 0, tx, ty, n = 0; uint8_t det;
        readT(f, magic); readT(f, ver); readT(f, tx); readT(f, ty); readT(f, det); readT(f, n);
        if (magic == TILE_MAGIC && n > 1 && n < 4096) {
            ht.n = n;
            ht.h.resize((size_t)n * n);
            if (fread(ht.h.data(), 4, ht.h.size(), f) != ht.h.size()) ht.n = 0;
            else shiftTerrain(t.x, t.y, n, ht.h);
        }
        fclose(f);
    }
    if (lru_.size() >= 160) { heights_.erase(lru_.back()); lru_.pop_back(); }
    lru_.push_front(idx);
    return &(heights_[idx] = std::move(ht));
}

bool World::inBestHall(float x, float z) const {
    if (bestHall_.size() < 3 || x < bestHallBox_[0] || x > bestHallBox_[1] || z < bestHallBox_[2] || z > bestHallBox_[3]) return false;
    bool in = false;
    for (size_t k = 0, m = bestHall_.size() - 1; k < bestHall_.size(); m = k++) {
        auto A = bestHall_[m], Bq = bestHall_[k];
        if ((Bq.second > z) != (A.second > z) && x < (A.first - Bq.first) * (z - Bq.second) / (A.second - Bq.second) + Bq.first) in = !in;
    }
    return in;
}

bool World::inBestCut(float x, float z, float margin) const {
    for (const CutRect& r : bestCut_) {
        float dx = x - r.cx, dz = z - r.cz;
        float a = dx * r.ax + dz * r.az, b = -dx * r.az + dz * r.ax;
        if (std::fabs(a) < r.ha + margin && std::fabs(b) < r.hb + margin) return true;
    }
    return false;
}

float World::heightAt(float x, float z) const {
    double rx = rdX(x), ry = rdY(z);
    // Best: in de trappenhuizen geen terrein (anders liep je over schuine terreinvlakjes omhoog naast de trap)
    if (!bestCut_.empty() && inBestCut(x, z, 0.3f)) return -10.0f;
    // onder de stationshal van Best: geen grond (de hal heeft een eigen vloer, daaronder liggen tunnel en perrons)
    if (inBestHall(x, z)) return -10.0f;
    // Zwolle: in de trapgaten en opgangen is geen terrein (daar lopen trappen en roltrappen naar de tunnel)
    if (Zwolle::isNear(rx, ry, 0) && Zwolle::cut(rx, ry, 0.0f)) return -10.0f;
    int idx = findTile(rx, ry);
    if (idx < 0) return 17.0f;
    std::lock_guard<std::mutex> lock(heightMx_);
    const HeightTile* ht = heightTile(idx);
    if (!ht || ht->n < 2) return 17.0f;
    const Tile& t = tiles_[idx];
    int n = ht->n;
    float sp = (float)TILE / (n - 1);
    float fx = clampf((float)((rx - t.x) / sp), 0, n - 1.001f);
    float fy = clampf((float)((t.y + TILE - ry) / sp), 0, n - 1.001f);
    int i = (int)fx, j = (int)fy;
    float tx = fx - i, ty = fy - j;
    auto H = [&](int a, int b) { return ht->h[(size_t)b * n + a]; };
    float h = (H(i, j) * (1 - tx) + H(i + 1, j) * tx) * (1 - ty) + (H(i, j + 1) * (1 - tx) + H(i + 1, j + 1) * tx) * ty;
    return t.detail ? h : h - 0.4f;
}

// ---------- streaming ----------
float World::tileDistance(const Tile& t, Vec3 p) const {
    double rx = rdX(p.x), ry = rdY(p.z);
    double dx = std::max({(double)t.x - rx, 0.0, rx - (t.x + TILE)});
    double dy = std::max({(double)t.y - ry, 0.0, ry - (t.y + TILE)});
    return (float)std::sqrt(dx * dx + dy * dy);
}

void World::requestTile(int idx, bool withGround) {
    Tile& t = tiles_[idx];
    bool groundOnly = t.state == 2;
    t.state = groundOnly ? 2 : 1;
    t.wantGround = withGround;
    EnterCriticalSection(&sh_->cs);
    sh_->jobs.push_back({idx, withGround, groundOnly});
    LeaveCriticalSection(&sh_->cs);
    WakeConditionVariable(&sh_->cv);
}

void World::unloadTile(Tile& t) {
    destroyMesh(t.terrain);
    for (auto* v : {&t.buildings, &t.ground, &t.details}) {
        for (Mesh& m : *v) destroyMesh(m);
        v->clear();
    }
    if (t.photoSlot >= 0) freePhoto_.push_back(t.photoSlot);
    if (t.groundSlot >= 0) freeGround_.push_back(t.groundSlot);
    if (t.coarseSlot >= 0) freeCoarse_.push_back(t.coarseSlot);
    t.photoSlot = t.groundSlot = t.coarseSlot = -1;
    t.state = 0;
    t.wantGround = false;
    int c = (t.x - gx0_) / TILE, r = (t.y - gy0_) / TILE;
    float* L = &lookup_[((size_t)r * gcols_ + c) * 4];
    L[0] = L[1] = L[2] = 0;
    lookupDirty_ = true;
}

void World::finishLoad(TileLoad* r) {
    Tile& t = tiles_[r->idx];
    int c = (t.x - gx0_) / TILE, row = (t.y - gy0_) / TILE;
    float* L = &lookup_[((size_t)row * gcols_ + c) * 4];
    if (r->ok && r->n > 1) {
        // hoogtes meteen in de cache
        std::lock_guard<std::mutex> lock(heightMx_);
        if (!heights_.count(r->idx)) {
            if (lru_.size() >= 160) { heights_.erase(lru_.back()); lru_.pop_back(); }
            lru_.push_front(r->idx);
            heights_[r->idx] = HeightTile{r->n, r->h};
        }
    }
    if (!r->groundOnly) {
        if (t.state != 1) { delete r; return; }  // intussen weer opgeruimd
        t.terrain = createMesh(r->tv, r->ti);
        t.bmin = t.terrain.bmin; t.bmax = t.terrain.bmax;
        for (int g = 0; g < 3; g++) {
            std::vector<Mesh>& dst = g == 0 ? t.buildings : g == 1 ? t.ground : t.details;
            for (size_t k = 0; k < r->mv[g].size(); k++) {
                dst.push_back(createMesh(r->mv[g][k], r->mi[g][k]));
                Mesh& m = dst.back();
                t.bmin = Vec3(std::min(t.bmin.x, m.bmin.x), std::min(t.bmin.y, m.bmin.y), std::min(t.bmin.z, m.bmin.z));
                t.bmax = Vec3(std::max(t.bmax.x, m.bmax.x), std::max(t.bmax.y, m.bmax.y), std::max(t.bmax.z, m.bmax.z));
            }
        }
        if (!r->photo.empty()) {
            if (t.detail && !freePhoto_.empty()) {
                t.photoSlot = freePhoto_.back();
                freePhoto_.pop_back();
                glBindTexture(GL_TEXTURE_2D_ARRAY, photoTex_);
                for (int l = 0; l < (int)r->photo.size() && l < photoLevels_; l++) {
                    int s = std::max(1, r->photoSize >> l);
                    glCompressedTexSubImage3D(GL_TEXTURE_2D_ARRAY, l, 0, 0, t.photoSlot, s, s, 1, GL_COMPRESSED_RGB_S3TC_DXT1_EXT,
                                              (GLsizei)r->photo[l].size(), r->photo[l].data());
                }
                L[0] = t.photoSlot + 1.0f;
            } else if (!t.detail && !freeCoarse_.empty()) {
                t.coarseSlot = freeCoarse_.back();
                freeCoarse_.pop_back();
                glBindTexture(GL_TEXTURE_2D_ARRAY, coarseTex_);
                for (int l = 0; l < (int)r->photo.size(); l++) {
                    int s = std::max(1, r->photoSize >> l);
                    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, l, 0, 0, t.coarseSlot, s, s, 1, GL_RGB, GL_UNSIGNED_BYTE, r->photo[l].data());
                }
                L[2] = t.coarseSlot + 1.0f;
            }
        }
        t.state = 2;
    }
    if (!r->ground.empty() && t.state == 2 && t.groundSlot < 0 && t.wantGround && !freeGround_.empty()) {
        t.groundSlot = freeGround_.back();
        freeGround_.pop_back();
        glBindTexture(GL_TEXTURE_2D_ARRAY, groundTex_);
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, t.groundSlot, GROUND_PX, GROUND_PX, 1, GL_RED, GL_UNSIGNED_BYTE, r->ground.data());
        L[1] = t.groundSlot + 1.0f;
    }
    lookupDirty_ = true;
    delete r;
}

void World::update(Vec3 cam) {
    cam_ = cam;
    // klaargezette tegels verwerken (max. een paar per frame tegen haperen)
    std::vector<TileLoad*> done;
    EnterCriticalSection(&sh_->cs);
    int pending = (int)sh_->jobs.size() + sh_->busy;
    size_t take = std::min<size_t>(sh_->done.size(), 3);
    done.assign(sh_->done.begin(), sh_->done.begin() + take);
    sh_->done.erase(sh_->done.begin(), sh_->done.begin() + take);
    pending += (int)sh_->done.size();
    LeaveCriticalSection(&sh_->cs);
    for (TileLoad* r : done) finishLoad(r);

    // opruimen en aanvragen
    std::vector<std::pair<float, int>> want;
    for (int i = 0; i < (int)tiles_.size(); i++) {
        Tile& t = tiles_[i];
        float d = tileDistance(t, cam);
        float R = t.detail ? DETAIL_RADIUS : COARSE_RADIUS;
        if (t.state == 2 && d > R + 300) { unloadTile(t); continue; }
        if (t.state == 2 && t.groundSlot >= 0 && d > GROUND_RADIUS + 250) {
            freeGround_.push_back(t.groundSlot);
            t.groundSlot = -1;
            t.wantGround = false;
            int c = (t.x - gx0_) / TILE, r = (t.y - gy0_) / TILE;
            lookup_[((size_t)r * gcols_ + c) * 4 + 1] = 0;
            lookupDirty_ = true;
        }
        if (t.state == 0 && d < R) want.push_back({d, i});
        else if (t.state == 2 && t.detail && t.groundSlot < 0 && !t.wantGround && d < GROUND_RADIUS && !freeGround_.empty()) want.push_back({d - 1e5f, i});
    }
    std::sort(want.begin(), want.end());
    for (auto& w : want) {
        if (pending >= 6) break;
        Tile& t = tiles_[w.second];
        bool ground = t.detail && tileDistance(t, cam) < GROUND_RADIUS;
        if (t.state == 0 && t.detail && freePhoto_.size() <= (size_t)pending) continue;  // geen fotoslot meer vrij
        requestTile(w.second, ground);
        pending++;
    }
    if (lookupDirty_) {
        glBindTexture(GL_TEXTURE_2D, lookupTex_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, gcols_, grows_, GL_RGBA, GL_FLOAT, lookup_.data());
        lookupDirty_ = false;
    }
}

bool World::streamingIdle() const {
    EnterCriticalSection(&sh_->cs);
    bool idle = sh_->jobs.empty() && sh_->busy == 0 && sh_->done.empty();
    LeaveCriticalSection(&sh_->cs);
    if (!idle) return false;
    for (const Tile& t : tiles_) {
        float d = tileDistance(t, cam_);
        if (t.state == 0 && d < (t.detail ? DETAIL_RADIUS : COARSE_RADIUS)) return false;
    }
    return true;
}

int World::loadedTiles() const {
    int n = 0;
    for (const Tile& t : tiles_) n += t.state == 2;
    return n;
}

std::function<void()> World::preloadTick;

void World::preload(Vec3 pos) {
    // lokaal: hooguit ~40 s; met een server mag het langer duren (eerste keer downloaden)
    double limit = DataStore::remote() ? 300.0 : 40.0;
    DWORD t0 = GetTickCount(), lastTick = t0;
    for (;;) {
        update(pos);
        if (streamingIdle()) break;
        Sleep(2);
        DWORD now = GetTickCount();
        if (preloadTick && now - lastTick > 200) { preloadTick(); lastTick = now; }
        if ((now - t0) / 1000.0 > limit) break;
    }
    update(pos);
}

// ---------- tekenen ----------
void World::beginDraw(const Mat4& viewProj, Vec3 cam) {
    frustum_.fromMatrix(viewProj);
    cam_ = cam;
    glUseProgram(prog_);
    // camera-relatief tekenen als main een relatieve kijkmatrix heeft gegeven (anders: absoluut, oorsprong 0)
    origin_ = hasRel_ ? cam : Vec3(0, 0, 0);
    glUniformMatrix4fv(uViewProj_, 1, GL_FALSE, hasRel_ ? relVP_.m : viewProj.m);
    glUniform3f(glGetUniformLocation(prog_, "uOrigin"), origin_.x, origin_.y, origin_.z);
    setModel(Mat4::identity());
    Vec3 sun = normalize(sunDir);
    glUniform3f(uSun_, sun.x, sun.y, sun.z);
    glUniform3f(glGetUniformLocation(prog_, "uSunCol"), sunColor.x, sunColor.y, sunColor.z);
    glUniform1f(glGetUniformLocation(prog_, "uAmb"), ambient);
    glUniform3f(uCam_, cam.x, cam.y, cam.z);
    glUniform3f(uFog_, skyColor.x, skyColor.y, skyColor.z);
    glUniform3f(uSky_, skyColor.x, skyColor.y, skyColor.z);
    glUniform1f(uFogDist_, fogDistance);
    glUniform2f(uGridOrigin_, (float)(ORIGIN_X - gx0_), (float)(ORIGIN_Y - gy0_));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, photoTex_);
    glUniform1i(uPhoto_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D_ARRAY, groundTex_);
    glUniform1i(uGround_, 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, signTex_);
    glUniform1i(uSigns_, 2);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, boardTex_ ? boardTex_ : signTex_);
    glUniform1i(uBoards_, 5);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D_ARRAY, coarseTex_);
    glUniform1i(uCoarse_, 3);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, lookupTex_);
    glUniform1i(uLookup_, 4);
    glActiveTexture(GL_TEXTURE0);
}

void World::beginTransparent() {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    setMode(MODE_OBJECT);
    setModel(Mat4::identity());
}

void World::endTransparent() {
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void World::setMode(DrawMode m) { glUniform1i(uMode_, (int)m); }
void World::setModel(const Mat4& m) {
    Mat4 r = m;
    r.m[12] -= origin_.x; r.m[13] -= origin_.y; r.m[14] -= origin_.z;  // relatief t.o.v. de camera
    glUniformMatrix4fv(uModel_, 1, GL_FALSE, r.m);
}

void World::drawStatic() {
    drawnChunks = 0;
    setModel(Mat4::identity());
    setMode(MODE_GROUND);
    for (const Tile& t : tiles_) {
        if (t.state != 2 || !frustum_.boxVisible(t.bmin, t.bmax)) continue;
        drawMesh(t.terrain);
        drawnChunks++;
        for (const Mesh& m : t.ground)
            if (frustum_.boxVisible(m.bmin, m.bmax)) drawMesh(m);
    }
    setMode(MODE_OBJECT);
    for (const Tile& t : tiles_) {
        if (t.state != 2 || !t.detail || !frustum_.boxVisible(t.bmin, t.bmax)) continue;
        float d = tileDistance(t, cam_);
        if (d > drawDistance) continue;
        for (const Mesh& m : t.buildings)
            if (boxDistance(cam_, m.bmin, m.bmax) < drawDistance && frustum_.boxVisible(m.bmin, m.bmax)) { drawMesh(m); drawnChunks++; }
        const float detailDist = std::min(1300.0f, drawDistance * detailFactor);
        if (d < detailDist)
            for (const Mesh& m : t.details)
                if (boxDistance(cam_, m.bmin, m.bmax) < detailDist && frustum_.boxVisible(m.bmin, m.bmax)) { drawMesh(m); drawnChunks++; }
    }
    glBindVertexArray(0);
}
