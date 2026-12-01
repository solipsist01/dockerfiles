#include "cafetaria.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include "../common/worldformat.h"
#include "../engine/meshbuilder.h"
#include "../third_party/earcut.hpp"

namespace {
#include "cafetaria_data.inc"

const Vec3 BRICK(0.55f, 0.31f, 0.23f), BRICK2(0.62f, 0.52f, 0.42f), ROOF_SLOPE(0.26f, 0.22f, 0.21f), ROOF_FLAT(0.38f, 0.38f, 0.39f);
const Vec3 FRAME(0.14f, 0.14f, 0.15f), PANEL(0.90f, 0.88f, 0.84f), TILES(0.62f, 0.60f, 0.56f), STEEL(0.72f, 0.73f, 0.74f), DARK(0.08f, 0.08f, 0.09f);
const Vec3 WARM(1.0f, 0.86f, 0.62f);

struct Style { Vec3 band, text, accent, wall; };

// leesrichting van een bord met voorkant n (kijker kijkt naar -n): cross(right, omhoog) = n
inline Vec3 rightOf(Vec3 n) { return Vec3(n.z, 0, -n.x); }
inline Vec3 G(double x, double y, double z) { return Vec3(WorldFormat::gameX(x), (float)z, WorldFormat::gameZ(y)); }

// vlak 3D-polygoon (BAG-vlak) trianguleren: projecteren op het vlak loodrecht op de grootste normaalcomponent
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
    // achterkant (vanaf binnen of als de BAG-ring andersom loopt)
    base = (uint32_t)mb.v.size();
    for (const Vec3& q : p) mb.vert(q, n * -1.0f, col * 0.8f, ex);
    for (size_t k = 0; k < idx.size(); k += 3) mb.i.insert(mb.i.end(), {base + idx[k], base + idx[k + 2], base + idx[k + 1]});
}

// polygoon afknippen op hoogte: alleen het deel boven y0 houden
std::vector<Vec3> clipAbove(const std::vector<Vec3>& p, float y0) {
    std::vector<Vec3> out;
    for (size_t i = 0; i < p.size(); i++) {
        const Vec3 &a = p[i], &b = p[(i + 1) % p.size()];
        bool ina = a.y >= y0, inb = b.y >= y0;
        if (ina) out.push_back(a);
        if (ina != inb) {
            float t = (y0 - a.y) / (b.y - a.y);
            out.push_back(a + (b - a) * t);
        }
    }
    return out;
}
}  // namespace

