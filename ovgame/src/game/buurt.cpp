#include "buurt.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include "../common/worldformat.h"
#include "../engine/meshbuilder.h"
#include "../third_party/earcut.hpp"

namespace {
inline Vec3 G(double x, double y, double z) { return Vec3(WorldFormat::gameX(x), (float)z, WorldFormat::gameZ(y)); }
inline float hash01(uint32_t s, int k) {
    uint32_t h = s * 2654435761u + (uint32_t)k * 40503u + 0x9e3779b9u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (h & 0xffffff) / (float)0x1000000;
}
const Vec3 BRICKS[] = {{0.55f, 0.27f, 0.20f}, {0.48f, 0.24f, 0.18f}, {0.62f, 0.36f, 0.26f}, {0.42f, 0.30f, 0.24f}, {0.86f, 0.84f, 0.80f}, {0.66f, 0.52f, 0.40f}};
const Vec3 ROOFS[] = {{0.22f, 0.22f, 0.24f}, {0.40f, 0.20f, 0.14f}, {0.30f, 0.28f, 0.27f}, {0.18f, 0.18f, 0.20f}};
const Vec3 PLASTER(0.90f, 0.89f, 0.86f), CEIL(0.94f, 0.94f, 0.93f), FRAMEW(0.93f, 0.93f, 0.91f), FRAMED(0.18f, 0.18f, 0.19f), GLASSC(0.28f, 0.33f, 0.36f);
const Vec3 WOODF(0.58f, 0.42f, 0.27f), WOODD(0.36f, 0.25f, 0.16f), BLACK(0.06f, 0.06f, 0.07f), STEEL(0.70f, 0.71f, 0.72f);

// vlak 3D-polygoon trianguleren (beide kanten)
void polygon(MeshBuilder& mb, const std::vector<Vec3>& p, Vec3 col, float ex) {
    if (p.size() < 3) return;
    Vec3 n(0, 0, 0);
    for (size_t i = 0; i < p.size(); i++) {
        const Vec3 &a = p[i], &b = p[(i + 1) % p.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    float l = length(n);
    if (l < 1e-6f) return;
    n = n * (1.0f / l);
    int drop = std::fabs(n.x) > std::fabs(n.y) ? (std::fabs(n.x) > std::fabs(n.z) ? 0 : 2) : (std::fabs(n.y) > std::fabs(n.z) ? 1 : 2);
    using P2 = std::array<float, 2>;
    std::vector<std::vector<P2>> poly(1);
    for (const Vec3& q : p) poly[0].push_back(drop == 0 ? P2{q.y, q.z} : drop == 1 ? P2{q.x, q.z} : P2{q.x, q.y});
    std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(poly);
    uint32_t base = (uint32_t)mb.v.size();
    for (const Vec3& q : p) mb.vert(q, n, col, ex);
    for (uint32_t k : idx) mb.i.push_back(base + k);
    base = (uint32_t)mb.v.size();
    for (const Vec3& q : p) mb.vert(q, n * -1.0f, col * 0.85f, ex);
    for (size_t k = 0; k + 2 < idx.size(); k += 3) mb.i.insert(mb.i.end(), {base + idx[k], base + idx[k + 2], base + idx[k + 1]});
}
std::vector<Vec3> clipAbove(const std::vector<Vec3>& p, float y0) {
    std::vector<Vec3> out;
    for (size_t i = 0; i < p.size(); i++) {
        const Vec3 &a = p[i], &b = p[(i + 1) % p.size()];
        bool ina = a.y >= y0, inb = b.y >= y0;
        if (ina) out.push_back(a);
        if (ina != inb) out.push_back(a + (b - a) * ((y0 - a.y) / (b.y - a.y)));
    }
    return out;
}
// horizontaal vlak (grondvlak-vorm) op hoogte y, met optioneel een gat
void floorPoly(MeshBuilder& mb, const std::vector<Vec3>& ring, float y, Vec3 col, float ex, bool up, const std::vector<Vec3>* hole = nullptr) {
    using P2 = std::array<float, 2>;
    std::vector<std::vector<P2>> poly(1);
    for (const Vec3& p : ring) poly[0].push_back({p.x, p.z});
    if (hole) { poly.emplace_back(); for (const Vec3& p : *hole) poly.back().push_back({p.x, p.z}); }
    std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(poly);
    uint32_t base = (uint32_t)mb.v.size();
    for (auto& r : poly)
        for (auto& p : r) mb.vert(Vec3(p[0], y, p[1]), Vec3(0, up ? 1.0f : -1.0f, 0), col, ex);
    for (size_t k = 0; k + 2 < idx.size(); k += 3) {
        if (up) mb.i.insert(mb.i.end(), {base + idx[k], base + idx[k + 1], base + idx[k + 2]});
        else mb.i.insert(mb.i.end(), {base + idx[k], base + idx[k + 2], base + idx[k + 1]});
    }
}
// lage bol (kruin, struik) met kleurvariatie
void blob(MeshBuilder& mb, Vec3 c, float rx, float ry, Vec3 col, uint32_t seed, int sl = 7, int st = 5) {
    uint32_t base = (uint32_t)mb.v.size();
    for (int j = 0; j <= st; j++) {
        float v = PI * j / st;
        for (int i = 0; i <= sl; i++) {
            float u = 2 * PI * (i % sl) / sl;
            Vec3 n(std::sin(v) * std::cos(u), std::cos(v), std::sin(v) * std::sin(u));
            float jit = (j == 0 || j == st) ? 1.0f : 0.85f + 0.3f * hash01(seed, j * 31 + (i % sl));
            Vec3 p = c + Vec3(n.x * rx * jit, n.y * ry * jit, n.z * rx * jit);
            float shade = (0.80f + 0.35f * hash01(seed + 7, j * 17 + (i % sl))) * (0.75f + 0.25f * (n.y * 0.5f + 0.5f));
            mb.vert(p, n, col * shade, EX_PLAIN);
        }
    }
    for (int j = 0; j < st; j++)
        for (int i = 0; i < sl; i++) {
            uint32_t a = base + j * (sl + 1) + i, b = a + 1, c2 = a + (sl + 1), d = c2 + 1;
            mb.i.insert(mb.i.end(), {a, c2, b, b, c2, d});
        }
}
bool inPoly(const std::vector<std::pair<float, float>>& r, float x, float z) {
    bool in = false;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        if ((r[i].second > z) != (r[j].second > z) && x < (r[j].first - r[i].first) * (z - r[i].second) / (r[j].second - r[i].second) + r[i].first) in = !in;
    return in;
}
int64_t ckey(int x, int z) { return ((int64_t)x << 32) ^ (uint32_t)z; }
}  // namespace

// ============================== bouwen ==============================
void Buurt::build(const World& world, Collision& col, const std::string& dataDir) {
    std::ifstream in(dataDir + "/bus/buurt.txt");
    if (!in) return;
    std::unordered_map<int64_t, MeshBuilder> ext;  // buitenkant per cel van 60 m
    MeshBuilder gl;
    auto chunk = [&](Vec3 p) -> MeshBuilder& { return ext[ckey((int)std::floor(p.x / 60), (int)std::floor(p.z / 60))]; };
    struct RawHouse { uint32_t seed; float g, dmin, dmax; int front; std::vector<Vec3> ring; std::vector<int> shared; std::vector<std::vector<Vec3>> walls, roofs; };
    std::vector<RawHouse> raws;
    std::vector<std::pair<Vec3, uint32_t>> trees;
    std::vector<std::vector<std::pair<float, float>>> shrubs;
    struct Item { std::string kind; Vec3 p; float a, b, ang; };
    std::vector<Item> items;
    std::string line;
    RawHouse* cur = nullptr;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string k;
        ls >> k;
        if (k == "huis") {
            raws.emplace_back();
            cur = &raws.back();
            int n;
            ls >> cur->seed >> cur->g >> cur->dmin >> cur->dmax >> cur->front >> n;
        } else if (k == "ring" && cur) {
            double x, y;
            int sh;
            while (ls >> x >> y >> sh) { cur->ring.push_back(G(x, y, cur->g)); cur->shared.push_back(sh); }
        } else if ((k == "muur" || k == "dak") && cur) {
            std::vector<Vec3> poly;
            double x, y, z;
            while (ls >> x >> y >> z) poly.push_back(G(x, y, z));
            if (poly.size() > 1 && length(poly.front() - poly.back()) < 1e-3f) poly.pop_back();
            (k == "muur" ? cur->walls : cur->roofs).push_back(poly);
        } else if (k == "eind") {
            cur = nullptr;
        } else if (k == "boom") {
            double x, y;
            uint32_t s;
            ls >> x >> y >> s;
            trees.push_back({G(x, y, 0), s});
        } else if (k == "gras" || k == "heester") {
            std::vector<std::pair<float, float>> r;
            double x, y;
            while (ls >> x >> y) r.push_back({WorldFormat::gameX(x), WorldFormat::gameZ(y)});
            if (r.size() >= 3) (k == "gras" ? grassPolys_ : shrubs).push_back(r);
        } else if (k == "meubel") {
            std::string kind;
            double x, y;
            ls >> kind >> x >> y;
            items.push_back({kind, G(x, y, 0), 0, 0, 0});
        } else if (k == "speel") {
            std::string kind;
            double x, y;
            float a, b, ang;
            ls >> kind >> x >> y >> a >> b >> ang;
            items.push_back({kind, G(x, y, 0), a, b, ang});
        }
    }
    // middelpunt (voor afstand/tekenen)
    Vec3 cs(0, 0, 0);
    for (const RawHouse& r : raws) cs = cs + r.ring[0] * (1.0f / std::max<size_t>(1, raws.size()));
    center_ = cs;
    radius_ = 0;
    for (const RawHouse& r : raws) radius_ = std::max(radius_, std::hypot(r.ring[0].x - cs.x, r.ring[0].z - cs.z) + 30);

    // ---------------- huizen ----------------
    for (const RawHouse& rh : raws) {
        const uint32_t S = rh.seed;
        const int n = (int)rh.ring.size();
        if (n < 3) continue;
        // vloerhoogte: maaiveld of hoger als het terrein (DTM onder het pand) erboven uitkomt
        float gTer = rh.g;
        {
            Vec3 cc(0, 0, 0);
            for (const Vec3& p : rh.ring) cc = cc + p * (1.0f / n);
            gTer = std::max(gTer, world.heightAt(cc.x, cc.z));
            for (const Vec3& p : rh.ring) gTer = std::max(gTer, world.heightAt(p.x + (cc.x - p.x) * 0.15f, p.z + (cc.z - p.z) * 0.15f));
        }
        const float g = gTer + 0.03f, H = std::max(2.8f, rh.dmin - g);
        const bool two = H >= 5.0f;
        const float SLAB = 2.8f, C0 = two ? 2.6f : std::min(H - 0.1f, 3.0f), C1 = two ? std::min(H - 0.08f, 5.4f) : 0;
        Vec3 brick = BRICKS[(S >> 3) % 6], roofc = ROOFS[(S >> 7) % 4];
        bool darkFrames = hash01(S, 1) < 0.3f;
        Vec3 frame = darkFrames ? FRAMED : FRAMEW;
        MeshBuilder ib, ig;  // interieur (alleen dichtbij getekend)
        Vec3 fa = rh.ring[rh.front], fb = rh.ring[(rh.front + 1) % n];
        fa.y = fb.y = 0;  // P() telt de hoogte zelf op
        Vec3 along = fb - fa;
        along.y = 0;
        float W = length(along);
        along = along * (1.0f / W);
        Vec3 c(0, 0, 0);
        for (const Vec3& p : rh.ring) c = c + p * (1.0f / n);
        Vec3 inward(-along.z, 0, along.x);
        if (dot(c - fa, inward) < 0) inward = inward * -1.0f;
        float D = 0;
        for (const Vec3& p : rh.ring) D = std::max(D, dot(p - fa, inward));
        auto P = [&](float u, float v, float y) { return fa + along * u + inward * v + Vec3(0, y, 0); };
        float hIn = std::atan2(inward.x, inward.z);
        auto box = [&](MeshBuilder& mb, float u0, float u1, float v0, float v1, float y0, float y1, Vec3 cc, float ex = EX_PLAIN) {
            Vec3 m = P((u0 + u1) / 2, (v0 + v1) / 2, g + (y0 + y1) / 2);
            mb.orientedBox(m, {u1 - u0, y1 - y0, v1 - v0}, hIn, cc, ex);
        };
        auto solid = [&](float u0, float u1, float v0, float v1, float y0, float y1) {
            Vec3 m = P((u0 + u1) / 2, (v0 + v1) / 2, 0);
            col.addBox({m.x, m.z, inward.x, inward.z, (v1 - v0) / 2, (u1 - u0) / 2, g + y0, g + y1});
        };
        // trap (langs de zijwand, beginnend achter de voordeur) en deur
        const float SW = 0.9f, SV0 = 1.0f, SV1 = std::min(4.6f, D - 2.0f);
        bool stairs = two && W >= 4.0f && D >= 6.5f && SV1 - SV0 > 3.0f;
        float su0 = 0.25f, su1 = su0 + SW;
        float doorU = stairs ? std::min(W - 0.7f, su1 + 0.8f) : std::clamp(W * 0.3f, 0.8f, W - 0.8f);
        // ---- gevels met openingen ----
        for (int e = 0; e < n; e++) {
            Vec3 a = rh.ring[e], b = rh.ring[(e + 1) % n];
            Vec3 dir = b - a;
            dir.y = 0;
            float L = length(dir);
            if (L < 0.05f) continue;
            dir = dir * (1.0f / L);
            Vec3 nIn(-dir.z, 0, dir.x);
            if (dot(c - (a + b) * 0.5f, nIn) < 0) nIn = nIn * -1.0f;
            float he = std::atan2(dir.x, dir.z);
            struct Hole { float x0, x1, y0, y1; bool door; };
            std::vector<Hole> holes;
            bool shared = rh.shared[e] != 0;
            float doorX = -1;
            if (e == rh.front) {
                // voordeur: positie langs deze rand (front loopt van fa naar fb, zelfde richting als dir)
                doorX = doorU;
                holes.push_back({doorX - 0.5f, doorX + 0.5f, 0.0f, 2.25f, true});
            }
            if (!shared && L > 1.6f) {
                int nw = std::max(1, (int)((L - 0.8f) / 2.3f));
                for (int k = 0; k < nw; k++) {
                    float x = L * (k + 0.5f) / nw;
                    float hw = std::min(0.75f, L / nw / 2 - 0.35f);
                    if (hw < 0.3f) continue;
                    bool clash = doorX >= 0 && std::fabs(x - doorX) < hw + 0.9f;
                    if (!clash) holes.push_back({x - hw, x + hw, 0.85f, 2.2f, false});
                    if (two && H > 5.0f) holes.push_back({x - hw, x + hw, SLAB + 0.85f, std::min(SLAB + 2.2f, H - 0.25f), false});
                }
            }
            // verticale stroken: dicht waar geen opening is
            std::vector<float> cuts{0, L};
            for (const Hole& h : holes) { cuts.push_back(std::clamp(h.x0, 0.0f, L)); cuts.push_back(std::clamp(h.x1, 0.0f, L)); }
            std::sort(cuts.begin(), cuts.end());
            auto wallBox = [&](MeshBuilder& mb, float x0, float x1, float y0, float y1, float t0, float t1, Vec3 cc, float ex) {
                Vec3 m = a + dir * ((x0 + x1) / 2) + nIn * ((t0 + t1) / 2) + Vec3(0, (y0 + y1) / 2, 0);
                mb.orientedBox(m, {t1 - t0, y1 - y0, x1 - x0}, he, cc, ex);
            };
            for (size_t k = 0; k + 1 < cuts.size(); k++) {
                float x0 = cuts[k], x1 = cuts[k + 1];
                if (x1 - x0 < 0.01f) continue;
                float xm = (x0 + x1) / 2;
                std::vector<std::pair<float, float>> open;
                for (const Hole& h : holes) if (xm > h.x0 && xm < h.x1) open.push_back({h.y0, h.y1});
                std::sort(open.begin(), open.end());
                float y = 0;
                open.push_back({H, H});
                for (auto& o : open) {
                    if (o.first > y + 0.005f) {
                        wallBox(chunk(a), x0, x1, y, o.first, 0.0f, 0.12f, brick, EX_PLAIN);   // metselwerk
                        wallBox(ib, x0, x1, y, o.first, 0.12f, 0.22f, PLASTER, EX_INDOOR);       // binnenkant (stuc)
                    }
                    y = std::max(y, o.second);
                }
            }
            // kozijnen, glas, vensterbanken; voordeur
            for (const Hole& h : holes) {
                Vec3 m0 = a + dir * h.x0, m1 = a + dir * h.x1;
                if (h.door) {
                    // deurkozijn en een open voordeur (naar binnen gedraaid)
                    wallBox(chunk(a), h.x0 - 0.07f, h.x0, h.y0, h.y1 + 0.07f, 0.0f, 0.22f, frame, EX_PLAIN);
                    wallBox(chunk(a), h.x1, h.x1 + 0.07f, h.y0, h.y1 + 0.07f, 0.0f, 0.22f, frame, EX_PLAIN);
                    wallBox(chunk(a), h.x0, h.x1, h.y1, h.y1 + 0.07f, 0.0f, 0.22f, frame, EX_PLAIN);
                    Vec3 hinge = a + dir * h.x0 + nIn * 0.2f;
                    Vec3 leafDir = normalize(dir * 0.25f + nIn * 0.97f);
                    float lh = std::atan2(leafDir.x, leafDir.z);
                    Vec3 doorCol = std::array<Vec3, 4>{Vec3(0.12f, 0.20f, 0.35f), Vec3(0.40f, 0.10f, 0.08f), Vec3(0.12f, 0.25f, 0.15f), Vec3(0.15f, 0.15f, 0.16f)}[(S >> 11) % 4];
                    chunk(a).orientedBox(hinge + leafDir * 0.48f + Vec3(0, h.y1 / 2, 0), {0.05f, h.y1 - 0.03f, 0.95f}, lh, doorCol, EX_PLAIN);
                    chunk(a).orientedBox(hinge + leafDir * 0.85f + nIn * -0.04f + Vec3(0, 1.0f, 0), {0.04f, 0.04f, 0.14f}, lh, STEEL, EX_PLAIN);
                    wallBox(chunk(a), h.x0 - 0.1f, h.x1 + 0.1f, -0.05f, 0.03f, -0.35f, 0.0f, Vec3(0.5f, 0.5f, 0.5f), EX_PLAIN);  // stoep
                    continue;
                }
                wallBox(chunk(a), h.x0 - 0.06f, h.x0, h.y0 - 0.06f, h.y1 + 0.06f, 0.0f, 0.12f, frame, EX_PLAIN);
                wallBox(chunk(a), h.x1, h.x1 + 0.06f, h.y0 - 0.06f, h.y1 + 0.06f, 0.0f, 0.12f, frame, EX_PLAIN);
                wallBox(chunk(a), h.x0, h.x1, h.y1, h.y1 + 0.06f, 0.0f, 0.12f, frame, EX_PLAIN);
                wallBox(chunk(a), h.x0 - 0.05f, h.x1 + 0.05f, h.y0 - 0.06f, h.y0, -0.06f, 0.12f, Vec3(0.5f, 0.5f, 0.5f), EX_PLAIN);  // waterslag
                if (h.x1 - h.x0 > 1.0f) wallBox(chunk(a), (h.x0 + h.x1) / 2 - 0.03f, (h.x0 + h.x1) / 2 + 0.03f, h.y0, h.y1, 0.04f, 0.1f, frame, EX_PLAIN);
                wallBox(ib, h.x0 - 0.05f, h.x1 + 0.05f, h.y0 - 0.03f, h.y0, 0.12f, 0.28f, PLASTER * 0.95f, EX_INDOOR);  // vensterbank binnen
                Vec3 g0 = m0 + nIn * 0.07f + Vec3(0, h.y0, 0), g1 = m1 + nIn * 0.07f + Vec3(0, h.y0, 0);
                gl.quad(g0, g1, g1 + Vec3(0, h.y1 - h.y0, 0), g0 + Vec3(0, h.y1 - h.y0, 0), nIn * -1.0f, GLASSC, EX_GLASS);
            }
            // botsing: hele wand behalve de deur
            std::vector<std::pair<float, float>> solidX{{0, L}};
            for (const Hole& h : holes)
                if (h.door) {
                    std::vector<std::pair<float, float>> nx;
                    for (auto& s2 : solidX) {
                        if (h.x1 <= s2.first || h.x0 >= s2.second) { nx.push_back(s2); continue; }
                        if (h.x0 > s2.first) nx.push_back({s2.first, h.x0});
                        if (h.x1 < s2.second) nx.push_back({h.x1, s2.second});
                    }
                    solidX = nx;
                }
            for (auto& s2 : solidX) {
                Vec3 m = a + dir * ((s2.first + s2.second) / 2) + nIn * 0.11f;
                col.addBox({m.x, m.z, dir.x, dir.z, (s2.second - s2.first) / 2, 0.13f, g, g + H});
            }
        }
        // ---- puntgevels en dak (BAG, boven de goot) ----
        for (const auto& w : rh.walls) polygon(chunk(rh.ring[0]), clipAbove(w, g + H - 0.02f), brick, EX_PLAIN);
        for (const auto& r : rh.roofs) {
            float mn = 1e9f, mx = -1e9f;
            for (const Vec3& q : r) { mn = std::min(mn, q.y); mx = std::max(mx, q.y); }
            polygon(chunk(rh.ring[0]), r, mx - mn > 0.5f ? roofc : Vec3(0.35f, 0.35f, 0.36f), EX_PLAIN);
        }
        // ---- vloeren, plafonds, trap ----
        std::vector<std::pair<float, float>> cp;
        for (const Vec3& p : rh.ring) cp.push_back({p.x, p.z});
        Vec3 floorCol = hash01(S, 2) < 0.5f ? WOODF : Vec3(0.62f, 0.60f, 0.56f);
        floorPoly(ib, rh.ring, g + 0.02f, floorCol, EX_TILEFLOOR, true);
        col.addPolyFloor(cp, g + 0.02f);
        std::vector<Vec3> hole;
        if (stairs) hole = {P(su0, SV0, 0), P(su1, SV0, 0), P(su1, SV1, 0), P(su0, SV1, 0)};
        if (two) {
            floorPoly(ib, rh.ring, g + C0, CEIL, EX_INDOOR, false, stairs ? &hole : nullptr);
            floorPoly(ib, rh.ring, g + SLAB, floorCol * 0.95f, EX_TILEFLOOR, true, stairs ? &hole : nullptr);
            floorPoly(ib, rh.ring, g + C1, CEIL, EX_INDOOR, false);
            col.addPolyFloor(cp, g + SLAB);
            if (stairs) {
                Vec3 hc = P((su0 + su1) / 2, (SV0 + SV1) / 2, 0);
                col.addCutout({hc.x, hc.z, inward.x, inward.z, (SV1 - SV0) / 2, SW / 2, g + SLAB - 0.5f, g + SLAB + 0.5f});
            }
        } else {
            floorPoly(ib, rh.ring, g + C0, CEIL, EX_INDOOR, false);
        }
        if (stairs) {
            int steps = 14;
            float run = (SV1 - SV0) / steps, rise = SLAB / steps;
            for (int k = 0; k < steps; k++) {
                float v0 = SV0 + k * run;
                box(ib, su0, su1, v0, v0 + run, rise * k, rise * (k + 1), WOODF * (k % 2 ? 1.0f : 0.94f), EX_PLAIN);
            }
            box(ib, su1, su1 + 0.04f, SV0, SV1, 0, SLAB + 0.9f, PLASTER, EX_INDOOR);  // trapwand
            Vec3 sc = P((su0 + su1) / 2, (SV0 + SV1) / 2, 0);
            col.addFloor({sc.x, sc.z, inward.x, inward.z, (SV1 - SV0) / 2, SW / 2, g, g + SLAB, 0});
            solid(su1, su1 + 0.05f, SV0 + 0.4f, SV1, 0, SLAB + 0.9f);
            // leuning boven langs het trapgat
            box(ib, su1, su1 + 0.05f, SV0, SV1, SLAB, SLAB + 0.95f, WOODD, EX_PLAIN);
            box(ib, su0, su1, SV0 - 0.05f, SV0, SLAB, SLAB + 0.95f, WOODD, EX_PLAIN);
            solid(su0, su1 + 0.05f, SV0 - 0.06f, SV0, SLAB, SLAB + 1.0f);
        }
        // ---- tussenwanden (met deuropening) ----
        float vp = std::clamp(D * 0.52f, (stairs ? SV1 : 0) + 0.6f, D - 2.4f);
        bool split = D >= 6.0f && W >= 3.0f && vp > 2.5f;
        auto partition = [&](float y0, float y1) {
            float du0 = std::clamp(W * 0.62f, 0.9f, W - 1.0f), du1 = du0 + 0.9f;
            box(ib, 0.2f, du0, vp, vp + 0.1f, y0, y1, PLASTER, EX_INDOOR);
            box(ib, du1, W - 0.2f, vp, vp + 0.1f, y0, y1, PLASTER, EX_INDOOR);
            box(ib, du0, du1, vp, vp + 0.1f, y0 + 2.1f, y1, PLASTER, EX_INDOOR);
            box(ib, du0 - 0.05f, du0, vp - 0.02f, vp + 0.12f, y0, y0 + 2.1f, frame, EX_PLAIN);
            box(ib, du1, du1 + 0.05f, vp - 0.02f, vp + 0.12f, y0, y0 + 2.1f, frame, EX_PLAIN);
            solid(0.2f, du0, vp, vp + 0.1f, y0, y1);
            solid(du1, W - 0.2f, vp, vp + 0.1f, y0, y1);
        };
        if (split) {
            partition(0, C0);
            if (two) partition(SLAB, C1);
        }
        // ---- inrichting ----
        const Vec3 sofaCols[] = {{0.25f, 0.27f, 0.30f}, {0.45f, 0.38f, 0.30f}, {0.20f, 0.30f, 0.35f}, {0.55f, 0.52f, 0.48f}};
        Vec3 sofa = sofaCols[(S >> 13) % 4];
        float fr = split ? vp : D - 0.3f;  // achterkant voorkamer
        if (W >= 3.5f && fr > 3.0f) {
            // woonkamer: bank tegen de zijwand, salontafel, tv-meubel, kleed, plant, staande lamp
            float bu = W - 0.25f, bv0 = std::max(1.2f, fr * 0.25f), bv1 = std::min(fr - 0.4f, bv0 + 2.2f);
            box(ib, bu - 0.9f, bu, bv0, bv1, 0, 0.42f, sofa, EX_PLAIN);
            box(ib, bu - 0.22f, bu, bv0, bv1, 0.42f, 0.85f, sofa * 0.9f, EX_PLAIN);
            box(ib, bu - 0.9f, bu, bv0 - 0.15f, bv0, 0, 0.6f, sofa * 0.85f, EX_PLAIN);
            box(ib, bu - 0.9f, bu, bv1, bv1 + 0.15f, 0, 0.6f, sofa * 0.85f, EX_PLAIN);
            for (int k = 0; k < 2; k++) box(ib, bu - 0.75f, bu - 0.25f, bv0 + 0.2f + k * 1.0f, bv0 + 0.9f + k * 1.0f, 0.42f, 0.55f, sofa * 1.1f, EX_PLAIN);
            solid(bu - 0.9f, bu, bv0 - 0.15f, bv1 + 0.15f, 0, 0.85f);
            float tu = bu - 1.6f, tv = (bv0 + bv1) / 2;
            box(ib, tu - 0.4f, tu + 0.4f, tv - 0.55f, tv + 0.55f, 0.38f, 0.42f, WOODD, EX_PLAIN);
            box(ib, tu - 0.35f, tu + 0.35f, tv - 0.5f, tv + 0.5f, 0, 0.38f, WOODD * 0.8f, EX_PLAIN);
            solid(tu - 0.4f, tu + 0.4f, tv - 0.55f, tv + 0.55f, 0, 0.42f);
            box(ib, tu - 1.0f, tu + 0.9f, tv - 1.2f, tv + 1.2f, 0.02f, 0.03f, Vec3(0.55f, 0.20f, 0.18f) * (0.8f + 0.4f * hash01(S, 3)), EX_PLAIN);  // kleed
            float tvu = stairs ? su1 + 0.3f : 0.4f;
            if (tvu < tu - 1.2f) {
                box(ib, tvu, tvu + 0.45f, tv - 0.8f, tv + 0.8f, 0, 0.5f, WOODD, EX_PLAIN);
                box(ib, tvu + 0.15f, tvu + 0.2f, tv - 0.6f, tv + 0.6f, 0.55f, 1.25f, BLACK, EX_PLAIN);  // tv
                box(ib, tvu + 0.2f, tvu + 0.21f, tv - 0.56f, tv + 0.56f, 0.59f, 1.21f, Vec3(0.10f, 0.14f, 0.22f), EX_LIGHT);
                solid(tvu, tvu + 0.45f, tv - 0.8f, tv + 0.8f, 0, 1.2f);
            }
            box(ib, bu - 0.4f, bu - 0.1f, bv1 + 0.3f, bv1 + 0.6f, 0, 0.35f, Vec3(0.45f, 0.30f, 0.20f), EX_PLAIN);  // plantenbak
            Vec3 plant = P(bu - 0.25f, bv1 + 0.45f, g + 0.75f);
            blob(ib, plant, 0.3f, 0.4f, Vec3(0.18f, 0.40f, 0.14f), S, 6, 4);
        }
        if (split && D - vp > 2.8f && W >= 3.0f) {
            // keuken: aanrecht tegen de achterwand met spoelbak, kookplaat en kastjes, koelkast; eettafel met stoelen
            float kv = D - 0.25f;
            box(ib, 0.3f, W - 0.3f, kv - 0.62f, kv, 0, 0.88f, Vec3(0.85f, 0.85f, 0.83f) * (0.8f + 0.25f * hash01(S, 4)), EX_PLAIN);
            box(ib, 0.28f, W - 0.28f, kv - 0.64f, kv, 0.88f, 0.92f, Vec3(0.20f, 0.20f, 0.21f), EX_PLAIN);
            box(ib, W * 0.3f, W * 0.3f + 0.6f, kv - 0.55f, kv - 0.1f, 0.92f, 0.93f, BLACK, EX_PLAIN);              // kookplaat
            box(ib, W * 0.6f, W * 0.6f + 0.5f, kv - 0.5f, kv - 0.15f, 0.88f, 0.91f, STEEL, EX_PLAIN);             // spoelbak
            box(ib, 0.3f, W - 0.3f, kv - 0.35f, kv, 1.5f, 2.2f, Vec3(0.88f, 0.88f, 0.86f), EX_PLAIN);              // bovenkastjes
            solid(0.3f, W - 0.3f, kv - 0.64f, kv, 0, 0.92f);
            box(ib, W - 0.95f, W - 0.3f, vp + 0.25f, vp + 0.9f, 0, 1.85f, STEEL * 1.05f, EX_PLAIN);               // koelkast
            solid(W - 0.95f, W - 0.3f, vp + 0.25f, vp + 0.9f, 0, 1.85f);
            float tu = W / 2, tv = (vp + kv - 0.6f) / 2;
            box(ib, tu - 0.75f, tu + 0.75f, tv - 0.45f, tv + 0.45f, 0.72f, 0.76f, WOODF * 1.05f, EX_PLAIN);
            for (int a2 = -1; a2 <= 1; a2 += 2)
                for (int b2 = -1; b2 <= 1; b2 += 2) box(ib, tu + a2 * 0.68f - 0.03f, tu + a2 * 0.68f + 0.03f, tv + b2 * 0.38f - 0.03f, tv + b2 * 0.38f + 0.03f, 0, 0.72f, WOODD, EX_PLAIN);
            solid(tu - 0.75f, tu + 0.75f, tv - 0.45f, tv + 0.45f, 0, 0.76f);
            for (int k = -1; k <= 1; k += 2)
                for (int side = -1; side <= 1; side += 2) {
                    float cu2 = tu + k * 0.38f, cv2 = tv + side * 0.62f;
                    box(ib, cu2 - 0.2f, cu2 + 0.2f, cv2 - 0.2f, cv2 + 0.2f, 0.43f, 0.47f, WOODD, EX_PLAIN);
                    box(ib, cu2 - 0.2f, cu2 + 0.2f, cv2 + side * 0.18f - 0.02f, cv2 + side * 0.18f + 0.02f, 0.47f, 0.9f, WOODD, EX_PLAIN);
                }
        }
        if (two && W >= 3.0f) {
            // boven: tweepersoonsbed met nachtkastjes, kledingkast; achter een eenpersoonsbed met bureau
            float y0 = SLAB;
            const Vec3 sheets[] = {{0.85f, 0.85f, 0.88f}, {0.60f, 0.70f, 0.82f}, {0.82f, 0.72f, 0.60f}};
            Vec3 sh = sheets[(S >> 17) % 3];
            float bu1 = W - 0.25f, bu0 = std::max(bu1 - 2.05f, (stairs ? su1 + 0.3f : 0.3f)), bv0 = 1.0f, bv1 = std::min(bv0 + 1.6f, (split ? vp : D) - 0.5f);
            if (bu1 - bu0 > 1.6f && bv1 - bv0 > 1.2f) {
                box(ib, bu0, bu1, bv0, bv1, y0, y0 + 0.5f, WOODF, EX_PLAIN);
                box(ib, bu0 + 0.05f, bu1 - 0.05f, bv0 + 0.05f, bv1 - 0.05f, y0 + 0.5f, y0 + 0.6f, sh, EX_PLAIN);
                box(ib, bu1 - 0.45f, bu1 - 0.1f, bv0 + 0.15f, bv1 - 0.15f, y0 + 0.6f, y0 + 0.72f, Vec3(0.95f, 0.95f, 0.95f), EX_PLAIN);  // kussens
                box(ib, bu1 - 0.08f, bu1, bv0, bv1, y0, y0 + 1.1f, WOODD, EX_PLAIN);  // hoofdbord
                for (float nv : {bv0 - 0.5f, bv1 + 0.05f}) box(ib, bu1 - 0.45f, bu1, nv, nv + 0.45f, y0, y0 + 0.5f, WOODD, EX_PLAIN);
                solid(bu0, bu1, bv0, bv1, y0, y0 + 0.6f);
            }
            if (split) {
                box(ib, W * 0.55f, W - 0.3f, vp - 0.65f, vp - 0.05f, y0, y0 + 2.1f, Vec3(0.88f, 0.86f, 0.80f), EX_PLAIN);  // kledingkast
                solid(W * 0.55f, W - 0.3f, vp - 0.65f, vp - 0.05f, y0, y0 + 2.1f);
                if (D - vp > 2.6f) {
                    float sv = D - 0.3f;
                    box(ib, W - 1.2f, W - 0.25f, sv - 2.0f, sv, y0, y0 + 0.45f, WOODF, EX_PLAIN);
                    box(ib, W - 1.15f, W - 0.3f, sv - 1.95f, sv - 0.05f, y0 + 0.45f, y0 + 0.55f, Vec3(0.55f, 0.75f, 0.55f), EX_PLAIN);
                    solid(W - 1.2f, W - 0.25f, sv - 2.0f, sv, y0, y0 + 0.55f);
                    box(ib, 0.3f, 1.5f, sv - 0.6f, sv, y0 + 0.72f, y0 + 0.76f, Vec3(0.92f, 0.92f, 0.90f), EX_PLAIN);  // bureau
                    box(ib, 0.32f, 0.36f, sv - 0.58f, sv - 0.02f, y0, y0 + 0.72f, BLACK, EX_PLAIN);
                    box(ib, 1.44f, 1.48f, sv - 0.58f, sv - 0.02f, y0, y0 + 0.72f, BLACK, EX_PLAIN);
                    box(ib, 0.7f, 1.1f, sv - 0.35f, sv - 0.3f, y0 + 0.76f, y0 + 1.06f, BLACK, EX_PLAIN);  // laptop
                    solid(0.3f, 1.5f, sv - 0.6f, sv, y0, y0 + 0.76f);
                }
            }
        }
        // lampen aan het plafond
        for (float v : {std::min(2.0f, fr * 0.5f), split ? (vp + D) / 2 : D * 0.75f}) {
            box(ib, W / 2 - 0.2f, W / 2 + 0.2f, v - 0.2f, v + 0.2f, C0 - 0.04f, C0 - 0.01f, Vec3(1.0f, 0.92f, 0.75f), EX_LIGHT);
            if (two) box(ib, W / 2 - 0.2f, W / 2 + 0.2f, v - 0.2f, v + 0.2f, C1 - 0.04f, C1 - 0.01f, Vec3(1.0f, 0.92f, 0.75f), EX_LIGHT);
        }
        House h;
        h.center = c;
        h.door = P(doorU, -1.2f, g);
        h.face = std::atan2(inward.x, inward.z);
        h.interior = ib.upload();
        h.interiorGlass = ig.upload();
        houses_.push_back(std::move(h));
    }

    // ---------------- bomen ----------------
    for (auto& [p0, seed] : trees) {
        Vec3 p = p0;
        p.y = world.heightAt(p.x, p.z);
        MeshBuilder& mb = chunk(p);
        int kind = seed % 10 < 5 ? 0 : seed % 10 < 7 ? 3 : seed % 10 < 9 ? 1 : 2;  // 0 rond, 1 slank, 2 naaldboom, 3 berk
        float h = 7.0f + 7.0f * hash01(seed, 1);
        Vec3 bark = kind == 3 ? Vec3(0.85f, 0.84f, 0.80f) : Vec3(0.30f, 0.24f, 0.19f);
        Vec3 leaf = kind == 2 ? Vec3(0.10f, 0.24f, 0.14f) : kind == 3 ? Vec3(0.36f, 0.50f, 0.18f) : Vec3(0.20f, 0.36f, 0.13f) * (0.85f + 0.3f * hash01(seed, 2));
        float tr = 0.12f + h * 0.012f;
        if (kind == 2) {
            mb.tube(p - Vec3(0, 0.2f, 0), p + Vec3(0, h * 0.95f, 0), tr, 7, bark, EX_PLAIN);
            for (int k = 0; k < 5; k++) {  // gestapelde kegels als lage bollen
                float y = h * (0.25f + k * 0.15f), r = (1.0f - k * 0.17f) * h * 0.22f;
                blob(mb, p + Vec3(0, y, 0), r, h * 0.12f, leaf * (0.9f + 0.05f * k), seed + k, 8, 4);
            }
            continue;
        }
        float trunkH = kind == 1 ? h * 0.25f : h * 0.42f;
        mb.tube(p - Vec3(0, 0.2f, 0), p + Vec3(0, trunkH + 0.5f, 0), tr, 7, bark, EX_PLAIN);
        if (kind == 3)  // donkere vlekken op de berk
            for (int k = 0; k < 6; k++) mb.tube(p + Vec3(0, 0.6f + k * trunkH / 6, 0), p + Vec3(0, 0.68f + k * trunkH / 6, 0), tr + 0.005f, 7, BLACK, EX_PLAIN);
        // takken naar de deelkruinen
        int clusters = kind == 1 ? 4 : 6;
        float cr = kind == 1 ? h * 0.13f : h * 0.24f;
        Vec3 top = p + Vec3(0, trunkH, 0);
        for (int k = 0; k < clusters; k++) {
            float ang = 2 * PI * (k + hash01(seed, 10 + k) * 0.5f) / clusters;
            float rad = (kind == 1 ? 0.35f : 0.55f) * cr * (0.7f + 0.5f * hash01(seed, 20 + k));
            float y = trunkH + (h - trunkH) * (kind == 1 ? 0.15f + 0.7f * k / clusters : 0.35f + 0.35f * hash01(seed, 30 + k));
            Vec3 cc = p + Vec3(std::cos(ang) * rad, y, std::sin(ang) * rad);
            mb.tube(top, cc, tr * 0.45f, 5, bark, EX_PLAIN);
            blob(mb, cc, cr * (0.55f + 0.25f * hash01(seed, 40 + k)), cr * (kind == 1 ? 0.9f : 0.5f) * (0.7f + 0.3f * hash01(seed, 50 + k)),
                 leaf * (0.85f + 0.3f * hash01(seed, 60 + k)), seed + 100 + k);
        }
        blob(mb, p + Vec3(0, h - cr * 0.6f, 0), cr * 0.7f, cr * 0.55f, leaf * 1.05f, seed + 200);  // top
    }
    // ---------------- heesters ----------------
    for (size_t si = 0; si < shrubs.size(); si++) {
        const auto& r = shrubs[si];
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (auto& q : r) { x0 = std::min(x0, q.first); x1 = std::max(x1, q.first); z0 = std::min(z0, q.second); z1 = std::max(z1, q.second); }
        uint32_t s = (uint32_t)si * 7919u + 13;
        Vec3 col2 = std::array<Vec3, 3>{Vec3(0.16f, 0.32f, 0.12f), Vec3(0.22f, 0.34f, 0.14f), Vec3(0.14f, 0.28f, 0.16f)}[si % 3];
        int count = 0;
        for (float x = x0 + 0.5f; x < x1 && count < 400; x += 1.0f)
            for (float z = z0 + 0.5f; z < z1 && count < 400; z += 1.0f) {
                float jx = x + (hash01(s, count * 2) - 0.5f) * 0.6f, jz = z + (hash01(s, count * 2 + 1) - 0.5f) * 0.6f;
                if (!inPoly(r, jx, jz)) continue;
                float hh = 0.6f + 0.7f * hash01(s, count + 500);
                Vec3 c2(jx, world.heightAt(jx, jz) + hh * 0.5f, jz);
                blob(chunk(c2), c2, 0.55f + 0.3f * hash01(s, count + 900), hh * 0.6f, col2 * (0.85f + 0.3f * hash01(s, count + 700)), s + count, 6, 4);
                count++;
            }
    }
    // ---------------- speeltuin, trapveld, bankjes ----------------
    for (const Item& it : items) {
        Vec3 p = it.p;
        p.y = world.heightAt(p.x, p.z);
        MeshBuilder& mb = chunk(p);
        // richting: graden t.o.v. RD-oost -> game
        float ar = it.ang * PI / 180;
        Vec3 fx(std::cos(ar), 0, -std::sin(ar)), fz(std::sin(ar), 0, std::cos(ar));  // fx = 'langs', fz = dwars
        float hd = std::atan2(fx.x, fx.z);
        auto ob = [&](Vec3 c2, float sx, float sy, float sz, Vec3 cc) { mb.orientedBox(c2, {sz, sy, sx}, hd, cc, EX_PLAIN); };  // sx langs fx
        auto L = [&](float a2, float b2, float y) { return p + fx * a2 + fz * b2 + Vec3(0, y, 0); };
        auto solidAt = [&](Vec3 c2, float ha, float hb, float hgt) { col.addBox({c2.x, c2.z, fx.x, fx.z, ha, hb, p.y - 0.1f, p.y + hgt}); };
        const Vec3 RED(0.80f, 0.15f, 0.10f), YEL(0.95f, 0.78f, 0.10f), BLUE(0.15f, 0.35f, 0.70f), GRN(0.20f, 0.55f, 0.25f), WOOD(0.55f, 0.40f, 0.25f);
        if (it.kind == "zandbak") {
            float a2 = it.a / 2, b2 = it.b / 2;
            std::vector<Vec3> sand;
            for (int k = 0; k < 24; k++) {  // afgeronde vorm
                float t = 2 * PI * k / 24;
                float cx = std::cos(t), cz = std::sin(t);
                float sx = std::copysign(std::pow(std::fabs(cx), 0.5f), cx), sz = std::copysign(std::pow(std::fabs(cz), 0.5f), cz);
                Vec3 q = L(sx * a2, sz * b2, 0);
                q.y = world.heightAt(q.x, q.z) + 0.04f;
                sand.push_back(q);
            }
            floorPoly(mb, sand, p.y + 0.05f, Vec3(0.86f, 0.78f, 0.58f), EX_PLAIN, true);
            for (size_t k = 0; k < sand.size(); k++) {  // houten rand
                Vec3 a3 = sand[k], b3 = sand[(k + 1) % sand.size()];
                Vec3 d = b3 - a3;
                float l = std::hypot(d.x, d.z);
                mb.orientedBox((a3 + b3) * 0.5f + Vec3(0, 0.05f, 0), {0.15f, 0.2f, l}, std::atan2(d.x, d.z), WOOD, EX_PLAIN);
            }
        } else if (it.kind == "schommel") {
            // A-frame met twee schommels
            for (int s2 = -1; s2 <= 1; s2 += 2)
                for (int lg = -1; lg <= 1; lg += 2) mb.tube(L(s2 * 1.8f, lg * 0.9f, 0), L(s2 * 1.8f, 0, 2.5f), 0.06f, 6, GRN, EX_PLAIN);
            mb.tube(L(-1.9f, 0, 2.5f), L(1.9f, 0, 2.5f), 0.07f, 6, GRN, EX_PLAIN);
            for (int s2 = -1; s2 <= 1; s2 += 2) {
                float sx = s2 * 0.8f;
                for (int ch = -1; ch <= 1; ch += 2) mb.tube(L(sx + ch * 0.22f, 0, 2.48f), L(sx + ch * 0.22f, 0, 0.5f), 0.012f, 4, STEEL, EX_PLAIN);
                ob(L(sx, 0, 0.48f), 0.48f, 0.04f, 0.18f, BLACK);
                solidAt(L(sx, 0, 0), 0.25f, 0.12f, 0.5f);
            }
            for (int s2 = -1; s2 <= 1; s2 += 2) solidAt(L(s2 * 1.8f, 0, 0), 0.1f, 0.95f, 2.5f);
        } else if (it.kind == "nestschommel") {
            for (int s2 = -1; s2 <= 1; s2 += 2)
                for (int lg = -1; lg <= 1; lg += 2) mb.tube(L(s2 * 1.6f, lg * 1.0f, 0), L(s2 * 1.6f, 0, 2.6f), 0.07f, 6, BLUE, EX_PLAIN);
            mb.tube(L(-1.7f, 0, 2.6f), L(1.7f, 0, 2.6f), 0.08f, 6, BLUE, EX_PLAIN);
            for (int k = 0; k < 4; k++) {
                float t = PI / 4 + k * PI / 2;
                mb.tube(L(std::cos(t) * 0.3f, 0, 2.58f), L(std::cos(t) * 0.55f, std::sin(t) * 0.55f, 0.6f), 0.012f, 4, STEEL, EX_PLAIN);
            }
            {   // rond zitvlak (net), horizontaal
                std::vector<Vec3> disc;
                for (int k = 0; k < 18; k++) disc.push_back(L(std::cos(2 * PI * k / 18) * 0.6f, std::sin(2 * PI * k / 18) * 0.6f, 0.55f));
                floorPoly(mb, disc, p.y + 0.6f, Vec3(0.75f, 0.18f, 0.12f), EX_PLAIN, true);
                floorPoly(mb, disc, p.y + 0.58f, Vec3(0.30f, 0.30f, 0.30f), EX_PLAIN, false);
            }
            for (int s2 = -1; s2 <= 1; s2 += 2) solidAt(L(s2 * 1.6f, 0, 0), 0.1f, 1.05f, 2.6f);
            solidAt(L(0, 0, 0), 0.6f, 0.6f, 0.6f);
        } else if (it.kind == "glijbaan") {
            // toren met platform, trapje en glijbaan
            for (int a2 = -1; a2 <= 1; a2 += 2)
                for (int b2 = -1; b2 <= 1; b2 += 2) mb.tube(L(a2 * 0.6f, b2 * 0.6f, 0), L(a2 * 0.6f, b2 * 0.6f, 2.6f), 0.06f, 6, WOOD, EX_PLAIN);
            ob(L(0, 0, 1.2f), 1.3f, 0.06f, 1.3f, WOOD);
            ob(L(0, 0, 2.55f), 1.5f, 0.12f, 1.5f, RED);  // dakje
            for (int s2 = -1; s2 <= 1; s2 += 2) ob(L(s2 * 0.62f, 0, 1.6f), 0.04f, 0.6f, 1.2f, YEL);  // borstwering
            for (int k = 0; k < 5; k++) ob(L(-0.62f - 0.2f * k, 0, 0.25f + k * 0.22f), 0.08f, 0.04f, 0.6f, WOOD);  // trapje
            Vec3 s0 = L(0.65f, 0, 1.2f), s1 = L(3.4f, 0, 0.25f);
            Vec3 d = s1 - s0;
            float l = length(d);
            Vec3 sd = normalize(d);
            float pitch = std::asin(d.y / l);
            (void)pitch;
            Vec3 w = fz * 0.32f;
            mb.quad(s0 - w, s1 - w, s1 + w, s0 + w, normalize(Vec3(0, 1, 0) - sd * sd.y), Vec3(0.20f, 0.45f, 0.85f), EX_PLAIN);
            for (int s2 = -1; s2 <= 1; s2 += 2) {
                Vec3 o = fz * (0.32f * s2);
                mb.quad(s0 + o, s1 + o, s1 + o + Vec3(0, 0.25f, 0), s0 + o + Vec3(0, 0.25f, 0), fz * (float)s2, Vec3(0.20f, 0.45f, 0.85f) * 0.9f, EX_PLAIN);
            }
            solidAt(L(0, 0, 0), 0.7f, 0.7f, 2.6f);
        } else if (it.kind == "wip") {
            ob(L(0, 0, 0.3f), 0.3f, 0.6f, 0.4f, RED);
            Vec3 a3 = L(-1.8f, 0, 0.2f), b3 = L(1.8f, 0, 0.75f);
            Vec3 d = b3 - a3;
            Vec3 w = fz * 0.15f;
            mb.quad(a3 - w, b3 - w, b3 + w, a3 + w, Vec3(0, 1, 0), WOOD, EX_PLAIN);
            mb.quad(a3 - w + Vec3(0, -0.06f, 0), a3 + w + Vec3(0, -0.06f, 0), b3 + w + Vec3(0, -0.06f, 0), b3 - w + Vec3(0, -0.06f, 0), Vec3(0, -1, 0), WOOD * 0.8f, EX_PLAIN);
            for (float t : {0.12f, 0.88f}) {
                Vec3 q = a3 + d * t;
                mb.tube(q + fz * -0.15f + Vec3(0, 0.05f, 0), q + fz * -0.15f + Vec3(0, 0.35f, 0), 0.02f, 5, YEL, EX_PLAIN);
                mb.tube(q + fz * 0.15f + Vec3(0, 0.05f, 0), q + fz * 0.15f + Vec3(0, 0.35f, 0), 0.02f, 5, YEL, EX_PLAIN);
                mb.tube(q + fz * -0.15f + Vec3(0, 0.35f, 0), q + fz * 0.15f + Vec3(0, 0.35f, 0), 0.02f, 5, YEL, EX_PLAIN);
            }
            solidAt(L(0, 0, 0), 1.8f, 0.2f, 0.7f);
        } else if (it.kind == "pingpong") {
            ob(L(0, 0, 0.74f), 2.74f, 0.06f, 1.525f, Vec3(0.30f, 0.45f, 0.35f));
            ob(L(0, 0, 0.775f), 2.70f, 0.005f, 0.03f, Vec3(0.9f, 0.9f, 0.9f));  // middenlijn
            ob(L(0, 0, 0.85f), 0.03f, 0.15f, 1.6f, Vec3(0.12f, 0.12f, 0.12f));  // net (staal)
            for (float a2 : {-1.0f, 1.0f}) ob(L(a2, 0, 0.36f), 0.25f, 0.72f, 1.2f, Vec3(0.55f, 0.55f, 0.53f));
            solidAt(L(0, 0, 0), 1.4f, 0.78f, 0.78f);
        } else if (it.kind == "doel") {
            // klein doeltje 3 x 2 m (geel), met net
            for (int s2 = -1; s2 <= 1; s2 += 2) mb.tube(L(0, s2 * 1.5f, 0), L(0, s2 * 1.5f, 2.0f), 0.05f, 6, YEL, EX_PLAIN);
            mb.tube(L(0, -1.5f, 2.0f), L(0, 1.5f, 2.0f), 0.05f, 6, YEL, EX_PLAIN);
            for (int s2 = -1; s2 <= 1; s2 += 2) mb.tube(L(0, s2 * 1.5f, 2.0f), L(-1.0f, s2 * 1.5f, 0), 0.025f, 5, YEL, EX_PLAIN);
            for (int k = 0; k <= 10; k++) mb.tube(L(-1.0f + 1.0f * (k % 2) * 0, -1.5f + 0.3f * k, 0), L(0, -1.5f + 0.3f * k, 2.0f), 0.006f, 3, Vec3(0.9f, 0.9f, 0.9f), EX_PLAIN);
            for (int k = 1; k < 7; k++) mb.tube(L(-1.0f + k / 7.0f, -1.5f, 2.0f * k / 7.0f), L(-1.0f + k / 7.0f, 1.5f, 2.0f * k / 7.0f), 0.006f, 3, Vec3(0.9f, 0.9f, 0.9f), EX_PLAIN);
            solidAt(L(0, -1.5f, 0), 0.06f, 0.06f, 2.0f);
            solidAt(L(0, 1.5f, 0), 0.06f, 0.06f, 2.0f);
        } else if (it.kind == "bank") {
            ob(L(0, 0, 0.45f), 1.8f, 0.05f, 0.45f, WOOD);
            ob(L(0, 0.22f, 0.75f), 1.8f, 0.45f, 0.05f, WOOD);
            for (float a2 : {-0.8f, 0.8f}) ob(L(a2, 0, 0.22f), 0.06f, 0.45f, 0.45f, BLACK);
            solidAt(L(0, 0, 0), 0.9f, 0.25f, 0.5f);
        } else if (it.kind == "afval") {
            mb.tube(L(0, 0, 0), L(0, 0, 0.9f), 0.25f, 10, Vec3(0.15f, 0.30f, 0.20f), EX_PLAIN);
            solidAt(L(0, 0, 0), 0.25f, 0.25f, 0.9f);
        }
    }
    // ---------------- gras: polygonen per cel ----------------
    for (size_t pi = 0; pi < grassPolys_.size(); pi++) {
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (auto& q : grassPolys_[pi]) { x0 = std::min(x0, q.first); x1 = std::max(x1, q.first); z0 = std::min(z0, q.second); z1 = std::max(z1, q.second); }
        for (int cx = (int)std::floor(x0 / 8); cx <= (int)std::floor(x1 / 8); cx++)
            for (int cz = (int)std::floor(z0 / 8); cz <= (int)std::floor(z1 / 8); cz++) grass_[ckey(cx, cz)].polys.push_back((int)pi);
    }
    // naar de GPU
    for (auto& kv : ext) {
        Chunk ch;
        Vec3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
        for (const auto& v : kv.second.v) { mn = Vec3(std::min(mn.x, v.px), std::min(mn.y, v.py), std::min(mn.z, v.pz)); mx = Vec3(std::max(mx.x, v.px), std::max(mx.y, v.py), std::max(mx.z, v.pz)); }
        ch.mn = mn; ch.mx = mx;
        ch.mesh = kv.second.upload();
        chunks_.push_back(std::move(ch));
    }
    glass_ = gl.upload();
    printf("Buurt: %zu huizen (met interieur), %zu bomen, %zu heesterperken, %zu grasvlakken, %zu speeltoestellen/meubels\n", houses_.size(), trees.size(), shrubs.size(),
           grassPolys_.size(), items.size());
}

// grassprieten in cellen van 8 m binnen ~40 m van de speler (pas dan aanmaken, verder weg weer opruimen)
void Buurt::update(const World& world, Vec3 cam) {
    if (grass_.empty() || std::hypot(cam.x - center_.x, cam.z - center_.z) > radius_ + 80) {
        for (auto& kv : grass_)
            if (kv.second.built) { destroyMesh(kv.second.mesh); kv.second.built = false; }
        return;
    }
    int built = 0;
    for (auto& kv : grass_) {
        GrassCell& c = kv.second;
        int cx = (int)(kv.first >> 32), cz = (int)(int32_t)(kv.first & 0xffffffff);
        float mx = cx * 8 + 4.0f, mz = cz * 8 + 4.0f;
        float d = std::hypot(mx - cam.x, mz - cam.z);
        if (c.built && d > 70) { destroyMesh(c.mesh); c.built = false; }
        if (!c.built && d < 42 && built < 3) {
            MeshBuilder mb;
            uint32_t s = (uint32_t)kv.first * 2654435761u;
            const float STEPG = 0.2f;
            int k = 0;
            for (float x = cx * 8.0f; x < cx * 8.0f + 8; x += STEPG)
                for (float z = cz * 8.0f; z < cz * 8.0f + 8; z += STEPG, k++) {
                    float jx = x + hash01(s, k * 3) * STEPG, jz = z + hash01(s, k * 3 + 1) * STEPG;
                    bool in = false;
                    for (int pi : c.polys) if (inPoly(grassPolys_[pi], jx, jz)) { in = true; break; }
                    if (!in) continue;
                    float y = world.heightAt(jx, jz);
                    float hgt = 0.07f + 0.13f * hash01(s, k * 3 + 2), ang = hash01(s, k * 5) * 2 * PI, lean = 0.04f + 0.06f * hash01(s, k * 7);
                    Vec3 side(std::cos(ang) * 0.012f, 0, std::sin(ang) * 0.012f), tipOff(std::sin(ang) * lean, 0, -std::cos(ang) * lean);
                    Vec3 b0(jx, y, jz);
                    float shade = 0.75f + 0.45f * hash01(s, k * 11);
                    Vec3 base = Vec3(0.12f, 0.24f, 0.07f) * shade, tip = Vec3(0.36f, 0.52f, 0.18f) * shade;
                    uint32_t i0 = mb.vert(b0 - side, Vec3(0, 1, 0), base, EX_PLAIN), i1 = mb.vert(b0 + side, Vec3(0, 1, 0), base, EX_PLAIN),
                             i2 = mb.vert(b0 + tipOff + Vec3(0, hgt, 0), Vec3(0, 1, 0), tip, EX_PLAIN);
                    mb.i.insert(mb.i.end(), {i0, i1, i2, i0, i2, i1});
                }
            c.mesh = mb.upload();
            c.built = true;
            built++;
        }
    }
}

void Buurt::drawOpaque(World& world, Vec3 cam) const {
    if (houses_.empty() || std::hypot(cam.x - center_.x, cam.z - center_.z) > radius_ + world.drawDistance) return;
    world.setMode(MODE_OBJECT);
    world.setModel(Mat4::identity());
    for (const Chunk& c : chunks_)
        if (World::boxDistance(cam, c.mn, c.mx) < world.drawDistance && world.visible(c.mn, c.mx)) drawMesh(c.mesh);
    for (const House& h : houses_)
        if (std::hypot(h.center.x - cam.x, h.center.z - cam.z) < 60) drawMesh(h.interior);
    for (const auto& kv : grass_)
        if (kv.second.built) drawMesh(kv.second.mesh);
}

void Buurt::drawGlass(World& world, Vec3 cam) const {
    if (houses_.empty() || std::hypot(cam.x - center_.x, cam.z - center_.z) > radius_ + 600) return;
    world.setModel(Mat4::identity());
    drawMesh(glass_);
}
