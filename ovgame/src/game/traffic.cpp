#include <atomic>
#include "werk.h"
#include <chrono>
#include <thread>
#include "traffic.h"
#include "sprinter.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

using namespace WorldFormat;

namespace {
const float TRACK_V[7] = {0, -30.68f, -11.73f, -7.23f, 7.99f, 12.94f, 30.37f};  // sporen Eindhoven Centraal (lokaal v)
const float SAMPLE = 2.0f;        // afstand tussen beveiligingsmonsters (m)
const float CLEAR = 2.9f;         // minimale afstand tussen treinen op verschillende sporen (hart-hart)
const float YARD_ZONE = 900.0f;   // emplacementen Eindhoven en 's-Hertogenbosch: 80 km/u
const float EXTRA = 1500.0f;      // pad doortrekken buiten de spoordata (de mist in)
const float LINE_MAX = 38.9f;     // baanvaksnelheid Eindhoven - Boxtel - 's-Hertogenbosch: 140 km/u
// vaste tussenpunten (RD) tussen twee opeenvolgende haltes van een rit: de HSL tussen Breda en Rotterdam (bij het Hollandsch Diep)
const struct { const char *a, *b; double x, y; } RS_VIA[] = {{"Breda", "Rotterdam Centraal", 101917, 417810},
                                                             {"'s-Hertogenbosch", "Tilburg", 144631, 405573}};  // IC 3600: rechtstreeks via Vught Aansluiting (niet via Boxtel)
// HSL-stuk waar 200 km/u mag (RD): voorbij Breda-Prinsenbeek tot de tunnel bij Barendrecht
const double RS_HSL_FAST[2][2] = {{107600, 405200}, {99785, 425522}};
#define OV_NPTS(a) (int)(sizeof(a) / sizeof(a[0]))
const char* CS = "Eindhoven Centraal";

Vec3 csPoint(int track, float u) {
    float x, z;
    stationToGame(u, TRACK_V[track], x, z);
    return Vec3(x, 0, z);
}
Vec3 rdPoint(double x, double y) { return Vec3(gameX(x), 0, gameZ(y)); }

TrackPath reversed(const TrackPath& p) {
    TrackPath r;
    r.pts.assign(p.pts.rbegin(), p.pts.rend());
    r.build();
    return r;
}

// pad aan het begin en/of eind recht doortrekken (buiten de detailtegels liggen geen sporen)
void extrapolate(TrackPath& p, bool atStart, bool atEnd) {
    if (p.pts.size() < 3) return;
    auto dirOf = [&](const Vec3& a, const Vec3& b) {
        Vec3 d = b - a;
        float l = std::hypot(d.x, d.z);
        return l > 1e-3f ? Vec3(d.x / l, 0, d.z / l) : Vec3(1, 0, 0);
    };
    if (atEnd) {
        size_t n = p.pts.size();
        Vec3 last = p.pts[n - 1], d = dirOf(p.pts[n >= 8 ? n - 8 : 0], last);
        for (float s = 25; s <= EXTRA; s += 25) p.pts.push_back(Vec3(last.x + d.x * s, last.y, last.z + d.z * s));
    }
    if (atStart) {
        Vec3 first = p.pts[0], d = dirOf(p.pts[std::min<size_t>(p.pts.size() - 1, 7)], first);
        std::vector<Vec3> pre;
        for (float s = EXTRA; s >= 25; s -= 25) pre.push_back(Vec3(first.x + d.x * s, first.y, first.z + d.z * s));
        p.pts.insert(p.pts.begin(), pre.begin(), pre.end());
    }
    p.build();
}

TrackPath concat(const TrackPath& a, const TrackPath& b) {
    TrackPath r = a;
    for (size_t k = 0; k < b.pts.size(); k++) {
        if (k == 0 && !r.pts.empty() && std::hypot(r.pts.back().x - b.pts[0].x, r.pts.back().z - b.pts[0].z) < 0.5f) continue;
        r.pts.push_back(b.pts[k]);
    }
    r.build();
    return r;
}

Vec3 dirAt(const TrackPath& p, float d) {
    Vec3 a = p.pos(d - 10), b = p.pos(d + 10);
    return b - a;
}

// Route langs vaste punten, met rechts-rijden-tussenpunten (rank 0 = buitenspoor, 1 = middenspoor)
// buiten de beschermde zones (emplacementen, aftakkingen).
bool smartRoute(const Railways& rail, const std::vector<Vec3>& fixed, Vec3 dir, int rank, float extend,
                const std::vector<std::pair<Vec3, float>>& protect, TrackPath& out) {
    std::vector<bool> req(fixed.size(), true);
    TrackPath base;
    if (!rail.routeSmart(fixed, req, dir.x, dir.z, base, extend)) return false;
    struct Pt { float d; Vec3 p; bool req; };
    std::vector<Pt> pts;
    for (const Vec3& f : fixed) pts.push_back({base.closest(f.x, f.z), f, true});
    pts[0].d = -1;  // eerste punt blijft eerst
    for (size_t k = 1; k < pts.size(); k++) pts[k].d = std::max(pts[k].d, pts[k - 1].d + 0.01f);
    for (float d = 100; d < base.length - 30; d += 200) {
        Vec3 p = base.pos(d);
        bool skip = false;
        for (auto& pr : protect)
            if (std::hypot(p.x - pr.first.x, p.z - pr.first.z) < pr.second) skip = true;
        for (const Vec3& f : fixed)
            if (std::hypot(p.x - f.x, p.z - f.z) < 120) skip = true;
        if (skip) continue;
        Vec3 r;
        // ten noorden van 's-Hertogenbosch lopen andere lijnen (Tiel, Dordrecht, Betuweroute) soms op 15-30 m naast
        // de lijn naar Utrecht: daar alleen de sporen van de eigen lijn bekijken
        float radius = p.z < -28500.0f ? 14.0f : 30.0f;
        if (rail.rankedTrack(p, dirAt(base, d), radius, p.z < -28500.0f ? 0 : rank, r)) pts.push_back({d, r, false});
    }
    std::stable_sort(pts.begin(), pts.end(), [](const Pt& a, const Pt& b) { return a.d < b.d; });
    std::vector<Vec3> all;
    std::vector<bool> rq;
    for (auto& p : pts) { all.push_back(p.p); rq.push_back(p.req); }
    if (!rail.routeSmart(all, rq, dir.x, dir.z, out, extend)) {
        // lukt het niet in één keer: per stuk tussen twee vaste punten (een stuk zonder rechts-rijden-punten als het
        // daarmee niet lukt), zodat één lastig stuk niet de hele rit terugzet naar de kortste route
        TrackPath acc;
        Vec3 d = dir;
        bool ok = true;
        size_t s0 = 0;
        for (size_t k = 1; k < all.size() && ok; k++) {
            if (!rq[k]) continue;
            bool last = k == all.size() - 1;
            std::vector<Vec3> seg(all.begin() + s0, all.begin() + k + 1);
            std::vector<bool> sr(rq.begin() + s0, rq.begin() + k + 1);
            sr[0] = true;
            TrackPath t;
            if (!rail.routeSmart(seg, sr, d.x, d.z, t, last ? extend : 0)) {
                std::vector<Vec3> two{all[s0], all[k]};
                std::vector<bool> r2{true, true};
                if (!rail.routeSmart(two, r2, d.x, d.z, t, last ? extend : 0)) { ok = false; break; }
            }
            acc = acc.pts.empty() ? t : concat(acc, t);
            if (t.pts.size() >= 2) d = t.pts.back() - t.pts[t.pts.size() - 2];
            s0 = k;
        }
        out = ok && !acc.pts.empty() ? acc : base;
    }
    return true;
}

// Rijtijd (numeriek, zoals Train::update) van het treinmidden van d0 naar d1, met kruissnelheid vcap
struct SimResult { double t; float v; };
SimResult simulate(const RollingStock& rs, const std::vector<SpeedZone>& zones, float half, float d0, float d1, float v0, bool stopAtEnd,
                   float vcap, const std::vector<float>& marks = {}, std::vector<double>* markT = nullptr) {
    const float dt = 0.25f;
    float d = d0, v = v0;
    double t = 0;
    size_t mk = 0;
    if (markT) markT->assign(marks.size(), 0);
    for (int guard = 0; guard < 800000 && d < d1 - 0.02f; guard++) {
        float rem = stopAtEnd ? d1 - d : 1e9f;
        float lim = std::min(std::min(rs.vmax, vcap), std::sqrt(2 * rs.dec * std::max(0.0f, rem)));
        for (const SpeedZone& z : zones) {
            if (d + half >= z.d0 && d - half <= z.d1) lim = std::min(lim, z.v);
            else if (z.d0 > d + half) lim = std::min(lim, std::sqrt(z.v * z.v + 2 * rs.dec * (z.d0 - d - half)));
        }
        v = v < lim ? std::min(v + rs.acc * dt, lim) : std::max(lim, v - rs.dec * 1.6f * dt);
        float step = std::min(std::max(v, 0.3f) * dt, d1 - d);
        d += step;
        t += dt;
        while (markT && mk < marks.size() && d >= marks[mk]) (*markT)[mk++] = t;
    }
    return {t, v};
}
}  // namespace

Traffic::~Traffic() {
    for (Train* t : active_) delete t;
}

int Traffic::nameIndex(const std::string& n) {
    for (size_t i = 0; i < names_.size(); i++)
        if (names_[i] == n) return (int)i;
    names_.push_back(n);
    return (int)names_.size() - 1;
}

