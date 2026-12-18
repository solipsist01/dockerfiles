#include "railways.h"
#include <map>

// vak van 500 m voor de spoor-meshes (tekenen alleen wat in de buurt en in beeld is)
static size_t g_cntBallast = 0, g_cntBridge = 0, g_cntRails = 0, g_cntSlope = 0;
static long long railChunk(Vec3 p) {
    long long cx = (long long)std::floor(p.x / 500.0f), cz = (long long)std::floor(p.z / 500.0f);
    return (cx << 32) ^ (cz & 0xffffffffLL);
}
#include <algorithm>
#include <cstdio>
#include <map>
#include <queue>
#include <atomic>
#include <cstring>
#include <thread>
#include <unordered_map>
#include "../engine/meshbuilder.h"

// ---------------- TrackPath ----------------
void TrackPath::build() {
    cum.assign(pts.size(), 0);
    for (size_t k = 1; k < pts.size(); k++) cum[k] = cum[k - 1] + std::hypot(pts[k].x - pts[k - 1].x, pts[k].z - pts[k - 1].z);
    length = cum.empty() ? 0 : cum.back();
}

Vec3 TrackPath::pos(float d) const {
    d = clampf(d, 0, length);
    size_t lo = 0, hi = cum.size() - 1;
    while (hi - lo > 1) {
        size_t m = (lo + hi) / 2;
        if (cum[m] <= d) lo = m; else hi = m;
    }
    float seg = cum[hi] - cum[lo];
    float t = seg > 0 ? (d - cum[lo]) / seg : 0;
    return pts[lo] + (pts[hi] - pts[lo]) * t;
}

float TrackPath::heading(float d) const {
    Vec3 a = pos(d - 2.0f), b = pos(d + 2.0f);
    return std::atan2(b.x - a.x, b.z - a.z);
}

float TrackPath::closest(float x, float z) const {
    float best = 1e18f, bd = 0;
    for (size_t k = 0; k + 1 < pts.size(); k++) {
        float ax = pts[k].x, az = pts[k].z, bx = pts[k + 1].x, bz = pts[k + 1].z;
        float dx = bx - ax, dz = bz - az, l2 = dx * dx + dz * dz;
        float t = l2 > 0 ? clampf(((x - ax) * dx + (z - az) * dz) / l2, 0, 1) : 0;
        float px = ax + dx * t, pz = az + dz * t;
        float d2 = (x - px) * (x - px) + (z - pz) * (z - pz);
        if (d2 < best) { best = d2; bd = cum[k] + (cum[k + 1] - cum[k]) * t; }
    }
    return bd;
}

// ---------------- Railways ----------------
namespace {
const Vec3 BALLAST(0.36f, 0.33f, 0.30f);
const Vec3 STEEL(0.55f, 0.53f, 0.50f);
const Vec3 RAILSIDE(0.32f, 0.24f, 0.18f);  // roestbruin
const Vec3 SLOPE(0.33f, 0.36f, 0.24f);
const float GAUGE_HALF = 0.7175f;  // halve spoorwijdte (1435 mm)
}  // namespace