void Cafetarias::build(const World& world, Collision& col, std::vector<FoodCounter>& counters) {
    MeshBuilder b, g, s;
    atlas_.begin();
    const Style styles[2] = {{Vec3(0.10f, 0.22f, 0.45f), Vec3(1.0f, 0.85f, 0.15f), Vec3(0.85f, 0.12f, 0.10f), BRICK2},   // De Eetage
                             {Vec3(0.75f, 0.08f, 0.06f), Vec3(1, 1, 1), Vec3(1.0f, 0.80f, 0.10f), BRICK}};               // D'n Bol
    for (int k = 0; k < CAFETARIA_COUNT; k++) {
        const CafBuilding& cb = CAFETARIAS[k];
        const Style& st = styles[k % 2];
        // grondvlak (game) en voorgevel
        std::vector<Vec3> ring;
        for (int i = 0; i < cb.nGround; i++) ring.push_back(G(cb.groundRing[2 * i], cb.groundRing[2 * i + 1], 0));
        int n = (int)ring.size();
        Vec3 fa = ring[cb.front], fb = ring[(cb.front + 1) % n];
        Vec3 along = fb - fa;
        along.y = 0;
        float L = length(along);
        along = along * (1.0f / L);
        Vec3 c(0, 0, 0);
        for (const Vec3& p : ring) c = c + p * (1.0f / n);
        Vec3 inward(-along.z, 0, along.x);
        if (dot(c - fa, inward) < 0) inward = inward * -1.0f;
        // vloerhoogte: maaiveld of hoger als het terrein erboven uitkomt
        float F = (float)cb.ground;
        for (const Vec3& p : ring) F = std::max(F, world.heightAt(p.x + inward.x * 0.5f, p.z + inward.z * 0.5f));
        F = std::max(F, world.heightAt(c.x, c.z)) + 0.03f;
        auto P = [&](float sA, float dIn, float y) { return fa + along * sA + inward * dIn + Vec3(0, F + y, 0); };  // lokaal: langs de pui, naar binnen, hoogte
        auto box = [&](MeshBuilder& mb, float s0, float s1, float d0, float d1, float y0, float y1, Vec3 col, float ex = EX_PLAIN) {
            Vec3 cc = P((s0 + s1) / 2, (d0 + d1) / 2, (y0 + y1) / 2);
            float hd = std::atan2(inward.x, inward.z);
            // orientedBox: lokale x = (cos h, 0, -sin h); bij h = richting van 'inward' is dat 'along' of -along
            Vec3 ax(std::cos(hd), 0, -std::sin(hd));
            float sx = s1 - s0, sz = d1 - d0;
            (void)ax;
            mb.orientedBox(cc, {sx, y1 - y0, sz}, hd, col, ex);
        };
        auto solid = [&](float s0, float s1, float d0, float d1, float y0, float y1) {
            Vec3 cc = P((s0 + s1) / 2, (d0 + d1) / 2, 0);
            col.addBox({cc.x, cc.z, inward.x, inward.z, (d1 - d0) / 2, (s1 - s0) / 2, F + y0, F + y1});
        };
        // ---- BAG-gevels en -daken; de voorgevel alleen boven de winkelpui ----
        const float PUI = 3.2f;
        auto onFront = [&](const std::vector<Vec3>& poly) {
            for (const Vec3& q : poly) {
                Vec3 d = q - fa;
                float t = dot(Vec3(d.x, 0, d.z), along), off = std::fabs(dot(Vec3(d.x, 0, d.z), inward));
                if (off > 0.35f || t < -0.3f || t > L + 0.3f) return false;
            }
            return true;
        };
        for (int f = 0; f < cb.nFaces; f++) {
            const CafFace& cf = cb.faces[f];
            std::vector<Vec3> poly;
            for (int i = 0; i < cf.n; i++) poly.push_back(G(cf.p[3 * i], cf.p[3 * i + 1], cf.p[3 * i + 2]));
            if (poly.size() > 1 && length(poly.front() - poly.back()) < 1e-3f) poly.pop_back();
            if (cf.roof) {
                float minY = 1e9f, maxY = -1e9f;
                for (const Vec3& q : poly) { minY = std::min(minY, q.y); maxY = std::max(maxY, q.y); }
                polygon(b, poly, maxY - minY > 0.4f ? ROOF_SLOPE : ROOF_FLAT, EX_PLAIN);
            } else if (onFront(poly)) {
                polygon(b, clipAbove(poly, F + PUI), st.wall, EX_PLAIN);
            } else {
                polygon(b, poly, st.wall, EX_PLAIN);
            }
        }
        // ---- winkelpui: plint, glas, deur rond het OSM-punt, naamband ----
        Vec3 node = G(cb.nodeX, cb.nodeY, 0);
        float doorS = std::clamp(dot(node - fa, along), 1.2f, L - 1.2f);
        const float DW = 1.1f;
        float d0 = 0.0f, d1 = 0.22f;  // pui in de gevellijn
        for (auto seg : {std::make_pair(0.0f, doorS - DW / 2), std::make_pair(doorS + DW / 2, L)}) {
            if (seg.second - seg.first < 0.05f) continue;
            box(b, seg.first, seg.second, d0, d1, 0, 0.45f, FRAME);
            Vec3 g0 = P(seg.first, 0.11f, 0.45f), g1 = P(seg.second, 0.11f, 0.45f), g2 = P(seg.second, 0.11f, 2.7f), g3 = P(seg.first, 0.11f, 2.7f);
            g.quad(g0, g1, g2, g3, inward * -1.0f, Vec3(0.30f, 0.36f, 0.38f), EX_GLASS);
            int nm = std::max(1, (int)std::round((seg.second - seg.first) / 1.6f));
            for (int m = 0; m <= nm; m++) {
                float sm = seg.first + (seg.second - seg.first) * m / nm;
                box(b, std::max(seg.first, sm - 0.05f), std::min(seg.second, sm + 0.05f), d0, d1, 0.45f, 2.7f, FRAME);
            }
            solid(seg.first, seg.second, d0, d1, 0, 3.0f);
        }
        box(b, doorS - DW / 2 - 0.08f, doorS - DW / 2, d0, d1, 0, 2.7f, FRAME);
        box(b, doorS + DW / 2, doorS + DW / 2 + 0.08f, d0, d1, 0, 2.7f, FRAME);
        // open deur (naar binnen gedraaid)
        {
            Vec3 h0 = P(doorS - DW / 2, 0.22f, 0.02f), h1 = h0 + (inward * 0.9f + along * 0.2f) * (DW / std::hypot(0.9f, 0.2f)) * 0.95f;
            Vec3 t0 = h0 + Vec3(0, 2.6f, 0), t1 = h1 + Vec3(0, 2.6f, 0);
            g.quad(h0, h1, t1, t0, along, Vec3(0.30f, 0.36f, 0.38f), EX_GLASS);
        }
        box(b, 0, L, d0 - 0.05f, d1, 2.7f, PUI, st.band);                      // naamband
        box(b, 0, L, -0.45f, d0, 2.85f, 2.95f, FRAME);                         // luifeltje
        {
            SignRect r = atlas_.add(cb.name, st.band, st.text, 96, true, 0.2f);
            float hgt = std::min(0.42f, (L - 0.6f) / r.aspect);
            Vec3 cpos = P(L / 2, d0 - 0.07f, 2.95f + (PUI - 2.95f) / 2 - 0.02f);
            SignAtlas::quad(s, r, cpos, rightOf(inward * -1.0f), hgt, false);
        }
        // uithangbord (haaks op de gevel, dubbelzijdig)
        {
            float sS = std::min(L - 0.3f, doorS + DW / 2 + 0.9f);
            box(b, sS - 0.03f, sS + 0.03f, -0.9f, 0.0f, 3.35f, 3.4f, FRAME);
            box(b, sS - 0.05f, sS + 0.05f, -0.85f, -0.05f, 2.75f, 3.35f, st.band);
            SignRect r = atlas_.add(k == 0 ? "Snacks" : "Friet", st.band, st.text, 64, true, 0.15f);
            for (int sd = -1; sd <= 1; sd += 2) {
                Vec3 pos = P(sS + sd * 0.06f, -0.45f, 3.05f);
                SignAtlas::quad(s, r, pos, rightOf(along * (float)sd), 0.26f, false);
            }
        }
        // ---- binnen: vloer, plafond, wanden ----
        {
            using P2 = std::array<float, 2>;
            std::vector<std::vector<P2>> poly(1);
            std::vector<std::pair<float, float>> cp;
            for (const Vec3& p : ring) { poly[0].push_back({p.x, p.z}); cp.push_back({p.x, p.z}); }
            std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(poly);
            for (int layer = 0; layer < 2; layer++) {
                float y = layer == 0 ? F + 0.005f : F + 3.0f;
                uint32_t base = (uint32_t)b.v.size();
                for (const Vec3& p : ring) b.vert(Vec3(p.x, y, p.z), Vec3(0, layer == 0 ? 1.0f : -1.0f, 0), layer == 0 ? TILES : PANEL, layer == 0 ? EX_TILEFLOOR : EX_INDOOR);
                for (uint32_t i : idx) b.i.push_back(base + i);
            }
            col.addPolyFloor(cp, F);
            // binnenwanden (wit) langs alle randen behalve de pui, en botsing
            for (int i = 0; i < n; i++) {
                if (i == cb.front) continue;
                Vec3 a = ring[i], e = ring[(i + 1) % n];
                Vec3 dd = e - a;
                dd.y = 0;
                float l = length(dd);
                if (l < 0.05f) continue;
                Vec3 u = dd * (1.0f / l), nrm(-u.z, 0, u.x);
                if (dot(c - a, nrm) < 0) nrm = nrm * -1.0f;
                Vec3 m = (a + e) * 0.5f + nrm * 0.08f;
                float hd = std::atan2(u.x, u.z);
                b.orientedBox(Vec3(m.x, F + 1.5f, m.z), {0.04f, 3.0f, l}, hd, PANEL, EX_INDOOR);
                col.addBox({m.x, m.z, u.x, u.z, l / 2, 0.15f, F, F + 3.0f});
            }
        }
        // ---- inrichting ----
        const float CD = 3.4f;          // diepte van de toonbank (klantkant)
        const float BACK = 6.2f;        // scheidingswand naar de keuken
        float c0 = 0.7f, c1 = std::max(2.5f, L * 0.62f);
        box(b, c0, c1, CD, CD + 0.7f, 0, 1.0f, st.accent, EX_PLAIN);
        box(b, c0 - 0.03f, c1 + 0.03f, CD - 0.05f, CD + 0.75f, 1.0f, 1.05f, STEEL);
        solid(c0, c1, CD, CD + 0.7f, 0, 1.05f);
        // warmhoudvitrine met snacks op de toonbank
        box(b, c0 + 0.2f, c0 + 1.6f, CD + 0.05f, CD + 0.6f, 1.05f, 1.08f, STEEL);
        g.quad(P(c0 + 0.2f, CD + 0.05f, 1.08f), P(c0 + 1.6f, CD + 0.05f, 1.08f), P(c0 + 1.6f, CD + 0.05f, 1.45f), P(c0 + 0.2f, CD + 0.05f, 1.45f), inward * -1.0f,
               Vec3(0.30f, 0.36f, 0.38f), EX_GLASS);
        for (int m = 0; m < 6; m++) {
            float sm = c0 + 0.35f + m * 0.2f;
            box(b, sm - 0.06f, sm + 0.06f, CD + 0.2f, CD + 0.45f, 1.09f, 1.16f, m % 2 ? Vec3(0.55f, 0.30f, 0.12f) : Vec3(0.80f, 0.60f, 0.30f));
        }
        box(b, c0 + 0.2f, c0 + 1.6f, CD + 0.05f, CD + 0.6f, 1.44f, 1.47f, WARM, EX_LIGHT);
        box(b, c1 - 0.9f, c1 - 0.6f, CD + 0.2f, CD + 0.45f, 1.05f, 1.3f, DARK);  // kassa / pinautomaat
        // achter de toonbank: frituren en werkbank, menuborden op de scheidingswand
        box(b, 0.3f, L - 0.3f, BACK - 0.75f, BACK - 0.1f, 0, 0.95f, STEEL);
        for (float sm = 0.6f; sm < c1 - 0.6f; sm += 0.75f) box(b, sm, sm + 0.6f, BACK - 0.7f, BACK - 0.15f, 0.95f, 0.97f, Vec3(0.55f, 0.42f, 0.12f));
        box(b, 0.3f, c1, BACK - 0.9f, BACK - 0.1f, 2.2f, 2.6f, STEEL);  // afzuigkap
        box(b, 0, L, BACK, BACK + 0.15f, 0, 3.0f, PANEL, EX_INDOOR);
        box(b, L * 0.75f, L * 0.75f + 0.9f, BACK - 0.02f, BACK, 0, 2.1f, Vec3(0.45f, 0.45f, 0.47f));  // deur keuken
        solid(0, L, BACK, BACK + 0.15f, 0, 3.0f);
        solid(0.3f, L - 0.3f, BACK - 0.75f, BACK - 0.1f, 0, 1.0f);
        {
            const char* items[2][8] = {{"Friet klein 2,60", "Friet groot 3,40", "Kroket 2,80", "Frikandel 2,50", "Kaassouffle 2,80", "Frikandel XXL 4,25",
                                        "Bitterballen 8 st 5,25", "Broodje bal 4,25"},
                                       {"Friet klein 2,50", "Friet groot 3,30", "Frikandel speciaal 3,50", "Kroket 2,75", "Frikandel XXL 4,15", "Kipcorn 3,20",
                                        "Gehaktbal 3,95", "Lekkerbek 5,50"}};
            for (int bd = 0; bd < 2; bd++) {
                float s0 = 0.6f + bd * (L - 1.2f) / 2 + 0.1f, s1 = 0.6f + (bd + 1) * (L - 1.2f) / 2 - 0.1f, sm = (s0 + s1) / 2;
                box(b, s0, s1, BACK - 0.04f, BACK, 1.75f, 2.85f, DARK);
                SignRect hdr = atlas_.add(bd == 0 ? "Friet & snacks" : "Specialiteiten", DARK, st.accent * 0.5f + Vec3(0.5f, 0.5f, 0.5f), 48, true, 0.2f);
                Vec3 rgt = rightOf(inward * -1.0f);  // borden kijken naar de klanten (naar de pui)
                SignAtlas::quad(s, hdr, P(sm, BACK - 0.05f, 2.7f), rgt, 0.15f, false);
                for (int i = 0; i < 4; i++) {
                    SignRect r = atlas_.add(items[k % 2][bd * 4 + i], DARK, Vec3(1, 1, 1), 40, true, 0.2f);
                    SignAtlas::quad(s, r, P(sm, BACK - 0.05f, 2.48f - i * 0.17f), rgt, 0.12f, false);
                }
            }
        }
        // koelkast met frisdrank (glazen deur, verlicht) en tafeltjes aan de andere kant
        float fs = L - 0.75f;
        box(b, fs - 0.35f, fs + 0.35f, CD + 0.4f, CD + 1.1f, 0, 1.95f, Vec3(0.75f, 0.08f, 0.06f));
        box(b, fs - 0.3f, fs + 0.3f, CD + 0.38f, CD + 0.4f, 0.1f, 1.85f, Vec3(0.85f, 0.92f, 0.95f) * 0.9f, EX_LIGHT);
        for (int sh = 0; sh < 4; sh++)
            for (int m = 0; m < 4; m++) box(b, fs - 0.25f + m * 0.14f, fs - 0.17f + m * 0.14f, CD + 0.41f, CD + 0.5f, 0.25f + sh * 0.42f, 0.45f + sh * 0.42f,
                                            (m + sh) % 3 == 0 ? Vec3(0.75f, 0.05f, 0.05f) : (m + sh) % 3 == 1 ? Vec3(0.95f, 0.55f, 0.05f) : Vec3(0.1f, 0.5f, 0.2f));
        solid(fs - 0.35f, fs + 0.35f, CD + 0.4f, CD + 1.1f, 0, 2.0f);
        for (float sm = c1 + 0.9f; sm < L - 0.6f; sm += 1.6f) {
            float dm = 1.4f;
            box(b, sm - 0.35f, sm + 0.35f, dm - 0.35f, dm + 0.35f, 0.72f, 0.76f, Vec3(0.55f, 0.38f, 0.22f));
            box(b, sm - 0.04f, sm + 0.04f, dm - 0.04f, dm + 0.04f, 0, 0.72f, FRAME);
            solid(sm - 0.35f, sm + 0.35f, dm - 0.35f, dm + 0.35f, 0, 0.76f);
            for (int sd = -1; sd <= 1; sd += 2) {
                float cd = dm + sd * 0.62f;
                box(b, sm - 0.2f, sm + 0.2f, cd - 0.2f, cd + 0.2f, 0.43f, 0.47f, st.accent * 0.8f);
                box(b, sm - 0.2f, sm + 0.2f, cd + sd * 0.18f - 0.02f, cd + sd * 0.18f + 0.02f, 0.47f, 0.92f, st.accent * 0.7f);
                for (int a = -1; a <= 1; a += 2)
                    for (int e = -1; e <= 1; e += 2) box(b, sm + a * 0.17f - 0.015f, sm + a * 0.17f + 0.015f, cd + e * 0.17f - 0.015f, cd + e * 0.17f + 0.015f, 0, 0.43f, FRAME);
            }
        }
        // lampen
        for (float sm = 1.0f; sm < L - 0.5f; sm += 2.0f)
            for (float dm : {1.4f, CD + 1.6f}) box(b, sm - 0.3f, sm + 0.3f, dm - 0.3f, dm + 0.3f, 2.96f, 2.99f, WARM, EX_LIGHT);
        // ---- bestellen, personeel, kaart ----
        float cs = (c0 + c1) / 2;
        Vec3 stand = P(cs, CD - 0.7f, 0), counterP = P(cs, CD, 0);
        counters.push_back({Vec3(stand.x, F, stand.z), normalize(counterP - stand), cb.name, 0});
        Shop sh;
        sh.center = c;
        sh.door = P(doorS, -1.5f, 0);
        sh.door.y = world.heightAt(sh.door.x, sh.door.z);
        sh.h = std::atan2(inward.x, inward.z);
        sh.staff = P(cs, CD + 1.3f, 0);
        sh.staffH = std::atan2(-inward.x, -inward.z);
        shops_.push_back(sh);
        pois_.push_back({cb.name, node.x, node.z, 1});
    }
    atlasTex_ = atlas_.finish();
    body_ = b.upload();
    glass_ = g.upload();
    signs_ = s.upload();
    printf("Cafetaria's Bergeijk: %zu gebouwd\n", shops_.size());
}