// ============================ routes ============================
bool Traffic::buildPattern(Pattern& p, const World& world, const Railways& rail, const Stations& st, std::string& err) {
    const Def& df = p.def;
    // Intercity's op de middensporen; richting Tilburg rijden ze over dezelfde sporen als de Sprinters (aftakking Boxtel)
    bool viaTilburg = false;
    for (const StopDef& sd : df.stops) if (std::string(sd.station) == "Tilburg") viaTilburg = true;
    const bool tilburgLine = df.exit == TILBURG || df.origin == TILBURG || viaTilburg;
    const int rank = p.rs->product == "Intercity" && !tilburgLine ? 1 : 0;
    const bool north = p.north;
    (void)st;
    auto stationPt = [&](const std::string& name, Vec3& out) {
        for (const MapPoint& m : world.points)
            if (m.kind == POINT_STATION && m.name == name) { out = Vec3(m.x, 0, m.z); return true; }
        return false;
    };
    // perronspoor Eindhoven Centraal: vanaf het stoppunt het spoor volgen naar oost en west
    Vec3 csStop = csPoint(df.csTrack, 40), csE = csPoint(df.csTrack, 130), csW = csPoint(df.csTrack, -50);
    {
        TrackPath t;
        Vec3 a = csPoint(df.csTrack, 55), b = csPoint(df.csTrack, 25);
        if (rail.routeVia({csStop, a}, a.x - csStop.x, a.z - csStop.z, t, 90)) csE = t.pts.back();
        if (rail.routeVia({csStop, b}, b.x - csStop.x, b.z - csStop.z, t, 90)) csW = t.pts.back();
    }
    const Vec3 tilburg = rdPoint(148058, 399976), tilburgMid = rdPoint(149265, 400058);  // op het spoor naar Tilburg (OSM)
    Vec3 dbC, boxC, utC, gdmC;
    stationPt("'s-Hertogenbosch", dbC);
    stationPt("Boxtel", boxC);
    stationPt("Utrecht Centraal", utC);
    stationPt("Geldermalsen", gdmC);
    bool toTilburg = tilburgLine;
    // Stations langs de lijn (van Eindhoven naar Utrecht). Een rit gebruikt het stuk tussen zijn begin en eind.
    static const char* LINE_EU[] = {"Eindhoven Strijp-S", "Best", "Boxtel", "Vught", "'s-Hertogenbosch", "Zaltbommel", "Geldermalsen",
                                     "Culemborg", "Houten Castellum", "Houten", "Utrecht Lunetten", "Utrecht Vaartsche Rijn", "Utrecht Centraal"};
    // lijn Utrecht - Zwolle ("noord" = richting Zwolle)
    static const char* LINE_ZW[] = {"Utrecht Centraal", "Utrecht Overvecht", "Bilthoven", "Den Dolder", "Amersfoort Centraal",
                                     "Amersfoort Schothorst", "Amersfoort Vathorst", "Nijkerk", "Putten", "Ermelo", "Harderwijk", "Nunspeet",
                                     "'t Harde", "Wezep", "Zwolle"};
    const bool kpLine = kpEnd(df.origin) || kpEnd(df.exit);  // Zwolle - Kampen
    const bool hzLine = hzEnd(df.origin) || hzEnd(df.exit);  // Zwolle - Lelystad
    const bool ozLine = ozEnd(df.origin) || ozEnd(df.exit);  // Oost/Zeeland (vanuit Zwolle naar Vlissingen/Enschede e.d.)
    const bool zwLine = (zwEnd(df.origin) || zwEnd(df.exit)) && !kpLine && !hzLine && !ozLine;
    const char* const* LINE_ST = zwLine ? LINE_ZW : LINE_EU;
    const int NLS = zwLine ? (int)(sizeof(LINE_ZW) / sizeof(LINE_ZW[0])) : (int)(sizeof(LINE_EU) / sizeof(LINE_EU[0]));
    const End southEnd = north ? df.origin : df.exit, northEnd = north ? df.exit : df.origin;
    const bool zwUtOnly = zwLine && !(df.origin == ZWOLLE || df.origin == ZWN || df.origin == AMFE || df.exit == ZWOLLE || df.exit == ZWN || df.exit == AMFE);
    int i0 = zwLine ? 0 : southEnd == DENBOSCH ? 4 : southEnd == TIEL ? 6 : 0;
    int i1 = zwLine ? (zwUtOnly ? 0 : (northEnd == AMFE || southEnd == AMFE) ? 4 : NLS - 1) : northEnd == DENBOSCH || northEnd == NORTH ? 4 : northEnd == TILBURG ? 1 : NLS - 1;
    // lijn naar Alkmaar (en de IC's die vanuit Brabant doorrijden naar Alkmaar/Enkhuizen/Schiphol)
    const bool akLine = akEnd(df.origin) || akEnd(df.exit);
    const bool rsLine = (df.origin >= DHC && df.origin <= DDZS) || (df.exit >= DHC && df.exit <= DDZS);  // Eindhoven - Breda - Rotterdam - Den Haag - Schiphol
    auto euEnd = [](End e) { return e == EAST || e == HELMOND || e == TILBURG || e == DENBOSCH || e == NORTH || e == TIEL; };
    auto lbEnd = [](End e) { return e >= VENLO && e <= AAC; };  // Limburg
    const bool viaDB = !zwLine && !rsLine && (!akLine || euEnd(df.origin) || euEnd(df.exit) || lbEnd(df.origin) != lbEnd(df.exit)) && i0 < 4 && i1 >= 4;  // rijdt ten zuiden van 's-Hertogenbosch
    Vec3 amfC, zwC;
    stationPt("Amersfoort Centraal", amfC);
    stationPt("Zwolle", zwC);
    // eindstation van een kerende rit
    auto termName = [&](End e) {
        return e == DENBOSCH ? "'s-Hertogenbosch" : e == UTC ? "Utrecht Centraal" : e == ZWOLLE ? "Zwolle" : e == AKM ? "Alkmaar" :
               e == BKL ? "Breukelen" : e == UITG ? "Uitgeest" : e == ASD ? "Amsterdam Centraal" : e == KPN ? "Kampen" : e == LLS ? "Lelystad Centrum" :
               e == DHC ? "Den Haag Centraal" : e == DDR ? "Dordrecht" : e == TBU ? "Tilburg Universiteit" : e == RTC ? "Rotterdam Centraal" :
               e == VENLO ? "Venlo" : e == DEURNE ? "Deurne" : e == WEERT ? "Weert" : e == NIJMEGEN ? "Nijmegen" : e == VENRAY ? "Venray" :
               e == ROERMOND ? "Roermond" : e == SITTARD ? "Sittard" : e == HEERLEN ? "Heerlen" :
               e == ROOSENDAAL ? "Roosendaal" : e == VLISSINGEN ? "Vlissingen" : e == ENSCHEDE ? "Enschede" : e == ARNHEM ? "Arnhem Centraal" :
               e == WIJCHEN ? "Wijchen" : e == ZUTPHEN ? "Zutphen" : e == ALMELO ? "Almelo" :
               e == GRONINGEN ? "Groningen" : e == LEEUWARDEN ? "Leeuwarden" : e == EMMEN ? "Emmen" : e == ALPHEN ? "Alphen aan den Rijn" : "";
    };
    const bool linked = isTerm(df.origin) && df.linkFrom >= 0;  // beginpunt = eindpunt van de aansluitende rit
    // uitlopers (de mist in): punten in de rijrichting "naar buiten"
    auto rdArr = [](const double (*p)[2], int k) { return rdPoint(p[k][0], p[k][1]); };
    auto branch = [&](End e, Vec3& bMid, Vec3& bFar) {
        if (e == TILBURG) { bMid = tilburgMid; bFar = tilburg; return true; }
        if (e == UTN) { bMid = rdArr(UT_NORTH_PTS, 3); bFar = rdArr(UT_NORTH_PTS, 7); return true; }
        if (e == UTW) { bMid = rdArr(UT_WEST_PTS, 3); bFar = rdArr(UT_WEST_PTS, 6); return true; }
        if (e == TIEL) { bMid = rdArr(TIEL_PTS, 3); bFar = rdArr(TIEL_PTS, 6); return true; }
        if (e == ZWN) { bMid = rdArr(ZW_NORTH_PTS, 7); bFar = rdArr(ZW_NORTH_PTS, 12); return true; }
        if (e == HELMOND) { bMid = rdArr(HELMOND_STUB_PTS, 2); bFar = rdArr(HELMOND_STUB_PTS, HELMOND_STUB_N - 1); return true; }
        if (e == AMFE) { bMid = rdArr(AMF_EAST_PTS, 8); bFar = rdArr(AMF_EAST_PTS, 10); return true; }
        if (e == UTO) { bMid = rdArr(UTO_PTS, 7); bFar = rdArr(UTO_PTS, 11); return true; }
        if (e == BKW) { bMid = rdArr(BKW_PTS, 5); bFar = rdArr(BKW_PTS, 10); return true; }
        if (e == HLM) { bMid = rdArr(HLM_PTS, 4); bFar = rdArr(HLM_PTS, 10); return true; }
        if (e == HRN) { bMid = rdArr(HRN_PTS, 6); bFar = rdArr(HRN_PTS, 10); return true; }
        if (e == BVW) { bMid = rdArr(BVW_PTS, 4); bFar = rdArr(BVW_PTS, 8); return true; }
        if (e == AKN) { bMid = rdArr(AKN_PTS, 4); bFar = rdArr(AKN_PTS, 10); return true; }
        if (e == DVZ) { bMid = rdArr(DVZ_PTS, 2); bFar = rdArr(DVZ_PTS, 7); return true; }
        if (e == LLW) { bMid = rdArr(LLW_PTS, 6); bFar = rdArr(LLW_PTS, 11); return true; }
        if (e == ASZ) { bMid = rdArr(DVZ_PTS, 8); bFar = rdArr(DVZ_PTS, 4); return true; }  // voorbij Amsterdam Zuid (richting Duivendrecht)
        if (e == LDN) { bMid = rdArr(RS_LDN_PTS, 2); bFar = rdArr(RS_LDN_PTS, OV_NPTS(RS_LDN_PTS) - 1); return true; }
        if (e == DDZS) { bMid = rdArr(RS_DDZ_PTS, 2); bFar = rdArr(RS_DDZ_PTS, OV_NPTS(RS_DDZ_PTS) - 1); return true; }
        if (e == SMS) { bMid = rdArr(LB_SMS_PTS, 2); bFar = rdArr(LB_SMS_PTS, OV_NPTS(LB_SMS_PTS) - 1); return true; }
        if (e == HVK) { bMid = rdArr(LB_HVK_PTS, 2); bFar = rdArr(LB_HVK_PTS, OV_NPTS(LB_HVK_PTS) - 1); return true; }
        if (e == LKR) { bMid = rdArr(LB_LKR_PTS, 2); bFar = rdArr(LB_LKR_PTS, OV_NPTS(LB_LKR_PTS) - 1); return true; }
        if (e == AAC) { bMid = rdArr(LB_AAC_PTS, 1); bFar = rdArr(LB_AAC_PTS, OV_NPTS(LB_AAC_PTS) - 1); return true; }
        if (e == ARNW) { bMid = rdArr(OZ_AW_PTS, 3); bFar = rdArr(OZ_AW_PTS, OV_NPTS(OZ_AW_PTS) - 1); return true; }
        if (e == WRD) { bMid = rdArr(OZ_WR_PTS, 3); bFar = rdArr(OZ_WR_PTS, OV_NPTS(OZ_WR_PTS) - 1); return true; }
        if (e == RSN) { bMid = rdArr(OZ_RN_PTS, 3); bFar = rdArr(OZ_RN_PTS, OV_NPTS(OZ_RN_PTS) - 1); return true; }
        if (e == GDH) { bMid = rdArr(GA_GH_PTS, 8); bFar = rdArr(GA_GH_PTS, OV_NPTS(GA_GH_PTS) - 1); return true; }
        if (e == GDR) { bMid = rdArr(GA_GR_PTS, 8); bFar = rdArr(GA_GR_PTS, OV_NPTS(GA_GR_PTS) - 1); return true; }
        return false;
    };

    // Eindhoven Centraal midden in de rit (Limburg, Helmond): komt de trein van de oostkant (Helmond/Weert)?
    // (de halte ervoor ligt oostelijk, of anders ligt de halte erna westelijk)
    auto csFromEast = [&]() {
        Vec3 ax = csE - csW;
        int k = -1;
        for (int q = 0; q < (int)df.stops.size(); q++) if (std::string(df.stops[q].station) == CS) k = q;
        Vec3 c;
        if (k > 0 && stationPt(df.stops[k - 1].station, c)) return (c.x - csStop.x) * ax.x + (c.z - csStop.z) * ax.z > 0;
        if (k >= 0 && k + 1 < (int)df.stops.size() && stationPt(df.stops[k + 1].station, c)) return (c.x - csStop.x) * ax.x + (c.z - csStop.z) * ax.z < 0;
        return df.origin == HELMOND;
    };
    const bool csEnd = df.origin == EAST || df.exit == EAST || df.origin == HELMOND || df.exit == HELMOND;
    // ---- voorlopige route langs de corridor (voor de rijrichting bij de stations), eerst in noordelijke volgorde ----
    // (langs de stations zelf; tussenpunten zouden op een andere lijn kunnen liggen). Voor de uitlopers drie pogingen:
    // het ruwe eindpunt, het rechter spoor in de rijrichting, of alleen tot het middelpunt van de uitloper.
    // voorbij Utrecht is de lijn viersporig: Intercity's op de binnenste sporen (die leiden naar de IC-perrons 7/18)
    auto branchRank = [&](End e) {
        return e == UTW && p.rs->product == "Intercity" ? 1 : 0;
    };
    auto rightOf = [&](End e, Vec3 bMid, Vec3 bFar) {
        Vec3 d = e == df.exit ? bFar - bMid : bMid - bFar, r = bFar;
        rail.rankedTrack(bFar, d, 30.0f, branchRank(e), r);
        return r;
    };
    // lijn naar Zwolle: Utrecht Centraal niet via het stationsmidden (bij spoor 14; vandaar is de lijn naar Amersfoort niet
    // bereikbaar) maar via het perronspoor uit de dienstregeling (beide sporen langs dat perron proberen)
    std::vector<Vec3> utCands;
    if (zwLine)
        for (const StopDef& sd : df.stops) {
            if (std::string(sd.station) != "Utrecht Centraal" || !sd.track) continue;
            for (const OsmPlatform& op : world.platforms) {
                if (op.pts.size() < 3) continue;
                float cx = 0, cz = 0;
                for (auto& q : op.pts) { cx += q.first; cz += q.second; }
                cx /= op.pts.size(); cz /= op.pts.size();
                if (std::hypot(cx - utC.x, cz - utC.z) > 450) continue;
                const char* t = op.name.c_str();
                while (*t && (*t < '0' || *t > '9')) t++;
                if (std::string(t) != sd.track) continue;
                for (const RailLine& r : world.rails) {
                    float bd = 13.0f;
                    Vec3 bp;
                    for (const RailPoint& q : r.pts) {
                        float dd = std::hypot(q.x - cx, q.z - cz);
                        if (dd < bd) { bd = dd; bp = Vec3(q.x, q.y, q.z); }
                    }
                    if (bd < 13.0f) utCands.push_back(bp);
                }
            }
        }
    TrackPath base0;
    bool base0ok = false;
    std::string base0diag;
    // spoorpunten langs een perronvlak met dit nummer ("7a"; als dat niet bestaat ook "7") bij dit station, dichtstbijzijnde eerst
    auto platTrackPts = [&](Vec3 c, const char* want, float maxDist) {
        std::vector<std::pair<float, Vec3>> found;
        for (int pass = 0; pass < 2 && found.empty(); pass++) {
            std::string w = want;
            if (pass == 1) { while (!w.empty() && (w.back() < '0' || w.back() > '9')) w.pop_back(); if (w == want) break; }
            for (const OsmPlatform& op : world.platforms) {
                if (op.pts.size() < 3) continue;
                float cx = 0, cz = 0;
                for (auto& q : op.pts) { cx += q.first; cz += q.second; }
                cx /= op.pts.size(); cz /= op.pts.size();
                if (std::hypot(cx - c.x, cz - c.z) > maxDist) continue;
                const char* t = op.name.c_str();
                while (*t && (*t < '0' || *t > '9')) t++;
                if (std::string(t) != w) continue;
                for (const RailLine& r : world.rails) {
                    float bd = 13.0f;
                    Vec3 bp;
                    for (const RailPoint& q : r.pts) {
                        if (std::fabs(q.y - (op.height - 0.8f)) > 4.0f) continue;  // ander niveau (sporen boven elkaar)
                        float dd = std::hypot(q.x - cx, q.z - cz);
                        if (dd < bd) { bd = dd; bp = Vec3(q.x, q.y, q.z); }
                    }
                    if (bd < 13.0f) found.push_back({bd, bp});
                }
            }
        }
        std::sort(found.begin(), found.end(), [](const std::pair<float, Vec3>& a, const std::pair<float, Vec3>& b) { return a.first < b.first; });
        std::vector<Vec3> out;
        for (auto& f : found) out.push_back(f.second);
        return out;
    };
    // lijn naar Alkmaar: voorlopige route in rijvolgorde langs alle haltes van de rit zelf (perronspoor uit de dienstregeling,
    // anders het stationsmidden), met de uitlopers of Eindhoven Centraal aan begin en eind
    for (int pass = 0; pass < 2 && !base0ok; pass++)  // pass 1: laatste poging met cutBack (zie Railways::routeSmart)
    for (int variant = 0; akLine && variant < 3 && !base0ok; variant++) {
        std::vector<Vec3> base0pts;
        std::vector<bool> base0req;
        Vec3 bm, bf;
        auto endPt = [&](End e) { return variant == 0 ? bf : variant == 1 ? rightOf(e, bm, bf) : bm; };
        static const char* HELMOND_ST[] = {"Helmond Brouwhuis", "Helmond", "Helmond 't Hout", "Helmond Brandevoort"};
        // middelpunt van een uitloper op een hoofdspoor in de rijrichting (niet op een zijspoor ernaast)
        auto midPt = [&](End e) {
            if (variant != 1) return bm;
            Vec3 d = e == df.exit ? bf - bm : bm - bf, r = bm;
            rail.rankedTrack(bm, d, 30.0f, 0, r);
            return r;
        };
        if (branch(df.origin, bm, bf)) {
            if (variant < 2) { base0pts.push_back(endPt(df.origin)); base0req.push_back(true); }
            base0pts.push_back(midPt(df.origin)); base0req.push_back(variant == 2);
        }
        if (df.origin == HELMOND)
            for (const char* hs : HELMOND_ST) { Vec3 c; if (stationPt(hs, c)) { base0pts.push_back(c); base0req.push_back(false); } }
        if (df.origin == EAST || df.origin == HELMOND) for (Vec3 q : {csE, csStop, csW}) { base0pts.push_back(q); base0req.push_back(true); }
        const char* prevSt = nullptr;
        for (const StopDef& sd : df.stops) {
            if (std::string(sd.station) == CS) {
                if (!csEnd) for (Vec3 q : csFromEast() ? std::vector<Vec3>{csE, csStop, csW} : std::vector<Vec3>{csW, csStop, csE}) { base0pts.push_back(q); base0req.push_back(true); }
                continue;
            }
            Vec3 c;
            if (!stationPt(sd.station, c)) continue;
            // tussen twee haltes een vast tussenpunt (de HSL Breda - Rotterdam; anders kiest de router de lijn via Dordrecht)
            for (auto& v : RS_VIA)
                if (prevSt && ((std::string(prevSt) == v.a && std::string(sd.station) == v.b) || (std::string(prevSt) == v.b && std::string(sd.station) == v.a))) {
                    base0pts.push_back(rdPoint(v.x, v.y));
                    base0req.push_back(true);
                }
            prevSt = sd.station;
            std::vector<Vec3> tp;
            if (sd.track) tp = platTrackPts(c, sd.track, 450);
            base0pts.push_back(tp.empty() ? c : tp[0]);
            base0req.push_back(false);
        }
        if (df.exit == EAST || df.exit == HELMOND) for (Vec3 q : {csW, csStop, csE}) { base0pts.push_back(q); base0req.push_back(true); }
        if (df.exit == HELMOND)
            for (int k = 3; k >= 0; k--) { Vec3 c; if (stationPt(HELMOND_ST[k], c)) { base0pts.push_back(c); base0req.push_back(false); } }
        if (branch(df.exit, bm, bf)) {
            base0pts.push_back(midPt(df.exit)); base0req.push_back(variant == 2);
            if (variant < 2) { base0pts.push_back(endPt(df.exit)); base0req.push_back(true); }
        }
        if (linked) {
            // keren op het perron: het perronpunt van dit station kan net achter het keerpunt liggen (doorgaand station,
            // bijv. Lelystad spoor 2); dat punt overslaan, de trein vertrekt vanaf het keerpunt zelf
            for (size_t q = 0; q < base0pts.size();)
                if (std::hypot(base0pts[q].x - p.linkTerminal.x, base0pts[q].z - p.linkTerminal.z) < 50.0f) { base0pts.erase(base0pts.begin() + q); base0req.erase(base0req.begin() + q); }
                else q++;
            base0pts.insert(base0pts.begin(), p.linkTerminal); base0req.insert(base0req.begin(), true);
        }
        if (base0pts.size() < 2) break;
        base0req[0] = true;
        base0req.back() = true;
        Vec3 d0 = base0pts[1] - base0pts[0];
        for (size_t q = 1; q < base0pts.size(); q++)
            if (std::hypot(base0pts[q].x - base0pts[0].x, base0pts[q].z - base0pts[0].z) > 100) { d0 = base0pts[q] - base0pts[0]; break; }
        // na keren op een perron: langs het spoor zelf vertrekken (de volgende halte kan schuin opzij liggen, bijv. Dronten
        // vanaf Lelystad; dan zou geen enkel spoor binnen de toegestane beginrichting vallen)
        if (linked) d0 = rail.trackDir(p.linkTerminal, d0);
        base0ok = rail.routeSmart(base0pts, base0req, d0.x, d0.z, base0, 0, pass == 1);
        // keren op een perronspoor dat schuin op de route ligt (Zwolle 14: spoor oost-west, de route naar Meppel gaat noord):
        // dan vertrekken tegengesteld aan de aankomstrichting van de aansluitende rit
        if (!base0ok && linked && std::hypot(p.linkDir.x, p.linkDir.z) > 1.0f &&
            rail.routeSmart(base0pts, base0req, p.linkDir.x, p.linkDir.z, base0, 0, pass == 1)) { base0ok = true; d0 = p.linkDir; }
        // beginnen op een perronspoor dat schuin op de route ligt (zonder aansluitende rit): beide richtingen langs dat spoor
        if (!base0ok) {
            Vec3 td = rail.trackDir(base0pts[0], d0);
            for (Vec3 tdir : {td, td * -1.0f})
                if (!base0ok && std::hypot(tdir.x, tdir.z) > 1e-3f && rail.routeSmart(base0pts, base0req, tdir.x, tdir.z, base0, 0, pass == 1)) { base0ok = true; d0 = tdir; }
        }
        if (!base0ok && variant == 0 && pass == 0) {
            for (size_t n = 2; n <= base0pts.size(); n++) {
                std::vector<Vec3> pre(base0pts.begin(), base0pts.begin() + n);
                std::vector<bool> rq(base0req.begin(), base0req.begin() + n);
                rq.back() = true;
                TrackPath t;
                if (!rail.routeSmart(pre, rq, d0.x, d0.z, t, 0)) {
                    char b[200];
                    snprintf(b, sizeof b, " [voorlopige route: punt %d van %d (%.0f,%.0f) niet bereikbaar vanaf (%.0f,%.0f)]", (int)n - 1,
                             (int)base0pts.size(), base0pts[n - 1].x, base0pts[n - 1].z, base0pts[n - 2].x, base0pts[n - 2].z);
                    base0diag = b;
                    break;
                }
            }
        }
    }
    for (int pass = 0; pass < 2 && !base0ok; pass++)
    for (size_t uc = 0; !akLine && uc < std::max<size_t>(1, utCands.size()) && !base0ok; uc++)
    for (int variant = 0; variant < 3 && !base0ok; variant++) {
        std::vector<Vec3> base0pts;
        std::vector<bool> base0req;
        Vec3 bm, bf;
        auto endPt = [&](End e) { return variant == 0 ? bf : variant == 1 ? rightOf(e, bm, bf) : bm; };
        if (southEnd == EAST) for (Vec3 q : {csE, csStop, csW}) { base0pts.push_back(q); base0req.push_back(true); }
        if (branch(southEnd, bm, bf)) {
            if (variant < 2) { base0pts.push_back(endPt(southEnd)); base0req.push_back(true); }
            base0pts.push_back(bm); base0req.push_back(variant == 2);
        }
        if (southEnd == HELMOND) {
            // van voorbij Helmond Brouwhuis langs de Helmondse stations naar Eindhoven Centraal (oostkant binnen)
            for (const char* hs : {"Helmond Brouwhuis", "Helmond", "Helmond 't Hout", "Helmond Brandevoort"}) {
                Vec3 c;
                if (stationPt(hs, c)) { base0pts.push_back(c); base0req.push_back(false); }
            }
            for (Vec3 q : {csE, csStop, csW}) { base0pts.push_back(q); base0req.push_back(true); }
        }
        for (int k = i0; k <= i1; k++) {
            // Utrecht Centraal met een uitloper erachter: niet via het stationsmidden (dat ligt bij spoor 14; vandaar is
            // niet elk spoor naar Amsterdam/Woerden bereikbaar). Het perronspoor (anker) bepaalt daar de weg.
            if (!zwLine && k == NLS - 1 && (northEnd == UTN || northEnd == UTW)) continue;
            if (zwLine && k == 0) {
                if (!utCands.empty()) { base0pts.push_back(utCands[uc]); base0req.push_back(false); continue; }
                if (southEnd == UTW || northEnd == UTW) continue;
            }
            Vec3 c;
            if (stationPt(LINE_ST[k], c)) { base0pts.push_back(c); base0req.push_back(false); }
        }
        if (branch(northEnd, bm, bf)) {
            base0pts.push_back(bm); base0req.push_back(variant == 2);
            if (variant < 2) { base0pts.push_back(endPt(northEnd)); base0req.push_back(true); }
        }
        if (!north) {
            std::reverse(base0pts.begin(), base0pts.end());
            std::reverse(base0req.begin(), base0req.end());
        }
        if (linked) { base0pts.insert(base0pts.begin(), p.linkTerminal); base0req.insert(base0req.begin(), true); }
        base0req[0] = true;
        base0req.back() = true;
        Vec3 d0 = base0pts[1] - base0pts[0];
        for (size_t q = 1; q < base0pts.size(); q++)  // richting naar het eerste punt dat echt verder ligt (niet hetzelfde perron)
            if (std::hypot(base0pts[q].x - base0pts[0].x, base0pts[q].z - base0pts[0].z) > 100) { d0 = base0pts[q] - base0pts[0]; break; }
        if (df.origin == DENBOSCH && linked)
            d0 = (north ? rdPoint(UTRECHT_PTS[2][0], UTRECHT_PTS[2][1]) : rdPoint(ROUTE_PTS[24][0], ROUTE_PTS[24][1])) - base0pts[0];
        base0ok = rail.routeSmart(base0pts, base0req, d0.x, d0.z, base0, 0, pass == 1);
        if (!base0ok && variant == 0 && uc == 0 && pass == 0) {  // diagnose: eerste vereiste punt dat niet lukt
            for (size_t n = 2; n <= base0pts.size(); n++) {
                std::vector<Vec3> pre(base0pts.begin(), base0pts.begin() + n);
                std::vector<bool> rq(base0req.begin(), base0req.begin() + n);
                rq.back() = true;
                TrackPath t;
                if (!rail.routeSmart(pre, rq, d0.x, d0.z, t, 0)) {
                    char b[200];
                    snprintf(b, sizeof b, " [voorlopige route: punt %d van %d (%.0f,%.0f) niet bereikbaar vanaf (%.0f,%.0f), start (%.0f,%.0f) richting (%.0f,%.0f)]", (int)n - 1,
                             (int)base0pts.size(), base0pts[n - 1].x, base0pts[n - 1].z, base0pts[n - 2].x, base0pts[n - 2].z, base0pts[0].x, base0pts[0].z, d0.x, d0.z);
                    base0diag = b;
                    break;
                }
            }
        }
    }
    if (!base0ok) {
        err = "Geen route " + std::string(df.number) + " naar " + df.dest + base0diag + " (" + std::to_string(utCands.size()) + " sporen Utrecht)";
        // diagnose: welk stuk (tussen twee opeenvolgende punten van de voorlopige route) is onbereikbaar?
        std::vector<Vec3> pts;
        std::vector<std::string> nm;
        Vec3 bm2, bf2;
        if (branch(southEnd, bm2, bf2)) { pts.push_back(bf2); nm.push_back("uitloper-ver"); pts.push_back(bm2); nm.push_back("uitloper-midden"); }
        for (int k = i0; k <= i1; k++) {
            Vec3 c;
            if (stationPt(LINE_ST[k], c)) { pts.push_back(c); nm.push_back(LINE_ST[k]); }
            else err += std::string(" [station ") + LINE_ST[k] + " niet gevonden]";
        }
        if (branch(northEnd, bm2, bf2)) { pts.push_back(bm2); nm.push_back("uitloper-midden"); pts.push_back(bf2); nm.push_back("uitloper-ver"); }
        for (size_t k = 0; k + 1 < pts.size(); k++) {
            TrackPath t;
            Vec3 d = pts[k + 1] - pts[k];
            std::vector<bool> rq{true, true};
            if (!rail.routeSmart({pts[k], pts[k + 1]}, rq, d.x, d.z, t, 0)) err += " [onbereikbaar: " + nm[k] + " -> " + nm[k + 1] + "]";
        }
        err += " (sporen in de wereld: " + std::to_string(world.rails.size()) + ")";
        return false;
    }
    Vec3 bm, bf;

    std::string diag;
    // ---- spoor per station (rechts rijden: Sprinter buitenspoor, Intercity middenspoor op viersporig baanvak) ----
    struct Anchor { std::string name; Vec3 p; int count; bool fixed; std::vector<Vec3> alts = {}; };  // alts: andere sporen langs dat perron
    std::vector<Anchor> anchors;
    // spoor naast een perronvlak met dit nummer ("2", "4b", "6a") bij dit station
    bool lenient = false;
    std::string wantNum;
    auto trackAt0 = [&](Vec3 c, const char* want, Vec3& out) {
        float bestD = 1e9f;
        bool found = false;
        for (const OsmPlatform& op : world.platforms) {
            if (op.pts.size() < 3) continue;
            float cx = 0, cz = 0;
            for (auto& q : op.pts) { cx += q.first; cz += q.second; }
            cx /= op.pts.size(); cz /= op.pts.size();
            if (std::hypot(cx - c.x, cz - c.z) > 400) continue;
            const char* s = op.name.c_str();
            while (*s && (*s < '0' || *s > '9')) s++;
            if (std::string(s) != want && !(akLine && lenient && std::string(s) == wantNum)) continue;
            // sporen langs dit perron (binnen 9 m van het midden); bij twijfel (eilandperron) het meest rechtse
            float bd0 = base0.closest(cx, cz);
            Vec3 dd = dirAt(base0, bd0);
            float dl = std::max(1e-3f, std::hypot(dd.x, dd.z));
            struct Cand { float dist, lat; Vec3 p; };
            std::vector<Cand> cands;
            for (const RailLine& r : world.rails) {
                float lineBest = 1e9f;  // ook "siding": in Boxtel zijn de perronsporen zo getagd
                Vec3 lp;
                for (const RailPoint& q : r.pts) {
                    if (akLine && std::fabs(q.y - (op.height - 0.8f)) > 4.0f) continue;  // ander niveau
                    float d = std::hypot(q.x - cx, q.z - cz);
                    if (d < lineBest) { lineBest = d; lp = Vec3(q.x, q.y, q.z); }
                }
                if (lineBest > 13.0f) continue;
                cands.push_back({lineBest, ((lp.x - cx) * -dd.z + (lp.z - cz) * dd.x) / dl, lp});  // lat: + = rechts
            }
            float nearest = 1e9f;
            for (auto& k : cands) nearest = std::min(nearest, k.dist);
            for (auto& k : cands) {
                if (k.dist > nearest + 2.0f) continue;  // alleen (bijna) even dichtbij: dan rechts rijden
                if (!found || k.lat > bestD) { bestD = k.lat; out = k.p; found = true; }
            }
        }
        return found;
    };
    // lijn naar Alkmaar: als er geen perronvlak "7a" is, dan "7"
    auto trackAt = [&](Vec3 c, const char* want, Vec3& out) {
        lenient = false;
        if (trackAt0(c, want, out)) return true;
        wantNum = want;
        while (!wantNum.empty() && (wantNum.back() < '0' || wantNum.back() > '9')) wantNum.pop_back();
        if (!akLine || wantNum == want) return false;
        lenient = true;
        bool ok = trackAt0(c, want, out);
        lenient = false;
        return ok;
    };
    const bool viaHelmond = df.origin == HELMOND || df.exit == HELMOND;
    for (const StopDef& s : df.stops) {
        if (std::string(s.station) == CS) {
            // lijn naar Helmond: Eindhoven Centraal ligt midden in de rit; het perronspoor (csTrack) vastleggen
            if (viaHelmond || !csEnd) {
                bool fromEast = viaHelmond ? df.origin == HELMOND : csFromEast();
                for (Vec3 q : fromEast ? std::vector<Vec3>{csE, csStop, csW} : std::vector<Vec3>{csW, csStop, csE})
                    anchors.push_back(Anchor{"(Eindhoven Centraal)", q, -1, true});
            }
            continue;
        }
        Vec3 c;
        if (!stationPt(s.station, c)) { err = std::string("Station niet gevonden: ") + s.station; return false; }
        const bool freeTrack = s.track && s.track[0] == '~';  // "~" of "~4": geen vast spoor; "~4" toont spoor 4  // halte zonder vast spoor (de router kiest; zie de vaste spoorpunten XP)
        Anchor a{s.station, c, 0, (s.stop || s.track != nullptr) && !freeTrack};
        if (linked && a.name == termName(df.origin)) a.p = p.linkTerminal;
        else if (s.track && !freeTrack && trackAt(c, s.track, a.p)) a.count = -1;
        else {
            float d = base0.closest(c.x, c.z);
            // ten noorden van 's-Hertogenbosch (Houten, Houten Castellum): Sprinters langs het eilandperron tussen de
            // binnenste sporen, Intercity's over de buitenste - dus ook voor IC's het meest rechtse spoor
            // (gemeten vanaf het stationsmidden, niet vanaf de voorlopige route: die kan aan de verkeerde kant liggen)
            int rk = c.z < -28500.0f ? 0 : rank;
            Vec3 q = c.z < -28500.0f ? Vec3(c.x, base0.pos(d).y, c.z) : base0.pos(d);
            if (!rail.rankedTrack(q, dirAt(base0, d), c.z < -28500.0f ? 14.0f : 30.0f, rk, a.p, &a.count)) a.p = base0.pos(d);
            // viersporig: ook bij doorkomst het juiste spoor vastleggen (niet vlak bij Utrecht Centraal: daar lopen de lijnen
            // naar Arnhem en 's-Hertogenbosch naast elkaar; de route naar het perronspoor zoekt de router zelf)
            // Ten noorden van 's-Hertogenbosch is alleen Houten Castellum - Houten echt viersporig; Geldermalsen en Zaltbommel
            // hebben extra perronsporen (daar zou "middenspoor" het hoofdspoor van de tegenrichting zijn).
            // Geldermalsen: het meest rechtse spoor binnen 14 m is daar het doorgaande spoor naast het eiland 3/4
            bool fourTrackLine = c.z > -28500.0f || std::string(s.station) == "Houten" || std::string(s.station) == "Houten Castellum" ||
                                 std::string(s.station) == "Geldermalsen";
            if (a.count >= 4 && fourTrackLine && std::hypot(c.x - utC.x, c.z - utC.z) > 3500) a.fixed = true;
            if (std::string(s.station) == "Geldermalsen" && !s.stop) {
                // vanaf het stationsmidden: perronsporen 3/4 op +11/-13 m, de doorgaande sporen zonder perron op +16/-17 m,
                // spoor 1 en 6 op +21/-22 m. Binnen 18 m is het meest rechtse spoor dus het doorgaande spoor.
                Vec3 r;
                int cnt = 0;
                if (rail.rankedTrack(c, dirAt(base0, d), 18.0f, 0, r, &cnt) && cnt >= 2) { a.p = r; a.count = cnt; a.fixed = true; }
            }
            // lijn naar Alkmaar: ook doorkomende treinen vastleggen op het rechter spoor (anders kan de route kilometers op
            // het linker spoor blijven); niet bij de knooppunten met sporen op meerdere niveaus
            if (akLine && !s.stop && !s.track && (a.count == 2 || a.count == 4)) {
                static const char* COMPLEX[] = {"Duivendrecht", "Amsterdam Sloterdijk", "Amsterdam Centraal", "Utrecht Centraal", "Amsterdam Muiderpoort"};
                bool cx = false;
                for (const char* n : COMPLEX) if (std::string(s.station) == n) cx = true;
                if (!cx) a.fixed = true;
            }
            if (s.track && !freeTrack) {
                // diagnose: perronvlakken met dit nummer en de afstand van het dichtstbijzijnde spoorpunt tot hun midden
                int np = 0;
                float md = 1e9f;
                for (const OsmPlatform& op : world.platforms) {
                    if (op.pts.size() < 3) continue;
                    float cx = 0, cz = 0;
                    for (auto& q : op.pts) { cx += q.first; cz += q.second; }
                    cx /= op.pts.size(); cz /= op.pts.size();
                    const char* t = op.name.c_str();
                    while (*t && (*t < '0' || *t > '9')) t++;
                    if (std::hypot(cx - c.x, cz - c.z) > 400 || std::string(t) != s.track) continue;
                    np++;
                    for (const RailLine& r : world.rails)
                        for (const RailPoint& q : r.pts) md = std::min(md, std::hypot(q.x - cx, q.z - cz));
                }
                char b4[96];
                snprintf(b4, sizeof b4, " [%d perrons, spoorpunt op %.1f m]", np, md);
                diag += std::string(" (spoor ") + s.track + " in " + s.station + " niet gevonden" + b4 + ")";
            }
        }
        // Amsterdam Centraal: perrons in een a- en b-helft met wissels halverwege. Wie van de b-kant (oost) naar een a-helft
        // rijdt (of van de a-kant naar een b-helft), eerst langs de eigen andere helft - anders steekt de route halverwege
        // over vanaf het naastgelegen spoor (waar dan net een trein kan staan)
        if (akLine && s.track && std::string(s.station) == "Amsterdam Centraal" && a.count == -1) {
            std::string t = s.track;
            char suf = t.empty() ? 0 : t.back();
            if ((north && suf == 'a') || (!north && suf == 'b')) {
                std::string other = t.substr(0, t.size() - 1) + (suf == 'a' ? "b" : "a");
                Anchor h{"(" + std::string(s.station) + " " + other + ")", c, -1, true};
                if (trackAt(c, other.c_str(), h.p)) anchors.push_back(h);
            }
        }
        anchors.push_back(a);
    }
    // controlepunt ~1 km ten zuiden van 's-Hertogenbosch: rechter spoor van het dubbelspoor naar Vught
    if (viaDB) {
        float dDB = base0.closest(dbC.x, dbC.z);
        float dc = north ? dDB - 1000 : dDB + 1000;
        Vec3 r;
        int cnt = 0;
        if (dc > 0 && dc < base0.length && rail.rankedTrack(base0.pos(dc), dirAt(base0, dc), 30.0f, 0, r, &cnt)) {
            Anchor a{"(Den Bosch-zuid)", r, cnt, true};
            char b3[160];
            Vec3 q = base0.pos(dc);
            int c30 = 0;
            Vec3 r30;
            rail.rankedTrack(q, dirAt(base0, dc), 30.0f, 0, r30, &c30);
            snprintf(b3, sizeof(b3), " [DB-zuid: %d sporen binnen 12 m, %d binnen 30 m, gekozen %.1f m rechts]", cnt, c30, ((r.x - q.x) * -dirAt(base0, dc).z + (r.z - q.z) * dirAt(base0, dc).x) / std::max(1e-3f, length(dirAt(base0, dc))));
            diag += b3;
            // invoegen in rijvolgorde: noordwaarts vóór Den Bosch, zuidwaarts erna
            auto it = std::find_if(anchors.begin(), anchors.end(), [](const Anchor& x) { return x.name == "'s-Hertogenbosch"; });
            if (north) anchors.insert(it, a);
            else if (it != anchors.end()) anchors.insert(it + 1, a);
        }
    }
    // controlepunt ~1 km ten noorden van 's-Hertogenbosch (lijn naar Utrecht): rechter spoor, zodat een trein niet al
    // kilometers voor het station naar een perronspoor aan de andere kant oversteekt
    if (i0 <= 4 && i1 > 4 && (df.exit == DENBOSCH || df.origin == DENBOSCH)) {  // alleen ritten die daar keren
        float dDB = base0.closest(dbC.x, dbC.z);
        float dc = north ? dDB + 1000 : dDB - 1000;
        Vec3 r;
        int cnt = 0;
        if (dc > 0 && dc < base0.length && rail.rankedTrack(base0.pos(dc), dirAt(base0, dc), 14.0f, 0, r, &cnt) && cnt >= 2) {
            Anchor a{"(Den Bosch-noord)", r, cnt, true};
            auto it = std::find_if(anchors.begin(), anchors.end(), [](const Anchor& x) { return x.name == "'s-Hertogenbosch"; });
            if (it == anchors.end()) anchors.push_back(a);
            else if (north) anchors.insert(it + 1, a);
            else anchors.insert(it, a);
        }
    }
    // controlepunt op een uitloper (Tilburg-, Tiel-lijn, voorbij Utrecht): rechter spoor per rijrichting
    for (End e : {df.origin, df.exit}) {
        if (!branch(e, bm, bf)) continue;
        if (e == AAC && e == df.origin) continue;  // uit Aken: het middelpunt ligt in een wisselcomplex (tak zonder vervolg noordwaarts)
        bool out = e == df.exit;  // naar buiten rijden
        Vec3 d = out ? bf - bm : bm - bf, r;
        int cnt = 0;
        if (rail.rankedTrack(bm, d, 30.0f, branchRank(e), r, &cnt) && cnt >= 2) {
            Anchor a{e == TILBURG ? "(Tilburg-lijn)" : e == TIEL ? "(Tiel-lijn)" : e == ZWN ? "(voorbij Zwolle)" : e == AMFE ? "(Apeldoorn-lijn)" : e == HELMOND ? "(voorbij Helmond)" : e == AKN ? "(voorbij Alkmaar)" : e == UTO ? "(Bunnik-lijn)" : e == BKW ? "(Woerden-lijn)" :
                     e == HLM ? "(Haarlem-lijn)" : e == HRN ? "(Purmerend-lijn)" : e == BVW ? "(Beverwijk-lijn)" : e == DVZ ? "(Amsterdam Zuid-lijn)" : e == LLW ? "(Almere-lijn)" : e == ASZ ? "(voorbij Amsterdam Zuid)" : e == LDN ? "(Haarlem-lijn bij Leiden)" :
                     e == DDZS ? "(Roosendaal-lijn)" : e == SMS ? "(Maastricht-lijn)" : e == HVK ? "(Heuvellandlijn)" : e == LKR ? "(Kerkrade-lijn)" : e == AAC ? "(Aken-lijn)" :
                     e == ARNW ? "(Ede-lijn)" : e == WRD ? "(Deventer-lijn bij Wierden)" : e == RSN ? "(Dordrecht-lijn bij Roosendaal)" : e == GDH ? "(Den Haag-lijn bij Gouda)" : e == GDR ? "(Rotterdam-lijn bij Gouda)" : "(voorbij Utrecht)", r, cnt, true};
            if (out) anchors.push_back(a);
            else anchors.insert(anchors.begin(), a);
        }
    }
    // lijn naar Alkmaar: controlepunten op dubbelspoor zonder station (rechter spoor in de rijrichting), in rijvolgorde
    if (akLine) {
        // left: hier het linker spoor (Muiderpoort - Centraal: vanaf spoor 8 sluit in de spoordata alleen het linker spoor
        // aan, dus rijden de treinen daar links langs elkaar)
        static const struct { const char* name; double x, y; bool left; bool scan = false; } CP[] = {{"(Muiderpoort - Centraal)", 123462, 487575, true},
                                                                              {"(Zaandam - Kogerveld)", 115905, 496489, true},
                                                                              {"(HSL Hollandsch Diep)", RS_VIA[0].x, RS_VIA[0].y, false},
                                                                              // Randstad: rechts rijden afdwingen op lange stukken waar de router
                                                                              // anders het spoor van de tegenrichting neemt (--trafficlog: vastlopers)
                                                                              {"(Tilburg - Tilburg Universiteit)", 132823, 397127, false},
                                                                              {"(Mariahoeve - Voorschoten)", 87099, 457607, false},
                                                                              {"(Voorschoten-zuid)", 88720, 459113, false},
                                                                              {"(Voorschoten - De Vink)", 90528, 461378, false},
                                                                              // Limburg: Weert - Roermond (24 km dubbelspoor zonder station)
                                                                              {"(Weert - Roermond west)", 181541, 361756, false},
                                                                              {"(Weert - Roermond midden)", 187114, 361024, false},
                                                                              {"(Weert - Roermond oost)", 191695, 360202, false},
                                                                              // Arnhem - Nijmegen: tussen Elst en Arnhem Zuid nam de IC 3000 naar Arnhem het spoor van de tegenrichting
                                                                              {"(Elst - Arnhem Zuid)", 187319, 434400, false},
                                                                              // Noord: dubbelspoor zonder station (Zwolle - Meppel - Leeuwarden / Groningen), elke ~5 km,
                                                                              // minstens 2,5 km van een perron (anders reden beide richtingen over hetzelfde spoor: vastlopers)
                                                                              {"(Noord LW-1)", 210168, 507590, false},
                                                                              {"(Noord LW-2)", 212015, 512237, false},
                                                                              {"(Noord LW-3)", 212014, 516821, false},
                                                                              {"(Noord LW-4)", 210156, 525509, false},
                                                                              {"(Noord LW-5)", 208337, 530165, false},
                                                                              {"(Noord LW-6)", 202273, 535743, false},
                                                                              {"(Noord LW-7)", 199508, 539898, false},
                                                                              {"(Noord LW-8)", 195044, 545960, false},
                                                                              {"(Noord LW-9)", 188958, 554874, false},
                                                                              {"(Noord LW-10)", 186559, 559164, false},
                                                                              {"(Noord LW-11)", 183437, 569446, false},
                                                                              {"(Noord LW-12)", 181985, 574228, false},
                                                                              {"(Noord GN-13)", 210723, 508986, false},
                                                                              {"(Noord GN-14)", 212569, 513633, false},
                                                                              {"(Noord GN-15)", 211197, 518090, false},
                                                                              {"(Noord GN-16)", 212023, 524182, false},
                                                                              {"(Noord GN-17)", 217017, 524452, false},
                                                                              {"(Noord GN-18)", 221880, 525398, false},
                                                                              {"(Noord GN-19)", 229121, 530316, false},
                                                                              {"(Noord GN-20)", 230120, 535219, false},
                                                                              {"(Noord GN-21)", 231878, 543889, false},
                                                                              {"(Noord GN-22)", 232873, 548793, false},
                                                                              {"(Noord GN-23)", 233867, 553698, false},
                                                                              {"(Noord GN-24)", 236328, 558507, false},
                                                                              {"(Noord GN-25)", 237722, 563293, false},
                                                                              {"(Noord GN-26)", 238044, 568233, false},
                                                                              {"(Noord GN-27)", 238339, 573175, false},
                                                                              // Woerden - Gouda: dubbelspoor, de IC 1700 naar Enschede reed anders op het spoor van de tegenrichting
                                                                              {"(Woerden - Gouda 1)", 119664, 453380, false},
                                                                              {"(Woerden - Gouda 2)", 118532, 451482, false},
                                                                              {"(Woerden - Gouda 3)", 116967, 449973, false},
                                                                              {"(Woerden - Gouda 4)", 115134, 448756, false},
                                                                              {"(Woerden - Gouda 5)", 113270, 447595, false}};
        for (auto& cp : CP) {
            Vec3 q = rdPoint(cp.x, cp.y);
            float dq = base0.closest(q.x, q.z);
            Vec3 on = base0.pos(dq);
            if (std::hypot(on.x - q.x, on.z - q.z) > 60) continue;  // rit komt hier niet langs
            Vec3 r;
            int cnt = 0;
            Vec3 dd = dirAt(base0, dq);
            if (cp.left) dd = dd * -1.0f;
            bool found = rail.rankedTrack(Vec3(q.x, on.y, q.z), dd, 14.0f, 0, r, &cnt) && cnt >= 2;
            for (float o = 10; cp.scan && !found && o <= 400; o += 10)
                for (float sg : {1.0f, -1.0f}) {
                    float dz = std::clamp(dq + sg * o, 0.0f, base0.length);
                    Vec3 qq = base0.pos(dz);
                    Vec3 d2 = dirAt(base0, dz);
                    if (cp.left) d2 = d2 * -1.0f;
                    if (!found && rail.rankedTrack(qq, d2, 14.0f, 0, r, &cnt) && cnt >= 2) { found = true; dq = dz; }
                }
            if (!found) continue;
            Anchor a{cp.name, r, cnt, true};
            auto it = anchors.begin();
            while (it != anchors.end() && base0.closest(it->p.x, it->p.z) < dq) ++it;
            anchors.insert(it, a);
            diag += std::string(" ") + cp.name + ":" + std::to_string(cnt) + " sporen";
        }
        // vaste spoorpunten (exacte OSM-knoop op het gewenste spoor) voor bepaalde series en rijrichtingen
        // Weert: IC's naar Roermond via het zuidelijke spoor langs de Sprinter op 3a, pas daarna de overloopwissel naar 3b
        static const struct { const char* name; double x, y; const char* series; bool north; } XP[] = {
            {"(Weert langs 3a)", 176661, 362220, "2700 3900", false},
            // Heerlen (vanuit Landgraaf): Drielandentrein naar Maastricht over spoor 4, de Heuvellandlijntrein over spoor 3
            // (punten midden op de spoorlijnen langs die perronranden; de perronvlakken 3/4/5 overlappen in de data)
            {"(Heerlen spoor 4)", 196477.3, 322477.8, "18900", true},
            {"(Heerlen spoor 3)", 196472.1, 322475.0, "32000", true},
            // Herzogenrath: uit Aken via de westelijke sporen naar de aftakking Heerlen
            {"(Herzogenrath west)", 204745, 320363, "18900", true},
            // Sittard: de perronvlakken 2a/2b liggen met hun midden dichter bij spoor 3 dan bij spoor 2, dus het
            // perronspoor zelf kiezen (punten op de spoorlijnen langs de perronranden, gemeten in de wereld)
            {"(Sittard spoor 2b)", 188187.8, 335002.4, "2700 3900", true},
            {"(Sittard - Susteren oost)", 187994.5, 337400.9, "2700 3900", true},
            {"(Sittard spoor 2a)", 188078.8, 334700.9, "32400", true},
            // Groningen Europapark: de perronvlakken 2 en 3 overlappen (zelfde midden); naar Groningen 4-7 alleen via het
            // spoor langs perron 3/4 (vanaf 1/2 alleen Groningen 2/3). Punt op dat spoor midden langs perron 3.
            {"(Groningen Europapark spoor 3)", 235028.4, 580478.4, "500 700 6100", true}};
        for (auto& xp : XP) {
            if (north != xp.north || !strstr(xp.series, df.number)) continue;
            Vec3 q = rdPoint(xp.x, xp.y);
            float dq = base0.closest(q.x, q.z);
            Vec3 on = base0.pos(dq);
            if (std::hypot(on.x - q.x, on.z - q.z) > 60) continue;
            float bd = 2.5f;
            Vec3 r;
            for (const RailLine& rl : world.rails)
                for (const RailPoint& rp : rl.pts) {
                    float dd2 = std::hypot(rp.x - q.x, rp.z - q.z);
                    if (dd2 < bd) { bd = dd2; r = Vec3(rp.x, rp.y, rp.z); }
                }
            if (bd >= 2.5f) { diag += std::string(" (") + xp.name + ": geen spoorpunt)"; continue; }
            Anchor a{xp.name, r, 2, true};
            auto it = anchors.begin();
            while (it != anchors.end() && base0.closest(it->p.x, it->p.z) < dq) ++it;
            anchors.insert(it, a);
            diag += std::string(" ") + xp.name;
        }
    }
    // ---- definitieve route ----
    // eind- en beginpunten op een uitloper: het rechter spoor voor deze rijrichting
    auto farPt = [&](End e, Vec3& out) {
        if (!branch(e, bm, bf)) return false;
        Vec3 d = e == df.exit ? bf - bm : bm - bf;
        out = bf;
        rail.rankedTrack(bf, d, 30.0f, branchRank(e), out);
        return true;
    };
    auto assemble = [&]() {
        std::vector<Vec3> f;
        Vec3 q;
        if (df.origin == EAST) f = {csE, csStop, csW};
        else if (farPt(df.origin, q)) f.push_back(q);
        for (auto& a : anchors) if (a.fixed) f.push_back(a.p);
        if (df.exit == EAST) for (Vec3 c : {csW, csStop, csE}) f.push_back(c);
        else if (farPt(df.exit, q)) f.push_back(q);
        return f;
    };
    std::vector<Vec3> fixed = assemble();
    Vec3 dir;
    if (df.origin == EAST) dir = csW - csE;
    else {
        float d = base0.closest(fixed[0].x, fixed[0].z);
        dir = dirAt(base0, d + 15);
    }
    std::vector<std::pair<Vec3, float>> protect{{csStop, YARD_ZONE}, {dbC, 120.0f}, {boxC, 600.0f}, {utC, 1300.0f}};
    if (df.origin == TIEL || df.exit == TIEL) protect.push_back({gdmC, 700.0f});  // aftakking: de router kiest de wissels zelf
    if (zwLine) { protect.push_back({amfC, 1100.0f}); protect.push_back({zwC, 1100.0f}); }  // grote emplacementen
    if (kpLine || hzLine || ozLine) protect.push_back({zwC, 1100.0f});
    if (hzLine) { Vec3 c; if (stationPt("Lelystad Centrum", c)) protect.push_back({c, 900.0f}); }
    // lijn naar Alkmaar: emplacementen en knooppunten (de router kiest daar de wissels zelf)
    std::vector<std::pair<Vec3, float>> akYards;
    if (akLine) {
        const std::pair<const char*, float> AKY[] = {{"Amsterdam Centraal", 1300.0f}, {"Amsterdam Sloterdijk", 900.0f}, {"Duivendrecht", 800.0f},
                                                     {"Amsterdam Amstel", 500.0f}, {"Zaandam", 700.0f}, {"Uitgeest", 600.0f}, {"Alkmaar", 900.0f},
                                                     {"Breukelen", 500.0f}, {"Amsterdam Muiderpoort", 500.0f},
                                                     {"Rotterdam Centraal", 1300.0f}, {"Den Haag Centraal", 1000.0f}, {"Den Haag HS", 600.0f},
                                                     {"Leiden Centraal", 900.0f}, {"Dordrecht", 900.0f}, {"Breda", 800.0f}, {"Tilburg", 600.0f},
                                                     {"Schiphol Airport", 900.0f}, {"Den Haag Laan van NOI", 500.0f}, {"Amsterdam Zuid", 700.0f},
                                                     {"Rotterdam Blaak", 400.0f},
                                                     {"Venlo", 900.0f}, {"Roermond", 700.0f}, {"Sittard", 700.0f}, {"Heerlen", 700.0f}, {"Nijmegen", 900.0f},
                                                     {"Weert", 500.0f}, {"Blerick", 500.0f}, {"Landgraaf", 400.0f},
                                                     {"Deventer", 800.0f}, {"Zutphen", 700.0f}, {"Arnhem Centraal", 1000.0f}, {"Roosendaal", 900.0f},
                                                     {"Vlissingen", 400.0f}, {"Almelo", 700.0f}, {"Hengelo", 600.0f}, {"Enschede", 700.0f}};
        for (auto& y : AKY) { Vec3 c; if (stationPt(y.first, c)) { protect.push_back({c, y.second}); akYards.push_back({c, y.second}); } }
    }
    float extEnd = isTerm(df.exit) ? 160.0f : 6000.0f;
    TrackPath main;
    // onbereikbaar vast punt (bijv. ontbrekende overloopwissel in de OSM-data): dat station terugvallen op rechts rijden
    for (int attempt = 0; attempt < 30; attempt++) {
        std::vector<bool> rq(fixed.size(), true);
        TrackPath t;
        size_t bad = rail.firstUnreachable(fixed, dir.x, dir.z);  // eerste onbereikbare vaste punt (0 = route lukt)
        if (bad == 0) break;
        if (getenv("OV_ROUTEDIAG")) {
            char b[160];
            snprintf(b, sizeof b, " {onbereikbaar %zu/%zu: RD %.0f,%.0f -> %.0f,%.0f}", bad, fixed.size(), rdX(fixed[bad - 1].x), rdY(fixed[bad - 1].z), rdX(fixed[bad].x), rdY(fixed[bad].z));
            diag += b;
            if (attempt == 0) {  // aankomstrichting bij het laatste bereikbare vaste punt (en het pad ervoor, in RD)
                std::vector<Vec3> pre(fixed.begin(), fixed.begin() + bad);
                std::vector<bool> rq2(pre.size(), true);
                TrackPath t2;
                if (pre.size() >= 2 && rail.routeSmart(pre, rq2, dir.x, dir.z, t2, 0)) {
                    for (float q = std::max(0.0f, t2.length - 3000); q <= t2.length; q += 250) {
                        Vec3 v = t2.pos(q);
                        snprintf(b, sizeof b, " <%.0f: %.0f,%.0f>", q, rdX(v.x), rdY(v.z));
                        diag += b;
                    }
                }
                for (size_t f = 0; f < fixed.size(); f++) { snprintf(b, sizeof b, " [vast %zu: %.0f,%.0f]", f, rdX(fixed[f].x), rdY(fixed[f].z)); diag += b; }
                if (pre.size() >= 2 && t2.length > 10) {
                    Vec3 a = t2.pos(t2.length), ad = a - t2.pos(t2.length - 10);
                    float s0 = base0.closest(a.x, a.z);
                    for (float q = 50; s0 + q < base0.length; q += 50) {
                        Vec3 g = base0.pos(s0 + q);
                        if (rail.firstUnreachable({a, g}, ad.x, ad.z) != 0) {
                            snprintf(b, sizeof b, " [vanaf het laatste punt: base0 +%.0f m (%.0f,%.0f) niet bereikbaar; base0 lengte %.0f, s0 %.0f]", q, rdX(g.x), rdY(g.z), base0.length, s0);
                            diag += b;
                            break;
                        }
                    }
                    if (getenv("OV_ROUTEDIAG2")) {  // vaste testpunten (spelcoordinaten x z), los gezocht vanaf het laatste punt
                        float tx, tz; const char* e = getenv("OV_ROUTEDIAG2");
                        int nread;
                        while (sscanf(e, "%f %f%n", &tx, &tz, &nread) == 2) {
                            e += nread;
                            Vec3 g(tx, world.heightAt(tx, tz), tz);
                            size_t r1 = rail.firstUnreachable({a, g}, ad.x, ad.z), r2 = rail.firstUnreachable({a, g}, -ad.x, -ad.z);
                            snprintf(b, sizeof b, " [test %.0f,%.0f: vooruit %s, achteruit %s]", tx, tz, r1 ? "NEE" : "ja", r2 ? "NEE" : "ja");
                            diag += b;
                        }
                    }
                }
            }
        }
        bool fixedIt = false;
        Anchor* hit = nullptr;
        for (size_t bi : {bad, bad - 1})
            for (auto& a : anchors)
                if (!hit && a.fixed && std::hypot(a.p.x - fixed[bi].x, a.p.z - fixed[bi].z) < 0.1f) hit = &a;
        for (Anchor* ap : {hit})
            if (ap) {
                Anchor& a = *ap;
                Vec3 c = a.p;
                float d = base0.closest(c.x, c.z);
                Vec3 r;
                if (a.count == -1 && rail.rankedTrack(base0.pos(d), dirAt(base0, d), 30.0f, rank, r, &a.count)) {
                    diag += " (" + a.name + ": spoor niet bereikbaar, rechts rijden)";
                    a.p = r;
                } else {
                    diag += " (" + a.name + ": geen vast spoor)";
                    a.fixed = false;
                    a.p = base0.pos(d);
                }
                fixedIt = true;
                break;
            }
        if (!fixedIt) break;
        // vaste punten opnieuw samenstellen
        fixed = assemble();
    }
    if (!smartRoute(rail, fixed, dir, rank, extEnd, protect, main)) {
        err = "Geen route " + std::string(df.number) + " naar " + df.dest + ": vast punt";
        for (size_t n = 2; n <= fixed.size(); n++) {
            std::vector<Vec3> pre(fixed.begin(), fixed.begin() + n);
            std::vector<bool> rq(n, true);
            TrackPath t;
            if (!rail.routeSmart(pre, rq, dir.x, dir.z, t, 0)) {
                err += " " + std::to_string(n - 1) + " van " + std::to_string(fixed.size()) + " onbereikbaar";
                for (size_t q : {n - 2, n - 1})
                    for (auto& a : anchors)
                        if (a.fixed && std::hypot(a.p.x - fixed[q].x, a.p.z - fixed[q].z) < 0.1f) { err += std::string(q == n - 1 ? " -> " : " (van ") + a.name; break; }
                err += ")";
                break;
            }
        }
        for (auto& a : anchors) err += " [" + a.name + " " + std::to_string((int)a.p.x) + "," + std::to_string((int)a.p.z) + " sporen " + std::to_string(a.count) + "]";
        return false;
    }
    // ---- aanloop vóór het eerste vaste punt ----
    if (df.origin == EAST) {
        TrackPath ap;
        std::vector<bool> req{true, true};
        Vec3 farPt = csPoint(df.csTrack, 300);
        if (rail.routeSmart({csE, farPt}, req, farPt.x - csE.x, farPt.z - csE.z, ap, 4000) && ap.pts.size() >= 2) main = concat(reversed(ap), main);
    } else {
        Vec3 a0 = main.pos(0), a1 = main.pos(30);
        Vec3 away = a0 - a1;
        Vec3 farPt = a0 + normalize(away) * 40.0f;
        TrackPath ap;
        std::vector<bool> req{true, true};
        float len = isTerm(df.origin) ? 170.0f : 6000.0f;
        if (rail.routeSmart({a0, farPt}, req, away.x, away.z, ap, len) && ap.pts.size() >= 2) {
            if (!isTerm(df.origin)) {
                // rechts rijden t.o.v. de echte rijrichting (tegengesteld aan de bouwrichting)
                std::vector<Vec3> pts{a0};
                std::vector<bool> rq{true};
                for (float d = 200; d < ap.length - 30; d += 200) {
                    Vec3 r, dd = dirAt(ap, d), q = ap.pos(d);
                    bool skip = false;
                    for (auto& pr : protect) if (std::hypot(q.x - pr.first.x, q.z - pr.first.z) < pr.second) skip = true;
                    if (!skip && rail.rankedTrack(q, Vec3(-dd.x, 0, -dd.z), 30.0f, rank, r)) { pts.push_back(r); rq.push_back(false); }
                }
                TrackPath ap2;
                if (pts.size() >= 2 && rail.routeSmart(pts, rq, away.x, away.z, ap2, len)) ap = ap2;
            }
            main = concat(reversed(ap), main);
        }
    }
    extrapolate(main, !isTerm(df.origin), !isTerm(df.exit));
    p.path = main;
    p.samples.clear();
    for (float d = 0; d <= main.length; d += SAMPLE) p.samples.push_back(main.pos(d));

    // ---- haltes: perron naast ons spoor (OSM-perronvlak "Spoor N" waarvan het midden het dichtst bij ons spoor ligt) ----
    auto platformOf = [&](Vec3 a, int& track, float& dStop) {
        track = 0;
        float bd = 11.0f;
        dStop = main.closest(a.x, a.z);
        for (const OsmPlatform& op : world.platforms) {
            if (op.pts.size() < 3) continue;
            float cx = 0, cz = 0;
            for (auto& q : op.pts) { cx += q.first; cz += q.second; }
            cx /= op.pts.size(); cz /= op.pts.size();
            if (std::hypot(cx - a.x, cz - a.z) > 300) continue;
            float dc = main.closest(cx, cz);
            Vec3 q = main.pos(dc);
            if (akLine && std::fabs(q.y - (op.height - 0.8f)) > 4.0f) continue;  // perron op een ander niveau
            float dist = std::hypot(cx - q.x, cz - q.z);
            if (dist < bd) {
                bd = dist;
                // "Spoor 3", "Spoor 3a", "3b" ...: eerste getal
                const char* s = op.name.c_str();
                while (*s && (*s < '0' || *s > '9')) s++;
                track = atoi(s);
                dStop = dc;
            }
        }
    };
    p.stops.clear();
    char buf[512];
    for (const StopDef& s : df.stops) {
        StopTime t;
        t.station = s.station;
        t.stop = s.stop;
        if (t.station == CS) {
            t.track = df.csTrack;
            t.d = main.closest(csStop.x, csStop.z);
        } else {
            const Anchor& a = *std::find_if(anchors.begin(), anchors.end(), [&](const Anchor& x) { return x.name == s.station; });
            float dS;
            platformOf(a.p, t.track, dS);
            if (!s.stop) platformOf(main.pos(main.closest(a.p.x, a.p.z)), t.track, dS);
            t.d = s.stop ? dS : main.closest(a.p.x, a.p.z);
            if (s.track && a.count == -1) t.track = atoi(s.track);  // echt spoor uit de dienstregeling
            if (s.track && s.track[0] == '~' && s.track[1]) t.track = atoi(s.track + 1);  // getoond spoor bij een halte zonder vast spoor
            snprintf(buf, sizeof(buf), " %s:%d(%d sporen)", s.station, t.track, a.count);
            diag += buf;
            // Weert: de kerende Sprinter op 3a met de kop vóór de wissel waar het doorgaande spoor (IC's naar 3b) aansluit
            // (gemeten: de paden komen vanaf RD x 177010 binnen 3 m van elkaar)
            if (df.exit == WEERT && s.station == std::string("Weert")) {
                Vec3 sw = rdPoint(177000.0, 362197.7);
                float lim = main.closest(sw.x, sw.z) - p.rs->totalLength() * 0.5f - 5.0f;
                if (t.d > lim) t.d = lim;
            }
            if (isTerm(df.exit) && s.station == std::string(termName(df.exit))) {
                p.terminal = main.pos(t.d);
                p.terminalDir = main.pos(t.d) - main.pos(std::max(0.0f, t.d - 10.0f));
            }
        }
        p.stops.push_back(t);
    }
    for (size_t k = 1; k < p.stops.size(); k++)
        if (p.stops[k].d <= p.stops[k - 1].d) {
            err = "Haltevolgorde klopt niet (" + std::string(df.number) + " naar " + df.dest + "):";
            for (const StopTime& t : p.stops) err += " " + t.station + "=" + std::to_string((int)t.d);
            err += " pad " + std::to_string((int)main.length) + " m;" + diag;
            return false;
        }
    // snelheidsbeperkingen: emplacementen 80 km/u; aftakking Boxtel 80 km/u voor treinen van/naar Tilburg
    p.zones.clear();
    std::vector<Vec3> yards{csStop, dbC, utC};
    if (zwLine) { yards.push_back(amfC); yards.push_back(zwC); }
    if (kpLine || hzLine || ozLine) yards.push_back(zwC);
    for (Vec3 c : yards) {
        float d = main.closest(c.x, c.z);
        float zone = c.x == utC.x && c.z == utC.z ? 1300.0f : YARD_ZONE;  // Utrecht: groot emplacement
        if (std::hypot(main.pos(d).x - c.x, main.pos(d).z - c.z) < 200) p.zones.push_back({d - zone, d + zone, 22.2f});
    }
    // lijn naar Alkmaar: 80 km/u op de grote emplacementen (Amsterdam Centraal, Alkmaar), 100 km/u bij de knooppunten
    for (auto& y : akYards) {
        float d = main.closest(y.first.x, y.first.z);
        if (std::hypot(main.pos(d).x - y.first.x, main.pos(d).z - y.first.z) < 250)
            p.zones.push_back({d - y.second * 0.8f, d + y.second * 0.8f, y.second >= 900.0f ? 22.2f : 27.8f});
    }
    if (toTilburg) {
        float d = main.closest(boxC.x, boxC.z);
        p.zones.push_back({d - 450, d + 450, 22.2f});
    }
    if (df.origin == TIEL || df.exit == TIEL) {  // aftakking Geldermalsen
        float d = main.closest(gdmC.x, gdmC.z);
        p.zones.push_back({d - 500, d + 500, 22.2f});
    }
    p.lineMax = LINE_MAX;
    {
        Vec3 h0 = rdPoint(RS_HSL_FAST[0][0], RS_HSL_FAST[0][1]), h1 = rdPoint(RS_HSL_FAST[1][0], RS_HSL_FAST[1][1]), hv = rdPoint(RS_VIA[0].x, RS_VIA[0].y);
        float dv = main.closest(hv.x, hv.z);
        if (std::hypot(main.pos(dv).x - hv.x, main.pos(dv).z - hv.z) < 60) {
            float da = main.closest(h0.x, h0.z), db = main.closest(h1.x, h1.z);
            if (da > db) std::swap(da, db);
            p.lineMax = std::min(p.rs->vmax, 55.6f);
            p.zones.push_back({-1e6f, da, LINE_MAX});
            p.zones.push_back({db, 1e7f, LINE_MAX});
        }
    }
    std::sort(p.zones.begin(), p.zones.end(), [](const SpeedZone& a, const SpeedZone& b) { return a.d0 < b.d0; });
    snprintf(buf, sizeof(buf), "%s %s naar %s (%s, CS spoor %d): pad %.0f m\n   sporen:", p.rs->product.c_str(), df.number, df.dest,
             p.rs->typeName.c_str(), df.csTrack, main.length);
    p.info = buf + diag + "\n";
    // diagnose: per 500 m welk spoor (0 = meest rechts in de rijrichting, binnen 14 m) - '.' = enkel spoor
    if (verbose) {
        std::string lane = "   rijstrook per 500 m: ";
        for (float d = 0; d < main.length; d += 500) {
            Vec3 q = main.pos(d), dd = dirAt(main, d);
            float dl = std::hypot(dd.x, dd.z);
            if (dl < 1e-3f) { lane += '?'; continue; }
            float rx = -dd.z / dl, rz = dd.x / dl;
            int right = 0, total = 0;
            for (const RailLine& rl : world.rails) {
                if (rl.pts.size() < 2) continue;
                float bestLat = 1e9f;
                for (size_t k = 0; k + 1 < rl.pts.size(); k++) {
                    float ax = rl.pts[k].x - q.x, az = rl.pts[k].z - q.z;
                    float along = (ax * dd.x + az * dd.z) / dl;
                    if (std::fabs(along) > 30) continue;
                    float lat = ax * rx + az * rz;
                    if (std::fabs(lat) < std::fabs(bestLat)) bestLat = lat;
                }
                if (std::fabs(bestLat) < 14.0f) { total++; if (bestLat > 1.2f) right++; }
            }
            lane += total <= 1 ? '.' : (char)('0' + std::min(9, right));
        }
        p.info += lane + "\n";
        if (getenv("OV_ROUTEDIAG")) printf("ROUTE %s naar %s:%s\n", df.number, df.dest, diag.c_str());
        if (const char* pa = getenv("OV_PATHAT")) {  // test: padpunten rond een RD-plek wegschrijven ("rdx rdy r bestand")
            double PX = 0, PY = 0, PR = 0;
            char fn[260] = {0};
            if (sscanf(pa, "%lf %lf %lf %259s", &PX, &PY, &PR, fn) == 4)
                if (FILE* o = fopen(fn, "a")) {
                    fprintf(o, "T %s %s", df.number, df.dest);
                    for (float d = 0; d < main.length; d += 10) {
                        Vec3 q = main.pos(d);
                        if (std::hypot(rdX(q.x) - PX, rdY(q.z) - PY) < PR) fprintf(o, " %.0f %.1f %.1f", d, rdX(q.x), rdY(q.z));
                    }
                    fprintf(o, "\n");
                    fclose(o);
                }
        }
    }
    return true;
}