void Railways::build(const World& world) {
    // bovenleiding hangt alleen van world.rails af: tegelijk in een eigen thread (scheelt seconden bij het opstarten)
    std::vector<MeshBuilder> cat;
    std::thread catThread([&] { buildCatenary(world, cat); });
    MeshBuilder mb;
    std::map<int64_t, int> idMap;
    // ---- bruggen: raster met alle spoorpunten om sporen ernaast te vinden (geen borstwering/vakwerk tussen twee sporen) ----
    struct BP { float x, y, z; int line; };
    std::map<std::pair<int, int>, std::vector<BP>> bgrid;
    auto bcell = [](float v) { return (int)std::floor(v / 12.0f); };
    {
        bool anyBridge = false;
        for (const RailLine& r : world.rails) anyBridge |= r.bridge;
        if (anyBridge)
            for (size_t li = 0; li < world.rails.size(); li++)
                for (const RailPoint& p : world.rails[li].pts) bgrid[{bcell(p.x), bcell(p.z)}].push_back({p.x, p.y, p.z, (int)li});
    }
    // is er een spoor naast p aan kant s (zijrichting sd), binnen 'maxLat' m en op ongeveer dezelfde hoogte?
    auto sideTrack = [&](Vec3 p, Vec3 sd, float s, int self, float maxLat) {
        Vec3 d(sd.z, 0, -sd.x);
        int cx = bcell(p.x), cz = bcell(p.z);
        for (int gx = cx - 1; gx <= cx + 1; gx++)
            for (int gz = cz - 1; gz <= cz + 1; gz++) {
                auto it = bgrid.find({gx, gz});
                if (it == bgrid.end()) continue;
                for (const BP& q : it->second) {
                    if (q.line == self) continue;
                    float ax = q.x - p.x, az = q.z - p.z;
                    float al = ax * d.x + az * d.z, lt = (ax * sd.x + az * sd.z) * s;
                    if (std::fabs(al) < 8 && lt > 1.5f && lt < maxLat && std::fabs(q.y - p.y) < 2.5f) return true;
                }
            }
        return false;
    };
    const Vec3 CONCRETE(0.58f, 0.57f, 0.54f), STEELBR(0.36f, 0.43f, 0.46f);
    const float DW = 3.3f;  // halve breedte van het brugdek per spoor (de mast van de bovenleiding staat op 3,1 m)
    for (size_t li = 0; li < world.rails.size(); li++) {
        const RailLine& r = world.rails[li];
        if ((li & 63) == 0) progTrack_ = (float)li / world.rails.size();
        // ---- geometrie ----
        float along = 0;
        float nextPier = 16.0f, nextPanel = 0;
        bool havePanel = false;
        Vec3 panelL, panelR;
        bool panelSideL = true, panelSideR = true;
        int panelIdx = 0;
        for (size_t k = 0; k + 1 < r.pts.size(); k++) {
            Vec3 a(r.pts[k].x, r.pts[k].y, r.pts[k].z), b(r.pts[k + 1].x, r.pts[k + 1].y, r.pts[k + 1].z);
            Vec3 d = b - a;
            float len = std::hypot(d.x, d.z);
            if (len < 0.01f) continue;
            // zijrichting in het midden van de knik middelen voor naadloze aansluiting
            Vec3 dirA = d * (1.0f / len), dirB = dirA;
            if (k > 0) {
                Vec3 p(r.pts[k - 1].x, 0, r.pts[k - 1].z);
                Vec3 dp = Vec3(a.x, 0, a.z) - p;
                float lp = std::hypot(dp.x, dp.z);
                if (lp > 0.01f) dirA = normalize(dirA + dp * (1.0f / lp));
            }
            if (k + 2 < r.pts.size()) {
                Vec3 nx(r.pts[k + 2].x, 0, r.pts[k + 2].z);
                Vec3 dn = nx - Vec3(b.x, 0, b.z);
                float ln = std::hypot(dn.x, dn.z);
                if (ln > 0.01f) dirB = normalize(dirB + dn * (1.0f / ln));
            }
            Vec3 sa = normalize(Vec3(-dirA.z, 0, dirA.x)), sb = normalize(Vec3(-dirB.z, 0, dirB.x));
            float e0 = EX_TRACKBED + along, e1 = EX_TRACKBED + along + len;
            size_t vBal = mb.v.size();
            // ballastbed: boven 3,0 m breed, talud naar 4,4 m op -0,5 m
            {
                Vec3 up(0, 1, 0);
                uint32_t i0 = mb.vert(a - sa * 1.5f, up, Vec3(-1.5f, 0, 0), e0), i1 = mb.vert(a + sa * 1.5f, up, Vec3(1.5f, 0, 0), e0);
                uint32_t i2 = mb.vert(b + sb * 1.5f, up, Vec3(1.5f, 0, 0), e1), i3 = mb.vert(b - sb * 1.5f, up, Vec3(-1.5f, 0, 0), e1);
                mb.i.insert(mb.i.end(), {i0, i1, i2, i0, i2, i3});
                for (int s = -1; s <= 1; s += 2) {
                    Vec3 na = normalize(sa * (float)s + Vec3(0, 1.4f, 0)), nb = normalize(sb * (float)s + Vec3(0, 1.4f, 0));
                    mb.quad(a + sa * (1.5f * s), b + sb * (1.5f * s), b + sb * (2.2f * s) - Vec3(0, 0.5f, 0), a + sa * (2.2f * s) - Vec3(0, 0.5f, 0),
                            na, nb, nb, na, BALLAST * 0.9f, EX_PLAIN);
                }
            }
            g_cntBallast += mb.v.size() - vBal;
            size_t vBr = mb.v.size();
            // brug: betonnen dek met randbalk/borstwering, pijlers; grote rivierbruggen met een stalen vakwerk
            if (r.bridge) {
                Vec3 mid = (a + b) * 0.5f, sm = normalize(sa + sb);
                const float top = -0.55f, bot = -1.9f;
                Vec3 Ta(0, top, 0), Ba(0, bot, 0);
                // dekplaat (onder het ballastbed) en onderkant
                mb.quad(a - sa * DW + Ta, a + sa * DW + Ta, b + sb * DW + Ta, b - sb * DW + Ta, Vec3(0, 1, 0), CONCRETE * 0.8f, EX_PLAIN);
                mb.quad(a - sa * DW + Ba, b - sb * DW + Ba, b + sb * DW + Ba, a + sa * DW + Ba, Vec3(0, -1, 0), CONCRETE * 0.75f, EX_PLAIN);
                for (int s = -1; s <= 1; s += 2) {
                    bool open = !sideTrack(mid, sm, (float)s, (int)li, 6.8f);
                    Vec3 n = sm * (float)s;
                    if (open) {
                        // buitenkant van dek en randbalk, borstwering 0,9 m boven de ballast (niet bij een vakwerk)
                        float ph = r.steel ? 0.1f : 0.9f;
                        Vec3 oa = a + sa * (DW * s), ob = b + sb * (DW * s);
                        Vec3 ia = a + sa * ((DW - 0.3f) * s), ib = b + sb * ((DW - 0.3f) * s);
                        if (s > 0) mb.quad(oa + Ba, ob + Ba, ob + Vec3(0, ph, 0), oa + Vec3(0, ph, 0), n, CONCRETE, EX_PLAIN);
                        else mb.quad(ob + Ba, oa + Ba, oa + Vec3(0, ph, 0), ob + Vec3(0, ph, 0), n, CONCRETE, EX_PLAIN);
                        mb.quad(oa + Vec3(0, ph, 0), ob + Vec3(0, ph, 0), ib + Vec3(0, ph, 0), ia + Vec3(0, ph, 0), Vec3(0, 1, 0), CONCRETE * 1.05f, EX_PLAIN);
                        if (s > 0) mb.quad(ia + Ta, ia + Vec3(0, ph, 0), ib + Vec3(0, ph, 0), ib + Ta, n * -1.0f, CONCRETE * 0.9f, EX_PLAIN);
                        else mb.quad(ib + Ta, ib + Vec3(0, ph, 0), ia + Vec3(0, ph, 0), ia + Ta, n * -1.0f, CONCRETE * 0.9f, EX_PLAIN);
                    }
                    if (s < 0) panelSideL = open; else panelSideR = open;
                }
                // pijlers (om de ~32 m, bij een vakwerk ~60 m) tot in de grond of het water
                float pierStep = r.steel ? 60.0f : 32.0f;
                while (nextPier < along + len) {
                    float t = (nextPier - along) / len;
                    Vec3 m = a + (b - a) * t;
                    float g = world.heightAt(m.x, m.z);
                    float h = m.y + bot - g;
                    if (h > 0.8f) {
                        float hd = std::atan2(d.x, d.z);
                        // pijler (smaller dan het dek) met een oplegbalk eronder
                        mb.orientedBox(m + Vec3(0, bot - 0.3f, 0), {2 * DW - 0.4f, 0.6f, 1.6f}, hd, CONCRETE * 0.95f, EX_PLAIN);
                        float ph = h - 0.6f + 1.5f;
                        mb.orientedBox(Vec3(m.x, g - 1.5f + ph / 2, m.z), {2 * DW - 1.4f, ph, 1.1f}, hd, CONCRETE * 0.9f, EX_PLAIN);
                    }
                    nextPier += pierStep;
                }
                // stalen vakwerk: panelen van 10 m, 9 m hoog, onder- en bovenrand, stijlen, diagonalen en dwarsverbanden
                if (r.steel) {
                    const float H = 8.6f, TW = DW - 0.25f, beam = 0.22f;
                    auto member = [&](Vec3 p, Vec3 q, float w) { mb.tube(p, q, w, 4, STEELBR, EX_PLAIN); };
                    while (nextPanel <= along + len + 0.01f) {
                        float t = clampf((nextPanel - along) / len, 0, 1);
                        Vec3 m = a + (b - a) * t, sd = normalize(sa + (sb - sa) * t);
                        Vec3 L = m - sd * TW + Vec3(0, -0.2f, 0), R = m + sd * TW + Vec3(0, -0.2f, 0), up(0, H, 0);
                        if (havePanel) {
                            if (panelSideL) {
                                member(panelL, L, beam * 1.3f);
                                member(panelL + up, L + up, beam * 1.3f);
                                member(panelIdx % 2 ? panelL : panelL + up, panelIdx % 2 ? L + up : L, beam);
                            }
                            if (panelSideR) {
                                member(panelR, R, beam * 1.3f);
                                member(panelR + up, R + up, beam * 1.3f);
                                member(panelIdx % 2 ? panelR : panelR + up, panelIdx % 2 ? R + up : R, beam);
                            }
                            member(panelL + up, R + up, beam * 0.6f);   // windverband boven (kruislings)
                        }
                        if (panelSideL) member(L, L + up, beam);
                        if (panelSideR) member(R, R + up, beam);
                        member(L + up, R + up, beam * 0.9f);              // dwarsdrager boven
                        panelL = L; panelR = R; havePanel = true; panelIdx++;
                        nextPanel += 10.0f;
                    }
                }
            }
            g_cntBridge += mb.v.size() - vBr;
            size_t vRail = mb.v.size();
            // rails (kop 7 cm, 17 cm hoog boven de dwarsligger)
            for (int s = -1; s <= 1; s += 2) {
                Vec3 ra = a + sa * (GAUGE_HALF * s), rb = b + sb * (GAUGE_HALF * s);
                Vec3 h(0, 0.17f, 0);
                Vec3 wa = sa * 0.035f, wb = sb * 0.035f;
                mb.quad(ra - wa + h, rb - wb + h, rb + wb + h, ra + wa + h, Vec3(0, 1, 0), STEEL, 0.0f - 2000.0f);
                mb.quad(ra - wa, rb - wb, rb - wb + h, ra - wa + h, sa * -1.0f, RAILSIDE, EX_PLAIN);
                mb.quad(ra + wa, ra + wa + h, rb + wb + h, rb + wb, sa, RAILSIDE, EX_PLAIN);
            }
            g_cntRails += mb.v.size() - vRail;
            size_t vSlope = mb.v.size();
            // talud naar het maaiveld waar het spoor iets boven het terrein ligt (niet bij bruggen)
            for (int s = -1; s <= 1 && !r.bridge; s += 2) {
                Vec3 ea = a + sa * (2.2f * s) - Vec3(0, 0.5f, 0), eb = b + sb * (2.2f * s) - Vec3(0, 0.5f, 0);
                float ga = world.heightAt(ea.x + sa.x * s, ea.z + sa.z * s), gb = world.heightAt(eb.x + sb.x * s, eb.z + sb.z * s);
                float da = ea.y - ga, db = eb.y - gb;
                if (da > 0.05f && db > 0.05f && da < 2.5f && db < 2.5f) {
                    Vec3 fa = ea + sa * (da * 1.5f * s), fb = eb + sb * (db * 1.5f * s);
                    fa.y = ga - 0.1f; fb.y = gb - 0.1f;
                    Vec3 n = normalize(sa * (float)s + Vec3(0, 1.5f, 0));
                    mb.quad(ea, eb, fb, fa, n, SLOPE, EX_PLAIN);
                }
            }
            g_cntSlope += mb.v.size() - vSlope;
            along += len;
            if (mb.v.size() > 400000 || railChunk(a) != railChunk(b)) { pending_.push_back(std::move(mb)); mb = MeshBuilder(); }  // per stuk van 500 m (zie upload)
        }
        // ---- graaf ----
        int prev = -1;
        for (size_t k = 0; k < r.pts.size(); k++) {
            const RailPoint& p = r.pts[k];
            int idx;
            if (p.node != 0) {
                auto it = idMap.find(p.node);
                if (it == idMap.end()) { idx = (int)graph_.size(); graph_.push_back({Vec3(p.x, p.y, p.z), {}, r.main}); idMap[p.node] = idx; }
                else idx = it->second;
            } else {
                idx = (int)graph_.size();
                graph_.push_back({Vec3(p.x, p.y, p.z), {}, r.main});
            }
            if (prev >= 0 && prev != idx) { graph_[prev].nb.push_back(idx); graph_[idx].nb.push_back(prev); }
            prev = idx;
        }
    }
    if (!mb.v.empty()) pending_.push_back(std::move(mb));
    // kaartfoutjes herstellen: een spoor dat doodloopt vlak vóór een ander spoor (binnen 3 m, in het verlengde)
    // hoort daar in werkelijkheid met een wissel op aan te sluiten (bijv. ten noorden van Amsterdam Muiderpoort)
    {
        std::map<std::pair<int, int>, std::vector<int>> cell;
        auto key = [](const Vec3& p) { return std::make_pair((int)std::floor(p.x / 4), (int)std::floor(p.z / 4)); };
        for (int k = 0; k < (int)graph_.size(); k++) cell[key(graph_[k].p)].push_back(k);
        int joined = 0;
        for (int k = 0; k < (int)graph_.size(); k++) {
            if (graph_[k].nb.size() != 1) continue;
            const Vec3 p = graph_[k].p, q = graph_[graph_[k].nb[0]].p;
            Vec3 d = p - q;
            float dl = std::hypot(d.x, d.z);
            if (dl < 0.5f) continue;
            float fx = d.x / dl, fz = d.z / dl;
            int best = -1;
            float bd = 3.0f;
            auto c0 = key(p);
            for (int gx = -1; gx <= 1; gx++)
                for (int gz = -1; gz <= 1; gz++) {
                    auto it = cell.find({c0.first + gx, c0.second + gz});
                    if (it == cell.end()) continue;
                    for (int m : it->second) {
                        if (m == k || m == graph_[k].nb[0] || graph_[m].nb.size() < 2) continue;
                        Vec3 e = graph_[m].p - p;
                        float el = std::hypot(e.x, e.z);
                        if (el < 0.3f || el > bd || std::fabs(e.y) > 1.5f) continue;
                        if ((e.x * fx + e.z * fz) / el < 0.85f) continue;  // in het verlengde (vooruit, max ~30 graden opzij)
                        // en het andere spoor loopt dezelfde kant op
                        bool aligned = false;
                        for (int n : graph_[m].nb) {
                            Vec3 t = graph_[n].p - graph_[m].p;
                            float tl = std::hypot(t.x, t.z);
                            if (tl > 0.1f && std::fabs((t.x * fx + t.z * fz) / tl) > 0.94f) aligned = true;
                        }
                        if (aligned) { bd = el; best = m; }
                    }
                }
            if (best >= 0) { graph_[k].nb.push_back(best); graph_[best].nb.push_back(k); joined++; }
        }
        if (joined) printf("Spoor: %d doodlopende sporen aangesloten op een spoor vlak ernaast\n", joined);
    }
    progTrack_ = 1.0f;
    buildIndex();
    catThread.join();
    for (MeshBuilder& m : cat) pending_.push_back(std::move(m));  // na het spoor, zoals vroeger
    dedupePending();
    progress_ = 1.0f;
}

