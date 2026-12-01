#include "roads.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include "../engine/meshbuilder.h"

namespace {
const Vec3 PAINT(0.86f, 0.86f, 0.84f);       // wegmarkering
const Vec3 ASPHALT(0.23f, 0.23f, 0.24f);
const Vec3 BIKE_ASPHALT(0.45f, 0.20f, 0.17f); // rood fietspad
const Vec3 CONCRETE(0.60f, 0.59f, 0.56f);
const Vec3 RAIL(0.64f, 0.66f, 0.68f);         // verzinkt staal
const Vec3 POLE(0.50f, 0.52f, 0.54f);
const Vec3 GANTRY(0.70f, 0.72f, 0.74f);
const Vec3 SIGN_BLUE(0.0f, 0.25f, 0.58f);
const Vec3 HEAD(0.06f, 0.06f, 0.06f);
const Vec3 LAMP_OFF[3] = {Vec3(0.18f, 0.04f, 0.03f), Vec3(0.20f, 0.13f, 0.02f), Vec3(0.03f, 0.14f, 0.07f)};
const Vec3 LAMP_ON[3] = {Vec3(1.0f, 0.12f, 0.06f), Vec3(1.0f, 0.62f, 0.05f), Vec3(0.15f, 1.0f, 0.45f)};
const float CHUNK = 250.0f;

int64_t cellKey(int cx, int cz) { return ((int64_t)cx << 32) ^ (uint32_t)cz; }

// polylijn met afstand langs de lijn; positie en richting op afstand s
struct Line {
    std::vector<Vec3> p;   // y ongebruikt
    std::vector<float> cum;
    void finish() {
        cum.assign(p.size(), 0);
        for (size_t k = 1; k < p.size(); k++) cum[k] = cum[k - 1] + std::hypot(p[k].x - p[k - 1].x, p[k].z - p[k - 1].z);
    }
    float length() const { return cum.empty() ? 0 : cum.back(); }
    void at(float s, Vec3& pos, Vec3& dir) const {
        s = clampf(s, 0, length());
        size_t k = std::upper_bound(cum.begin(), cum.end(), s) - cum.begin();
        k = std::clamp<size_t>(k, 1, p.size() - 1);
        float seg = cum[k] - cum[k - 1];
        float t = seg > 0 ? (s - cum[k - 1]) / seg : 0;
        pos = p[k - 1] + (p[k] - p[k - 1]) * t;
        Vec3 d = p[k] - p[k - 1];
        float l = std::hypot(d.x, d.z);
        dir = l > 1e-4f ? Vec3(d.x / l, 0, d.z / l) : Vec3(0, 0, 1);
        // bij een knik: richting geleidelijk (binnen 3 m van een hoekpunt middelen)
        if (s - cum[k - 1] < 3 && k >= 2) {
            Vec3 e = p[k - 1] - p[k - 2];
            float el = std::hypot(e.x, e.z);
            if (el > 1e-4f) dir = normalize(dir + Vec3(e.x / el, 0, e.z / el) * (1 - (s - cum[k - 1]) / 3) * 0.5f);
        } else if (cum[k] - s < 3 && k + 1 < p.size()) {
            Vec3 e = p[k + 1] - p[k];
            float el = std::hypot(e.x, e.z);
            if (el > 1e-4f) dir = normalize(dir + Vec3(e.x / el, 0, e.z / el) * (1 - (cum[k] - s) / 3) * 0.5f);
        }
    }
};
inline Vec3 leftOf(Vec3 f) { return Vec3(f.z, 0, -f.x); }
}  // namespace

MeshBuilder& RoadDressing::chunkFor(Vec3 p, bool signs) {
    int64_t k = cellKey((int)std::floor(p.x / CHUNK), (int)std::floor(p.z / CHUNK));
    return signs ? buildSigns_[k] : build_[k];
}