// ============================ tijden ============================
// Tijden uit de dienstregeling; per baanvak (tussen twee stops) wordt de kruissnelheid zo gekozen dat de trein
// precies op tijd aankomt (met 3% marge), nooit sneller dan de baanvaksnelheid (140 km/u) of het materieel.
void Traffic::timetable(Pattern& p, std::string& log) {
    const Def& df = p.def;
    const RollingStock& rs = *p.rs;
    float half = rs.totalLength() / 2;
    char buf[256];
    std::vector<StopTime>& S = p.stops;
    for (size_t k = 0; k < S.size(); k++) {
        S[k].arr = df.stops[k].arr < 0 ? -1 : df.stops[k].arr * 60.0;
        S[k].dep = df.stops[k].dep < 0 ? -1 : df.stops[k].dep * 60.0;
        S[k].vcruise = p.lineMax;
    }
    // eerste halte
    int first = 0;
    if (S[0].arr < 0) S[0].arr = S[0].dep - (isTerm(df.origin) ? 0 : (S[0].station == CS || S[0].station == "'s-Hertogenbosch") ? 120 : 40);
    p.entrySpeed = std::min(rs.vmax, LINE_MAX);
    if (!isTerm(df.origin)) p.entryRel = S[0].arr - simulate(rs, p.zones, half, half + 1, S[0].d, p.entrySpeed, true, p.lineMax).t;
    else p.entryRel = S[0].dep - 300;
    // baanvakken
    int a = first;
    while (a < (int)S.size() - 1) {
        int b = a + 1;
        while (b < (int)S.size() - 1 && !S[b].stop) b++;
        std::vector<float> marks;
        for (int k = a + 1; k < b; k++) marks.push_back(S[k].d);
        std::vector<double> mt;
        double tmin = simulate(rs, p.zones, half, S[a].d, S[b].d, 0, S[b].stop, p.lineMax, marks, &mt).t;
        double budget = -1;
        if (S[b].arr >= 0) budget = S[b].arr - S[a].dep;
        else if (S[b].dep >= 0 && b < (int)S.size() - 1 && S[b].station != CS) budget = S[b].dep - 25 - S[a].dep;
        float vc = p.lineMax;
        const float MARGIN = 0.92f;  // speling: de trein rijdt iets sneller en wacht dan kort op de vertrektijd
        // Intercity's op de lijn naar Alkmaar rijden door en wachten de speling op het station uit (anders worden ze tussen
        // Abcoude en Amsterdam Amstel ingehaald door het moment waarop de Sprinter voor ze op hetzelfde spoor komt)
        // (Noord-IC's alleen ten noorden van Zwolle: zuidelijker rijden ze mee in de dienstregeling van de lijn naar Utrecht,
        // anders lopen ze bij Utrecht Overvecht in op de Sprinter 5600)
        bool fullSpeed = rs.product == "Intercity" && (akEnd(df.origin) || akEnd(df.exit));
        if (fullSpeed && (df.origin >= GRONINGEN || df.exit >= GRONINGEN) && !(df.origin >= GRONINGEN && df.exit >= GRONINGEN)) {
            int kz = -1;
            for (int k = 0; k < (int)S.size(); k++)
                if (S[k].station == "Zwolle") kz = k;
            if (kz >= 0) fullSpeed = df.exit >= GRONINGEN ? a >= kz : b <= kz;
        }
        if (budget > 0 && tmin < budget * MARGIN && !fullSpeed) {
            float lo = 16.7f, hi = p.lineMax;  // niet langzamer dan 60 km/u kruisen: dan liever even wachten
            for (int it = 0; it < 22; it++) {
                float m = (lo + hi) / 2;
                if (simulate(rs, p.zones, half, S[a].d, S[b].d, 0, S[b].stop, m).t > budget * MARGIN) lo = m; else hi = m;
            }
            vc = hi;
        }
        double t = simulate(rs, p.zones, half, S[a].d, S[b].d, 0, S[b].stop, vc, marks, &mt).t;
        for (int k = a + 1; k <= b; k++) S[k].vcruise = vc;
        for (int k = a + 1; k < b; k++) S[k].arr = S[k].dep = S[a].dep + mt[k - a - 1];
        if (S[b].arr < 0) S[b].arr = S[b].dep >= 0 && S[b].station != CS && budget > 0 ? std::max(S[a].dep + t, S[b].dep - 25) : std::ceil((S[a].dep + t * 1.03) / 30) * 30;
        if (S[b].dep < 0) S[b].dep = S[b].arr + (S[b].stop && b < (int)S.size() - 1 ? 30 : 0);
        snprintf(buf, sizeof(buf), "    %-20s -> %-20s %5.1f km  min %4.1f min, gepland %4.1f min -> %3.0f km/u%s\n", S[a].station.c_str(), S[b].station.c_str(),
                 (S[b].d - S[a].d) / 1000, tmin / 60, (S[b].arr - S[a].dep) / 60, vc * 3.6f, budget > 0 && tmin > budget ? "  TE LAAT" : "");
        log += buf;
        a = b;
    }
    for (const StopTime& s : S) {
        auto mm = [](double t) { return t < 0 ? std::string("  -  ") : std::to_string((int)std::floor(t / 60)) + ":" + (((int)t % 60) < 10 ? "0" : "") + std::to_string((int)t % 60); };
        snprintf(buf, sizeof(buf), "    %-20s spoor %d  aank %7s  vertr %7s  %s\n", s.station.c_str(), s.track, mm(s.arr).c_str(), mm(s.dep).c_str(),
                 s.stop ? "stopt" : "rijdt door");
        log += buf;
    }
}