// Opeenvolgende stukjes spoor/draad leggen elk hun eigen begin- en eindpunten aan; die zijn (bijna) gelijk aan
// die van het vorige stukje. Samenvoegen scheelt bijna de helft van het videogeheugen. Parallel per stuk.
static void dedupeMesh(MeshBuilder& mb) {
    struct K { int32_t q[10]; bool operator==(const K& o) const { return std::memcmp(q, o.q, sizeof q) == 0; } };
    struct H { size_t operator()(const K& k) const { uint64_t h = 1469598103934665603ULL; for (int32_t x : k.q) h = (h ^ (uint32_t)x) * 1099511628211ULL; return (size_t)h; } };
    std::unordered_map<K, uint32_t, H> seen;
    seen.reserve(mb.v.size());
    std::vector<uint32_t> remap(mb.v.size());
    std::vector<Vertex> out;
    out.reserve(mb.v.size() * 6 / 10);
    for (size_t n = 0; n < mb.v.size(); n++) {
        const Vertex& v = mb.v[n];
        K k{{(int32_t)std::lround(v.px * 1000.0f), (int32_t)std::lround(v.py * 1000.0f), (int32_t)std::lround(v.pz * 1000.0f),
             (int32_t)std::lround(v.nx * 500.0f), (int32_t)std::lround(v.ny * 500.0f), (int32_t)std::lround(v.nz * 500.0f),
             (int32_t)std::lround(v.r * 500.0f), (int32_t)std::lround(v.g * 500.0f), (int32_t)std::lround(v.b * 500.0f),
             (int32_t)std::lround(v.extra * 20.0f)}};
        auto it = seen.emplace(k, (uint32_t)out.size());
        if (it.second) out.push_back(v);
        remap[n] = it.first->second;
    }
    for (uint32_t& q : mb.i) q = remap[q];
    mb.v.swap(out);
}