void RoadDressing::build(const World& world, const std::string& dataDir) {
    std::ifstream in(dataDir + "/bus/wegen.txt");
    if (!in) { printf("Geen wegaankleding (bus/wegen.txt)\n"); return; }
    atlas_.begin();
    MeshBuilder litB[2][3];
    std::vector<Vec3> linkEnds;  // begin/eind van op- en afritten (geen vangrail/doorgetrokken kantstreep op de splitsing)
    struct Way { int kind, lanes; bool oneway, bridge; float off; Line line; };
    std::vector<Way> ways;
    struct Sig { Vec3 p, f; float hw; };
    std::vector<Sig> sigs;
    struct Gan { Vec3 p, f; int lanes; float off; std::string ref, main, exit; };
    std::vector<Gan> gans;
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 2 || line[0] == '#') continue;
        std::istringstream ls(line);
        char t;
        ls >> t;
        if (t == 'w') {
            Way w;
            int ow, br, n;
            ls >> w.kind >> w.lanes >> ow >> br >> w.off >> n;
            w.oneway = ow != 0;
            w.bridge = br != 0;
            for (int k = 0; k < n; k++) { float x, z; ls >> x >> z; w.line.p.push_back(Vec3(x, 0, z)); }
            if (w.line.p.size() < 2) continue;
            w.line.finish();
            if (w.kind == 1 || w.kind == 3) { linkEnds.push_back(w.line.p.front()); linkEnds.push_back(w.line.p.back()); }
            ways.push_back(std::move(w));
        } else if (t == 's') {
            Sig s;
            ls >> s.p.x >> s.p.z >> s.f.x >> s.f.z >> s.hw;
            s.f = normalize(Vec3(s.f.x, 0, s.f.z));
            sigs.push_back(s);
        } else if (t == 'g') {
            Gan g;
            ls >> g.p.x >> g.p.z >> g.f.x >> g.f.z >> g.lanes;
            std::string rest;
            std::getline(ls, rest);
            std::vector<std::string> parts;
            std::stringstream rs(rest);
            std::string part;
            while (std::getline(rs, part, '|')) parts.push_back(part);
            if (parts.size() < 4) continue;
            g.off = (float)atof(parts[0].c_str());
            g.ref = parts[1];
            g.main = parts[2];
            g.exit = parts[3];
            g.f = normalize(Vec3(g.f.x, 0, g.f.z));
            gans.push_back(g);
        }
    }
    // op- en afritten in een raster (snel zoeken)
    std::unordered_map<int64_t, std::vector<Vec3>> linkCell;
    for (const Vec3& e : linkEnds) linkCell[cellKey((int)std::floor(e.x / 100), (int)std::floor(e.z / 100))].push_back(e);
    auto nearLink = [&](Vec3 p, float r) {
        int cx = (int)std::floor(p.x / 100), cz = (int)std::floor(p.z / 100), R = (int)std::ceil(r / 100);
        for (int x = cx - R; x <= cx + R; x++)
            for (int z = cz - R; z <= cz + R; z++) {
                auto it = linkCell.find(cellKey(x, z));
                if (it == linkCell.end()) continue;
                for (const Vec3& e : it->second)
                    if (std::hypot(e.x - p.x, e.z - p.z) < r) return true;
            }
        return false;
    };

    int nMark = 0, nBridge = 0;
    for (const Way& w : ways) {
        const Line& L = w.line;
        float len = L.length();
        if (len < 1) continue;
        float lw = w.kind <= 1 ? 3.5f : w.kind <= 3 ? 3.4f : w.kind == 4 ? 3.25f : w.kind == 5 ? 3.1f : w.kind == 6 ? 3.0f : w.kind == 7 ? 2.8f : 2.0f;
        float W = w.lanes * lw;
        bool motor = w.kind <= 3;
        // hoogte van het wegdek op afstand s langs de weg, op dwarspositie lat (+ = links)
        float h0 = world.heightAt(L.p.front().x, L.p.front().z), h1 = world.heightAt(L.p.back().x, L.p.back().z);
        auto surface = [&](float s, Vec3 p) {
            float g = world.heightAt(p.x, p.z);
            if (!w.bridge) return g;
            return std::max(h0 + (h1 - h0) * s / len, g + 0.05f);
        };
        auto posAt = [&](float s, float lat, Vec3& pos, Vec3& dir) {
            Vec3 c;
            L.at(s, c, dir);
            pos = c + leftOf(dir) * (w.off + lat);
        };
        const float STEP = 6.0f;
        int nSteps = std::max(1, (int)std::ceil(len / STEP));
        auto sAt = [&](int i) { return len * i / nSteps; };
        // ---- strook langs de weg (doorgetrokken lijn, dekvlak, ...) tussen dwarsposities l0 en l1 op hoogte dy ----
        auto band = [&](float l0, float l1, float dy, Vec3 col, float ex, float sFrom, float sTo, bool onTerrain) {
            Vec3 pa, pb, da, db;
            for (int i = 0; i < nSteps; i++) {
                float s0 = std::max(sAt(i), sFrom), s1 = std::min(sAt(i + 1), sTo);
                if (s1 <= s0) continue;
                posAt(s0, l0, pa, da); posAt(s1, l0, pb, db);
                Vec3 qa, qb;
                posAt(s0, l1, qa, da); posAt(s1, l1, qb, db);
                float ya = onTerrain ? surface(s0, (pa + qa) * 0.5f) : surface(s0, (pa + qa) * 0.5f);
                float yb = onTerrain ? surface(s1, (pb + qb) * 0.5f) : surface(s1, (pb + qb) * 0.5f);
                pa.y = qa.y = ya + dy;
                pb.y = qb.y = yb + dy;
                chunkFor(pa).quad(pa, pb, qb, qa, Vec3(0, 1, 0), col, ex);
            }
        };
        // ---- belijning (snel-/autowegen; op bruggen ook bij gewone wegen niet) ----
        if (motor) {
            float mk = w.bridge ? 0.03f : 0.07f;
            float edgeR = -W / 2 + 0.12f, edgeL = W / 2 - 0.10f;
            // rechterkantstreep: doorgetrokken, maar onderbroken bij een splitsing (in- en uitvoegstrook)
            for (int i = 0; i < nSteps; i++) {
                float s0 = sAt(i), s1 = sAt(i + 1);
                Vec3 m, d;
                posAt((s0 + s1) / 2, 0, m, d);
                bool split = (w.kind == 0 || w.kind == 2) && nearLink(m, 160.0f);
                if (!split) band(edgeR - 0.10f, edgeR + 0.10f, mk, PAINT, EX_PLAIN, s0, s1, true);
                else
                    for (float s = s0; s < s1; s += 4.0f) band(edgeR - 0.15f, edgeR + 0.15f, mk, PAINT, EX_PLAIN, s, std::min(s + 1.0f, s1), true);
            }
            if (w.oneway) band(edgeL - 0.075f, edgeL + 0.075f, mk, PAINT, EX_PLAIN, 0, len, true);
            else band(-0.08f, 0.08f, mk, PAINT, EX_PLAIN, 0, len, true);  // tweerichtingen-autoweg: middenstreep
            // deelstrepen tussen de rijstroken: 3 m streep, 9 m gat
            for (int k = 1; k < w.lanes; k++) {
                float lat = -W / 2 + k * lw;
                if (!w.oneway && std::fabs(lat) < 0.5f) continue;
                for (float s = 0; s < len; s += 12.0f) {
                    Vec3 a, b, da, db;
                    float s1 = std::min(s + 3.0f, len);
                    posAt(s, lat, a, da); posAt(s1, lat, b, db);
                    a.y = surface(s, a) + mk; b.y = surface(s1, b) + mk;
                    Vec3 la = leftOf(da) * 0.075f, lb = leftOf(db) * 0.075f;
                    chunkFor(a).quad(a - la, b - lb, b + lb, a + la, Vec3(0, 1, 0), PAINT, EX_PLAIN);
                }
            }
            nMark++;
        }
        // ---- vangrails (snel-/autowegen, niet op bruggen: daar staat de borstwering) ----
        if (motor && !w.bridge) {
            std::vector<float> sides;
            sides.push_back(-(W / 2 + ((w.kind == 0 || w.kind == 2) ? 3.0f : 1.2f)));
            if (w.oneway && (w.kind == 0 || w.kind == 2)) sides.push_back(W / 2 + 0.9f);
            for (float lat : sides) {
                bool right = lat < 0;
                Vec3 pa, pb, da, db;
                for (int i = 0; i < nSteps; i++) {
                    float s0 = sAt(i), s1 = sAt(i + 1);
                    posAt(s0, lat, pa, da); posAt(s1, lat, pb, db);
                    Vec3 m = (pa + pb) * 0.5f;
                    if (right && (w.kind == 0 || w.kind == 2) && nearLink(m, 220.0f)) continue;
                    if (right && (w.kind == 1 || w.kind == 3) && (s0 < 60 || s1 > len - 60)) continue;
                    float ga = world.heightAt(pa.x, pa.z), gb = world.heightAt(pb.x, pb.z);
                    Vec3 n = leftOf(da) * (right ? 1.0f : -1.0f);
                    MeshBuilder& mb = chunkFor(pa);
                    // geleiderail (profiel ~30 cm) op 0,45-0,75 m
                    mb.quad(Vec3(pa.x, ga + 0.45f, pa.z), Vec3(pb.x, gb + 0.45f, pb.z), Vec3(pb.x, gb + 0.75f, pb.z), Vec3(pa.x, ga + 0.75f, pa.z), n, RAIL, EX_PLAIN);
                    Vec3 back = leftOf(da) * (right ? -0.12f : 0.12f);
                    mb.quad(Vec3(pa.x, ga + 0.75f, pa.z), Vec3(pb.x, gb + 0.75f, pb.z), Vec3(pb.x, gb + 0.75f, pb.z) + back, Vec3(pa.x, ga + 0.75f, pa.z) + back,
                            Vec3(0, 1, 0), RAIL * 0.9f, EX_PLAIN);
                    // paaltje
                    Vec3 post = pa + back * 1.3f;
                    mb.quad(Vec3(post.x - da.x * 0.06f, ga - 0.1f, post.z - da.z * 0.06f), Vec3(post.x + da.x * 0.06f, ga - 0.1f, post.z + da.z * 0.06f),
                            Vec3(post.x + da.x * 0.06f, ga + 0.70f, post.z + da.z * 0.06f), Vec3(post.x - da.x * 0.06f, ga + 0.70f, post.z - da.z * 0.06f), n, RAIL * 0.8f, EX_PLAIN);
                }
            }
        }
        // ---- brug: dek, randbalken met borstwering, onderkant en pijlers ----
        if (w.bridge) {
            float side = w.kind == 8 ? 0.4f : motor ? ((w.kind == 0 || w.kind == 2) ? 2.6f : 1.0f) : 1.8f;  // vluchtstrook / stoep
            float hw = W / 2 + side;
            Vec3 top = w.kind == 8 ? BIKE_ASPHALT : ASPHALT;
            band(-hw, hw, 0.02f, top, EX_PLAIN, 0, len, false);
            if (!motor && w.kind != 8) {  // stoepen iets hoger
                band(-hw, -hw + side, 0.14f, CONCRETE * 0.85f, EX_PLAIN, 0, len, false);
                band(hw - side, hw, 0.14f, CONCRETE * 0.85f, EX_PLAIN, 0, len, false);
            }
            band(-hw - 0.3f, hw + 0.3f, -0.9f, CONCRETE * 0.7f, EX_PLAIN, 0, len, false);  // onderkant
            float ph = w.kind == 8 ? 1.1f : 1.0f;
            for (int sd = -1; sd <= 1; sd += 2) {
                float lo = sd * hw, hi = sd * (hw + 0.3f);
                Vec3 pa, pb, qa, qb, da, db;
                for (int i = 0; i < nSteps; i++) {
                    float s0 = sAt(i), s1 = sAt(i + 1);
                    posAt(s0, lo, pa, da); posAt(s1, lo, pb, db);
                    posAt(s0, hi, qa, da); posAt(s1, hi, qb, db);
                    Vec3 mc;
                    posAt(s0, 0, mc, da);
                    Vec3 mc1;
                    posAt(s1, 0, mc1, db);
                    float ya = surface(s0, mc), yb = surface(s1, mc1);
                    Vec3 n = leftOf(da) * (float)sd;
                    MeshBuilder& mb = chunkFor(pa);
                    auto Y = [](Vec3 p, float y) { return Vec3(p.x, y, p.z); };
                    mb.quad(Y(qa, ya - 0.9f), Y(qb, yb - 0.9f), Y(qb, yb + ph), Y(qa, ya + ph), n, CONCRETE, EX_PLAIN);              // buitenkant
                    mb.quad(Y(pa, ya), Y(pb, yb), Y(pb, yb + ph), Y(pa, ya + ph), n * -1.0f, CONCRETE * 0.92f, EX_PLAIN);              // binnenkant
                    mb.quad(Y(pa, ya + ph), Y(pb, yb + ph), Y(qb, yb + ph), Y(qa, ya + ph), Vec3(0, 1, 0), CONCRETE * 1.05f, EX_PLAIN);  // bovenkant
                }
            }
            // pijlers om de ~25 m (lange bruggen), alleen waar ruimte onder het dek is
            if (len > 30) {
                int np = (int)(len / 25.0f);
                for (int k = 1; k <= np; k++) {
                    float s = len * k / (np + 1);
                    Vec3 c, d;
                    posAt(s, 0, c, d);
                    float y = surface(s, c), g = world.heightAt(c.x, c.z);
                    if (y - 0.9f - g < 1.5f) continue;
                    float hgt = y - 0.9f - (g - 1.0f);
                    chunkFor(c).orientedBox(Vec3(c.x, g - 1.0f + hgt / 2, c.z), {std::max(1.5f, hw * 1.2f), hgt, 1.0f}, std::atan2(d.x, d.z), CONCRETE * 0.85f, EX_PLAIN);
                }
            }
            // dek voor deckAt
            for (int i = 0; i < nSteps; i++) {
                float s0 = sAt(i), s1 = sAt(i + 1);
                Vec3 a, b, d;
                posAt(s0, 0, a, d); posAt(s1, 0, b, d);
                Deck dk{a.x, a.z, surface(s0, a) + 0.02f, b.x, b.z, surface(s1, b) + 0.02f, hw};
                int idx = (int)decks_.size();
                decks_.push_back(dk);
                int x0 = (int)std::floor((std::min(a.x, b.x) - hw) / 20), x1 = (int)std::floor((std::max(a.x, b.x) + hw) / 20);
                int z0 = (int)std::floor((std::min(a.z, b.z) - hw) / 20), z1 = (int)std::floor((std::max(a.z, b.z) + hw) / 20);
                for (int x = x0; x <= x1; x++)
                    for (int z = z0; z <= z1; z++) deckCells_[cellKey(x, z)].push_back(idx);
            }
            nBridge++;
        }
    }
    // ---- verkeerslichten ----
    for (const Sig& s : sigs) {
        Vec3 f = s.f, r = leftOf(f) * -1.0f;
        Vec3 b = s.p + r * s.hw;
        float g = world.heightAt(b.x, b.z);
        b.y = g;
        float hd = std::atan2(f.x, f.z);
        MeshBuilder& mb = chunkFor(b);
        mb.orientedBox(b + Vec3(0, 1.6f, 0), {0.11f, 3.2f, 0.11f}, hd, POLE, EX_PLAIN);
        Vec3 H = b + Vec3(0, 2.75f, 0) + r * -0.05f;
        mb.orientedBox(H, {0.34f, 1.0f, 0.24f}, hd, HEAD, EX_PLAIN);
        mb.orientedBox(H + f * 0.02f, {0.46f, 1.14f, 0.03f}, hd, HEAD * 1.4f, EX_PLAIN);  // achterplaat (contrastplaat)
        int grp = std::fabs(f.x) > std::fabs(f.z) ? 1 : 0;
        for (int c = 0; c < 3; c++) {
            Vec3 L = H - f * 0.125f + Vec3(0, 0.31f - c * 0.31f, 0);
            mb.orientedBox(L, {0.21f, 0.21f, 0.02f}, hd, LAMP_OFF[c], EX_PLAIN);
            mb.orientedBox(L + Vec3(0, 0.13f, 0) - f * 0.07f, {0.24f, 0.02f, 0.15f}, hd, HEAD, EX_PLAIN);  // klep
            litB[grp][c].orientedBox(L - f * 0.012f, {0.21f, 0.21f, 0.02f}, hd, LAMP_ON[c], EX_LIGHT);
        }
    }
    // ---- portalen met bewegwijzering ----
    for (const Gan& gn : gans) {
        Vec3 f = gn.f, l = leftOf(f), r = l * -1.0f;
        Vec3 C = gn.p + l * gn.off;
        float lw = 3.5f, W = gn.lanes * lw;
        float hd = std::atan2(f.x, f.z);
        Vec3 pL = C + l * (W / 2 + 2.0f), pR = C + r * (W / 2 + 3.4f);
        float gl = world.heightAt(pL.x, pL.z), gr = world.heightAt(pR.x, pR.z), gc = world.heightAt(C.x, C.z);
        MeshBuilder& mb = chunkFor(C);
        float top = gc + 7.4f;
        mb.tube(Vec3(pL.x, gl - 0.2f, pL.z), Vec3(pL.x, top + 0.2f, pL.z), 0.16f, 8, GANTRY, EX_PLAIN);
        mb.tube(Vec3(pR.x, gr - 0.2f, pR.z), Vec3(pR.x, top + 0.2f, pR.z), 0.16f, 8, GANTRY, EX_PLAIN);
        // vakwerkligger (twee buizen boven elkaar, voor en achter, met diagonalen)
        for (float fo : {-0.35f, 0.35f}) {
            Vec3 o = f * fo;
            mb.tube(Vec3(pL.x, top, pL.z) + o, Vec3(pR.x, top, pR.z) + o, 0.08f, 6, GANTRY, EX_PLAIN);
            mb.tube(Vec3(pL.x, top - 1.0f, pL.z) + o, Vec3(pR.x, top - 1.0f, pR.z) + o, 0.08f, 6, GANTRY, EX_PLAIN);
            float span = std::hypot(pR.x - pL.x, pR.z - pL.z);
            int nd = std::max(2, (int)(span / 1.2f));
            for (int k = 0; k < nd; k++) {
                Vec3 a = pL + (pR - pL) * ((float)k / nd), b = pL + (pR - pL) * ((float)(k + 1) / nd);
                mb.tube(Vec3(a.x, top - (k % 2 ? 0.0f : 1.0f), a.z) + o, Vec3(b.x, top - (k % 2 ? 1.0f : 0.0f), b.z) + o, 0.04f, 4, GANTRY, EX_PLAIN);
            }
        }
        // borden (blauw, witte tekst), aan de voorkant van het portaal
        auto board = [&](const std::string& text, float lat, const std::string& num) {
            std::vector<std::string> lines;
            std::stringstream ss(text);
            std::string ln;
            while (std::getline(ss, ln, ';')) {
                size_t a = ln.find_first_not_of(' '), b2 = ln.find_last_not_of(' ');
                if (a != std::string::npos) lines.push_back(ln.substr(a, b2 - a + 1));
            }
            if (lines.empty()) return;
            if (lines.size() > 3) lines.resize(3);
            const float LH = 0.62f;
            std::vector<SignRect> rects;
            float bw = 1.6f;
            for (const std::string& s : lines) {
                SignRect rr = atlas_.add(s, SIGN_BLUE, Vec3(1, 1, 1), 56, true, 0.25f);
                rects.push_back(rr);
                bw = std::max(bw, LH * rr.aspect + 0.5f);
            }
            float bh = lines.size() * LH + 0.35f;
            Vec3 c = C + l * lat - f * 0.55f;
            float cy = top - 0.5f;
            cy = std::max(cy, gc + 5.6f + bh / 2);
            mb.orientedBox(Vec3(c.x, cy, c.z), {bw, bh, 0.08f}, hd, SIGN_BLUE, EX_PLAIN);
            mb.orientedBox(Vec3(c.x, cy, c.z) + f * 0.03f, {bw + 0.10f, bh + 0.10f, 0.04f}, hd, Vec3(0.9f, 0.9f, 0.9f), EX_PLAIN);  // witte rand
            MeshBuilder& sb = chunkFor(C, true);
            for (size_t k = 0; k < rects.size(); k++) {
                float y = cy + bh / 2 - 0.175f - LH * (k + 0.5f);
                SignAtlas::quad(sb, rects[k], Vec3(c.x, y, c.z) - f * 0.045f, r, LH, false);
            }
            if (!num.empty()) {  // afritnummer: wit vlak rechtsboven
                SignRect nr = atlas_.add(num, Vec3(1, 1, 1), SIGN_BLUE, 56, true, 0.3f);
                float nw = 0.55f * nr.aspect;
                Vec3 nc = c + r * (bw / 2 - nw / 2 - 0.1f);
                SignAtlas::quad(sb, nr, Vec3(nc.x, cy + bh / 2 + 0.33f, nc.z) - f * 0.045f, r, 0.55f, false);
                mb.orientedBox(Vec3(nc.x, cy + bh / 2 + 0.33f, nc.z), {nw + 0.06f, 0.6f, 0.06f}, hd, SIGN_BLUE, EX_PLAIN);
            }
        };
        float exitLat = -W / 2 + lw / 2;
        float mainLat = gn.lanes >= 2 ? lw / 2 : W / 2 + 1.0f;
        board(gn.main, mainLat, "");
        board(gn.exit, exitLat - 0.6f, gn.ref);
    }
    atlasTex_ = atlas_.finish();
    // naar de GPU (in stukken van 250 m)
    for (auto& kv : build_) {
        Chunk c;
        Vec3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
        for (const auto& v : kv.second.v) { mn = Vec3(std::min(mn.x, v.px), std::min(mn.y, v.py), std::min(mn.z, v.pz)); mx = Vec3(std::max(mx.x, v.px), std::max(mx.y, v.py), std::max(mx.z, v.pz)); }
        c.mn = mn; c.mx = mx;
        c.mesh = kv.second.upload();
        auto it = buildSigns_.find(kv.first);
        if (it != buildSigns_.end()) c.signs = it->second.upload();
        chunks_.push_back(std::move(c));
    }
    build_.clear();
    buildSigns_.clear();
    for (int g = 0; g < 2; g++)
        for (int c = 0; c < 3; c++) lit_[g][c] = litB[g][c].upload();
    printf("Wegen: %d snelweg-/autowegstukken met belijning, %d bruggen, %zu verkeerslichten, %zu portalen (%zu stukken)\n", nMark, nBridge, sigs.size(), gans.size(),
           chunks_.size());
}