bool Traffic::setup(const World& world, const Railways& rail, const Stations& st, SignAtlas& atlas, std::string& err) {
    prepare(atlas);
    return build(world, rail, st, err, "", "");
}

void Traffic::prepare(SignAtlas& atlas) {
    stock_.emplace_back(makeFlirt());
    stock_.emplace_back(makeVirm());
    stock_.emplace_back(makeIcng());  // 2
    stock_.emplace_back(makeSng());   // 3
    stock_.emplace_back(makeSlt());   // 4
    stock_.emplace_back(makeIcm());   // 5
    stock_.emplace_back(makeDdz());   // 6
    stock_.emplace_back(makeGtw());   // 7: Arriva Limburg GTW (Spurt)
    stock_.emplace_back(makeFlirtArriva());  // 8: Arriva Limburg FLIRT
    stock_.emplace_back(makeFlirtKeolis());  // 9: Keolis (Blauwnet) FLIRT
    stock_.emplace_back(makeGtwVechtdal(false));  // 10: GTW Vechtdallijnen (blauwnet), stoptrein
    stock_.emplace_back(makeGtwVechtdal(true));   // 11: GTW Vechtdallijnen (blauwnet), sneltrein
    stock_.emplace_back(makeGtwSnel());           // 12: Arriva GTW, sneltrein (Groningen - Leeuwarden)
    // Dienstregeling 2026 (OV in Nederland Wiki; 's-Hertogenbosch - Utrecht uit de GTFS van OVapi, november 2026), vertrektijden
    // per station. Minuten na het begin van het halfuur (de rit een halfuur later rijdt 30 minuten later; tijden > 30 lopen
    // door in het volgende halfuur). -1 = uitrekenen uit de rijtijd. Sporen in Den Bosch en Utrecht zoals in de GTFS.
    // Materieel: Intercity's VIRM, IC 1100 ICNG, IC 3000 DDZ; IC 500/600/1700 ICMm; Sprinters in Brabant (6400, 6500) FLIRT, 5600/4800/8800/6900 SNG,
    // 7300/4000 SLT.
    // Utrecht: de IC 3500 naar Dordrecht (via Woerden/Gouda) vertrekt van spoor 8 - in de spoordata sluiten alleen 8/9/11/12
    // en 20/21 aan op de lijn naar Woerden (in werkelijkheid spoor 7). De 3500 naar Venlo komt van de kant van Amsterdam
    // binnen en vertrekt, zoals in de GTFS, van spoor 18.
    const char *ES = "Eindhoven Strijp-S", *BE = "Best", *BX = "Boxtel", *VU = "Vught", *DB = "'s-Hertogenbosch";
    const char *ZB = "Zaltbommel", *GM = "Geldermalsen", *CL = "Culemborg", *HC = "Houten Castellum", *HT = "Houten",
               *UL = "Utrecht Lunetten", *UV = "Utrecht Vaartsche Rijn", *UT = "Utrecht Centraal";
    const char *HBV = "Helmond Brandevoort", *HTH = "Helmond 't Hout", *HM = "Helmond", *HBW = "Helmond Brouwhuis";
    const char *UO = "Utrecht Overvecht", *BH = "Bilthoven", *DD = "Den Dolder", *AMF = "Amersfoort Centraal", *AS = "Amersfoort Schothorst",
               *AV = "Amersfoort Vathorst", *NK = "Nijkerk", *PT = "Putten", *EM = "Ermelo", *HD = "Harderwijk", *NS = "Nunspeet",
               *TH = "'t Harde", *WZ = "Wezep", *ZL = "Zwolle";
    // Intercity's Utrecht - Amersfoort - Zwolle: alle tussenstations zonder te stoppen
    // doorkomen langs dezelfde sporen als de Sprinter in die richting (dubbelspoor; anders blijft de route op het linker spoor hangen)
    auto icZw = [&](double utA, double utD, const char* utT, double amA, double amD, double zlA, double zlD, const char* zlT) {
        return std::vector<StopDef>{{UT, true, utA, utD, utT}, {UO, false, -1, -1, "1"}, {BH, false, -1, -1, "2"}, {DD, false, -1, -1, "2"},
                                    {AMF, true, amA, amD, "2"}, {AS, false, -1, -1, "3"}, {AV, false, -1, -1, "3"}, {NK, false, -1, -1, "2"},
                                    {PT, false, -1, -1, "1"}, {EM, false, -1, -1, "1"}, {HD, false, -1, -1, "1"}, {NS, false, -1, -1, "1"},
                                    {TH, false, -1, -1, "2"}, {WZ, false, -1, -1, "1"}, {ZL, true, zlA, zlD, zlT}};
    };
    auto icZwSouth = [&](double zlA, double zlD, double amA, double amD, double utA, double utD, const char* utT) {
        return std::vector<StopDef>{{ZL, true, zlA, zlD, "5"}, {WZ, false, -1, -1, "2"}, {TH, false, -1, -1, "1"}, {NS, false, -1, -1, "2"},
                                    {HD, false, -1, -1, "2"}, {EM, false, -1, -1, "2"}, {PT, false, -1, -1, "2"}, {NK, false, -1, -1, "1"},
                                    {AV, false, -1, -1, "1"}, {AS, false, -1, -1, "1"}, {AMF, true, amA, amD, "6"}, {DD, false, -1, -1, "1"},
                                    {BH, false, -1, -1, "1"}, {UO, false, -1, -1, "3"}, {UT, true, utA, utD, utT}};
    };
    // Amsterdam Centraal: Sprinters richting Utrecht van 8b (in de GTFS 2b; dat perron ontbreekt in de OSM-data)
    // Amsterdam Sloterdijk noordwaarts: spoor 3 (in de GTFS soms 4; in de spoordata komt de route vanaf 4 niet in Zaandam)
    // Intercity's tussen 's-Hertogenbosch en Utrecht: alle tussenstations zonder te stoppen
    auto icNorth = [&](double dbArr, double dbDep, double utArr, double utDep, const char* utTrack = "7") {
        // doorkomen langs de doorgaande sporen: Zaltbommel 1/2, Culemborg 1/2 (Geldermalsen: rechts rijden, niet langs de
        // perronsporen 3/6 waar de Sprinters 6 minuten staan)
        return std::vector<StopDef>{{DB, true, dbArr, dbDep, "3a"}, {ZB, false, -1, -1, "1"}, {GM, false, -1, -1}, {CL, false, -1, -1, "1"},
                                    {HC, false, -1, -1}, {HT, false, -1, -1}, {UL, false, -1, -1}, {UV, false, -1, -1},
                                    {UT, true, utArr, utDep, utTrack}};
    };
    auto icSouth = [&](double utArr, double utDep, double dbArr, double dbDep, const char* utTrack = "18") {
        return std::vector<StopDef>{{UT, true, utArr, utDep, utTrack}, {UV, false, -1, -1}, {UL, false, -1, -1}, {HT, false, -1, -1},
                                    {HC, false, -1, -1}, {CL, false, -1, -1, "2"}, {GM, false, -1, -1}, {ZB, false, -1, -1, "2"},
                                    {DB, true, dbArr, dbDep, "6a"}};
    };
    auto cat = [](std::vector<StopDef> a, const std::vector<StopDef>& b) { a.insert(a.end(), b.begin(), b.end()); return a; };
    // ---- lijn Utrecht - Amsterdam - Zaandam - Alkmaar (GTFS november 2026) ----
    const char *UZ = "Utrecht Zuilen", *MS = "Maarssen", *BKN = "Breukelen", *AC = "Abcoude", *AHD = "Amsterdam Holendrecht",
               *ABA = "Amsterdam Bijlmer ArenA", *DVD = "Duivendrecht", *ASA = "Amsterdam Amstel", *ASM = "Amsterdam Muiderpoort",
               *ASDC = "Amsterdam Centraal", *ASS = "Amsterdam Sloterdijk", *ZD = "Zaandam", *KZD = "Koog aan de Zaan",
               *ZZS = "Zaandijk Zaanse Schans", *WM = "Wormerveer", *KMA = "Krommenie-Assendelft", *UTG = "Uitgeest", *CAS = "Castricum",
               *HLO = "Heiloo", *AMR = "Alkmaar";
    static const char* LINE_AK[] = {"Utrecht Centraal", "Utrecht Zuilen", "Maarssen", "Breukelen", "Abcoude", "Amsterdam Holendrecht",
                                    "Amsterdam Bijlmer ArenA", "Duivendrecht", "Amsterdam Amstel", "Amsterdam Muiderpoort", "Amsterdam Centraal",
                                    "Amsterdam Sloterdijk", "Zaandam", "Koog aan de Zaan", "Zaandijk Zaanse Schans", "Wormerveer",
                                    "Krommenie-Assendelft", "Uitgeest", "Castricum", "Heiloo", "Alkmaar"};
    // tussen twee opeenvolgende haltes op deze lijn de stations ertussen invoegen (doorkomst, rechts rijden)
    auto akFill = [&](const std::vector<StopDef>& in) {
        auto idx = [&](const char* n) {
            for (int k = 0; k < (int)(sizeof(LINE_AK) / sizeof(LINE_AK[0])); k++) if (std::string(LINE_AK[k]) == n) return k;
            return -1;
        };
        std::vector<StopDef> out;
        for (size_t k = 0; k < in.size(); k++) {
            if (k > 0) {
                int a = idx(in[k - 1].station), b = idx(in[k].station);
                if (a >= 0 && b >= 0) {
                    int st = b > a ? 1 : -1;
                    for (int m = a + st; m != b; m += st) {
                        // doorkomst langs de sporen van de Sprinter in die richting (dubbelspoor langs het perron; anders kan
                        // de route kilometers op het spoor van de tegenrichting blijven). Utrecht Zuilen - Abcoude: viersporig,
                        // de Sprinters langs het eiland in het midden, doorgaande treinen buitenom (rechts rijden, geen vast spoor)
                        static const struct { const char* st; const char *n, *s; } PASS[] = {
                            {"Amsterdam Muiderpoort", "8", "9"}, {"Koog aan de Zaan", "1", "2"},
                            {"Zaandijk Zaanse Schans", "1", "2"}, {"Wormerveer", "2", "3"}, {"Krommenie-Assendelft", "1", "2"},
                            {"Castricum", "1", "2"}, {"Heiloo", "1", "2"},
                            {"Amsterdam Bijlmer ArenA", "1", "8"},
                            {"Uitgeest", "3", "3"}};  // niet langs 1b/4b, waar de Sprinters keren  // IC's buitenom, niet achter de Sprinters (3/6) aan
                        const char* tr = nullptr;
                        for (auto& q : PASS) if (std::string(q.st) == LINE_AK[m]) tr = st > 0 ? q.n : q.s;
                        out.push_back({LINE_AK[m], false, -1, -1, tr});
                    }
                }
            }
            out.push_back(in[k]);
        }
        return out;
    };
    // ---- Randstad (Eindhoven - Den Haag, Rotterdam, Schiphol) ----
    const char *OW = "Oisterwijk", *TB = "Tilburg", *TBUS = "Tilburg Universiteit", *TBR = "Tilburg Reeshof", *GZ = "Gilze-Rijen", *BD = "Breda",
               *RTD = "Rotterdam Centraal", *BLK = "Rotterdam Blaak", *RTZ = "Rotterdam Zuid", *LMB = "Rotterdam Lombardijen", *BRD = "Barendrecht",
               *ZWD = "Zwijndrecht", *DDRS = "Dordrecht", *SDM = "Schiedam Centrum", *DTC = "Delft Campus", *DT = "Delft", *RSW = "Rijswijk",
               *MW = "Den Haag Moerwijk", *GVH = "Den Haag HS", *GVC = "Den Haag Centraal", *LAA = "Den Haag Laan van NOI", *MH = "Den Haag Mariahoeve",
               *VST = "Voorschoten", *DVK = "De Vink", *LDC = "Leiden Centraal", *SSH = "Sassenheim", *NVP = "Nieuw Vennep", *HFD = "Hoofddorp",
               *SHL = "Schiphol Airport", *ASZD = "Amsterdam Zuid";
    // SPR Den Haag Centraal -> Dordrecht (vertrek :dep van spoor gvcTr; Schiedam 1 of 2; aankomst Dordrecht ddrTr)
    auto sprGvcDdr = [=](double t, const char* gvcTr, const char* sdmTr, const char* ddrTr) {
        return std::vector<StopDef>{{GVC, true, -1, t, gvcTr}, {GVH, true, t + 3, t + 4, "3"}, {MW, true, -1, t + 7, "1"}, {RSW, true, -1, t + 10.5, "1"},
                                    {DT, true, -1, t + 15, "4"}, {DTC, true, -1, t + 18, "4"}, {SDM, true, -1, t + 24, sdmTr}, {RTD, true, t + 28, t + 30.5, "6"},
                                    {BLK, true, -1, t + 33.5, "4"}, {RTZ, true, -1, t + 36.5}, {LMB, true, -1, t + 40}, {BRD, true, -1, t + 43.5},
                                    {ZWD, true, -1, t + 49.5}, {DDRS, true, t + 53.5, -1, ddrTr}};
    };
    // SPR Dordrecht -> Den Haag Centraal (vertrek :dep van spoor ddrTr; aankomst Den Haag spoor gvc)
    auto sprDdrGvc = [=](double t, const char* ddrTr, int gvc) {
        return std::vector<StopDef>{{DDRS, true, -1, t, ddrTr}, {ZWD, true, -1, t + 3, "2"}, {BRD, true, -1, t + 9, "2"}, {LMB, true, -1, t + 12, "2"},
                                    {RTZ, true, -1, t + 16, "2"}, {BLK, true, -1, t + 19, "2"}, {RTD, true, t + 22, t + 23.5, "9"}, {SDM, true, -1, t + 28.5, "3"},
                                    {DTC, true, -1, t + 34, "2"}, {DT, true, -1, t + 37, "2"}, {RSW, true, -1, t + 41, "3"}, {MW, true, -1, t + 44, "3"},
                                    {GVH, true, t + 47, t + 49, "5"}, {GVC, true, t + 52, -1, gvc == 1 ? "1" : "2"}};
    };
    auto icLdnDdr = [=]() {
        return std::vector<StopDef>{{LDC, true, 13, 15, "9b"}, {DVK, false, -1, -1}, {VST, false, -1, -1}, {MH, false, -1, -1}, {LAA, true, 23, 25, "5"},
                                    {GVH, true, 28, 29, "4"}, {MW, false, -1, -1}, {RSW, false, -1, -1}, {DT, true, -1, 36, "3"}, {DTC, false, -1, -1},
                                    {SDM, true, -1, 44, "2"}, {RTD, true, 48, 51, "7"}, {BLK, true, -1, 54, "4"}, {RTZ, false, -1, -1}, {LMB, false, -1, -1},
                                    {BRD, false, -1, -1}, {ZWD, false, -1, -1}, {DDRS, true, 66, 67, "5"}};
    };
    auto icDdrLdn = [=]() {
        // doorkomst Zwijndrecht - Rotterdam Zuid langs de perronsporen van de Sprinters (anders komt de route op het spoor
        // van de tegenrichting en blijft daar tot voorbij Leiden)
        return std::vector<StopDef>{{DDRS, true, 23, 24, "1"}, {ZWD, false, -1, -1, "2"}, {BRD, false, -1, -1, "2"}, {LMB, false, -1, -1, "2"},
                                    {RTZ, false, -1, -1, "2"},
                                    {BLK, true, -1, 35, "2"}, {RTD, true, 38, 41, "8"}, {SDM, true, -1, 46, "5"}, {DTC, false, -1, -1}, {DT, true, -1, 54, "1"},
                                    {RSW, false, -1, -1}, {MW, false, -1, -1}, {GVH, true, 61, 62, "6"}, {LAA, true, 65, 66, "6"}, {MH, false, -1, -1},
                                    {VST, false, -1, -1}, {DVK, false, -1, -1}, {LDC, true, 75, 77, "4b"}};
    };
    // ---- Limburg (GTFS december 2026) ----
    const char *DEU = "Deurne", *HRS = "Horst-Sevenum", *BLR = "Blerick", *VL = "Venlo", *GP = "Geldrop", *HZE = "Heeze", *MZ = "Maarheeze",
               *WT = "Weert", *RM = "Roermond", *ECH = "Echt", *SUS = "Susteren", *STD = "Sittard", *GLO = "Geleen Oost", *SPB = "Spaubeek",
               *SCN = "Schinnen", *NUT = "Nuth", *HB = "Hoensbroek", *HRL = "Heerlen", *GLN = "Geleen-Lutterade", *NM = "Nijmegen",
               *NMH = "Nijmegen Heyendaal", *MMH = "Mook-Molenhoek", *CK = "Cuijk", *BMR = "Boxmeer", *VB = "Vierlingsbeek", *VR = "Venray",
               *TG = "Tegelen", *RV = "Reuver", *SWM = "Swalmen", *LG = "Landgraaf", *EGHM = "Eygelshoven Markt", *EGH = "Eygelshoven",
               *HRLW = "Heerlen Woonboulevard", *HZR = "Herzogenrath";
    // alle tijden een uur later (zodat de haltes in Limburg ook positieve tijden hebben)
    auto later = [](std::vector<StopDef> v, double dt) {
        for (StopDef& s : v) { if (s.arr != -1) s.arr += dt; if (s.dep != -1) s.dep += dt; }  // -1 = berekend; negatieve tijden zijn echt
        return v;
    };
    const std::vector<StopDef> ehvNorth{{ES, false, -1, -1}, {BE, false, -1, -1}, {BX, false, -1, -1, "2"}, {VU, false, -1, -1, "1"}};
    const std::vector<StopDef> ehvSouth{{VU, false, -1, -1, "2"}, {BX, false, -1, -1, "3"}, {BE, false, -1, -1}, {ES, false, -1, -1}};
    // ---- Utrecht - Woerden - Gouda, Woerden - Bodegraven - Alphen a/d Rijn (GTFS december 2026) ----
    // (ritten met tijden vóór het hele uur staan in later(..., 60): buiten later() betekent een negatieve tijd "berekenen";
    //  het kopmaak-verschil (linkBase) van de aansluitende rit schuift dan een uur mee)
    const char *ULR = "Utrecht Leidsche Rijn", *UTT = "Utrecht Terwijde", *VTN = "Vleuten", *WD = "Woerden", *GDG = "Gouda Goverwelle", *GD = "Gouda",
               *BDG = "Bodegraven", *APN = "Alphen aan den Rijn";
    std::vector<Def> defs = {
        // ---- noordwaarts (vanaf Eindhoven Centraal) ----
        {"2700", "Alkmaar", 1, 4, SMS, AKM, later(akFill(cat(cat(cat({{STD, true, -44, -43, "~2"}, {SUS, false, -1, -1}, {ECH, false, -1, -1}, {RM, true, -29, -28, "2"}, {WT, true, -1, -14, "2"},
                                                                {MZ, false, -1, -1}, {HZE, false, -1, -1}, {GP, false, -1, -1}, {CS, true, 3, 6}}, ehvNorth), icNorth(26, 30, 57, 59)),
                                                       {{ASA, true, -1, 77.5, "1"}, {ASDC, true, 85, 88, "7a"}, {ASS, true, 93, 95, "3"},
                                                        {ZD, true, -1, 102.5, "2"}, {CAS, true, -1, 114.5, "1"}, {HLO, false, -1, -1}, {AMR, true, 123, -1, "3"}})), 60)},
        // uit Deurne via Helmond (GTFS; een halfuur eerder gerekend dan Eindhoven, zodat alle tijden positief zijn)
        {"6500", "'s-Hertogenbosch", 0, 6, DEURNE, DENBOSCH, {{DEU, true, -1, 7, "3"}, {HBW, true, -1, 12, "1"}, {HM, true, -1, 16, "1"}, {HTH, true, -1, 19, "1"}, {HBV, true, -1, 21, "1"},
                                                                 {CS, true, 29, 35}, {ES, true, -1, 39}, {BE, true, -1, 44}, {BX, true, -1, 51, "2"}, {VU, true, -1, 58, "1"}, {DB, true, -1, -1, "4b"}}, 6, -90},
        // IC 1100 Eindhoven - Tilburg - Breda - HSL - Rotterdam - Delft - Den Haag (GTFS november 2026)
        // (Rotterdam spoor 12 i.p.v. 13: vanaf de HSL sluit 13 in de spoordata niet aan; doorkomst langs de Sprintersporen)
        {"1100", "Den Haag Centraal", 2, 5, EAST, DHC, {{CS, true, -1, 13}, {ES, false, -1, -1, "1"}, {BE, false, -1, -1, "1"}, {BX, false, -1, -1, "6"}, {OW, false, -1, -1},
                                                    {TB, true, 35, 37, "2"}, {TBUS, false, -1, -1}, {TBR, false, -1, -1}, {GZ, false, -1, -1}, {BD, true, 51, 53, "7"},
                                                    {LMB, false, -1, -1, "2"}, {RTZ, false, -1, -1, "2"}, {BLK, false, -1, -1, "2"}, {RTD, true, 74, 79, "9"}, {SDM, false, -1, -1, "5"}, {DTC, false, -1, -1}, {DT, true, -1, 89, "1"},
                                                    {RSW, false, -1, -1, "3"}, {MW, false, -1, -1, "3"}, {GVH, true, 96, 98, "6"}, {GVC, true, 101, -1, "3"}}},
        {"3500", "Dordrecht", 1, 6, VENLO, DVZ, later(akFill(cat(cat(cat({{VL, true, -1, -27, "3"}, {BLR, true, -1, -24, "2"}, {HRS, true, -1, -17, "1"}, {DEU, true, -1, -6, "1"},
                                                                    {HBW, false, -1, -1, "1"}, {HM, true, -1, 1, "1"}, {HTH, false, -1, -1, "1"}, {HBV, false, -1, -1, "1"}, {CS, true, 11, 16}}, ehvNorth),
                                                                   icNorth(36, 39, 65, 71, "8")), {{ABA, true, -1, 88.5, "2"}})), 60), 8, -90},
        {"6400", "Tilburg Universiteit", 0, 4, WEERT, TBU, later({{WT, true, -1, -10, "3a"}, {MZ, true, -1, -4, "1"}, {HZE, true, -1, 3, "1"}, {GP, true, -1, 7, "1"}, {CS, true, 13, 21}, {ES, true, -1, 24}, {BE, true, -1, 30}, {BX, true, -1, 37, "6"}, {OW, true, -1, 44, "2"},
                                                         {TB, true, 50, 54, "2"}, {TBUS, true, 59, -1, "3"}}, 60), 10, -60},
        {"3900", "Enkhuizen", 1, 5, HEERLEN, HRN, later(akFill(cat(cat(cat({{HRL, true, -1, -41, "5"}, {HB, false, -1, -1}, {NUT, false, -1, -1}, {SCN, false, -1, -1}, {SPB, false, -1, -1}, {GLO, false, -1, -1},
                                                                  {STD, true, -26, -25, "~2"}, {SUS, false, -1, -1}, {ECH, false, -1, -1}, {RM, true, -11, -10, "2"}, {WT, true, -1, 4, "2"},
                                                                  {MZ, false, -1, -1}, {HZE, false, -1, -1}, {GP, false, -1, -1}, {CS, true, 21, 26}}, ehvNorth), icNorth(46, 50, 76, 79)),
                                                         {{ASA, true, -1, 97.5, "1"}, {ASDC, true, 105, 108, "7a"}, {ASS, true, -1, 114.5, "3"}, {ZD, false, -1, -1}})), 60), 7, -150},
        // ---- zuidwaarts (naar Eindhoven Centraal) ----
        {"6500", "Deurne", 0, 2, DENBOSCH, DEURNE, {{DB, true, -1, 28, "4b"}, {VU, true, -1, 32.5, "2"}, {BX, true, -1, 39, "3"}, {BE, true, -1, 45}, {ES, true, -1, 51}, {CS, true, -1, 66}, {HBV, true, -1, 73, "2"}, {HTH, true, -1, 76, "2"}, {HM, true, -1, 80, "2"}, {HBW, true, -1, 83, "2"}, {DEU, true, 88, -1, "3"}}, 1, -60},
        {"3900", "Heerlen", 1, 1, HRN, HEERLEN, akFill(cat(cat(cat({{ZD, false, -1, -1}, {ASS, true, -1, 5.5, "6"}, {ASDC, true, 11, 14, "4b"}, {ASA, true, -1, 22.5, "4"}},
                                                                icSouth(41, 44, 72, 75)), ehvSouth),
                                                      {{CS, true, 95, 98}, {GP, false, -1, -1}, {HZE, false, -1, -1}, {MZ, false, -1, -1}, {WT, true, -1, 115, "3b"},
                                                       {RM, true, 128, 130, "1"}, {ECH, false, -1, -1}, {SUS, false, -1, -1}, {STD, true, 145, 146, "3a"}, {GLO, false, -1, -1},
                                                       {SPB, false, -1, -1}, {SCN, false, -1, -1}, {NUT, false, -1, -1}, {HB, false, -1, -1}, {HRL, true, 161, -1, "5"}}))},
        {"3500", "Venlo", 1, 2, DVZ, VENLO, akFill(cat(cat(cat({{ABA, true, 1, 2, "7"}}, icSouth(18, 24, 52, 55)), ehvSouth),
                                                          {{CS, true, 74.5, 79}, {HBV, false, -1, -1, "2"}, {HTH, false, -1, -1, "2"}, {HM, true, 88, 89, "2"}, {HBW, false, -1, -1, "2"}, {DEU, true, -1, 96, "2"},
                                                           {HRS, true, -1, 107, "2"}, {BLR, true, -1, 115, "1"}, {VL, true, 118, -1, "3"}}))},
        {"2700", "Maastricht", 1, 3, AKM, SMS, akFill(cat(cat(cat({{AMR, true, -1, 27, "3"}, {HLO, false, -1, -1}, {CAS, true, -1, 35.5, "2"}, {ZD, true, -1, 49.5, "4"},
                                                                    {ASS, true, 55, 56, "5"}, {ASDC, true, 62, 64, "4b"}, {ASA, true, -1, 72.5, "4"}},
                                                                   icSouth(91, 94, 122, 124)), ehvSouth),
                                                    {{CS, true, 144, 147}, {GP, false, -1, -1}, {HZE, false, -1, -1}, {MZ, false, -1, -1}, {WT, true, -1, 165, "3b"},
                                                     {RM, true, 178, 180, "1"}, {ECH, false, -1, -1}, {SUS, false, -1, -1}, {STD, true, 195, 196, "3a"}})), 0, -180},
        {"6400", "Weert", 0, 3, TBU, WEERT, {{TBUS, true, -1, 34, "3"}, {TB, true, 38, 39, "1"}, {OW, true, -1, 45, "1"}, {BX, true, 52, 53, "7"}, {BE, true, -1, 59},
                                            {ES, true, -1, 65}, {CS, true, 69, 77}, {GP, true, -1, 82, "2"}, {HZE, true, -1, 86, "2"}, {MZ, true, -1, 93, "2"},
                                            {WT, true, 100, -1, "3a"}}, 4, -90},
        // ---- Sprinters 's-Hertogenbosch - Utrecht (8800, kopmaken in Den Bosch) en Tiel - Utrecht (6900) ----
        // Woerden - Alphen: de Gouwespoorbrug bij Alphen wordt in de GTFS-periode vernieuwd (de Sprinters keren dan in
        // Bodegraven); in het spel ligt de nieuwe brug er al en rijden ze zoals gewoonlijk tot Alphen a/d Rijn (keren in 17 minuten)
        {"8800", "'s-Hertogenbosch", 3, 0, ALPHEN, DENBOSCH,
         later({{APN, true, -1, -21, "1"}, {BDG, true, -1, -13, "2"}, {WD, true, -6, -5, "6"}, {ULR, true, -1, 2, "1"}, {UT, true, 6, 10, "21"}, {UV, true, -1, 12, "4"}, {UL, true, -1, 15, "2"}, {HT, true, 18, 19, "2"}, {HC, true, -1, 22, "2"},
          {CL, true, -1, 28, "2"}, {GM, true, 36, 42, "6"}, {ZB, true, -1, 48, "2"}, {DB, true, 57, -1, "4a"}}, 60), 12, -60},
        {"8800", "Alphen a/d Rijn", 3, 0, DENBOSCH, ALPHEN,
         {{DB, true, -1, 3, "4a"}, {ZB, true, -1, 11, "1"}, {GM, true, 18, 24, "3"}, {CL, true, -1, 29, "1"}, {HC, true, 35, 36, "1"},
          {HT, true, -1, 39, "1"}, {UL, true, -1, 43, "1"}, {UV, true, -1, 46, "3"}, {UT, true, 49, 54, "20"},
          {ULR, true, -1, 58, "4"}, {WD, true, 66, 67, "1"}, {BDG, true, -1, 75, "1"}, {APN, true, 82, -1, "1"}}, 11, -120},
        {"6900", "Den Haag Centraal", 3, 0, TIEL, GDH,
         {{GM, true, 34, 44, "1"}, {CL, true, -1, 50, "1"}, {HC, true, -1, 56, "1"}, {HT, true, -1, 59, "1"}, {UL, true, -1, 63, "1"},
          {UV, true, -1, 66, "3"}, {UT, true, 69, 74, "20"}, {ULR, true, -1, 78, "4"}, {UTT, true, -1, 80, "4"}, {VTN, true, -1, 84, "4"},
          {WD, true, 90, 91, "1"}, {GDG, true, -1, 101, "4"}, {GD, true, 105, 110, "10"}}},
        {"6900", "Tiel", 3, 0, GDH, TIEL,
         later({{GD, true, -20, -15, "5"}, {GDG, true, -1, -12, "2"}, {WD, true, -3, -2, "5"}, {VTN, true, -1, 4, "1"}, {UTT, true, -1, 7, "1"},
          {ULR, true, -1, 10, "1"}, {UT, true, 14, 20, "21"}, {UV, true, -1, 22, "4"}, {UL, true, -1, 25, "2"}, {HT, true, 28, 29, "2"}, {HC, true, -1, 32, "2"},
          {CL, true, -1, 38, "2"}, {GM, true, 46, 54, "4"}}, 60)},
        // ---- Utrecht - Amersfoort - Zwolle (GTFS november 2026) ----
        // IC 500 (Groningen / Den Haag) en IC 600 (Leeuwarden / Den Haag) om en om elk uur; samen elk halfuur. De lijnen naar
        // Woerden/Gouda en naar Amersfoort komen allebei aan de noordkant van Utrecht Centraal binnen: deze IC's keren daar
        // (kopmaken). In de spoordata sluiten alleen 8 en 9 op allebei aan (in werkelijkheid noordwaarts 11/12).
        // Daarom per richting twee ritten: Woerden-kant -> Utrecht, en Utrecht -> verder (gekoppeld, zelfde trein).
        // Noordwaarts beginnen ze daarom op het perron in Utrecht (5 minuten voor vertrek klaar; in de spoordata is er vanaf
        // het rechter spoor van de Woerden-lijn geen verbinding naar 8/9). Zuidwaarts komen ze binnen, keren en rijden rechts
        // de Woerden-lijn op.
        // Voorbij Zwolle (2026-12-15): de 500 naar Groningen (keert op spoor 4), de 600 naar Leeuwarden (keert op spoor 4).
        // Zuidwaarts een uur eerder gerekend (later(..., 60)): de vertrektijd in Groningen/Leeuwarden ligt in het halfuur ervoor.
        {"500", "Groningen", 5, 0, UTC, GRONINGEN, cat(icZw(-1, 21, "12", 34, 36, 71, 76, "6"), {{"Meppel", false, -1, -1}, {"Hoogeveen", false, -1, -1},
            {"Beilen", false, -1, -1}, {"Assen", true, -1, 115, "3"}, {"Haren", false, -1, -1}, {"Groningen Europapark", false, -1, -1, "~"},
            {"Groningen", true, 132, -1, "4"}}), 110, -60, 1},  // 15
        {"600", "Leeuwarden", 5, 0, UTC, LEEUWARDEN, cat(icZw(-1, 21, "12", 34, 36, 71, 78, "7"), {{"Meppel", true, -1, 94, "3"}, {"Steenwijk", true, -1, 104, "2"},
            {"Wolvega", false, -1, -1}, {"Heerenveen", true, -1, 117, "2"}, {"Akkrum", false, -1, -1}, {"Grou-Jirnsum", false, -1, -1},
            {"Leeuwarden", true, 134, -1, "4"}}), 111, -60, 2},  // 16
        {"500", "Den Haag Centraal", 5, 0, GRONINGEN, UTC, cat({{"Groningen", true, -1, 18, "4"}, {"Groningen Europapark", false, -1, -1, "4"}, {"Haren", false, -1, -1},
            {"Assen", true, -1, 35, "1"}, {"Beilen", false, -1, -1}, {"Hoogeveen", false, -1, -1}, {"Meppel", false, -1, -1}},
            icZwSouth(74, 79, 114, 116, 129, -1, "9")), 15, -150, 2},  // 17
        {"500", "Den Haag Centraal", 5, 0, UTC, GDH, {{UT, true, -1, 73, "9"}, {WD, false, -1, -1, "1"}, {GDG, false, -1, -1, "4"}, {GD, true, 91, 93, "10"}}, 17, -60, 2},                            // 18
        {"600", "Den Haag Centraal", 5, 0, LEEUWARDEN, UTC, cat({{"Leeuwarden", true, -1, 16, "4"}, {"Grou-Jirnsum", false, -1, -1}, {"Akkrum", false, -1, -1},
            {"Heerenveen", true, -1, 32, "3"}, {"Wolvega", false, -1, -1}, {"Steenwijk", true, -1, 46, "1"}, {"Meppel", true, -1, 56, "2"}},
            icZwSouth(71, 79, 114, 116, 129, -1, "9")), 16, -150, 1},  // 19
        {"600", "Den Haag Centraal", 5, 0, UTC, GDH, {{UT, true, -1, 73, "9"}, {WD, false, -1, -1, "1"}, {GDG, false, -1, -1, "4"}, {GD, true, 91, 93, "10"}}, 19, -60, 1},                            // 20
        // IC 1700 Den Haag - Enschede: tot Amersfoort over deze lijn, dan richting Apeldoorn
        {"1700", "Enschede", 5, 0, UTC, AMFE, {{UT, true, -1, 7, "11"}, {UO, false, -1, -1, "1"}, {BH, false, -1, -1, "2"}, {DD, false, -1, -1, "2"}, {AMF, true, 20, 22, "2"}}, 112, -60},  // 21
        {"1700", "Den Haag Centraal", 5, 0, AMFE, UTC, {{AMF, true, 8, 10, "6"}, {DD, false, -1, -1, "1"}, {BH, false, -1, -1, "1"}, {UO, false, -1, -1, "3"}, {UT, true, 23, -1, "9"}}},  // 22
        {"1700", "Den Haag Centraal", 5, 0, UTC, GDH, {{UT, true, -1, 28, "9"}, {WD, false, -1, -1, "1"}, {GDG, false, -1, -1, "4"}, {GD, true, 46, 47, "8"}}, 22, 0},                             // 23
        // SPR 5600 Utrecht - Zwolle, alle stations; kopmaken in Utrecht (spoor 4) en Zwolle (spoor 1a/1b)
        {"5600", "Zwolle", 3, 0, UTC, ZWOLLE,
         {{UT, true, -1, 22, "4"}, {UO, true, -1, 25.5, "1"}, {BH, true, -1, 30, "2"}, {DD, true, -1, 33, "2"}, {AMF, true, 40, 42, "2"},
          {AS, true, -1, 46, "3"}, {AV, true, -1, 49, "3"}, {NK, true, -1, 54, "2"}, {PT, true, -1, 59, "1"}, {EM, true, -1, 64, "1"},
          {HD, true, -1, 68, "1"}, {NS, true, -1, 76, "1"}, {TH, true, -1, 82, "2"}, {WZ, true, -1, 89, "1"}, {ZL, true, 96, -1, "1b"}}, 25, -90},  // 24
        {"5600", "Utrecht Centraal", 3, 0, ZWOLLE, UTC,
         {{ZL, true, -1, 23, "1a"}, {WZ, true, -1, 30, "2"}, {TH, true, -1, 36, "1"}, {NS, true, -1, 42, "2"}, {HD, true, -1, 50, "2"},
          {EM, true, -1, 54, "2"}, {PT, true, -1, 59, "2"}, {NK, true, -1, 64, "1"}, {AV, true, -1, 69, "1"}, {AS, true, -1, 72, "1"},
          {AMF, true, 76, 79, "6"}, {DD, true, -1, 86, "1"}, {BH, true, -1, 90, "1"}, {UO, true, -1, 95, "3"}, {UT, true, 99, -1, "4"}}, 24, -90},  // 25
        // ---- Utrecht - Amsterdam - Zaandam - Alkmaar ----
        // IC 3000 Den Helder (in de GTFS overdag tot Heerhugowaard) - Utrecht - Arnhem - Nijmegen: van/naar Bunnik (de mist in).
        // Utrecht noordwaarts van spoor 7 (in werkelijkheid 5; dat is hier bezet door de IC 1700)
        {"3000", "Heerhugowaard", 6, 0, UTO, AKN, akFill({{UV, false, -1, -1}, {UT, true, 6, 9, "7"}, {ASA, true, -1, 28.5, "1"}, {ASDC, true, 35, 39, "7a"},
                                                          {ASS, true, -1, 44.5, "3"}, {ZD, true, -1, 52.5, "1"}, {CAS, true, -1, 64.5, "1"}, {HLO, true, -1, 70.5, "1"},
                                                          {AMR, true, 76, 79, "2"}})},  // 26
        {"3000", "Nijmegen", 6, 0, AKN, UTO, akFill({{AMR, true, 10, 13, "5"}, {HLO, true, -1, 19.5, "2"}, {CAS, true, -1, 25.5, "2"}, {ZD, true, -1, 38.5, "4"},
                                                     {ASS, true, -1, 45.5, "5"}, {ASDC, true, 51, 54, "4b"}, {ASA, true, 61, 62, "4"}, {UT, true, 81, 84, "19"},
                                                     {UV, false, -1, -1}})},  // 27
        // SPR 4000 Uitgeest - Breukelen - (Woerden - Rotterdam): kopmaken in Uitgeest (spoor 1b)
        {"4000", "Uitgeest", 4, 0, GDR, UITG, later(akFill({{GD, true, -11.5, -10.5, "3"}, {GDG, true, -1, -7.5, "1"}, {WD, true, 1.5, 3.5, "6"}, {BKN, true, -1, 11.5, "2"}, {AC, true, -1, 20.5, "2"}, {AHD, true, -1, 23.5, "2"}, {ABA, true, -1, 25.5, "3"},
                                                      {DVD, true, -1, 28.5, "5"}, {ASA, true, -1, 32.5, "1"}, {ASM, true, -1, 35.5, "8"}, {ASDC, true, 41, 43, "5a"},
                                                      {ASS, true, -1, 48.5, "3"}, {ZD, true, -1, 55.5, "2"}, {KZD, true, -1, 58.5, "1"}, {ZZS, true, -1, 60.5, "1"},
                                                      {WM, true, 63, 64, "2"}, {KMA, true, -1, 67.5, "1"}, {UTG, true, 72, -1, "1b"}}), 60)},  // 28
        {"4000", "Rotterdam Centraal", 4, 0, UITG, GDR, akFill({{UTG, true, -1, 18, "1b"}, {KMA, true, -1, 22.5, "2"}, {WM, true, -1, 26.5, "3"}, {ZZS, true, -1, 29.5, "2"},
                                                                {KZD, true, -1, 32.5, "2"}, {ZD, true, -1, 35.5, "5"}, {ASS, true, -1, 41.5, "6"}, {ASDC, true, 47, 49, "8b"},
                                                                {ASM, true, -1, 54.5, "9"}, {ASA, true, -1, 58.5, "4"}, {DVD, true, -1, 61.5, "8"}, {ABA, true, -1, 64.5, "6"},
                                                                {AHD, true, -1, 66.5, "5"}, {AC, true, -1, 70.5, "3"}, {BKN, true, -1, 78.5, "3"},
                                                                {WD, true, 86.5, 88.5, "2"}, {GDG, true, -1, 97.5, "3"}, {GD, true, 100.5, 101.5, "8"}}), 28, -120},  // 29
        // (SPR 7400 Uitgeest - Utrecht - Driebergen rijdt volgens de GTFS overdag niet; met zijn middagtijden haalt de IC 3900
        //  hem tussen Bijlmer ArenA en Duivendrecht in, waar maar twee sporen liggen)
        // SPR 7300 Breukelen - Utrecht - Rhenen (van/naar Bunnik); in Breukelen naar het opstelspoor (aankomst 2, vertrek 3)
        {"7300", "Breukelen", 4, 0, UTO, BKL, akFill({{UV, true, -1, 12.5, "1"}, {UT, true, 15, 19, "14"}, {UZ, true, -1, 22.5, "2"}, {MS, true, -1, 27.5, "2"},
                                                      {BKN, true, 31, -1, "2"}})},  // 30
        {"7300", "Rhenen", 4, 0, BKL, UTO, akFill({{BKN, true, -1, 28, "3"}, {MS, true, -1, 33.5, "3"}, {UZ, true, -1, 38.5, "3"}, {UT, true, 41, 44, "15"},
                                                   {UV, true, -1, 46.5, "2"}})},  // 31
        // SPR 4800 Amsterdam Centraal - Haarlem - Uitgeest - Alkmaar - Hoorn: in de spelwereld het stuk vanaf Beverwijk:
        // Uitgeest - Castricum - Heiloo - Alkmaar (het stuk Amsterdam - Sloterdijk - Haarlem: in de spoordata vindt de route
        // vanaf Sloterdijk de Haarlem-lijn niet)
        {"4800", "Hoorn", 3, 0, BVW, AKN, {{UTG, true, 70, 71, "4b"}, {CAS, true, -1, 75.5, "1"}, {HLO, true, -1, 81.5, "1"}, {AMR, true, 86, 91, "2"}}},  // 32
        {"4800", "Amsterdam Centraal", 3, 0, AKN, BVW, {{AMR, true, 29, 34, "4"}, {HLO, true, -1, 39.5, "2"}, {CAS, true, -1, 44.5, "2"}, {UTG, true, -1, 49.5, "4b"}}},  // 33
        // ---- Zwolle - Kampen (Kamperlijn, GTFS november 2026: SPR 8500 van blauwnet, elk halfuur) ----
        // Een trein pendelt: Zwolle :17 (spoor 12) - Zwolle Stadshagen :21 - Kampen :28, keert, Kampen :32 - Stadshagen :39 -
        // Zwolle :43, keert en vertrekt :47. Enkelspoor; met een trein onderweg geen kruisingen nodig.
        {"8500", "Kampen", 9, 0, ZWOLLE, KPN, {{"Zwolle", true, -1, 17, "12"}, {"Zwolle Stadshagen", true, -1, 21, "1"}, {"Kampen", true, 28, -1, "1"}}, 35, -30},  // 34
        {"8500", "Zwolle", 9, 0, KPN, ZWOLLE, {{"Kampen", true, -1, 32, "1"}, {"Zwolle Stadshagen", true, -1, 39, "1"}, {"Zwolle", true, 43, -1, "12"}}, 34, 0},     // 35
        // ---- Zwolle - Lelystad Centrum (Hanzelijn, GTFS dinsdag 1 december 2026) ----
        // SPR 9000 Leeuwarden - Lelystad elk halfuur (keert in Lelystad, spoor 2): Zwolle :07 - Kampen Zuid :17 - Dronten :25 -
        // Lelystad :37; terug :52 - Dronten :05 - Kampen Zuid :13 - Zwolle :23 en verder naar Leeuwarden (voorbij Zwolle).
        // (2026-12-15: vanaf/tot Leeuwarden; keert daar in 6 minuten op spoor 3. Zuidwaarts een uur eerder gerekend.)
        {"9000", "Lelystad Centrum", 3, 0, LEEUWARDEN, LLS, {{"Leeuwarden", true, -1, 3, "3"}, {"Grou-Jirnsum", true, -1, 12, "2"}, {"Akkrum", true, -1, 16, "2"},
            {"Heerenveen", true, -1, 23, "3"}, {"Wolvega", true, -1, 30, "2"}, {"Steenwijk", true, -1, 38, "1"}, {"Meppel", true, -1, 47, "2"},
            {"Zwolle", true, 62, 67, "5"}, {"Kampen Zuid", true, -1, 77, "1"}, {"Dronten", true, -1, 85, "1"}, {"Lelystad Centrum", true, 97, -1, "2"}}, 37, -150},  // 36
        {"9000", "Leeuwarden", 3, 0, LLS, LEEUWARDEN, {{"Lelystad Centrum", true, -1, 52, "2"}, {"Dronten", true, -1, 65, "4"}, {"Kampen Zuid", true, -1, 73, "2"},
            {"Zwolle", true, 83, 87, "7"}, {"Meppel", true, -1, 102, "3"}, {"Steenwijk", true, -1, 111, "2"}, {"Wolvega", true, -1, 119, "3"},
            {"Heerenveen", true, -1, 126, "2"}, {"Akkrum", true, -1, 133, "3"}, {"Grou-Jirnsum", true, -1, 137, "1"}, {"Leeuwarden", true, 147, -1, "3"}}, 36, -60},  // 37
        // IC 800 (Leeuwarden) en IC 700 (Groningen) - Lelystad - Schiphol om en om elk uur; voorbij Lelystad de mist in
        // (Almere-lijn), voorbij Zwolle richting Meppel. Zuidwaarts Zwolle :16 (800) / :46 (700), noordwaarts Lelystad :18 / :48.
        // (2026-12-15: vanaf/tot Leeuwarden (keert op 5a) en Groningen (keert op 5); zuidwaarts een uur eerder gerekend)
        {"800", "Schiphol Airport", 1, 0, LEEUWARDEN, LLW, {{"Leeuwarden", true, -1, 16, "5a"}, {"Grou-Jirnsum", false, -1, -1}, {"Akkrum", false, -1, -1},
            {"Heerenveen", true, -1, 32, "3"}, {"Wolvega", false, -1, -1}, {"Steenwijk", true, -1, 46, "1"}, {"Meppel", true, -1, 56, "2"},
            {"Zwolle", true, 71, 76, "3"}, {"Kampen Zuid", false, -1, -1}, {"Dronten", false, -1, -1}, {"Lelystad Centrum", true, 101, 102, "1"}}, 40, -120, 2},  // 38
        {"700", "Schiphol Airport", 1, 0, GRONINGEN, LLW, {{"Groningen", true, -1, 18, "5"}, {"Groningen Europapark", false, -1, -1, "4"}, {"Haren", false, -1, -1},
            {"Assen", true, -1, 35, "1"}, {"Beilen", false, -1, -1}, {"Hoogeveen", false, -1, -1}, {"Meppel", false, -1, -1},
            {"Zwolle", true, 74, 76, "3"}, {"Kampen Zuid", false, -1, -1}, {"Dronten", false, -1, -1}, {"Lelystad Centrum", true, 101, 102, "1"}}, 41, -120, 1},  // 39
        {"800", "Leeuwarden", 1, 0, LLW, LEEUWARDEN, {{"Lelystad Centrum", true, 16, 18, "4"}, {"Dronten", false, -1, -1}, {"Kampen Zuid", false, -1, -1},
            {"Zwolle", true, 44, 48, "7"}, {"Meppel", true, -1, 64, "3"}, {"Steenwijk", true, -1, 74, "2"}, {"Wolvega", false, -1, -1},
            {"Heerenveen", true, -1, 87, "2"}, {"Akkrum", false, -1, -1}, {"Grou-Jirnsum", false, -1, -1}, {"Leeuwarden", true, 104, -1, "5a"}}, -1, 0, 2},  // 40
        {"700", "Groningen", 1, 0, LLW, GRONINGEN, {{"Lelystad Centrum", true, 16, 18, "4"}, {"Dronten", false, -1, -1}, {"Kampen Zuid", false, -1, -1},
            {"Zwolle", true, 44, 46, "6"}, {"Meppel", false, -1, -1}, {"Hoogeveen", false, -1, -1}, {"Beilen", false, -1, -1},
            {"Assen", true, -1, 85, "3"}, {"Haren", false, -1, -1}, {"Groningen Europapark", false, -1, -1, "~"}, {"Groningen", true, 102, -1, "5"}}, -1, 0, 1},  // 41
        // ---- Eindhoven - Den Haag, Rotterdam - Dordrecht, Den Haag - Leiden - Schiphol (GTFS november 2026) ----
        {"1100", "Eindhoven Centraal", 2, 1, DHC, EAST, {{GVC, true, -1, 19, "4"}, {GVH, true, 22, 23, "4"}, {MW, false, -1, -1}, {RSW, false, -1, -1},
                                                     {DT, true, -1, 30, "3"}, {DTC, false, -1, -1}, {SDM, false, -1, -1}, {RTD, true, 40, 45, "3"},
                                                     {BD, true, 67, 68, "4"}, {GZ, false, -1, -1}, {TBR, false, -1, -1}, {TBUS, false, -1, -1},
                                                     {TB, true, 83, 85, "1"}, {OW, false, -1, -1}, {BX, false, -1, -1, "7"}, {BE, false, -1, -1, "4"},
                                                     {ES, false, -1, -1, "4"}, {CS, true, 107, 110}}},  // 42
        // Sprinters Den Haag - Rotterdam - Dordrecht (5000 en 5100, samen elk kwartier); keren op het perron waar ze aankomen
        {"5100", "Den Haag Centraal", 3, 0, DDR, DHC, sprDdrGvc(12, "3a", 1)},  // 43
        {"5100", "Dordrecht", 3, 0, DHC, DDR, sprGvcDdr(25, "1", "2", "5"), 43, -60},  // 44
        {"5000", "Den Haag Centraal", 3, 0, DDR, DHC, sprDdrGvc(2, "5", 2), 44, -90},  // 45
        {"5000", "Dordrecht", 3, 0, DHC, DDR, sprGvcDdr(5, "2", "1", "2a"), 45, -60},  // 46
        // IC 2200 / 2300 (Amsterdam -) Leiden - Den Haag HS - Rotterdam - Dordrecht (- Roosendaal - Goes), om en om elk uur
        {"2200", "Vlissingen", 1, 0, LDN, DDZS, icLdnDdr(), -1, 0, 2},  // 47
        {"2300", "Vlissingen", 1, 0, LDN, DDZS, icLdnDdr(), -1, 0, 1},  // 48
        {"2200", "Amsterdam Centraal", 1, 0, DDZS, LDN, icDdrLdn(), -1, 0, 2},  // 49
        {"2300", "Amsterdam Centraal", 1, 0, DDZS, LDN, icDdrLdn(), -1, 0, 1},  // 50
        // IC 3100 Den Haag - Leiden - Schiphol - Amsterdam Zuid (- Utrecht - Nijmegen)
        {"3100", "Nijmegen", 5, 0, DHC, ASZ, {{GVC, true, -1, 1, "10"}, {LAA, false, -1, -1}, {MH, false, -1, -1}, {VST, false, -1, -1}, {DVK, false, -1, -1},
                                              {LDC, true, 12, 17, "5b"}, {SSH, false, -1, -1}, {NVP, false, -1, -1}, {HFD, false, -1, -1},
                                              {SHL, true, 33, 35, "1"}, {ASZD, true, 42, 45, "2"}}},  // 51
        {"3100", "Den Haag Centraal", 5, 0, ASZ, DHC, {{ASZD, true, 14, 20, "3"}, {SHL, true, 27, 29, "5"}, {NVP, false, -1, -1},
                                                       {SSH, false, -1, -1}, {LDC, true, 45, 48, "8b"}, {DVK, false, -1, -1}, {VST, false, -1, -1},
                                                       {MH, false, -1, -1}, {LAA, false, -1, -1}, {GVC, true, 59, -1, "9"}}},  // 52
        // IC 3200 (Arnhem - Utrecht -) Amsterdam Zuid - Schiphol - Leiden - Den Haag HS - Rotterdam: keert in Rotterdam op spoor 8
        {"3200", "Rotterdam Centraal", 1, 0, ASZ, RTC, {{ASZD, true, 24, 27, "3"}, {SHL, true, 33, 35, "5"}, {NVP, false, -1, -1},
                                                        {SSH, false, -1, -1}, {LDC, true, 52, 54, "8b"}, {DVK, false, -1, -1}, {VST, false, -1, -1},
                                                        {MH, false, -1, -1}, {LAA, true, -1, 64, "5"}, {GVH, true, 66, 68, "4"}, {MW, false, -1, -1},
                                                        {RSW, false, -1, -1}, {DT, true, -1, 74, "3"}, {DTC, false, -1, -1}, {SDM, true, -1, 82, "1"},
                                                        {RTD, true, 87, -1, "8"}}},  // 53
        {"3200", "Arnhem Centraal", 1, 0, RTC, ASZ, {{RTD, true, -1, 3, "8"}, {SDM, true, -1, 8, "5"}, {DTC, false, -1, -1}, {DT, true, -1, 15, "1"},
                                                     {RSW, false, -1, -1}, {MW, false, -1, -1}, {GVH, true, 22, 24, "6"}, {LAA, true, -1, 27, "6"},
                                                     {MH, false, -1, -1}, {VST, false, -1, -1}, {DVK, false, -1, -1}, {LDC, true, 36, 38, "5b"},
                                                     {SSH, false, -1, -1}, {NVP, false, -1, -1}, {HFD, false, -1, -1}, {SHL, true, 53, 56, "1"},
                                                     {ASZD, true, 62, 66, "2"}}, 53, -90},  // 54
        // SPR 4200 Den Haag - Leiden (- Haarlem): keert in Den Haag op spoor 12
        {"4200", "Den Haag Centraal", 3, 0, LDN, DHC, {{LDC, true, 10, 16, "9a"}, {DVK, true, -1, 20, "1"}, {VST, true, -1, 23, "1"}, {MH, true, -1, 28, "1"},
                                                       {LAA, true, -1, 31, "3"}, {GVC, true, 34, -1, "12"}}},  // 55
        {"4200", "Haarlem", 3, 0, DHC, LDN, {{GVC, true, -1, 25, "12"}, {LAA, true, -1, 28, "4"}, {MH, true, -1, 31, "4"}, {VST, true, -1, 36, "4"},
                                             {DVK, true, -1, 39, "4"}, {LDC, true, 43, 50, "4a"}}, 55, -30},  // 56
        // ---- Limburg: Arriva (materieel 7 = GTW, 8 = FLIRT; GTFS december 2026) ----
        // Maaslijn Nijmegen - Venlo - Roermond (in werkelijkheid nog diesel-GTW's tot de elektrificatie eind 2027)
        {"32200", "Roermond", 7, 0, NIJMEGEN, ROERMOND, {{NM, true, -1, 8, "1b"}, {NMH, true, -1, 11, "1"}, {MMH, true, -1, 16, "1"}, {CK, true, 20, 22, "2"},
                                                         {BMR, true, 29, 32, "2"}, {VB, true, 37, 38, "2"}, {VR, true, 44, 45, "2"}, {BLR, true, -1, 58, "3"}  /* Venray: echt spoor 1; in de OSM-data sluit het passeerspoor (2|3) zuidelijk niet aan voor noordwaarts verkeer, daarom gekruist */,
                                                         {VL, true, 61, 63, "4b"}, {TG, true, -1, 68, "1"}, {RV, true, 74, 75, "1"}, {SWM, true, -1, 80, "2"},
                                                         {RM, true, 86, -1, "3b"}}, 58, -90},  // 57
        {"32200", "Nijmegen", 7, 0, ROERMOND, NIJMEGEN, {{RM, true, -1, 4, "3b"}, {SWM, true, -1, 9, "2"}, {RV, true, 14, 15, "2"}, {TG, true, -1, 21, "1"},
                                                         {VL, true, 27, 29, "1b"}, {BLR, true, -1, 31, "4"}, {VR, true, 44, 45, "1"}, {VB, true, 50, 51, "1"},
                                                         {BMR, true, 56, 60, "1"}, {CK, true, 67, 68, "1"}, {MMH, true, -1, 72, "2"}, {NMH, true, -1, 78, "2"},
                                                         {NM, true, 82, -1, "1b"}}, 57, -90},  // 58
        {"32300", "Venray", 7, 0, NIJMEGEN, VENRAY, {{NM, true, -1, 23, "35"}, {NMH, true, -1, 26, "1"}, {MMH, true, -1, 32, "1"}, {CK, true, 36, 37, "2"},
                                                     {BMR, true, -1, 45, "2"}, {VB, true, -1, 51, "2"}, {VR, true, 58, -1, "3"}}, 60, -30},  // 59
        {"32300", "Nijmegen", 7, 0, VENRAY, NIJMEGEN, {{VR, true, -1, 3, "3"}, {VB, true, 8, 9, "1"}, {BMR, true, 14, 15, "1"}, {CK, true, 22, 23, "1"},
                                                       {MMH, true, -1, 27, "2"}, {NMH, true, -1, 33, "2"}, {NM, true, 37, -1, "35"}}, 59, -60},  // 60
        // Roermond - Sittard - Maastricht Randwyck (FLIRT) en Sittard - Heerlen (GTW). Sittard heeft per richting maar
        // een perronspoor (3 zuid, 2 noord): de stoptrein rijdt achter de IC's aan (Roermond :12 na de IC naar Heerlen,
        // Sittard noord pas na vertrek van de IC naar Enkhuizen)
        {"32400", "Maastricht Randwyck", 8, 0, ROERMOND, SMS, {{RM, true, -1, 12, "3a"}, {ECH, true, -1, 20, "2"}, {SUS, true, -1, 24, "1"}, {STD, true, 30, 31, "3a"},
                                                               {GLN, true, -1, 35, "2"}}},  // 61
        {"32400", "Roermond", 8, 0, SMS, ROERMOND, {{GLN, true, 30, 32, "1"}, {STD, true, 37, 38, "~2"}, {SUS, true, -1, 43, "2"}, {ECH, true, -1, 47, "1"},
                                                    {RM, true, 56, -1, "3a"}}},  // 62
        {"32500", "Heerlen", 7, 0, SITTARD, HEERLEN, {{STD, true, -1, 18, "1a"}, {GLO, true, -1, 22, "1"}, {SPB, true, -1, 25, "1"}, {SCN, false, -1, -1},
                                                      {NUT, true, -1, 30, "1"}, {HB, true, -1, 34, "2"}, {HRL, true, 38, -1, "2"}}, 64, -30},  // 63
        {"32500", "Sittard", 7, 0, HEERLEN, SITTARD, {{HRL, true, -1, 22, "2"}, {HB, true, -1, 26, "1"}, {NUT, true, -1, 29, "2"}, {SCN, false, -1, -1},
                                                      {SPB, true, -1, 34, "2"}, {GLO, true, -1, 38, "2"}, {STD, true, 42, -1, "1a"}}, 63, -30},  // 64
        // Heuvellandlijn Kerkrade - Heerlen - Maastricht (GTW) en de Drielandentrein Aken - Heerlen - Maastricht/Luik (FLIRT)
        {"32000", "Maastricht Randwyck", 7, 0, LKR, HVK, {{EGH, true, -1, 6, "1"}, {LG, true, -1, 9, "1"}, {HRL, true, 13, 24, "~3"}, {HRLW, true, -1, 27, "2"}}},  // 65
        {"32000", "Kerkrade Centrum", 7, 0, HVK, LKR, {{HRLW, true, -1, 8, "1"}, {HRL, true, 11, 15, "1"}, {LG, true, -1, 19, "2"}, {EGH, true, -1, 22, "2"}}},  // 66
        {"18900", "Maastricht", 8, 0, AAC, HVK, {{HZR, true, 59, 61, "~"}, {EGHM, true, -1, 65, "1"}, {LG, true, 68, 73}, {HRL, true, 77, 79, "~4"}, {HRLW, false, -1, -1}}, -1, 0, 2},  // 67
        {"18900", "Luik-Guillemins", 8, 0, AAC, HVK, {{HZR, true, 59, 61, "~"}, {EGHM, true, -1, 65, "1"}, {LG, true, 68, 73}, {HRL, true, 77, 79, "~4"}, {HRLW, false, -1, -1}}, -1, 0, 1},  // 68
        {"18900", "Aachen Hbf", 8, 0, HVK, AAC, {{HRL, true, 45, 48, "1"}, {LG, true, -1, 52, "3"}, {EGHM, true, -1, 55, "1"}, {HZR, true, 59, 60}}},  // 69
        // ---- Oost/Zeeland (GTFS dinsdag 24 november 2026) ----
        // IC 3600 Zwolle - Deventer - Arnhem - Nijmegen - 's-Hertogenbosch - Breda - Roosendaal, elk uur door naar Vlissingen.
        // Zwolle :20 naar Vlissingen (aankomst :11, keert, :18 terug), Zwolle :50 naar Roosendaal (aankomst :33, keert, :57 terug).
        {"3600", "Vlissingen", 1, 0, ZWOLLE, VLISSINGEN, {{"Zwolle", true, -1, 20, "10"}, {"Wijhe", true, -1, 29, "1"}, {"Olst", true, -1, 36, "~2"},
            {"Deventer", true, 44, 45, "4b"}, {"Zutphen", true, 56, 58, "3"}, {"Dieren", true, -1, 67, "2"}, {"Arnhem Centraal", true, 79, 83, "7"},
            {"Nijmegen", true, 95, 99, "3b"}, {"Oss", true, 114, 115, "1"}, {"'s-Hertogenbosch", true, 127, 131, "~7"}, {"Tilburg", true, 146, 148, "~3"},
            {"Breda", true, 160, 165, "8"}, {"Etten-Leur", true, -1, 173, "2"}, {"Roosendaal", true, 183, 187, "3a"}, {"Bergen op Zoom", true, -1, 197, "1"},
            {"Rilland-Bath", true, -1, 207, "1"}, {"Krabbendijke", true, -1, 211, "2"}, {"Kruiningen-Yerseke", true, -1, 217, "2"},
            {"Kapelle-Biezelinge", true, -1, 223, "1"}, {"Goes", true, -1, 228, "1"}, {"Arnemuiden", true, -1, 238, "2"}, {"Middelburg", true, -1, 244, "1"},
            {"Vlissingen Souburg", true, -1, 248, "1"}, {"Vlissingen", true, 251, -1, "3"}}, 72, -240, 2},  // 70
        {"3600", "Roosendaal", 1, 0, ZWOLLE, ROOSENDAAL, {{"Zwolle", true, -1, 20, "10"}, {"Wijhe", true, -1, 29, "1"}, {"Olst", true, -1, 36, "~2"},
            {"Deventer", true, 44, 45, "3"}, {"Zutphen", true, 56, 58, "3"}, {"Dieren", true, -1, 67, "2"}, {"Arnhem Centraal", true, 79, 83, "7"},
            {"Nijmegen", true, 95, 99, "3b"}, {"Oss", true, 114, 115, "1"}, {"'s-Hertogenbosch", true, 127, 131, "~7"}, {"Tilburg", true, 146, 148, "~3"},
            {"Breda", true, 160, 165, "8"}, {"Etten-Leur", true, -1, 173, "2"}, {"Roosendaal", true, 183, -1, "3a"}}, 73, -210, 1},  // 71
        {"3600", "Zwolle", 1, 0, VLISSINGEN, ZWOLLE, {{"Vlissingen", true, -1, 18, "3"}, {"Vlissingen Souburg", true, -1, 22, "2"}, {"Middelburg", true, -1, 26, "2"},
            {"Arnemuiden", true, -1, 31, "1"}, {"Goes", true, -1, 41, "2"}, {"Kapelle-Biezelinge", true, -1, 46, "2"}, {"Kruiningen-Yerseke", true, -1, 52, "1"},
            {"Krabbendijke", true, -1, 58, "1"}, {"Rilland-Bath", true, -1, 62, "2"}, {"Bergen op Zoom", true, -1, 72, "2"}, {"Roosendaal", true, 82, 87, "3a"},
            {"Etten-Leur", true, -1, 97, "1"}, {"Breda", true, 105, 109, "3"}, {"Tilburg", true, 122, 124, "1"}, {"'s-Hertogenbosch", true, 140, 144, "1"},
            {"Oss", true, -1, 155, "2"}, {"Nijmegen", true, 172, 174, "1a"}, {"Arnhem Centraal", true, 187, 191, "3"}, {"Dieren", true, 202, 203, "1"},
            {"Zutphen", true, 212, 213, "3"}, {"Deventer", true, 225, 226, "3"}, {"Olst", true, -1, 233, "~3"}, {"Wijhe", true, -1, 239, "2"},
            {"Zwolle", true, 250, -1, "10"}}, 70, -240, 2},  // 72
        {"3600", "Zwolle", 1, 0, ROOSENDAAL, ZWOLLE, {{"Roosendaal", true, -1, 57, "3a"},
            {"Etten-Leur", true, -1, 67, "1"}, {"Breda", true, 75, 79, "3"}, {"Tilburg", true, 92, 94, "1"}, {"'s-Hertogenbosch", true, 110, 114, "1"},
            {"Oss", true, -1, 125, "2"}, {"Nijmegen", true, 142, 144, "1a"}, {"Arnhem Centraal", true, 157, 161, "3"}, {"Dieren", true, 172, 173, "1"},
            {"Zutphen", true, 182, 183, "3"}, {"Deventer", true, 195, 196, "4"}, {"Olst", true, -1, 203, "~3"}, {"Wijhe", true, -1, 209, "2"},
            {"Zwolle", true, 220, -1, "10"}}, 71, -150, 2},  // 73
        // Keolis (blauwnet) SPR 7900 Zwolle - Enschede elk halfuur (Zwolle :22/:52, keert in Enschede op 3) en de snelle
        // stoptrein 17900 elk uur (Zwolle :42; vanuit Enschede :31). Stadler FLIRT 3 in Keolis-kleuren (materieel 9).
        {"7900", "Enschede", 9, 0, ZWOLLE, ENSCHEDE, {{"Zwolle", true, -1, 22, "8"}, {"Heino", true, 29, 31, "2"}, {"Raalte", true, 35, 36, "2"},
            {"Nijverdal", true, 43, 47, "1"}, {"Wierden", true, 52, 55, "1"}, {"Almelo", true, 59, 60, "~2"}, {"Almelo de Riet", true, -1, 63, "2"},
            {"Borne", true, -1, 68, "1"}, {"Hengelo", true, 73, 77, "~3"}, {"Enschede Kennispark", true, -1, 81, "2"}, {"Enschede", true, 86, -1, "3"}}, 75, -60},  // 74
        {"7900", "Zwolle", 9, 0, ENSCHEDE, ZWOLLE, {{"Enschede", true, -1, 4, "3"}, {"Enschede Kennispark", true, -1, 8, "1"}, {"Hengelo", true, 12, 16, "~2"},
            {"Borne", true, -1, 21, "2"}, {"Almelo de Riet", true, -1, 27, "1"}, {"Almelo", true, -1, 30, "~4"}, {"Wierden", true, 34, 36, "3"},
            {"Nijverdal", true, 41, 43, "2"}, {"Raalte", true, 50, 54, "1"}, {"Heino", true, 58, 60, "1"}, {"Zwolle", true, 69, -1, "8"}}, 74, -90},  // 75
        {"17900", "Enschede", 9, 0, ZWOLLE, ENSCHEDE, {{"Zwolle", true, -1, 42, "9"}, {"Heino", false, -1, -1}, {"Raalte", true, -1, 52, "2"},
            {"Nijverdal", true, 60, 61, "1"}, {"Wierden", false, -1, -1}, {"Almelo", true, 69, 70, "~2"}, {"Borne", false, -1, -1},
            {"Hengelo", true, 81, 82, "~3"}, {"Enschede", true, 89, -1, "4a"}}, 77, -60, 2},  // 76
        {"17900", "Zwolle", 9, 0, ENSCHEDE, ZWOLLE, {{"Enschede", true, -1, 31, "4a"}, {"Hengelo", true, 38, 39, "~2"}, {"Borne", false, -1, -1},
            {"Almelo", true, 49, 50, "~4"}, {"Wierden", false, -1, -1}, {"Nijverdal", true, 59, 60, "2"}, {"Raalte", true, -1, 68, "1"}, {"Heino", false, -1, -1},
            {"Zwolle", true, 78, -1, "9"}}, 76, -60, 2},  // 77
        // IC 2200/2300 Amsterdam - Rotterdam - Roosendaal - Vlissingen: het stuk vanaf Roosendaal (uit de richting Dordrecht)
        {"2200", "Vlissingen", 1, 0, RSN, VLISSINGEN, {{"Roosendaal", true, 30, 36, "4a"}, {"Bergen op Zoom", true, -1, 45, "1"}, {"Rilland-Bath", true, -1, 55, "1"},
            {"Krabbendijke", true, -1, 60, "2"}, {"Kruiningen-Yerseke", true, -1, 65, "2"}, {"Kapelle-Biezelinge", true, -1, 71, "1"}, {"Goes", true, -1, 76, "1"},
            {"Arnemuiden", true, -1, 86, "2"}, {"Middelburg", true, -1, 91, "1"}, {"Vlissingen Souburg", true, -1, 96, "1"}, {"Vlissingen", true, 99, -1, "3"}}, -1, 0, 2},  // 78
        {"2200", "Amsterdam Centraal", 1, 0, VLISSINGEN, RSN, {{"Vlissingen", true, -1, 51, "3"}, {"Vlissingen Souburg", true, -1, 55, "2"}, {"Middelburg", true, -1, 59, "2"},
            {"Arnemuiden", true, -1, 64, "1"}, {"Goes", true, 73, 74, "2"}, {"Kapelle-Biezelinge", true, -1, 79, "2"}, {"Kruiningen-Yerseke", true, -1, 84, "1"},
            {"Krabbendijke", true, -1, 90, "1"}, {"Rilland-Bath", true, -1, 94, "2"}, {"Bergen op Zoom", true, 104, 105, "2"}, {"Roosendaal", true, 114, 121, "4a"}}, 78, -60, 2},  // 79
        {"2300", "Vlissingen", 1, 0, RSN, VLISSINGEN, {{"Roosendaal", true, 60, 62, "4b"}, {"Bergen op Zoom", true, -1, 72, "1"}, {"Goes", true, -1, 91, "1"},
            {"Middelburg", true, -1, 103, "1"}, {"Vlissingen", true, 110, -1, "1"}}, -1, 0, 2},  // 80
        {"2300", "Amsterdam Centraal", 1, 0, VLISSINGEN, RSN, {{"Vlissingen", true, -1, 40, "1"}, {"Middelburg", true, -1, 46, "2"}, {"Goes", true, 57, 58, "2"},
            {"Bergen op Zoom", true, 78, 79, "2"}, {"Roosendaal", true, 88, 91, "4a"}}, 80, -120, 2},  // 81
        // SPR 7600 Zutphen - Arnhem - Nijmegen - Wijchen elk halfuur
        {"7600", "Wijchen", 3, 0, ZUTPHEN, WIJCHEN, {{"Zutphen", true, -1, 7, "1a"}, {"Brummen", true, -1, 12, "2"}, {"Dieren", true, 17, 18, "2"}, {"Rheden", true, -1, 23, "1"},
            {"Velp", true, -1, 27, "1"}, {"Arnhem Presikhaaf", true, -1, 30, "1"}, {"Arnhem Velperpoort", true, -1, 33, "1"}, {"Arnhem Centraal", true, 36, 41, "7"},
            {"Arnhem Zuid", true, -1, 46, "1"}, {"Elst", true, -1, 50, "~1"}, {"Nijmegen Lent", true, -1, 55, "2"}, {"Nijmegen", true, 59, 60, "4b"},
            {"Nijmegen Goffert", true, -1, 64, "1"}, {"Nijmegen Dukenburg", true, -1, 67, "1"}, {"Wijchen", true, 71, -1, "2"}}, 99, -90, 2},  // 82 (:59 in Nijmegen door spoor 4; 98: :29 door spoor 3, dan staat de IC 3000 er niet)
        {"7600", "Zutphen", 3, 0, WIJCHEN, ZUTPHEN, {{"Wijchen", true, -1, 18, "2"}, {"Nijmegen Dukenburg", true, -1, 22, "2"}, {"Nijmegen Goffert", true, -1, 25, "2"},
            {"Nijmegen", true, 29, 32, "1a"}, {"Nijmegen Lent", true, -1, 35, "1"}, {"Elst", true, -1, 40, "~2"}, {"Arnhem Zuid", true, -1, 44, "2"},
            {"Arnhem Centraal", true, 49, 55, "3"}, {"Arnhem Velperpoort", true, -1, 57, "2"}, {"Arnhem Presikhaaf", true, -1, 61, "2"}, {"Velp", true, -1, 64, "2"},
            {"Rheden", true, -1, 68, "2"}, {"Dieren", true, 73, 74, "1"}, {"Brummen", true, -1, 78, "1"}, {"Zutphen", true, 84, -1, "1a"}}, 82, -60, 2},  // 83
        // IC 3000/3100 (Den Helder/Schiphol -) Ede - Arnhem - Nijmegen, elk uur. De trein keert in Arnhem Centraal (kopmaken):
        // binnenkomst uit Ede als aparte rit tot Arnhem, daarna gekoppeld verder naar Nijmegen (en omgekeerd)
        {"3000", "Nijmegen", 6, 0, ARNW, ARNHEM, {{"Arnhem Centraal", true, 29, -1, "8"}}, -1, 0, 2},  // 84
        {"3000", "Nijmegen", 6, 0, ARNHEM, NIJMEGEN, {{"Arnhem Centraal", true, -1, 35, "8"}, {"Arnhem Zuid", false, -1, -1}, {"Elst", false, -1, -1},
            {"Nijmegen", true, 47, -1, "3a"}}, 84, 0, 2},  // 85
        {"3000", "Den Helder", 6, 0, NIJMEGEN, ARNHEM, {{"Nijmegen", true, -1, 13, "3a"}, {"Elst", false, -1, -1, "~2"}, {"Arnhem Zuid", false, -1, -1},
            {"Arnhem Centraal", true, 26, -1, "11"}}, 85, -60, 2},  // 86
        {"3000", "Den Helder", 6, 0, ARNHEM, ARNW, {{"Arnhem Centraal", true, -1, 31, "11"}}, 86, 0, 2},  // 87
        {"3100", "Nijmegen", 5, 0, ARNW, ARNHEM, {{"Arnhem Centraal", true, 45, -1, "8"}}, -1, 0, 2},  // 88
        {"3100", "Nijmegen", 5, 0, ARNHEM, NIJMEGEN, {{"Arnhem Centraal", true, -1, 50, "8"}, {"Arnhem Zuid", false, -1, -1}, {"Elst", false, -1, -1},
            {"Nijmegen", true, 62, -1, "4a"}}, 88, 0, 2},  // 89
        {"3100", "Schiphol Airport", 5, 0, NIJMEGEN, ARNHEM, {{"Nijmegen", true, -1, 28, "4a"}, {"Elst", false, -1, -1, "~2"}, {"Arnhem Zuid", false, -1, -1},
            {"Arnhem Centraal", true, 40, -1, "11"}}, 89, -60, 2},  // 90
        {"3100", "Schiphol Airport", 5, 0, ARNHEM, ARNW, {{"Arnhem Centraal", true, -1, 45, "11"}}, 90, 0, 2},  // 91
        // IC 1700 (Den Haag - Utrecht - Deventer -) Almelo - Hengelo - Enschede elk halfuur; SPR 7000 (Apeldoorn - Deventer -) Wierden - Almelo
        // (keert in Enschede in een half uur: om en om op spoor 1 en 2, anders staat de vorige trein nog op het spoor; 96/97 hieronder)
        {"1700", "Enschede", 1, 0, WRD, ENSCHEDE, {{"Wierden", false, -1, 20.5, "1"}, {"Almelo", true, 24, 25, "~2"}, {"Hengelo", true, 36, 37, "~3"},
            {"Enschede", true, 44, -1, "1"}}, -1, 0, 2},  // 92
        {"1700", "Den Haag Centraal", 1, 0, ENSCHEDE, WRD, {{"Enschede", true, -1, 15, "1"}, {"Hengelo", true, 22, 23, "~2"}, {"Almelo", true, 34, 35, "~4"},
            {"Wierden", false, -1, -1, "2"}}, 92, -60, 2},  // 93
        {"7000", "Almelo", 4, 0, WRD, ALMELO, {{"Wierden", true, -1, 66, "1"}, {"Almelo", true, 70, -1, "3"}}},  // 4 min later dan echt: anders kruist hij in Almelo de vertrekkende IC 1700 (:05)  // 94
        {"7000", "Apeldoorn", 4, 0, ALMELO, WRD, {{"Almelo", true, -1, 23, "3"}, {"Wierden", true, -1, 28, "2"}}, 94, -60},  // 95
        {"1700", "Enschede", 1, 0, WRD, ENSCHEDE, {{"Wierden", false, -1, 20.5, "1"}, {"Almelo", true, 24, 25, "~2"}, {"Hengelo", true, 36, 37, "~3"},
            {"Enschede", true, 44, -1, "2"}}, -1, 0, 1},  // 96
        {"1700", "Den Haag Centraal", 1, 0, ENSCHEDE, WRD, {{"Enschede", true, -1, 15, "2"}, {"Hengelo", true, 22, 23, "~2"}, {"Almelo", true, 34, 35, "~4"},
            {"Wierden", false, -1, -1, "2"}}, 96, -60, 1},  // 97
        {"7600", "Wijchen", 3, 0, ZUTPHEN, WIJCHEN, {{"Zutphen", true, -1, 7, "1a"}, {"Brummen", true, -1, 12, "2"}, {"Dieren", true, 17, 18, "2"}, {"Rheden", true, -1, 23, "1"},
            {"Velp", true, -1, 27, "1"}, {"Arnhem Presikhaaf", true, -1, 30, "1"}, {"Arnhem Velperpoort", true, -1, 33, "1"}, {"Arnhem Centraal", true, 36, 41, "7"},
            {"Arnhem Zuid", true, -1, 46, "1"}, {"Elst", true, -1, 50, "~1"}, {"Nijmegen Lent", true, -1, 55, "2"}, {"Nijmegen", true, 59, 60, "3b"},
            {"Nijmegen Goffert", true, -1, 64, "1"}, {"Nijmegen Dukenburg", true, -1, 67, "1"}, {"Wijchen", true, 71, -1, "2"}}, 83, -90, 1},  // 98
        {"7600", "Zutphen", 3, 0, WIJCHEN, ZUTPHEN, {{"Wijchen", true, -1, 18, "2"}, {"Nijmegen Dukenburg", true, -1, 22, "2"}, {"Nijmegen Goffert", true, -1, 25, "2"},
            {"Nijmegen", true, 29, 32, "1a"}, {"Nijmegen Lent", true, -1, 35, "1"}, {"Elst", true, -1, 40, "~2"}, {"Arnhem Zuid", true, -1, 44, "2"},
            {"Arnhem Centraal", true, 49, 55, "3"}, {"Arnhem Velperpoort", true, -1, 57, "2"}, {"Arnhem Presikhaaf", true, -1, 61, "2"}, {"Velp", true, -1, 64, "2"},
            {"Rheden", true, -1, 68, "2"}, {"Dieren", true, 73, 74, "1"}, {"Brummen", true, -1, 78, "1"}, {"Zutphen", true, 84, -1, "1a"}}, 98, -60, 1},  // 99
        // ---- Noord (GTFS woensdag 9 december 2026) ----
        // SPR 6100 Zwolle - Groningen elk halfuur (SNG); keert in Groningen in 4 minuten op spoor 6, in Zwolle op 15
        {"6100", "Groningen", 3, 0, ZWOLLE, GRONINGEN, {{"Zwolle", true, -1, 23, "15"}, {"Meppel", true, -1, 38, "3"}, {"Hoogeveen", true, -1, 49, "1"},
            {"Beilen", true, -1, 58, "2"}, {"Assen", true, -1, 67, "3"}, {"Haren", true, -1, 79, "2"}, {"Groningen Europapark", true, -1, 85, "~3"},
            {"Groningen", true, 88, -1, "6"}}, 101, -60},  // 100
        {"6100", "Zwolle", 3, 0, GRONINGEN, ZWOLLE, {{"Groningen", true, -1, 2, "6"}, {"Groningen Europapark", true, -1, 5, "4"}, {"Haren", true, -1, 9, "1"},
            {"Assen", true, -1, 22, "1"}, {"Beilen", true, -1, 32, "1"}, {"Hoogeveen", true, -1, 40, "2"}, {"Meppel", true, -1, 51, "2"},
            {"Zwolle", true, 67, -1, "15"}}, 100, -90},  // 101
        // Vechtdallijn Zwolle - Emmen (blauwnet, GTW in Vechtdallijnen-kleuren): sneltrein 3800 (Zwolle :22) en stoptrein 8000
        // (Zwolle :52) elk uur; grotendeels enkelspoor (kruisen in Dalfsen en Mariënberg). Keren in Emmen (3800 -> 8000 op 1,
        // 8000 -> 3800 op 2) en in Zwolle op spoor 16.
        {"3800", "Emmen", 11, 0, ZWOLLE, EMMEN, {{"Zwolle", true, -1, 22, "16"}, {"Dalfsen", true, 29, 30, "2"}, {"Ommen", true, 36, 37, "2"},
            {"Mari\xEBnberg", true, -1, 44, "2"}, {"Hardenberg", true, -1, 49, "2"}, {"Gramsbergen", false, -1, -1}, {"Coevorden", true, 58, 60, "1"},
            {"Dalen", false, -1, -1}, {"Nieuw Amsterdam", true, 66, 67, "1"}, {"Emmen Zuid", true, -1, 71, "2"}, {"Emmen", true, 75, -1, "1"}}, 105, -60, 2},  // 102
        {"8000", "Emmen", 10, 0, ZWOLLE, EMMEN, {{"Zwolle", true, -1, 22, "16"}, {"Dalfsen", true, 29, 30, "2"}, {"Ommen", true, 36, 37, "2"},
            {"Mari\xEBnberg", true, -1, 44, "2"}, {"Hardenberg", true, -1, 49, "2"}, {"Gramsbergen", true, -1, 54, "2"}, {"Coevorden", true, 60, 62, "1"},
            {"Dalen", true, -1, 65, "1"}, {"Nieuw Amsterdam", true, 70, 71, "1"}, {"Emmen Zuid", true, 74, 75, "2"}, {"Emmen", true, 80, -1, "2"}}, 104, -60, 1},  // 103
        {"8000", "Zwolle", 10, 0, EMMEN, ZWOLLE, {{"Emmen", true, -1, 11, "1"}, {"Emmen Zuid", true, 14, 16, "1"}, {"Nieuw Amsterdam", true, 19, 20, "2"},
            {"Dalen", true, -1, 25, "1"}, {"Coevorden", true, 28, 30, "2"}, {"Gramsbergen", true, -1, 36, "1"}, {"Hardenberg", true, -1, 40, "1"},
            {"Mari\xEBnberg", true, -1, 46, "1"}, {"Ommen", true, 52, 53, "1"}, {"Dalfsen", true, -1, 60, "1"}, {"Zwolle", true, 68, -1, "16"}}, 102, -90, 1},  // 104
        {"3800", "Zwolle", 11, 0, EMMEN, ZWOLLE, {{"Emmen", true, -1, 15, "2"}, {"Emmen Zuid", true, -1, 20, "1"}, {"Nieuw Amsterdam", true, 23, 24, "2"},
            {"Dalen", false, -1, -1}, {"Coevorden", true, 31, 32, "2"}, {"Gramsbergen", false, -1, -1}, {"Hardenberg", true, -1, 40, "1"},
            {"Mari\xEBnberg", true, -1, 46, "1"}, {"Ommen", true, 52, 53, "1"}, {"Dalfsen", true, -1, 60, "1"}, {"Zwolle", true, 68, -1, "16"}}, 103, -90, 2},  // 105
        // Arriva Groningen - Leeuwarden (GTW): sneltrein 37300 en stoptrein 37400, elk halfuur. In Leeuwarden gaat de
        // sneltrein verder als stoptrein (op 8) en omgekeerd (op 6b); in Groningen keren ze op 3 (37300) en 2 (37400).
        // (In werkelijkheid rijdt een deel door naar Groningen Europapark.)
        {"37300", "Leeuwarden", 12, 0, GRONINGEN, LEEUWARDEN, {{"Groningen", true, -1, 9, "3"}, {"Zuidhorn", false, -1, -1}, {"Grijpskerk", false, -1, -1},
            {"Buitenpost", true, -1, 25, "2"}, {"De Westereen", false, -1, -1}, {"Feanw\xE2lden", true, 33, 34, "1"}, {"Hurdegaryp", false, -1, -1},
            {"Leeuwarden Camminghaburen", false, -1, -1}, {"Leeuwarden", true, 45, -1, "8"}}, 107, -60},  // 106
        {"37300", "Groningen", 12, 0, LEEUWARDEN, GRONINGEN, {{"Leeuwarden", true, -1, 16, "6b"}, {"Leeuwarden Camminghaburen", false, -1, -1},
            {"Hurdegaryp", false, -1, -1}, {"Feanw\xE2lden", true, -1, 25, "2"}, {"De Westereen", false, -1, -1}, {"Buitenpost", false, -1, -1},
            {"Grijpskerk", false, -1, -1}, {"Zuidhorn", true, -1, 41, "1"}, {"Groningen", true, 51, -1, "3"}}, 108, -60},  // 107
        {"37400", "Leeuwarden", 7, 0, GRONINGEN, LEEUWARDEN, {{"Groningen", true, -1, 24, "2"}, {"Zuidhorn", true, -1, 32, "2"}, {"Grijpskerk", true, -1, 38, "1"},
            {"Buitenpost", true, -1, 45, "2"}, {"De Westereen", true, -1, 51, "1"}, {"Feanw\xE2lden", true, 54, 55, "1"}, {"Hurdegaryp", true, -1, 60, "2"},
            {"Leeuwarden Camminghaburen", true, -1, 65, "1"}, {"Leeuwarden", true, 71, -1, "6b"}}, 109, -60},  // 108
        {"37400", "Groningen", 7, 0, LEEUWARDEN, GRONINGEN, {{"Leeuwarden", true, -1, 20, "8"}, {"Leeuwarden Camminghaburen", true, -1, 23, "1"},
            {"Hurdegaryp", true, -1, 29, "1"}, {"Feanw\xE2lden", true, 33, 34, "2"}, {"De Westereen", true, -1, 37, "2"}, {"Buitenpost", true, 43, 44, "1"},
            {"Grijpskerk", true, -1, 51, "2"}, {"Zuidhorn", true, -1, 57, "1"}, {"Groningen", true, 66, -1, "2"}}, 106, -30},  // 109
        // ---- Utrecht - Gouda (GTFS december 2026) ----
        // IC 500/600/1700 uit Den Haag (de mist in voorbij Gouda) komen via Woerden aan de noordkant van Utrecht binnen
        // (500/600 op 12, 1700 op 11) en keren daar: de rit verder naar Groningen/Leeuwarden/Enschede is gekoppeld (15, 16, 21)
        {"500", "Groningen", 5, 0, GDH, UTC, {{GD, true, 57, 59, "5"}, {GDG, false, -1, -1, "2"}, {WD, false, -1, -1, "5"}, {UT, true, 77, -1, "12"}}, -1, 0, 1},  // 110
        {"600", "Leeuwarden", 5, 0, GDH, UTC, {{GD, true, 57, 59, "5"}, {GDG, false, -1, -1, "2"}, {WD, false, -1, -1, "5"}, {UT, true, 77, -1, "12"}}, -1, 0, 2},  // 111
        {"1700", "Enschede", 5, 0, GDH, UTC, {{GD, true, 43, 44, "3"}, {GDG, false, -1, -1, "2"}, {WD, false, -1, -1, "5"}, {UT, true, 62, -1, "11"}}},  // 112
        // IC 2000 en 2800 Utrecht - Gouda - Rotterdam (VIRM; voorbij Gouda de mist in). Keren in Utrecht in 6 minuten (2000 en 2800 op 9, de 2800 van :30 tot :35 na de IC 1700 naar Den Haag; spoor 8 is vanaf Woerden onbereikbaar; op 11/12 stak de kerende trein over de wissel waar de IC 1700 naar Amersfoort langs moet)
        {"2000", "Rotterdam Centraal", 1, 0, UTC, GDR, {{UT, true, -1, 18, "9"}, {WD, false, -1, -1, "1"}, {GDG, false, -1, -1, "4"}, {GD, true, 36, 37, "8"}}, 114, -30},  // 113
        {"2000", "Utrecht Centraal", 1, 0, GDR, UTC, {{GD, true, 23, 24, "3"}, {GDG, false, -1, -1, "2"}, {WD, false, -1, -1, "5"}, {UT, true, 42, -1, "9"}}},  // 114
        {"2800", "Rotterdam Centraal", 1, 0, UTC, GDR, {{UT, true, -1, 35, "9"}, {WD, false, -1, -1, "1"}, {GDG, false, -1, -1, "4"}, {GD, true, 53, 54, "8"}}, 116, 0},  // 115
        {"2800", "Utrecht Centraal", 1, 0, GDR, UTC, {{GD, true, 8, 9, "3"}, {GDG, false, -1, -1, "2"}, {WD, false, -1, -1, "5"}, {UT, true, 30, -1, "9"}}},  // 116
    };
    for (size_t k = 0; k < defs.size(); k++)  // controle op de vaste indexen hierboven (linkFrom)
        if (std::string(defs[k].number) == "8500" && (int)k != (defs[k].exit == KPN ? 34 : 35)) printf("LET OP: SPR 8500 staat op index %zu\n", k);
    // namen (bestemmingsborden) en materieel: alles wat de treinen kunnen tonen is hier al bekend
    for (const char* n : {CS, ES, BE, BX, VU, DB, ZB, GM, CL, HC, HT, UL, UV, UT}) nameIndex(n);
    for (const char* n : {UO, BH, DD, AMF, AS, AV, NK, PT, EM, HD, NS, TH, WZ, ZL}) nameIndex(n);
    for (const char* n : {HBV, HTH, HM, HBW}) nameIndex(n);
    for (const char* n : {DEU, HRS, BLR, VL, GP, HZE, MZ, WT, RM, ECH, SUS, STD, GLO, SPB, SCN, NUT, HB, HRL, GLN, NM, NMH, MMH, CK, BMR, VB, VR, TG, RV, SWM,
                          LG, EGHM, EGH, HRLW, HZR}) nameIndex(n);
    for (const char* n : {"Zwolle Stadshagen", "Kampen", "Kampen Zuid", "Dronten", "Lelystad Centrum"}) nameIndex(n);
    for (const char* n : {"Wijhe", "Olst", "Deventer", "Zutphen", "Brummen", "Dieren", "Rheden", "Velp", "Arnhem Presikhaaf", "Arnhem Velperpoort",
                          "Arnhem Centraal", "Arnhem Zuid", "Elst", "Nijmegen Lent", "Nijmegen Goffert", "Nijmegen Dukenburg", "Wijchen", "Oss",
                          "Etten-Leur", "Roosendaal", "Bergen op Zoom", "Rilland-Bath", "Krabbendijke", "Kruiningen-Yerseke", "Kapelle-Biezelinge", "Goes",
                          "Arnemuiden", "Middelburg", "Vlissingen Souburg", "Vlissingen", "Heino", "Raalte", "Nijverdal", "Wierden", "Almelo",
                          "Almelo de Riet", "Borne", "Hengelo", "Enschede Kennispark", "Enschede"}) nameIndex(n);
    for (const char* n : {"Meppel", "Hoogeveen", "Beilen", "Assen", "Haren", "Groningen Europapark", "Groningen", "Steenwijk", "Wolvega", "Heerenveen",
                          "Akkrum", "Grou-Jirnsum", "Leeuwarden", "Zuidhorn", "Grijpskerk", "Buitenpost", "De Westereen", "Feanw\xE2lden", "Hurdegaryp",
                          "Leeuwarden Camminghaburen", "Dalfsen", "Ommen", "Mari\xEBnberg", "Hardenberg", "Gramsbergen", "Coevorden", "Dalen",
                          "Nieuw Amsterdam", "Emmen Zuid", "Emmen"}) nameIndex(n);
    for (const char* n : LINE_AK) nameIndex(n);
    for (const char* n : {ULR, UTT, VTN, WD, GDG, GD, BDG, APN}) nameIndex(n);
    for (const char* n : {OW, TB, TBUS, TBR, GZ, BD, RTD, BLK, RTZ, LMB, BRD, ZWD, DDRS, SDM, DTC, DT, RSW, MW, GVH, GVC, LAA, MH, VST, DVK, LDC, SSH, NVP,
                          HFD, SHL, ASZD}) nameIndex(n);
    for (const Def& d : defs) nameIndex(d.dest);
    for (auto& sk : stock_) { sk->applyTsCab(); sk->build(atlas, names_); sk->applyTsSeats(); }
    defs_ = std::move(defs);
}