void Railways::dedupePending() {
    std::atomic<size_t> next{0};
    auto work = [&] { for (size_t k; (k = next++) < pending_.size();) dedupeMesh(pending_[k]); };
    unsigned n = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::thread> th;
    for (unsigned t = 1; t < n; t++) th.emplace_back(work);
    work();
    for (auto& t : th) t.join();
}

// Bovenleiding (1500 V): rijdraad op 5,5 m en draagkabel op 6,7 m boven het spoor, hangers om de 9 m.
// Buiten tunnels: masten met uithouder om de ~55 m aan de buitenkant van een sporenbundel, of een portaal over
// de middensporen. In tunnels hangt de rijdraad aan beugels aan het plafond.
void Railways::buildCatenary(const World& world, std::vector<MeshBuilder>& out) {
    const Vec3 WIRE(0.20f, 0.17f, 0.12f), MAST(0.55f, 0.57f, 0.58f);
    MeshBuilder mb;
    // raster met alle hoofdspoorpunten (zijwaartse buren zoeken)
    struct GP { float x, y, z; int line; };
    std::map<std::pair<int, int>, std::vector<GP>> grid;
    auto cell = [](float v) { return (int)std::floor(v / 12.0f); };
    for (size_t li = 0; li < world.rails.size(); li++) {
        const RailLine& r = world.rails[li];
        if (!r.main) continue;
        for (const RailPoint& p : r.pts) grid[{cell(p.x), cell(p.z)}].push_back({p.x, p.y, p.z, (int)li});
    }
    // laterale posities van andere sporen rond p (rechts positief), evenwijdig binnen 'along' meter
    auto lateral = [&](Vec3 p, Vec3 d, int self, float maxLat, std::vector<float>& out) {
        Vec3 r(-d.z, 0, d.x);
        out.clear();
        int cx = cell(p.x), cz = cell(p.z), R = (int)std::ceil(maxLat / 12.0f);
        for (int gx = cx - R; gx <= cx + R; gx++)
            for (int gz = cz - R; gz <= cz + R; gz++) {
                auto it = grid.find({gx, gz});
                if (it == grid.end()) continue;
                for (const GP& q : it->second) {
                    if (q.line == self) continue;
                    float ax = q.x - p.x, az = q.z - p.z;
                    float al = ax * d.x + az * d.z, lt = ax * r.x + az * r.z;
                    if (std::fabs(al) < 6 && std::fabs(lt) < maxLat && std::fabs(lt) > 1.0f && std::fabs(q.y - p.y) < 3) out.push_back(lt);
                }
            }
    };
    auto ribbon = [&](Vec3 a, Vec3 b, float w) {  // dunne draad: kruisprofiel (zichtbaar van onder en opzij)
        Vec3 d = b - a;
        float l = std::hypot(d.x, d.z);
        if (l < 0.01f) return;
        Vec3 s(-d.z / l * w, 0, d.x / l * w), up(0, w, 0);
        mb.quad(a - s, b - s, b + s, a + s, Vec3(0, 1, 0), WIRE, EX_PLAIN);
        mb.quad(a - up, b - up, b + up, a + up, normalize(Vec3(-d.z, 0, d.x)), WIRE, EX_PLAIN);
    };
    std::vector<float> lats;
    for (size_t li = 0; li < world.rails.size(); li++) {
        const RailLine& r = world.rails[li];
        if ((li & 63) == 0) progCat_ = (float)li / world.rails.size();
        if (!r.main || r.pts.size() < 2) continue;
        float along = 0, nextMast = 20.0f + (li % 5) * 7.0f, nextHanger = 0;
        for (size_t k = 0; k + 1 < r.pts.size(); k++) {
            Vec3 a(r.pts[k].x, r.pts[k].y, r.pts[k].z), b(r.pts[k + 1].x, r.pts[k + 1].y, r.pts[k + 1].z);
            float len = std::hypot(b.x - a.x, b.z - a.z);
            if (len < 0.01f) continue;
            Vec3 d((b.x - a.x) / len, 0, (b.z - a.z) / len), rr(-d.z, 0, d.x);
            // rijdraad (licht zigzag) en draagkabel
            float zz0 = std::sin(along / 40.0f) * 0.2f, zz1 = std::sin((along + len) / 40.0f) * 0.2f;
            ribbon(a + rr * zz0 + Vec3(0, 5.5f, 0), b + rr * zz1 + Vec3(0, 5.5f, 0), 0.012f);
            if (!r.tunnel) ribbon(a + Vec3(0, 6.7f, 0), b + Vec3(0, 6.7f, 0), 0.010f);
            while (nextHanger < along + len) {
                Vec3 h = a + (b - a) * ((nextHanger - along) / len);
                float zz = std::sin(nextHanger / 40.0f) * 0.2f;
                if (r.tunnel) {
                    // beugel aan het plafond
                    mb.box(h + rr * zz + Vec3(0, 5.95f, 0), {0.06f, 0.9f, 0.06f}, MAST * 0.8f, EX_PLAIN);
                    mb.box(h + Vec3(0, 6.42f, 0), {0.9f, 0.06f, 0.10f}, MAST * 0.8f, EX_PLAIN);
                } else {
                    // dun draadje: twee gekruiste vlakjes i.p.v. een blokje (8 i.p.v. 24 hoekpunten)
                    Vec3 c = h + rr * (zz * 0.5f), lo = c + Vec3(0, 5.5f, 0), hi = c + Vec3(0, 6.7f, 0), w1 = rr * 0.006f, w2 = d * 0.006f;
                    mb.quad(lo - w1, lo + w1, hi + w1, hi - w1, d, WIRE, EX_PLAIN);
                    mb.quad(lo - w2, lo + w2, hi + w2, hi - w2, rr, WIRE, EX_PLAIN);
                }
                nextHanger += r.tunnel ? 12.0f : 9.0f;
            }
            // masten (niet in tunnels; op een vakwerkbrug hangt de draagkabel aan de dwarsdragers)
            if (r.steel) while (nextMast < along + len) nextMast += 55.0f;
            while (!r.tunnel && nextMast < along + len) {
                Vec3 m = a + (b - a) * ((nextMast - along) / len);
                lateral(m, d, (int)li, 16.0f, lats);
                bool right = true, left = true;
                float lmin = 0, lmax = 0;
                for (float l : lats) {
                    if (l > 0 && l < 6.0f) right = false;
                    if (l < 0 && l > -6.0f) left = false;
                    lmin = std::min(lmin, l);
                    lmax = std::max(lmax, l);
                }
                auto mast = [&](Vec3 foot, float top) {
                    mb.box(foot + Vec3(0, top / 2 - 0.3f, 0), {0.28f, top + 0.6f, 0.28f}, MAST, EX_PLAIN);
                    mb.box(foot + Vec3(0, 0.0f, 0), {0.6f, 0.6f, 0.6f}, Vec3(0.55f, 0.55f, 0.53f), EX_PLAIN);  // fundering
                };
                if (right || left) {
                    float s = right ? 1.0f : -1.0f;
                    Vec3 foot = m + rr * (3.1f * s);
                    mast(foot, 7.4f);
                    // uithouder (bovenbuis naar de draagkabel, onderbuis naar de rijdraad) en isolatoren
                    Vec3 top = foot + Vec3(0, 6.75f, 0), low = foot + Vec3(0, 5.65f, 0);
                    mb.tube(top, m + Vec3(0, 6.75f, 0), 0.035f, 5, MAST, EX_PLAIN);
                    mb.tube(low, m + rr * (0.2f * s) + Vec3(0, 5.55f, 0), 0.03f, 5, MAST, EX_PLAIN);
                    mb.tube(low, top - rr * (0.9f * s), 0.025f, 5, MAST, EX_PLAIN);
                    mb.box(foot - rr * (0.35f * s) + Vec3(0, 6.75f, 0), {0.12f, 0.12f, 0.35f}, Vec3(0.55f, 0.28f, 0.18f), EX_PLAIN);
                    mb.box(foot - rr * (0.35f * s) + Vec3(0, 5.65f, 0), {0.12f, 0.12f, 0.35f}, Vec3(0.55f, 0.28f, 0.18f), EX_PLAIN);
                } else {
                    // portaal over de hele bundel
                    Vec3 f0 = m + rr * (lmin - 3.1f), f1 = m + rr * (lmax + 3.1f);
                    mast(f0, 8.2f);
                    mast(f1, 8.2f);
                    Vec3 t0 = f0 + Vec3(0, 7.9f, 0), t1 = f1 + Vec3(0, 7.9f, 0);
                    Vec3 dd = t1 - t0;
                    float bl = length(dd);
                    mb.orientedBox((t0 + t1) * 0.5f, {0.3f, 0.45f, bl}, std::atan2(dd.x, dd.z), MAST, EX_PLAIN);
                    mb.tube(m + Vec3(0, 7.7f, 0), m + Vec3(0, 6.7f, 0), 0.03f, 5, MAST, EX_PLAIN);
                    mb.tube(m + Vec3(0, 6.7f, 0), m + Vec3(0, 5.55f, 0), 0.02f, 5, MAST, EX_PLAIN);
                }
                nextMast += 55.0f;
            }
            along += len;
            if (mb.v.size() > 400000 || railChunk(a) != railChunk(b)) { out.push_back(std::move(mb)); mb = MeshBuilder(); }  // per stuk van 500 m (zie upload)
        }
    }
    if (!mb.v.empty()) out.push_back(std::move(mb));
}