void RoadDressing::draw(World& world, Vec3 cam, double clock) const {
    world.setMode(MODE_OBJECT);
    world.setModel(Mat4::identity());
    float maxD = world.drawDistance + 200.0f;
    std::vector<const Chunk*> vis;
    for (const Chunk& c : chunks_) {
        if (World::boxDistance(cam, c.mn, c.mx) > maxD || !world.visible(c.mn, c.mx)) continue;
        drawMesh(c.mesh);
        vis.push_back(&c);
    }
    // verkeerslichten: cyclus van 50 s, noord-zuid en oost-west om en om
    float t = (float)std::fmod(clock, 50.0);
    int c0 = t < 20 ? 2 : t < 23 ? 1 : 0;
    int c1 = t < 25 ? 0 : t < 45 ? 2 : t < 48 ? 1 : 0;
    drawMesh(lit_[0][c0]);
    drawMesh(lit_[1][c1]);
    world.bindSignTexture(atlasTex_);
    for (const Chunk* c : vis)
        if (c->signs.count) drawMesh(c->signs);
    world.bindSignTexture(0);
}

float RoadDressing::deckAt(float x, float z, float y, float reach) const {
    auto it = deckCells_.find(cellKey((int)std::floor(x / 20), (int)std::floor(z / 20)));
    if (it == deckCells_.end()) return -1e9f;
    float best = -1e9f, bd = reach;
    for (int i : it->second) {
        const Deck& d = decks_[i];
        float dx = d.bx - d.ax, dz = d.bz - d.az, l2 = dx * dx + dz * dz;
        if (l2 < 1e-4f) continue;
        float t = ((x - d.ax) * dx + (z - d.az) * dz) / l2;
        if (t < -0.02f || t > 1.02f) continue;
        t = clampf(t, 0, 1);
        float px = d.ax + dx * t - x, pz = d.az + dz * t - z;
        if (px * px + pz * pz > d.hw * d.hw) continue;
        float h = d.ay + (d.by - d.ay) * t;
        if (std::fabs(h - y) < bd) { bd = std::fabs(h - y); best = h; }
    }
    return best;
}