bool Traffic::build(const World& world, const Railways& rail, const Stations& st, std::string& err, const std::string& cacheIn, const std::string& cacheOut) {
    auto tSetup = std::chrono::steady_clock::now();
    const std::vector<Def>& defs = defs_;
    // cacheIn: een of meer bestanden ("a|b"), het eerste dat klopt wordt gebruikt
    bool cacheOk = false;
    if (!cacheIn.empty() && !verbose) {
        uint64_t key = inputKey(world, st);
        for (size_t q = 0, e; q <= cacheIn.size() && !cacheOk; q = e + 1) {
            e = cacheIn.find('|', q);
            if (e == std::string::npos) e = cacheIn.size();
            std::string f = cacheIn.substr(q, e - q);
            if (!f.empty() && loadCache(f, key)) { cacheOk = true; printf("Dienstregeling uit %s\n", f.c_str()); }
        }
    }
    if (!cacheOk) {
    patterns_.clear();
    warnings_.clear();
    std::string log;
    // Een serie zonder route (bijv. een gat in de spoordata) wordt overgeslagen; de rest rijdt gewoon.
    std::vector<int> patOf(defs.size(), -1);  // def-index -> patroon-index
    // Alle series tegelijk opbouwen over de processorkernen (het routezoeken is per serie onafhankelijk); een rit die kopmaakt
    // op een eerdere serie (linkFrom eerder in de lijst) wacht tot die klaar is (niveau 1, 2, ...). Daarna in de volgorde
    // van de lijst achter elkaar zetten: zelfde indexen en uitkomst als één voor één.
    struct Job { std::unique_ptr<Pattern> p; bool ok = false, skipped = false; std::string perr; int level = 0; };
    std::vector<Job> jobs(defs.size());
    int maxLevel = 0;
    for (size_t di = 0; di < defs.size(); di++) {
        const Def& d = defs[di];
        auto p = std::make_unique<Pattern>();
        p->def = d;
        p->defIdx = (int)di;
        if (d.linkFrom >= 0) {
            p->linkDef = d.linkFrom;
            if (d.linkFrom < (int)di) jobs[di].level = jobs[d.linkFrom].level + 1;
            else p->def.linkFrom = -1;  // koppeling naar een latere serie: pas na afloop leggen
        }
        maxLevel = std::max(maxLevel, jobs[di].level);
        p->number = d.number;
        p->dest = d.dest;
        // "noord" = van Eindhoven af (richting Utrecht); volgorde van de eindpunten langs de lijn
        auto rankOf = [](End e) { return e == EAST || e == HELMOND || e == TILBURG ? 0 : e == DENBOSCH || e == NORTH ? 4 : e == TIEL ? 6 : 12; };
        // lijn naar Alkmaar: "noord" = van Utrecht af (volgorde van de eindpunten langs de lijn)
        auto akOrder = [](End e) {
            switch (e) { case UTO: return 0; case BKL: return 2; case BKW: return 3; case DVZ: return 4; case ASD: return 5; case HLM: return 6;
                         case HRN: return 7; case BVW: return 8; case UITG: return 9; case AKM: return 10; case AKN: return 11;
                         case ZWOLLE: return 20; case KPN: return 21; case LLW: return 30; case LLS: return 31; case ZWN: return 40;
                         case TBU: return 50; case DDZS: return 51; case DDR: return 52; case RTC: return 53; case DHC: return 54; case LDN: return 55;
                         case ASZ: return 56;
                         // Limburg: "noord" = richting Eindhoven/Nijmegen
                         case NIJMEGEN: return -5; case DEURNE: return -3; case WEERT: return -6; case VENRAY: return -7; case VENLO: return -10;
                         case ROERMOND: return -20; case SITTARD: return -25; case SMS: return -26; case HEERLEN: return -30; case HVK: return -31;
                         case LKR: return -33; case AAC: return -34;
                         // Oost/Zeeland: "noord" = richting Zwolle/Enschede (vanuit Zwolle: richting Vlissingen of Enschede)
                         case VLISSINGEN: return 60; case ROOSENDAAL: return 61; case RSN: return 62; case WIJCHEN: return 63; case ARNHEM: return 64;
                         case ARNW: return 65; case ZUTPHEN: return 66; case WRD: return 67; case ALMELO: return 68; case ENSCHEDE: return 69;
                         // Noord: "noord" = van Zwolle/Lelystad/Utrecht af (Groningen - Leeuwarden: richting Leeuwarden)
                         case GRONINGEN: return 80; case LEEUWARDEN: return 81; case EMMEN: return 82;
                         // Gouda/Alphen: "noord" = van Utrecht af
                         case GDH: return 90; case GDR: return 91; case ALPHEN: return 92;
                         default: return -1; }  // Kamperlijn: "noord" = richting Kampen
        };
        if (akEnd(d.origin) || akEnd(d.exit)) p->north = akOrder(d.exit) > akOrder(d.origin);
        else if (zwEnd(d.origin) || zwEnd(d.exit)) p->north = d.exit == ZWOLLE || d.exit == ZWN || d.exit == AMFE;  // richting Zwolle
        else p->north = d.origin == EAST || d.origin == HELMOND || (d.exit != EAST && d.exit != HELMOND && rankOf(d.origin) < rankOf(d.exit));
        p->rs = stock_[d.stock].get();
        jobs[di].p = std::move(p);
    }
    unsigned nThreads = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    for (int lvl = 0; lvl <= maxLevel; lvl++) {
        std::vector<size_t> todo;
        for (size_t di = 0; di < defs.size(); di++) {
            if (jobs[di].level != lvl) continue;
            const Def& d = defs[di];
            if (const char* only = getenv("OV_ONLYSERIES")) {  // test: alleen deze series (komma's), bijv. "5100,5000"
                std::string o = std::string(",") + only + ",";
                if (o.find(std::string(",") + d.number + ",") == std::string::npos) { jobs[di].skipped = true; continue; }
            }
            if (lvl > 0) {
                const Job& src = jobs[d.linkFrom];
                if (!src.ok) { jobs[di].skipped = true; continue; }  // aansluitende rit ontbreekt
                jobs[di].p->linkTerminal = src.p->terminal;
                jobs[di].p->linkDir = src.p->terminalDir * -1.0f;
            }
            todo.push_back(di);
        }
        std::atomic<size_t> next{0};
        auto work = [&]() {
            for (size_t k; (k = next++) < todo.size();) {
                Job& j = jobs[todo[k]];
                j.ok = buildPattern(*j.p, world, rail, st, j.perr);
                if (j.ok) {
                    std::string tl;
                    timetable(*j.p, tl);
                    j.p->info += tl;
                }
            }
        };
        std::vector<std::thread> pool;
        for (unsigned t = 1; t < std::min<unsigned>(nThreads, (unsigned)todo.size()); t++) pool.emplace_back(work);
        work();
        for (auto& t : pool) t.join();
    }
    for (size_t di = 0; di < defs.size(); di++) {
        const Def& d = defs[di];
        Job& j = jobs[di];
        if (j.skipped) { warnings_ += "overgeslagen: " + std::string(d.number) + " naar " + d.dest + " (aansluitende rit ontbreekt)\n"; continue; }
        if (!j.ok) {
            warnings_ += "overgeslagen: " + std::string(d.number) + " naar " + d.dest + ": " + j.perr + "\n";
            printf("Trein %s naar %s overgeslagen: %s\n", d.number, d.dest, j.perr.c_str());
            continue;
        }
        if (d.linkFrom >= 0 && d.linkFrom < (int)di) j.p->def.linkFrom = patOf[d.linkFrom];
        patOf[di] = (int)patterns_.size();
        patterns_.push_back(std::move(j.p));
    }
    if (patterns_.empty()) { err = "Geen enkele treinserie kon worden opgebouwd. " + warnings_; return false; }
    // koppelingen naar series die later in de lijst stonden
    for (auto& p : patterns_)
        if (p->linkDef >= 0 && p->def.linkFrom < 0) p->def.linkFrom = patOf[p->linkDef];
    printf("[tijd] setup: na routes %.2f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tSetup).count());
    // controle: rijden twee tegengestelde series ergens over hetzelfde spoor? (zou kunnen vastlopen)
    {
        std::map<std::pair<int, int>, std::vector<std::pair<int, int>>> grid;  // cel -> (patroon, monster)
        for (size_t pi = 0; pi < patterns_.size(); pi++)
            for (size_t k = 0; k < patterns_[pi]->samples.size(); k += 2) {
                const Vec3& s = patterns_[pi]->samples[k];
                grid[{(int)std::floor(s.x / 10), (int)std::floor(s.z / 10)}].push_back({(int)pi, (int)k});
            }
        for (size_t a = 0; a < patterns_.size(); a++)
            for (size_t b = a + 1; b < patterns_.size(); b++) {
                const Pattern& A = *patterns_[a];
                const Pattern& Bp = *patterns_[b];
                // "noord" verschilt per lijn: bij Oost/Zeeland-series (die andere lijnen kruisen) alleen de echte rijrichting
                if (A.north == Bp.north && !ozEnd(A.def.origin) && !ozEnd(A.def.exit) && !ozEnd(Bp.def.origin) && !ozEnd(Bp.def.exit)) continue;
                // kopmaken: bij het keerpunt is hetzelfde spoor juist de bedoeling; verderop niet (8800: enkelspoor Woerden - Alphen,
                // daar moeten de twee richtingen elkaar in Bodegraven kruisen, anders lopen ze vast)
                const bool aFromB = A.def.linkFrom == (int)b, bFromA = Bp.def.linkFrom == (int)a;
                const float TURN = 1200.0f;
                auto nearTurn = [&](const Pattern& P, int k, bool atStart, bool atEnd) {
                    float d = k * SAMPLE, len = P.samples.size() * SAMPLE;
                    return (atStart && d < TURN) || (atEnd && len - d < TURN);
                };
                float shared = 0, from = -1;
                std::vector<int> hitA, hitB;
                for (size_t k = 0; k + 1 < A.samples.size(); k += 5) {
                    const Vec3& s = A.samples[k];
                    Vec3 da = A.samples[k + 1] - s;
                    bool hit = false;
                    for (int gx = -1; gx <= 1 && !hit; gx++)
                        for (int gz = -1; gz <= 1 && !hit; gz++) {
                            auto it = grid.find({(int)std::floor(s.x / 10) + gx, (int)std::floor(s.z / 10) + gz});
                            if (it == grid.end()) continue;
                            for (auto& e : it->second) {
                                if (e.first != (int)b || e.second + 1 >= (int)Bp.samples.size()) continue;
                                const Vec3& q = Bp.samples[e.second];
                                if (std::hypot(q.x - s.x, q.z - s.z) > 1.5f) continue;
                                Vec3 db = Bp.samples[e.second + 1] - q;
                                if (da.x * db.x + da.z * db.z < 0) {
                                    if ((aFromB || bFromA) && (nearTurn(A, (int)k, aFromB, bFromA) || nearTurn(Bp, e.second, bFromA, aFromB))) continue;
                                    hit = true;
                                    hitB.push_back(e.second);
                                    break;
                                }
                            }
                        }
                    if (hit) { shared += 5 * SAMPLE; if (from < 0) from = k * SAMPLE; hitA.push_back((int)k); }
                }
                // gedeelde stukken (beide richtingen): alles-of-niets reserveren, anders kunnen twee treinen er van weerszijden
                // in rijden en elkaar vasthouden (bijv. enkelspoor in de spoordata tussen Amsterdam Muiderpoort en Centraal)
                auto addRanges = [](std::vector<int> h, std::vector<std::pair<int, int>>& out, int n) {
                    std::sort(h.begin(), h.end());
                    for (size_t q = 0; q < h.size();) {
                        size_t e = q;
                        while (e + 1 < h.size() && h[e + 1] - h[e] < 30) e++;
                        if (h[e] - h[q] >= 10) out.push_back({std::max(0, h[q] - 50), std::min(n - 1, h[e] + 50)});  // ruime marge: bij een aansluiting liggen de sporen ook vlak voor het splitsen nog binnen de vrije ruimte
                        q = e + 1;
                    }
                };
                addRanges(hitA, patterns_[a]->contested, (int)A.samples.size());
                addRanges(hitB, patterns_[b]->contested, (int)Bp.samples.size());
                if (shared > 150) {
                    char b2[256];
                    snprintf(b2, sizeof(b2), "LET OP: %s %s en %s %s delen %.0f m spoor in tegengestelde richting (vanaf d=%.0f)\n", A.number.c_str(), A.dest.c_str(),
                             Bp.number.c_str(), Bp.dest.c_str(), shared, from);
                    patterns_[a]->info += b2;
                }
            }
    }
    printf("[tijd] setup: na tegenrichting-controle %.2f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tSetup).count());
    // gedeelde stukken per serie sorteren en samenvoegen
    for (auto& p : patterns_) {
        auto& c = p->contested;
        std::sort(c.begin(), c.end());
        std::vector<std::pair<int, int>> m;
        for (auto& r : c) {
            if (!m.empty() && r.first <= m.back().second + 10) m.back().second = std::max(m.back().second, r.second);
            else m.push_back(r);
        }
        c = m;
        if (!c.empty()) {
            std::string t = "   gedeeld met tegenrichting (alles-of-niets):";
            for (auto& r : c) {
                t += " " + std::to_string((int)(r.first * SAMPLE)) + "-" + std::to_string((int)(r.second * SAMPLE));
                if (verbose && r.first < (int)p->samples.size() && r.second < (int)p->samples.size()) {  // RD-coordinaten van begin en eind
                    const Vec3 &a = p->samples[r.first], &b = p->samples[r.second];
                    char cb[96];
                    snprintf(cb, sizeof cb, "[RD %.0f,%.0f..%.0f,%.0f]", rdX(a.x), rdY(a.z), rdX(b.x), rdY(b.z));
                    t += cb;
                }
            }
            p->info += t + "\n";
        }
    }
    }  // !cacheOk
    if (!cacheOk && !cacheOut.empty() && !verbose) saveCache(cacheOut, inputKey(world, st));
    printf("[tijd] setup: patronen klaar %.2f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - tSetup).count());
    // ritten: dag 0 en dag 1, halfuren van 05:30 tot 00:30
    int id = 1;
    struct Inst { double entry; int pat; double base; };
    std::vector<Inst> order;
    for (int day = 0; day < 2; day++)
        for (size_t pi = 0; pi < patterns_.size(); pi++)
            for (int slot = 11; slot <= 49; slot++) {
                const int hourly = patterns_[pi]->def.hourly;  // 1: alleen vanaf :30 (oneven halfuur), 2: alleen vanaf :00
                if (hourly && (slot % 2) != (hourly == 1 ? 1 : 0)) continue;
                double base = day * 86400.0 + slot * 1800.0;
                order.push_back({base + patterns_[pi]->entryRel, (int)pi, base});
            }
    // werkzaamheden Eindhoven - Boxtel (werk.h): ritten over dat stuk rijden niet (treinvervangende bussen Boxtel - Best -
    // Eindhoven). Een rit rijdt erover als zijn pad langs het spoor bij Best komt (halte of doorkomst Best van een andere rit)
    if (werkVandaag()) {
        std::vector<Vec3> best;
        for (const auto& p : patterns_)
            for (const StopTime& t : p->stops)
                if (t.station == "Best") best.push_back(p->path.pos(t.d));
        std::vector<bool> cut(patterns_.size(), false);
        int n = 0;
        for (size_t pi = 0; pi < patterns_.size(); pi++) {
            for (const Vec3& b : best) {
                Vec3 q = patterns_[pi]->path.pos(patterns_[pi]->path.closest(b.x, b.z));
                if (std::hypot(q.x - b.x, q.z - b.z) < 30.0f) { cut[pi] = true; break; }
            }
            n += cut[pi];
            if (cut[pi] && verbose) printf("  werk: %s %s rijdt niet\n", patterns_[pi]->number.c_str(), patterns_[pi]->dest.c_str());
        }
        order.erase(std::remove_if(order.begin(), order.end(), [&](const Inst& o) { return cut[o.pat]; }), order.end());
        printf("Werkzaamheden Eindhoven - Boxtel: %d series rijden niet (treinvervangende bussen)\n", n);
    }
    std::sort(order.begin(), order.end(), [](const Inst& a, const Inst& b) { return a.entry < b.entry; });
    services_.reserve(order.size());
    std::vector<double> baseOf;
    for (auto& o : order) {
        const Pattern& p = *patterns_[o.pat];
        Service s;
        s.id = id++;
        s.rs = p.rs;
        s.number = p.number;
        s.dest = p.dest;
        s.path = &p.path;
        s.entry = o.entry;
        s.entrySpeed = p.entrySpeed;
        s.zones = p.zones;
        s.stops = p.stops;
        s.lineMax = p.lineMax;
        for (StopTime& t : s.stops) { t.arr += o.base; t.dep += o.base; }
        s.destIdx = nameIndex(p.dest);
        for (const StopTime& t : s.stops) s.stopIdx.push_back(nameIndex(t.station));
        s.startAtStop = isTerm(p.def.origin);
        services_.push_back(s);
        serviceOf_.push_back(o.pat);
        baseOf.push_back(o.base);
    }
    // kopmaken in 's-Hertogenbosch: koppel elke rit vanaf Den Bosch aan de aankomende rit van de andere richting
    for (size_t i = 0; i < services_.size(); i++) {
        const Def& d = patterns_[serviceOf_[i]]->def;
        if (d.linkFrom < 0) continue;
        double want = baseOf[i] + d.linkBase * 60.0;
        for (size_t j = 0; j < services_.size(); j++)
            if (serviceOf_[j] == d.linkFrom && std::fabs(baseOf[j] - want) < 1) {
                if (services_[j].stops.back().arr > services_[i].stops[0].dep - 120) break;
                services_[j].next = &services_[i];
                services_[j].stops.back().dep = services_[i].stops[0].dep;
                services_[i].hasPred = true;
                break;
            }
    }
    return true;
}

// ============================ beveiliging en verloop ============================
bool Traffic::conflict(const Vec3& p, const Run* self) const {
    for (const Run& o : runs_) {
        if (&o == self) continue;
        if (p.x < o.bmin.x - CLEAR || p.x > o.bmax.x + CLEAR || p.z < o.bmin.z - CLEAR || p.z > o.bmax.z + CLEAR) continue;
        const std::vector<Vec3>& s = o.pat->samples;
        for (int k = o.i0; k <= o.i1 && k < (int)s.size(); k++) {
            float dx = s[k].x - p.x, dz = s[k].z - p.z;
            if (dx * dx + dz * dz < CLEAR * CLEAR && std::fabs(s[k].y - p.y) < 5.0f) return true;
        }
    }
    return false;
}

void Traffic::reserve(Run& r) {
    const std::vector<Vec3>& s = r.pat->samples;
    r.i0 = std::max(0, (int)(r.train->rear() / SAMPLE) - 1);
    r.i1 = std::max(r.i1, std::min((int)s.size() - 1, (int)(r.train->front() / SAMPLE) + 1));
    Vec3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
    for (int k = r.i0; k <= r.i1; k++) {
        mn.x = std::min(mn.x, s[k].x); mn.z = std::min(mn.z, s[k].z);
        mx.x = std::max(mx.x, s[k].x); mx.z = std::max(mx.z, s[k].z);
    }
    r.bmin = mn;
    r.bmax = mx;
}

bool Traffic::spawn(const Service& s, const Collision& col) {
    const Pattern* pat = patterns_[patternOf(&s)].get();
    Train* t = new Train();
    t->start(&s, col);
    Run r{t, pat, 0, 0, {}, {}};
    int i0 = std::max(0, (int)(t->rear() / SAMPLE) - 1);
    int i1 = std::min((int)pat->samples.size() - 1, (int)((t->front() + (s.startAtStop ? 4 : 120)) / SAMPLE));
    for (int k = i0; k <= i1; k++)
        if (conflict(pat->samples[k], nullptr)) {
            static const bool diagS = getenv("OV_SPAWNDIAG") != nullptr;  // test: wie houdt een nieuwe trein bij het begin tegen
            if (diagS && std::fmod(clock_ - s.entry, 60.0) < 0.5 && clock_ - s.entry > 30)
                for (const Run& o : runs_)
                    for (int q = o.i0; q <= o.i1 && q < (int)o.pat->samples.size(); q++) {
                        const Vec3& a = o.pat->samples[q];
                        const Vec3& b = pat->samples[k];
                        if ((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z) < CLEAR * CLEAR && std::fabs(a.y - b.y) < 5.0f) {
                            printf("SPAWNWACHT %s naar %s %.0f s door %s bij RD %.0f,%.0f\n", s.number.c_str(), s.dest.c_str(), clock_ - s.entry,
                                   o.train->label().c_str(), b.x + 161420.0, 383770.0 - b.z);
                            q = 1 << 30;
                        }
                    }
            delete t;
            return false;
        }
    r.i1 = i1;
    reserve(r);
    runs_.push_back(r);
    active_.push_back(t);
    return true;
}

void Traffic::step(float dt, const Collision& col) {
    clock_ += dt;
    // nieuwe treinen. Een rit die nog niet kan starten (begin bezet) wacht apart: eerder hield die alle latere ritten in
    // het hele spel tegen (IC 3600 in Roosendaal: tot 10 minuten vertraging overal)
    auto trySpawn = [&](size_t k) {  // true = afgehandeld (gestart, gedekt of vervallen)
        Service& s = services_[k];
        if (s.hasPred) {
            // wordt gereden door de aankomende trein; alleen als die er niet is (bijv. na opnieuw starten) los beginnen
            for (const Train* a : active_)
                if (a->service().next == &s || &a->service() == &s) return true;
        }
        if (spawn(s, col)) return true;
        return clock_ - s.entry > 600;  // te laat: vervalt
    };
    for (size_t q = 0; q < waitSpawn_.size();) {
        // ritten van dezelfde serie en hetzelfde pad blijven op volgorde: een latere wacht als een eerdere nog wacht
        bool behind = false;
        for (size_t e = 0; e < q && !behind; e++) behind = patternOf(&services_[waitSpawn_[e]]) == patternOf(&services_[waitSpawn_[q]]);
        if (!behind && trySpawn(waitSpawn_[q])) waitSpawn_.erase(waitSpawn_.begin() + q);
        else q++;
    }
    while (nextSpawn_ < services_.size() && services_[nextSpawn_].entry <= clock_) {
        bool behind = false;
        for (size_t w : waitSpawn_) behind |= patternOf(&services_[w]) == patternOf(&services_[nextSpawn_]);
        if (behind || !trySpawn(nextSpawn_)) waitSpawn_.push_back(nextSpawn_);
        nextSpawn_++;
    }
    for (size_t i = 0; i < runs_.size(); i++) {
        Run& r = runs_[i];
        Train* t = r.train;
        const std::vector<Vec3>& s = r.pat->samples;
        int last = (int)s.size() - 1;
        float want = t->front() + t->brakingDistance() + 60.0f + t->speed() * 3.0f;
        if (t->stopped() && t->departureTime() - clock_ > 15) want = t->front() + 4.0f;  // staat stil: niets vasthouden
        else if (t->manual()) want = std::max(want, t->front() + 1500.0f);  // speler: rijweg ver vooruit (remweg bij baanvaksnelheid)
        int target = std::min(last, (int)std::ceil(want / SAMPLE));
        int fIdx = std::min(last, (int)(t->front() / SAMPLE) + 1);
        // gedeeld stuk met een tegenrichting vóór ons: pas inrijden als het hele stuk vrij is, en dan alles reserveren
        bool waiting = false;
        const Run* yieldTo = nullptr;  // diag: voorrang gegeven aan
        int blockQ = -1;               // diag: eerste bezette punt van het stuk
        for (const auto& c : r.pat->contested) {
            if (c.first <= r.i1 || c.first > target) continue;
            bool free = true;
            for (int q = r.i1 + 1; q <= c.second && free; q++) { free = !conflict(s[q], &r); if (!free) blockQ = q; }
            // eerlijk: wacht er al langer een andere trein voor een stuk dat (deels) hetzelfde spoor is, dan die eerst
            if (free)
                for (const Run& o : runs_) {
                    if (&o == &r || o.waitSince < 0 || (r.waitSince >= 0 && o.waitSince >= r.waitSince)) continue;
                    const std::vector<Vec3>& os = o.pat->samples;
                    bool overlap = false;
                    for (int q = c.first; q <= c.second && !overlap; q += 5)
                        for (int w = o.waitA; w <= o.waitB && w < (int)os.size(); w += 5)
                            if (std::fabs(os[w].x - s[q].x) < CLEAR && std::fabs(os[w].z - s[q].z) < CLEAR) { overlap = true; break; }
                    // staan we zelf al op het stuk waar die ander op wacht, dan geen voorrang geven (die wacht juist op ons)
                    if (overlap) {
                        bool inside = false;
                        for (int q = r.i0; q <= r.i1 && !inside; q += 3)
                            for (int w = o.waitA; w <= o.waitB && w < (int)os.size(); w += 5)
                                if (std::fabs(os[w].x - s[q].x) < CLEAR && std::fabs(os[w].z - s[q].z) < CLEAR) { inside = true; break; }
                        if (!inside) { free = false; yieldTo = &o; break; }
                    }
                }
            if (free) target = std::max(target, c.second);
            else {
                target = c.first - 1;
                waiting = true;
                if (r.waitSince < 0) { r.waitSince = clock_; r.waitA = c.first; r.waitB = c.second; }
            }
            break;
        }
        if (!waiting) r.waitSince = -1;
        if (target <= r.i1) {
            r.i1 = std::max(target, fIdx);
        } else {
            int k = r.i1 + 1;
            while (k <= target && !conflict(s[k], &r)) k++;
            r.i1 = k - 1;
        }
        float authority = r.i1 >= last ? 1e9f : r.i1 * SAMPLE - 12.0f;
        {
            static const bool diagS = getenv("OV_SPAWNDIAG") != nullptr;  // test: waarop wacht een trein voor een sein
            if (diagS && t->waitingForSignal() && std::fmod(clock_, 60.0) < dt && r.i1 + 1 <= last) {
                const Vec3& b = s[waiting && blockQ >= 0 ? blockQ : r.i1 + 1];
                std::string who = yieldTo ? "(voorrang aan " + yieldTo->train->label() + ")" : waiting ? "(wacht op tegenrichting-stuk)" : "?";
                for (const Run& o : runs_) {
                    if (&o == &r) continue;
                    for (int q = o.i0; q <= o.i1 && q < (int)o.pat->samples.size(); q++) {
                        const Vec3& a = o.pat->samples[q];
                        if (!yieldTo && (a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z) < CLEAR * CLEAR && std::fabs(a.y - b.y) < 5.0f) { who = (waiting ? "stuk bezet door " : "") + o.train->label(); break; }
                    }
                }
                printf("SEINWACHT %s om %.0f door %s bij RD %.0f,%.0f\n", t->label().c_str(), clock_, who.c_str(), b.x + 161420.0, 383770.0 - b.z);
            }
        }
        {
            static const char* tr = getenv("OV_TRACE");  // test: verloop van een rit volgen ("6900 naar Tiel")
            if (tr && t->label().find(tr) != std::string::npos && std::fmod(clock_, 10.0) < dt)
                printf("TRACE %s #%d om %.0f d=%.0f v=%.1f %s halte=%d laat=%.0f auth=%.0f wacht=%d\n", t->label().c_str(), t->service().id, clock_, t->front(), t->speed(),
                       t->stopped() ? "STAAT" : "rijdt", t->lastStopIndex(), t->maxDelay(), authority - t->front(), (int)t->waitingForSignal());
        }
        const Service* before = &t->service();
        t->update(dt, clock_, authority, col);
        if (&t->service() != before) {
            // kopmaken: verder op het pad van de vervolgrit
            r.pat = patterns_[patternOf(&t->service())].get();
            r.i1 = 0;
        }
        reserve(r);
    }
    // treinen die de spelwereld verlaten
    for (size_t i = 0; i < runs_.size();) {
        if (runs_[i].train->finished()) {
            Train* t = runs_[i].train;
            if (onLeave) onLeave(t);
            active_.erase(std::find(active_.begin(), active_.end(), t));
            delete t;
            runs_.erase(runs_.begin() + i);
        } else {
            i++;
        }
    }
}

void Traffic::update(float dt, const Collision& col) {
    // grote stappen opdelen (bij haperingen)
    while (dt > 0) {
        float s = std::min(dt, 0.1f);
        step(s, col);
        dt -= s;
    }
}

void Traffic::reset(double clock, const Collision& col) {
    for (Train* t : active_) {
        if (onLeave) onLeave(t);
        delete t;
    }
    active_.clear();
    runs_.clear();
    // ruim een uur terug beginnen, zodat alle treinen die nu onderweg zijn er al zijn
    double start = clock - 4500;
    nextSpawn_ = 0;
    waitSpawn_.clear();
    while (nextSpawn_ < services_.size() && services_[nextSpawn_].entry < start) nextSpawn_++;
    clock_ = start;
    auto keep = onLeave;
    onLeave = nullptr;
    while (clock_ < clock - 1e-6) step((float)std::min(0.5, clock - clock_), col);
    onLeave = keep;
}

std::vector<Departure> Traffic::departures(const std::string& station, int n, double horizon) const {
    std::vector<Departure> out;
    for (const Service& s : services_) {
        if (s.entry > clock_ + horizon) break;
        for (int k = 0; k < (int)s.stops.size(); k++) {
            const StopTime& t = s.stops[k];
            if (t.station != station || !t.stop) continue;
            if (k == (int)s.stops.size() - 1 && isTerm(patterns_[patternOf(&s)]->def.exit)) continue;  // eindpunt: geen vertrek
            if (t.dep > clock_ + horizon) continue;
            const Train* tr = nullptr;
            for (const Train* a : active_)
                if (&a->service() == &s) tr = a;
            // vertrokken treinen niet meer tonen
            if (tr) {
                int li = tr->lastStopIndex();
                if (li > k || (li == k && !tr->stopped())) continue;
            } else if (t.dep < clock_) {
                continue;
            }
            Departure d{t.dep, s.product(), s.number, s.dest, t.track, tr};
            d.arr = t.arr;
            d.delay = tr ? std::max(0.0f, tr->maxDelay()) : 0.0f;
            for (int q = k + 1; q < (int)s.stops.size() && d.via.size() < 4; q++)
                if (s.stops[q].stop && s.stops[q].station != s.dest && q != (int)s.stops.size() - 1) d.via.push_back(s.stops[q].station);
            if (s.rs) { d.stock = s.rs->typeName; d.cars = s.rs->cars; }
            d.serviceId = s.id;
            d.startsHere = k == 0 && (s.startAtStop || s.hasPred);
            out.push_back(d);
        }
    }
    std::sort(out.begin(), out.end(), [](const Departure& a, const Departure& b) { return a.time < b.time; });
    if ((int)out.size() > n) out.resize(n);
    return out;
}

std::vector<Traffic::DutyOption> Traffic::dutyOptions(double from, double to) const {
    std::vector<DutyOption> out;
    auto hm = [](double t) {
        char b[16];
        t = std::fmod(std::max(0.0, t), 86400.0);
        snprintf(b, sizeof b, "%02d:%02d", (int)(t / 3600), (int)std::fmod(t / 60, 60));
        return std::string(b);
    };
    for (const Service& s : services_) {
        if (!s.rs || s.stops.size() < 2) continue;
        int k0 = -1;
        for (int k = 0; k + 1 < (int)s.stops.size(); k++)
            if (s.stops[k].stop) { k0 = k; break; }
        if (k0 < 0) continue;
        double dep = s.stops[k0].dep;
        if (dep < from || dep > to) continue;
        // laatste halte in de spelwereld waar gestopt wordt
        int k1 = k0;
        std::string via;
        for (int k = k0 + 1; k < (int)s.stops.size(); k++)
            if (s.stops[k].stop) {
                k1 = k;
                via += (via.empty() ? "" : ", ") + s.stops[k].station;
            }
        if (k1 == k0) continue;
        DutyOption o;
        o.serviceId = s.id;
        o.stop = k0;
        o.arr = s.stops[k0].arr;
        o.dep = dep;
        char b[200];
        snprintf(b, sizeof b, "%s  %s %s  %s (sp. %d) - %s", hm(dep).c_str(), s.product().c_str(), s.number.c_str(), s.stops[k0].station.c_str(),
                 s.stops[k0].track, s.dest.c_str());
        o.label = b;
        snprintf(b, sizeof b, "Materieel: NS %s, %d bakken, %.0f m. Rijtijd in de spelwereld: %d min (aankomst %s in %s).",
                 s.rs->typeName.c_str(), s.rs->cars, s.rs->totalLength(), (int)((s.stops[k1].arr - dep) / 60), hm(s.stops[k1].arr).c_str(),
                 s.stops[k1].station.c_str());
        o.info = std::string(b) + "\nStopt in: " + via + ".\nEindbestemming: " + s.dest + (s.stops[k1].station != s.dest ? " (buiten de spelwereld)" : "") + ".";
        out.push_back(o);
    }
    std::sort(out.begin(), out.end(), [](const DutyOption& a, const DutyOption& b) { return a.dep < b.dep; });
    return out;
}

// ---------- eigen treinen (spawnmenu) ----------
static const int FREE_ID0 = 900000;
bool Traffic::isFree(const Train* t) { return t && t->service().id >= FREE_ID0; }

std::vector<std::string> Traffic::stockNames() const {
    std::vector<std::string> out;
    for (const auto& rs : stock_) out.push_back(rs->product + " " + rs->typeName);
    return out;
}

float Traffic::stockLength(int stock) const { return stock >= 0 && stock < (int)stock_.size() ? stock_[stock]->totalLength() : 0; }

Train* Traffic::spawnRemote(int netId, int stock, Vec3 p, Vec3 dir, const Railways& rail, const Collision& col, std::string& err) {
    if (trainOf(netId)) return trainOf(netId);
    Train* t = spawnFree(stock, p, dir, rail, col, err, netId);
    if (t) t->setRemote();
    return t;
}

void Traffic::removeNet(int netId) {
    for (size_t i = 0; i < runs_.size(); i++) {
        Train* t = runs_[i].train;
        if (t->remote() && t->service().id == netId) {
            if (onLeave) onLeave(t);
            active_.erase(std::find(active_.begin(), active_.end(), t));
            delete t;
            runs_.erase(runs_.begin() + i);
            return;
        }
    }
}

Train* Traffic::spawnFree(int stock, Vec3 p, Vec3 dir, const Railways& rail, const Collision& col, std::string& err, int netId) {
    if (stock < 0 || stock >= (int)stock_.size()) { err = "Onbekend materieel"; return nullptr; }
    RollingStock* rs = stock_[stock].get();
    float L = rs->totalLength();
    std::vector<Vec3> fwd, back;
    if (!rail.followStraight(p, dir, 40000.0f, fwd) || !rail.followStraight(p, dir * -1.0f, L / 2 + 40.0f, back)) {
        err = "Hier ligt geen spoor";
        return nullptr;
    }
    std::vector<Vec3> pts(back.rbegin(), back.rend());
    for (size_t k = 1; k < fwd.size(); k++) pts.push_back(fwd[k]);
    auto pat = std::make_unique<Pattern>();
    pat->path.pts = pts;
    pat->path.build();
    float backLen = 0;
    for (size_t k = 1; k < back.size(); k++) backLen += std::hypot(back[k].x - back[k - 1].x, back[k].z - back[k - 1].z);
    if (backLen < L / 2 + 2 || pat->path.length - backLen < L / 2 + 5) { err = "Te weinig spoor voor deze trein (eindpunt of wissel te dichtbij)"; return nullptr; }
    for (float d = 0; d <= pat->path.length; d += SAMPLE) pat->samples.push_back(pat->path.pos(d));
    pat->rs = rs;
    pat->number = "";
    pat->dest = "Eigen trein";
    auto svc = std::make_unique<Service>();
    svc->id = netId > 0 ? netId : FREE_ID0 + freeCount_++;
    svc->rs = rs;
    svc->number = "";
    svc->dest = "Eigen trein";
    svc->path = &pat->path;
    svc->startAtStop = true;
    svc->entrySpeed = 0;
    svc->lineMax = rs->vmax;
    StopTime st;
    st.station = "";
    st.d = backLen;
    st.arr = st.dep = clock_ + 1e8;  // vertrekt nooit vanzelf
    svc->stops.push_back(st);
    Train* t = new Train();
    t->start(svc.get(), col);
    int i0 = std::max(0, (int)(t->rear() / SAMPLE) - 1), i1 = std::min((int)pat->samples.size() - 1, (int)(t->front() / SAMPLE) + 2);
    for (int k = i0; k <= i1 && netId <= 0; k++)  // kopie van een ander: die heeft het al gecontroleerd
        if (conflict(pat->samples[k], nullptr)) { delete t; err = "Hier staat al een trein"; return nullptr; }
    t->spawnP = p;
    t->spawnDir = dir;
    t->spawnStock = stock;
    t->setManual(true, Train::defaultRealism, true);  // geen machinist: blijft staan tot de speler rijdt
    Run r{t, pat.get(), 0, 0, {}, {}};
    r.i1 = i1;
    reserve(r);
    runs_.push_back(r);
    active_.push_back(t);
    freePatterns_.push_back(std::move(pat));
    freeServices_.push_back(std::move(svc));
    return t;
}

void Traffic::removeFree(const Vehicle* keep) {
    for (size_t i = 0; i < runs_.size();) {
        Train* t = runs_[i].train;
        if (isFree(t) && !t->remote() && t != keep) {
            if (onLeave) onLeave(t);
            active_.erase(std::find(active_.begin(), active_.end(), t));
            delete t;
            runs_.erase(runs_.begin() + i);
        } else {
            i++;
        }
    }
}

Train* Traffic::trainOf(int serviceId) const {
    for (Train* t : active_)
        if (t->service().id == serviceId) return t;
    return nullptr;
}

std::string Traffic::pathsInfo() const {
    std::string s;
    char b[64];
    for (auto& p : patterns_) {
        s += "PAD " + p->number + " " + p->dest + "\n";
        for (float d = 0; d < p->path.length; d += 100) {
            Vec3 q = p->path.pos(d);
            snprintf(b, sizeof b, "%.1f %.1f\n", q.x, q.z);
            s += b;
        }
    }
    return s;
}

std::string Traffic::debugInfo() const {
    std::string s = warnings_;
    for (auto& p : patterns_) s += p->info;
    char buf[256];
    snprintf(buf, sizeof(buf), "%zu ritten, %zu actief\n", services_.size(), active_.size());
    s += buf;
    return s;
}

std::string Traffic::trainsInfo() const {
    std::string s;
    char buf[512];
    for (const Run& r : runs_) {
        const Train* t = r.train;
        const Service& sv = t->service();
        int li = t->lastStopIndex();
        // wie houdt deze trein tegen? (eerste monster voorbij de reservering)
        std::string block;
        int k = r.i1 + 1;
        if (k < (int)r.pat->samples.size()) {
            Vec3 p = r.pat->samples[k];
            for (const Run& o : runs_) {
                if (&o == &r) continue;
                for (int j = o.i0; j <= o.i1 && j < (int)o.pat->samples.size(); j++) {
                    float dx = o.pat->samples[j].x - p.x, dz = o.pat->samples[j].z - p.z;
                    if (dx * dx + dz * dz < CLEAR * CLEAR) {
                        // afstand tussen de twee paden over de 600 m voor het blokkeerpunt
                        float mn = 1e9f, mx = 0;
                        for (int q = std::max(0, k - 300); q <= k; q += 10) {
                            float bd = 1e9f;
                            for (const Vec3& w : o.pat->samples) bd = std::min(bd, std::hypot(w.x - r.pat->samples[q].x, w.z - r.pat->samples[q].z));
                            mn = std::min(mn, bd); mx = std::max(mx, bd);
                        }
                        char b2[128];
                        snprintf(b2, sizeof(b2), " [padafstand %.1f..%.1f m]", mn, mx);
                        block = o.train->label() + b2;
                        break;
                    }
                }
                if (!block.empty()) break;
            }
        }
        snprintf(buf, sizeof(buf), "%-45s vertr %s  laatste halte %-20s d=%6.0f/%6.0f  v=%4.1f  %s%s  te laat %.0f s %s%s\n", t->label().c_str(),
                 std::to_string((int)(sv.stops[0].dep / 3600)).c_str(), li >= 0 ? sv.stops[li].station.c_str() : "-", t->pathPos(), sv.path->length,
                 t->speed(), t->stopped() ? "STAAT " : "rijdt ", t->waitingForSignal() ? "WACHT-SEIN" : "", t->maxDelay(),
                 block.empty() ? "" : "geblokkeerd door: ", block.c_str());
        s += buf;
    }
    return s;
}

// ============================ cache (vooraf berekende dienstregeling) ============================
// data/world/timetable.bin: de routes en tijden per serie, zodat het spel bij het opstarten niet hoeft te rekenen.
// Wordt vóór elke release opnieuw gemaakt (OVGame.exe --buildtimetable). Het controlegetal (inputKey) dekt de spoordata,
// de perrons, de sporen in de stations en de serietabel; TIMETABLE_VERSION ophogen als de routeberekening zelf verandert.
namespace {
const uint32_t TT_MAGIC = 0x3154544F;  // "OTT1"
const uint32_t TIMETABLE_VERSION = 10;  // 10: gekoppelde ritten (kopmaken) delen enkelspoor buiten het keerpunt alles-of-niets (8800 kruist in Bodegraven); 9: Utrecht - Gouda, Woerden - Alphen a/d Rijn (IC 2000/2800, 6900/8800/4000 verder); 8: Noord (Groningen, Leeuwarden, Emmen; Arriva/blauwnet GTW); 7: Oost/Zeeland (IC 3600, Keolis Zwolle - Enschede);  6: Limburg (Venlo, Nijmegen, Roermond, Heerlen, Herzogenrath); 5: Eindhoven - Den Haag, Rotterdam, Schiphol; 2: DDZ (materieel 6) op de IC 3000; 3: SPR 8500 Zwolle - Kampen; 4: Hanzelijn (SPR 9000, IC 700/800)
struct Hasher {
    uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, size_t n) {
        const unsigned char* c = (const unsigned char*)p;
        for (size_t k = 0; k < n; k++) { h ^= c[k]; h *= 1099511628211ull; }
    }
    void f(float v) { bytes(&v, 4); }
    void d(double v) { bytes(&v, 8); }
    void i(int64_t v) { bytes(&v, 8); }
    void s(const char* v) { if (v) bytes(v, strlen(v) + 1); else i(-7); }
    void s(const std::string& v) { bytes(v.data(), v.size()); i((int64_t)v.size()); }
};
struct Out {
    FILE* f;
    void raw(const void* p, size_t n) { fwrite(p, 1, n, f); }
    void u32(uint32_t v) { raw(&v, 4); }
    void i32(int32_t v) { raw(&v, 4); }
    void f32(float v) { raw(&v, 4); }
    void f64(double v) { raw(&v, 8); }
    void str(const std::string& v) { u32((uint32_t)v.size()); raw(v.data(), v.size()); }
    void v3(const Vec3& v) { f32(v.x); f32(v.y); f32(v.z); }
};
struct In {
    const std::vector<char>& b;
    size_t o = 0;
    bool bad = false;
    void raw(void* p, size_t n) {
        if (bad || o + n > b.size()) { bad = true; memset(p, 0, n); return; }
        memcpy(p, b.data() + o, n);
        o += n;
    }
    uint32_t u32() { uint32_t v; raw(&v, 4); return v; }
    int32_t i32() { int32_t v; raw(&v, 4); return v; }
    float f32() { float v; raw(&v, 4); return v; }
    double f64() { double v; raw(&v, 8); return v; }
    std::string str() {
        uint32_t n = u32();
        if (bad || o + n > b.size()) { bad = true; return {}; }
        std::string s(b.data() + o, n);
        o += n;
        return s;
    }
    Vec3 v3() { float x = f32(), y = f32(), z = f32(); return Vec3(x, y, z); }
    bool count(uint32_t n, size_t each) { if (bad || (size_t)n * each > b.size() - o) bad = true; return !bad; }
};
}  // namespace

uint64_t Traffic::inputKey(const World& world, const Stations& st) const {
    Hasher h;
    h.i(TT_MAGIC);
    h.i(TIMETABLE_VERSION);
    for (const RailLine& r : world.rails) {
        h.i(r.main * 4 + r.tunnel * 2 + r.sunken);
        h.i((int64_t)r.pts.size());
        for (const RailPoint& p : r.pts) { h.f(p.x); h.f(p.y); h.f(p.z); h.i(p.node); }
    }
    for (const OsmPlatform& p : world.platforms) {
        h.s(p.name);
        h.f(p.height);
        for (auto& q : p.pts) { h.f(q.first); h.f(q.second); }
    }
    for (const PlatformInfo& t : st.tracks) { h.s(t.station); h.i(t.track); h.f(t.x); h.f(t.z); }
    for (const Def& d : defs_) {
        h.s(d.number); h.s(d.dest); h.i(d.stock); h.i(d.csTrack); h.i(d.origin); h.i(d.exit);
        h.i(d.linkFrom); h.i(d.linkBase); h.i(d.hourly);
        for (const StopDef& s : d.stops) { h.s(s.station); h.i(s.stop); h.d(s.arr); h.d(s.dep); h.s(s.track); }
    }
    return h.h;
}

bool Traffic::saveCache(const std::string& file, uint64_t key) const {
    std::string tmp = file + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    Out o{f};
    o.u32(TT_MAGIC);
    o.u32(TIMETABLE_VERSION);
    o.raw(&key, 8);
    o.str(warnings_);
    o.u32((uint32_t)patterns_.size());
    for (const auto& pp : patterns_) {
        const Pattern& p = *pp;
        o.i32(p.defIdx);
        o.i32(p.def.linkFrom);
        o.i32(p.linkDef);
        o.u32(p.north ? 1 : 0);
        o.u32((uint32_t)p.path.pts.size());
        for (const Vec3& v : p.path.pts) o.v3(v);
        o.u32((uint32_t)p.contested.size());
        for (auto& c : p.contested) { o.i32(c.first); o.i32(c.second); }
        o.u32((uint32_t)p.stops.size());
        for (const StopTime& t : p.stops) {
            o.str(t.station); o.i32(t.track); o.f32(t.d); o.f64(t.arr); o.f64(t.dep); o.u32(t.stop ? 1 : 0); o.f32(t.vcruise);
        }
        o.u32((uint32_t)p.zones.size());
        for (const SpeedZone& z : p.zones) { o.f32(z.d0); o.f32(z.d1); o.f32(z.v); }
        o.f64(p.entryRel);
        o.f32(p.entrySpeed);
        o.f32(p.lineMax);
        o.v3(p.terminal);
        o.v3(p.linkTerminal);
        o.str(p.info);
    }
    o.u32(TT_MAGIC);  // eindmarkering
    bool ok = ferror(f) == 0;
    ok = (fclose(f) == 0) && ok;
    if (!ok) { remove(tmp.c_str()); return false; }
    remove(file.c_str());
    if (rename(tmp.c_str(), file.c_str()) != 0) { remove(tmp.c_str()); return false; }
    printf("Dienstregeling opgeslagen: %s (%zu series)\n", file.c_str(), patterns_.size());
    return true;
}

bool Traffic::loadCache(const std::string& file, uint64_t key) {
    std::vector<char> buf;
    {
        FILE* f = fopen(file.c_str(), "rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 16) {
            buf.resize((size_t)sz);
            if (fread(buf.data(), 1, buf.size(), f) != buf.size()) buf.clear();
        }
        fclose(f);
    }
    if (buf.empty()) return false;
    In in{buf};
    uint64_t k = 0;
    if (in.u32() != TT_MAGIC || in.u32() != TIMETABLE_VERSION) return false;
    in.raw(&k, 8);
    if (k != key) { printf("Dienstregeling-cache %s hoort bij andere spoordata of een andere serietabel\n", file.c_str()); return false; }
    std::string warn = in.str();
    uint32_t np = in.u32();
    std::vector<std::unique_ptr<Pattern>> pats;
    for (uint32_t q = 0; q < np && !in.bad; q++) {
        auto p = std::make_unique<Pattern>();
        int di = in.i32();
        if (di < 0 || di >= (int)defs_.size()) return false;
        const Def& d = defs_[di];
        p->def = d;
        p->defIdx = di;
        p->def.linkFrom = in.i32();
        p->linkDef = in.i32();
        p->north = in.u32() != 0;
        p->number = d.number;
        p->dest = d.dest;
        if (d.stock < 0 || d.stock >= (int)stock_.size()) return false;
        p->rs = stock_[d.stock].get();
        uint32_t n = in.u32();
        if (!in.count(n, 12)) return false;
        p->path.pts.resize(n);
        for (Vec3& v : p->path.pts) v = in.v3();
        p->path.build();
        p->samples.clear();
        for (float dd = 0; dd <= p->path.length; dd += SAMPLE) p->samples.push_back(p->path.pos(dd));
        n = in.u32();
        if (!in.count(n, 8)) return false;
        p->contested.resize(n);
        for (auto& c : p->contested) { c.first = in.i32(); c.second = in.i32(); }
        n = in.u32();
        if (!in.count(n, 30)) return false;
        p->stops.resize(n);
        for (StopTime& t : p->stops) {
            t.station = in.str(); t.track = in.i32(); t.d = in.f32(); t.arr = in.f64(); t.dep = in.f64(); t.stop = in.u32() != 0; t.vcruise = in.f32();
        }
        n = in.u32();
        if (!in.count(n, 12)) return false;
        p->zones.resize(n);
        for (SpeedZone& z : p->zones) { z.d0 = in.f32(); z.d1 = in.f32(); z.v = in.f32(); }
        p->entryRel = in.f64();
        p->entrySpeed = in.f32();
        p->lineMax = in.f32();
        p->terminal = in.v3();
        p->linkTerminal = in.v3();
        p->info = in.str();
        pats.push_back(std::move(p));
    }
    if (in.bad || in.u32() != TT_MAGIC || pats.empty()) return false;
    for (auto& p : pats)
        if (p->def.linkFrom >= (int)pats.size()) return false;
    patterns_ = std::move(pats);
    warnings_ = warn;
    return true;
}