void Railways::upload() {
    // samenvoegen per vak van 500 m (midden van elk stuk), zodat alleen de vakken in beeld getekend worden
    std::map<long long, MeshBuilder> byChunk;
    for (MeshBuilder& mb : pending_) {
        if (mb.v.empty()) continue;
        Vec3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
        for (const Vertex& v : mb.v) {
            mn = Vec3(std::min(mn.x, v.px), std::min(mn.y, v.py), std::min(mn.z, v.pz));
            mx = Vec3(std::max(mx.x, v.px), std::max(mx.y, v.py), std::max(mx.z, v.pz));
        }
        MeshBuilder& d = byChunk[railChunk((mn + mx) * 0.5f)];
        uint32_t off = (uint32_t)d.v.size();
        d.v.insert(d.v.end(), mb.v.begin(), mb.v.end());
        d.i.reserve(d.i.size() + mb.i.size());
        for (uint32_t q : mb.i) d.i.push_back(q + off);
    }
    pending_.clear();
    size_t tris = 0, verts = 0;
    for (auto& kv : byChunk) { tris += kv.second.i.size() / 3; verts += kv.second.v.size(); meshes_.push_back(kv.second.upload()); }
    printf("[spoor] hoekpunten voor samenvoegen: ballast %.1f M, bruggen %.1f M, rails %.1f M, talud %.1f M, bovenleiding %.1f M\n", g_cntBallast / 1e6, g_cntBridge / 1e6,
           g_cntRails / 1e6, g_cntSlope / 1e6, (verts - g_cntBallast - g_cntBridge - g_cntRails - g_cntSlope) / 1e6);
    printf("[spoor] %zu vakken, %.1f miljoen driehoeken, %.1f miljoen hoekpunten, %.0f MB videogeheugen\n", meshes_.size(), tris / 1e6, verts / 1e6,
           (verts * sizeof(Vertex) + tris * 12) / 1048576.0);
}

void Railways::draw(World& world) const {
    world.setMode(MODE_OBJECT);
    world.setModel(Mat4::identity());
    // alleen vakken binnen het zicht en in beeld (vroeger: het hele spoornet van Nederland elke frame)
    Vec3 cam = world.camPos();
    float maxD = world.drawDistance + 300.0f;
    for (const Mesh& m : meshes_) {
        if (World::boxDistance(cam, m.bmin, m.bmax) > maxD || !world.visible(m.bmin, m.bmax)) continue;
        drawMesh(m);
    }
}

void Railways::buildIndex() {
    cells_.clear();
    for (int k = 0; k < (int)graph_.size(); k++)
        cells_[cellKey((int)std::floor(graph_[k].p.x / CELL), (int)std::floor(graph_[k].p.z / CELL))].push_back(k);
}