void Cafetarias::drawOpaque(World& world, Vec3 cam) const {
    bool nearAny = false;
    for (const Shop& s : shops_) nearAny |= std::hypot(cam.x - s.center.x, cam.z - s.center.z) < world.drawDistance + 100;
    if (!nearAny) return;
    world.setMode(MODE_OBJECT);
    world.setModel(Mat4::identity());
    drawMesh(body_);
    world.bindSignTexture(atlasTex_);
    drawMesh(signs_);
    world.bindSignTexture(0);
}

void Cafetarias::drawGlass(World& world, Vec3 cam) const {
    bool nearAny = false;
    for (const Shop& s : shops_) nearAny |= std::hypot(cam.x - s.center.x, cam.z - s.center.z) < world.drawDistance + 100;
    if (!nearAny) return;
    world.setModel(Mat4::identity());
    drawMesh(glass_);
}

void Cafetarias::collectPeople(std::vector<PersonDraw>& out, Vec3 cam, int lookCount) const {
    for (size_t k = 0; k < shops_.size(); k++) {
        const Shop& s = shops_[k];
        if (std::hypot(cam.x - s.center.x, cam.z - s.center.z) > 120) continue;
        PersonDraw pd;
        pd.look = lookCount > 0 ? (int)(13 + k * 7) % lookCount : 0;
        pd.pos = s.staff;
        pd.h = s.staffH;
        pd.interior = true;
        pd.anim.kind = ANIM_IDLE;
        pd.anim.t = (float)k * 3.1f;
        out.push_back(pd);
    }
}