void Railways::nodesNear(float x, float z, float r, std::vector<int>& out) const {
    out.clear();
    int x0 = (int)std::floor((x - r) / CELL), x1 = (int)std::floor((x + r) / CELL);
    int z0 = (int)std::floor((z - r) / CELL), z1 = (int)std::floor((z + r) / CELL);
    for (int cx = x0; cx <= x1; cx++)
        for (int cz = z0; cz <= z1; cz++) {
            auto it = cells_.find(cellKey(cx, cz));
            if (it != cells_.end()) out.insert(out.end(), it->second.begin(), it->second.end());
        }
    std::sort(out.begin(), out.end());
}

int Railways::nearest(float x, float z, float y) const {
    // y != 0: hoogte telt mee (knooppunten met sporen boven elkaar: Amsterdam Sloterdijk, Duivendrecht)
    int best = -1;
    float bd = 1e18f;
    auto consider = [&](int k) {
        const Vec3& p = graph_[k].p;
        float d = (p.x - x) * (p.x - x) + (p.z - z) * (p.z - z);
        if (y != 0.0f) d += 9.0f * (p.y - y) * (p.y - y);
        if (d < bd || (d == bd && k < best)) { bd = d; best = k; }
    };
    // ringen van cellen om het punt; klaar zodra de volgende ring zeker verder weg ligt dan het beste punt
    int cx0 = (int)std::floor(x / CELL), cz0 = (int)std::floor(z / CELL);
    for (int r = 0; r <= 250; r++) {
        for (int cx = cx0 - r; cx <= cx0 + r; cx++)
            for (int cz = cz0 - r; cz <= cz0 + r; cz++) {
                if (std::abs(cx - cx0) != r && std::abs(cz - cz0) != r) continue;  // alleen de rand van de ring
                auto it = cells_.find(cellKey(cx, cz));
                if (it != cells_.end()) for (int k : it->second) consider(k);
            }
        float edge = r * CELL;  // elk punt in een verdere ring ligt minstens zo ver weg
        if (best >= 0 && edge * edge > bd) return best;
    }
    for (int k = 0; k < (int)graph_.size(); k++) consider(k);  // ver van elk spoor: alles doorlopen
    return best;
}

bool Railways::rightmostTrack(Vec3 p, Vec3 dir, float radius, Vec3& out) const {
    float dl = std::hypot(dir.x, dir.z);
    if (dl < 1e-4f) return false;
    float fx = dir.x / dl, fz = dir.z / dl, rx = -fz, rz = fx;  // rechts van de rijrichting
    float best = -1e9f;
    bool found = false;
    std::vector<int> nearIdx;
    nodesNear(p.x, p.z, radius + 4.0f, nearIdx);
    for (int vi : nearIdx) {
        const Vtx& v = graph_[vi];
        if (!v.main) continue;
        float ax = v.p.x - p.x, az = v.p.z - p.z;
        float along = ax * fx + az * fz, lat = ax * rx + az * rz;
        if (std::fabs(along) > 4.0f || std::fabs(lat) > radius) continue;
        // alleen sporen die ongeveer evenwijdig lopen
        bool parallel = false;
        for (int n : v.nb) {
            Vec3 d = graph_[n].p - v.p;
            float l = std::hypot(d.x, d.z);
            if (l > 0.5f && std::fabs((d.x * fx + d.z * fz) / l) > 0.97f) parallel = true;
        }
        if (parallel && lat > best) { best = lat; out = v.p; found = true; }
    }
    return found;
}

bool Railways::rankedTrack(Vec3 p, Vec3 dir, float radius, int rank, Vec3& out, int* count) const {
    float dl = std::hypot(dir.x, dir.z);
    if (dl < 1e-4f) return false;
    float fx = dir.x / dl, fz = dir.z / dl, rx = -fz, rz = fx;  // rechts van de rijrichting
    struct Cand { float lat; Vec3 p; float along; };
    std::vector<Cand> c;
    std::vector<int> nearIdx;
    nodesNear(p.x, p.z, radius + 4.0f, nearIdx);
    for (int vi : nearIdx) {
        const Vtx& v = graph_[vi];
        if (!v.main) continue;
        float ax = v.p.x - p.x, az = v.p.z - p.z;
        float along = ax * fx + az * fz, lat = ax * rx + az * rz;
        if (std::fabs(along) > 4.0f || std::fabs(lat) > radius) continue;
        bool parallel = false;
        for (int n : v.nb) {
            Vec3 d = graph_[n].p - v.p;
            float l = std::hypot(d.x, d.z);
            if (l > 0.5f && std::fabs((d.x * fx + d.z * fz) / l) > 0.97f) parallel = true;
        }
        if (parallel) c.push_back({lat, v.p, std::fabs(along)});
    }
    if (c.empty()) return false;
    std::sort(c.begin(), c.end(), [](const Cand& a, const Cand& b) { return a.lat > b.lat; });
    // sporen samenvoegen (meerdere knopen van hetzelfde spoor), per spoor de knoop het dichtst bij p
    std::vector<Cand> tr;
    for (const Cand& k : c) {
        if (!tr.empty() && std::fabs(tr.back().lat - k.lat) < 1.6f) {
            if (k.along < tr.back().along) tr.back() = Cand{tr.back().lat, k.p, k.along};
            continue;
        }
        tr.push_back(k);
    }
    if (count) *count = (int)tr.size();
    int idx = (tr.size() >= 4) ? std::min(rank, (int)tr.size() - 1) : 0;
    out = tr[idx].p;
    return true;
}

size_t Railways::firstUnreachable(const std::vector<Vec3>& pts, float dx, float dz) const {
    if (pts.size() < 2) return 0;
    std::vector<int> all;
    int cur = nearest(pts[0].x, pts[0].z, pts[0].y);
    if (cur < 0) return 1;
    all.push_back(cur);
    for (size_t k = 1; k < pts.size(); k++) {
        int goal = nearest(pts[k].x, pts[k].z, pts[k].y);
        if (goal < 0) return k;
        if (goal == all.back()) continue;
        std::vector<int> leg;
        float straight = std::hypot(graph_[goal].p.x - graph_[all.back()].p.x, graph_[goal].p.z - graph_[all.back()].p.z);
        if (!search(all.back(), dx, dz, goal, leg, straight * 8.0f + 10000.0f)) return k;
        all.insert(all.end(), leg.begin() + 1, leg.end());
        if (all.size() >= 2) {
            Vec3 d = graph_[all.back()].p - graph_[all[all.size() - 2]].p;
            dx = d.x; dz = d.z;
        }
    }
    return 0;
}

bool Railways::routeSmart(const std::vector<Vec3>& pts, const std::vector<bool>& required, float dx, float dz, TrackPath& out,
                          float extend, bool cutBack) const {
    if (pts.size() < 2) return false;
    std::vector<int> all;
    int cur = nearest(pts[0].x, pts[0].z, pts[0].y);
    if (cur < 0) return false;
    all.push_back(cur);
    // begin van elke geaccepteerde etappe naar een optioneel tussenpunt: als het daarna niet verder kan (bijv. een
    // doodlopend spoor bij een station in aanbouw), dat tussenpunt alsnog laten vallen en het opnieuw proberen
    std::vector<size_t> optLeg;
    for (size_t k = 1; k < pts.size(); k++) {
        int goal = nearest(pts[k].x, pts[k].z, pts[k].y);
        if (goal < 0) { if (required[k]) return false; continue; }
        if (goal == all.back()) continue;
        std::vector<int> leg;
        // grens aan de zoektocht: een optioneel punt met een omweg > 1,25x + 40 m wordt toch overgeslagen, dus verder zoeken
        // heeft geen zin (een mislukte zoektocht liep anders het hele spoornet af)
        auto bound = [&](int from) {
            float straight = std::hypot(graph_[goal].p.x - graph_[from].p.x, graph_[goal].p.z - graph_[from].p.z);
            return required[k] ? straight * 8.0f + 10000.0f : straight * 1.25f + 40.0f + 1.0f;
        };
        bool tooLong = false;  // afgebroken op de omweggrens (dan net als vroeger: overslaan, niet terugzoeken)
        bool ok = search(all.back(), dx, dz, goal, leg, bound(all.back()), &tooLong);
        // verplicht doel en afgebroken op de grens: toch terugzoeken (in een groot spoornet loopt een zoektocht de verkeerde
        // kant op eerder tegen de grens dan dat het net op is; vroeger gaf dat hier wel een terugzoekpoging)
        if (!ok && !optLeg.empty() && (!tooLong || (cutBack && required[k]))) {
            // terug naar vóór het laatste optionele tussenpunt (verplicht doel: zo ver als nodig; optioneel: één stap)
            std::vector<int> saveAll = all;
            std::vector<size_t> saveOpt = optLeg;
            float sdx = dx, sdz = dz;
            bool longAfter = false;  // na terugzoeken wel bereikbaar maar te grote omweg: zoals vroeger niet terugdraaien
            while (!ok && !optLeg.empty()) {
                all.resize(optLeg.back());
                optLeg.pop_back();
                if (all.size() >= 2) {
                    Vec3 d = graph_[all.back()].p - graph_[all[all.size() - 2]].p;
                    dx = d.x; dz = d.z;
                }
                bool c2 = false;
                ok = search(all.back(), dx, dz, goal, leg, bound(all.back()), &c2);
                if (!ok && c2) { longAfter = true; break; }
                if (!required[k]) break;
            }
            if (!ok && !longAfter) { all = saveAll; optLeg = saveOpt; dx = sdx; dz = sdz; }
        }
        if (ok) {
            float len = 0;
            for (size_t i = 1; i < leg.size(); i++) len += std::hypot(graph_[leg[i]].p.x - graph_[leg[i - 1]].p.x, graph_[leg[i]].p.z - graph_[leg[i - 1]].p.z);
            float straight = std::hypot(graph_[goal].p.x - graph_[all.back()].p.x, graph_[goal].p.z - graph_[all.back()].p.z);
            if (!required[k] && len > straight * 1.25f + 40.0f) ok = false;  // omweg: dit tussenpunt overslaan
        }
        if (!ok) { if (required[k]) return false; continue; }
        if (!required[k]) optLeg.push_back(all.size());
        else optLeg.clear();
        all.insert(all.end(), leg.begin() + 1, leg.end());
        if (all.size() >= 2) {
            Vec3 d = graph_[all.back()].p - graph_[all[all.size() - 2]].p;
            dx = d.x; dz = d.z;
        }
    }
    const float cosMax = std::cos(35.0f * PI / 180);
    float extra = 0;
    while (extra < extend && all.size() >= 2) {
        int a = all[all.size() - 2], bnode = all.back();
        Vec3 d0 = graph_[bnode].p - graph_[a].p;
        float l0 = std::hypot(d0.x, d0.z);
        for (size_t back = 3; l0 < 0.5f && back <= all.size(); back++) {  // piepklein stukje: richting over een langer stuk
            d0 = graph_[bnode].p - graph_[all[all.size() - back]].p;
            l0 = std::hypot(d0.x, d0.z);
        }
        int best = -1;
        float bestCos = cosMax;
        for (int n : graph_[bnode].nb) {
            if (n == a) continue;
            Vec3 d1 = graph_[n].p - graph_[bnode].p;
            float l1 = std::hypot(d1.x, d1.z);
            if (l0 < 1e-3f) continue;
            float cs = l1 < 0.5f ? 0.999f : (d0.x * d1.x + d0.z * d1.z) / (l0 * l1);  // piepklein stukje: doorlaten
            if (cs > bestCos) { bestCos = cs; best = n; }
        }
        if (best < 0) break;
        extra += std::hypot(graph_[best].p.x - graph_[bnode].p.x, graph_[best].p.z - graph_[bnode].p.z);
        all.push_back(best);
    }
    out.pts.clear();
    for (int n : all) out.pts.push_back(graph_[n].p);
    out.build();
    return out.pts.size() >= 2;
}

bool Railways::findRoute(float x0, float z0, float dx, float dz, float x1, float z1, TrackPath& out, float extend) const {
    return routeVia({Vec3(x0, 0, z0), Vec3(x1, 0, z1)}, dx, dz, out, extend);
}

bool Railways::routeVia(const std::vector<Vec3>& pts, float dx, float dz, TrackPath& out, float extend) const {
    if (pts.size() < 2) return false;
    std::vector<int> all;
    int cur = nearest(pts[0].x, pts[0].z, pts[0].y);
    if (cur < 0) return false;
    all.push_back(cur);
    for (size_t k = 1; k < pts.size(); k++) {
        int goal = nearest(pts[k].x, pts[k].z, pts[k].y);
        if (goal < 0) return false;
        if (goal == all.back()) continue;
        std::vector<int> leg;
        if (!search(all.back(), dx, dz, goal, leg)) return false;
        all.insert(all.end(), leg.begin() + 1, leg.end());
        if (all.size() >= 2) {
            Vec3 d = graph_[all.back()].p - graph_[all[all.size() - 2]].p;
            dx = d.x; dz = d.z;
        }
    }
    std::vector<int>& nodes = all;
    const float cosMax = std::cos(35.0f * PI / 180);
    // pad voorbij de bestemming verlengen (zo recht mogelijk doorrijden), zodat een hele trein erop past
    {
        float extra = 0;
        while (extra < extend && nodes.size() >= 2) {
            int a = nodes[nodes.size() - 2], bnode = nodes.back();
            Vec3 d0 = graph_[bnode].p - graph_[a].p;
            float l0 = std::hypot(d0.x, d0.z);
            for (size_t back = 3; l0 < 0.5f && back <= nodes.size(); back++) {  // piepklein stukje: richting over een langer stuk
                d0 = graph_[bnode].p - graph_[nodes[nodes.size() - back]].p;
                l0 = std::hypot(d0.x, d0.z);
            }
            int best = -1;
            float bestCos = cosMax;
            for (int n : graph_[bnode].nb) {
                if (n == a) continue;
                Vec3 d1 = graph_[n].p - graph_[bnode].p;
                float l1 = std::hypot(d1.x, d1.z);
                if (l0 < 1e-3f) continue;
                float cs = l1 < 0.5f ? 0.999f : (d0.x * d1.x + d0.z * d1.z) / (l0 * l1);  // piepklein stukje: doorlaten
                if (cs > bestCos) { bestCos = cs; best = n; }
            }
            if (best < 0) break;
            extra += std::hypot(graph_[best].p.x - graph_[bnode].p.x, graph_[best].p.z - graph_[bnode].p.z);
            nodes.push_back(best);
        }
    }
    out.pts.clear();
    for (int n : nodes) out.pts.push_back(graph_[n].p);
    out.build();
    return out.pts.size() >= 2;
}

Vec3 Railways::trackDir(Vec3 p, Vec3 toward) const {
    int n = nearest(p.x, p.z, p.y);
    if (n < 0) return toward;
    float tl = std::hypot(toward.x, toward.z), best = -2;
    Vec3 out = toward;
    for (int m : graph_[n].nb) {
        Vec3 d = graph_[m].p - graph_[n].p;
        float l = std::hypot(d.x, d.z);
        if (l < 1e-3f || tl < 1e-3f) continue;
        float c = (d.x * toward.x + d.z * toward.z) / (l * tl);
        if (c > best) { best = c; out = Vec3(d.x / l, 0, d.z / l); }
    }
    return out;
}

bool Railways::followStraight(Vec3 p, Vec3 dir, float maxLen, std::vector<Vec3>& out, float radius) const {
    out.clear();
    int cur = nearest(p.x, p.z, p.y);
    if (cur < 0 || std::hypot(graph_[cur].p.x - p.x, graph_[cur].p.z - p.z) > radius) return false;
    out.push_back(graph_[cur].p);
    Vec3 d = normalize(Vec3(dir.x, 0, dir.z));
    int prev = -1;
    float len = 0;
    while (len < maxLen) {
        int best = -1;
        float bc = 0.7f;  // hoogstens ~45 graden per stap
        for (int m : graph_[cur].nb) {
            if (m == prev) continue;
            Vec3 e = graph_[m].p - graph_[cur].p;
            float l = std::hypot(e.x, e.z);
            if (l < 1e-3f) continue;
            float c = (e.x * d.x + e.z * d.z) / l + (graph_[m].main ? 0.03f : 0.0f);
            if (c > bc) { bc = c; best = m; }
        }
        if (best < 0) break;
        Vec3 e = graph_[best].p - graph_[cur].p;
        float l = std::hypot(e.x, e.z);
        d = Vec3(e.x / l, 0, e.z / l);
        len += l;
        prev = cur;
        cur = best;
        out.push_back(graph_[cur].p);
    }
    return out.size() >= 2;
}

bool Railways::search(int start, float dx, float dz, int goal, std::vector<int>& nodes, float maxCost, bool* cut) const {
    if (cut) *cut = false;
    // Dijkstra over gerichte stappen (van -> naar); bochten > 35 graden zijn niet toegestaan (geen terugknikken bij wissels)
    struct State { float cost; int from, to; bool operator>(const State& o) const { return cost > o.cost; } };
    // gerichte stap (van -> naar) als 64-bit sleutel in hashtabellen (veel sneller dan std::map bij grote zoektochten)
    struct PairHash { size_t operator()(const std::pair<int, int>& k) const { return std::hash<uint64_t>()(((uint64_t)(uint32_t)k.first << 32) | (uint32_t)k.second); } };
    std::unordered_map<std::pair<int, int>, float, PairHash> dist;
    std::unordered_map<std::pair<int, int>, std::pair<int, int>, PairHash> parent;
    dist.reserve(1 << 16);
    parent.reserve(1 << 16);
    std::priority_queue<State, std::vector<State>, std::greater<State>> pq;
    float dl = std::hypot(dx, dz);
    for (int n : graph_[start].nb) {
        Vec3 d = graph_[n].p - graph_[start].p;
        float l = std::hypot(d.x, d.z);
        if (l < 1e-3f || (d.x * dx + d.z * dz) / (l * dl) < 0.5f) continue;  // beginrichting
        dist[{start, n}] = l;
        parent[{start, n}] = {-1, -1};
        pq.push({l, start, n});
    }
    const float cosMax = std::cos(35.0f * PI / 180);
    std::pair<int, int> found{-1, -1};
    while (!pq.empty()) {
        State s = pq.top();
        pq.pop();
        if (s.cost > dist[{s.from, s.to}] + 1e-3f) continue;
        if (s.cost > maxCost) { if (cut) *cut = true; break; }  // langer dan toegestaan: niet het hele spoornet doorzoeken
        if (s.to == goal) { found = {s.from, s.to}; break; }
        Vec3 d0 = graph_[s.to].p - graph_[s.from].p;
        float l0 = std::hypot(d0.x, d0.z);
        // piepkleine stukjes (dubbele punten van de converter, bijv. 2 cm bij een wissel bij Gramsbergen) hebben een willekeurige
        // richting: dan de richting over een langer stuk terug nemen (via de vorige stappen)
        for (std::pair<int, int> pk = {s.from, s.to}; l0 < 0.5f;) {
            auto pit = parent.find(pk);
            if (pit == parent.end() || pit->second.first < 0) break;
            pk = pit->second;
            d0 = graph_[s.to].p - graph_[pk.first].p;
            l0 = std::hypot(d0.x, d0.z);
        }
        for (int n : graph_[s.to].nb) {
            if (n == s.from) continue;
            Vec3 d1 = graph_[n].p - graph_[s.to].p;
            float l1 = std::hypot(d1.x, d1.z);
            if (l1 < 1e-3f && l0 >= 1e-3f) {}  // samenvallend punt: doorlaten (de volgende stap kijkt weer terug)
            else if (l0 < 1e-3f) continue;
            else if (l1 >= 0.5f && (d0.x * d1.x + d0.z * d1.z) / (l0 * l1) < cosMax) continue;
            float c = s.cost + l1;
            auto key = std::make_pair(s.to, n);
            auto it = dist.find(key);
            if (it == dist.end() || c < it->second) {
                dist[key] = c;
                parent[key] = {s.from, s.to};
                pq.push({c, s.to, n});
            }
        }
    }
    if (found.first < 0) return false;
    nodes.clear();
    auto cur = found;
    nodes.push_back(cur.second);
    while (cur.first >= 0) {
        nodes.push_back(cur.first);
        cur = parent[cur];
    }
    std::reverse(nodes.begin(), nodes.end());
    return true;
}
