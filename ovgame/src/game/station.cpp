// Station Eindhoven Centraal, gereconstrueerd op basis van:
//  - OpenStreetMap: positie van passage, trappen, roltrappen, liften, winkels en perrons
//  - 3D BAG: plattegronden van Zuidhal (1956) en Noordhal (Noordzicht, 1985)
//  - AHN: hoogte van het spoor (perrons = spoor + 0,8 m)
// Alles wordt opgebouwd in het lokale stationsassenstelsel (u langs de sporen, v naar het noorden).
#include "station.h"
#include <chrono>
#include "loading.h"
#include <map>
#include <set>
#include <unordered_map>
#include <algorithm>
#include <array>
#include "../third_party/earcut.hpp"
#include "zwolle.h"

using namespace WorldFormat;

void buildUtrechtCentraal(const World& world, Collision& col, SignAtlas& atlas, MeshBuilder& op, MeshBuilder& gl,
                          std::vector<Elevator>& elevators, Vec3& hallSpawn, Vec3& platformSpawn, float& hallY);
void buildZwolle(const World& world, Collision& col, SignAtlas& atlas, MeshBuilder& op, MeshBuilder& gl, std::vector<Elevator>& elevators,
                 Escalators& esc, std::vector<BoardSpot>& boards, Vec3& tunnelSpawn);
void buildBestStation(const World& world, Collision& col, SignAtlas& atlas, MeshBuilder& op, MeshBuilder& gl,
                      std::vector<Elevator>& elevators, Vec3& center, float& platformY, float& hallY);

namespace {

// ---------- kleuren ----------
const Vec3 FLOOR_STONE(0.74f, 0.73f, 0.70f);
const Vec3 WALL_PANEL(0.86f, 0.86f, 0.84f);
const Vec3 WALL_DARK(0.30f, 0.31f, 0.33f);
const Vec3 CONCRETE(0.62f, 0.62f, 0.60f);
const Vec3 PLATFORM_TOP(0.60f, 0.60f, 0.58f);
const Vec3 STEEL_GREY(0.42f, 0.44f, 0.46f);
const Vec3 STAIR_STEP(0.50f, 0.50f, 0.50f);
const Vec3 GLASS_TINT(0.55f, 0.65f, 0.68f);
const Vec3 CEILING_LIGHT(0.92f, 0.92f, 0.88f);
const Vec3 WHITE_LINE(0.92f, 0.92f, 0.90f);
const Vec3 WOOD(0.55f, 0.38f, 0.22f);
const Vec3 NS_BLUE(0.0f, 0.13f, 0.43f);
const Vec3 NS_YELLOW(1.0f, 0.78f, 0.0f);

// Eilandperrons van Eindhoven Centraal (lokaal): v-grenzen uit OSM-sporen (+/- 1,65 m), u-grenzen uit OSM-perrons
typedef EhvIsland Island;
const auto& ISLANDS = EHV_ISLANDS;  // worldformat.h (ook gebruikt om het spoor recht te leggen)
// Sporen (hartlijn, lokaal v)
const float TRACK_V[7] = {0, -30.68f, -11.73f, -7.23f, 7.99f, 12.94f, 30.37f};

// Openingen in een perron (trappen, roltrappen, lift)
const float STAIR_U0 = -10.2f, STAIR_U1 = -0.6f, STAIR_W = 2.6f, STAIR_OFF = 3.1f, STAIR_HOLE_U0 = -8.2f;
const float ESC_U1 = 15.6f, ESC_HOLE_U0 = 6.5f;  // roltrappen: bovenste kam op ESC_U1
// per perron een opening: brede vaste trap in het midden, aan weerszijden een roltrap (zoals sinds de verbouwing 2018)
const float MAIN_STAIR_W = 4.4f, MAIN_STAIR_STEPS = 28, ESC_GAP = 0.14f;
const float ESC_OFF = MAIN_STAIR_W / 2 + ESC_GAP + 0.82f;      // hart roltrap t.o.v. het hart van de trap (Escalators::HALF_W)
const float ESC_HALF = ESC_OFF + 0.82f + 0.06f;                  // halve breedte van de opening
const float LIFT_U0 = -14.6f, LIFT_U1 = -12.2f;

struct Rect { float u0, u1, v0, v1; };

// Rechthoek min gaten -> lijst van rechthoeken (stroken langs u)
std::vector<Rect> subtract(const Rect& r, const std::vector<Rect>& holes) {
    std::vector<float> cuts{r.u0, r.u1};
    for (const Rect& h : holes) {
        if (h.u0 > r.u0 && h.u0 < r.u1) cuts.push_back(h.u0);
        if (h.u1 > r.u0 && h.u1 < r.u1) cuts.push_back(h.u1);
    }
    std::sort(cuts.begin(), cuts.end());
    std::vector<Rect> out;
    for (size_t k = 0; k + 1 < cuts.size(); k++) {
        float a = cuts[k], b = cuts[k + 1];
        if (b - a < 1e-3f) continue;
        float m = (a + b) / 2;
        std::vector<std::pair<float, float>> blocked;
        for (const Rect& h : holes)
            if (m > h.u0 && m < h.u1 && h.v1 > r.v0 && h.v0 < r.v1)  // alleen gaten die dit vlak echt raken
                blocked.push_back({std::max(h.v0, r.v0), std::min(h.v1, r.v1)});
        std::sort(blocked.begin(), blocked.end());
        float v = r.v0;
        for (auto& bl : blocked) {
            if (bl.first > v + 1e-3f) out.push_back({a, b, v, bl.first});
            v = std::max(v, bl.second);
        }
        if (r.v1 > v + 1e-3f) out.push_back({a, b, v, r.v1});
    }
    return out;
}

// ---------- bouwer in stationscoordinaten ----------
struct SB {
    MeshBuilder op, gl;
    Collision& col;
    SignAtlas& atlas;
    float b;
    Vec3 U, V;
    int frame;  // 0 = Eindhoven Centraal, 1 = Strijp-S
    SB(Collision& c, SignAtlas& a, int fr = 0) : col(c), atlas(a), frame(fr) {
        b = (float)((fr == 0 ? STATION_BEARING_DEG : STRIJPS_AXIS_DEG) * PI / 180.0);
        U = Vec3(std::cos(b), 0, -std::sin(b));
        V = Vec3(-std::sin(b), 0, -std::cos(b));
    }
    Vec3 P(float u, float v, float y) const {
        float x, z;
        if (frame == 0) stationToGame(u, v, x, z);
        else {
            double rx, ry;
            strijpsToRd(u, v, rx, ry);
            x = gameX(rx);
            z = gameZ(ry);
        }
        return Vec3(x, y, z);
    }
    // schuin vlak langs u (trap/helling): hoogte ya bij u0, yb bij u1
    void floorSlopeU(float u0, float u1, float v0, float v1, float ya, float yb) {
        Vec3 c = P((u0 + u1) / 2, (v0 + v1) / 2, 0);
        col.addFloor({c.x, c.z, U.x, U.z, (u1 - u0) / 2, (v1 - v0) / 2, ya, yb, 0});
    }
    void floorSlopeV(float u0, float u1, float v0, float v1, float ya, float yb) {
        Vec3 c = P((u0 + u1) / 2, (v0 + v1) / 2, 0);
        col.addFloor({c.x, c.z, V.x, V.z, (v1 - v0) / 2, (u1 - u0) / 2, ya, yb, 0});
    }
    void addBoxCollision(float u0, float u1, float v0, float v1, float y0, float y1) {
        Vec3 c = P((u0 + u1) / 2, (v0 + v1) / 2, 0);
        col.addBox({c.x, c.z, U.x, U.z, (u1 - u0) / 2, (v1 - v0) / 2, y0, y1});
    }
    void box(float u0, float u1, float v0, float v1, float y0, float y1, Vec3 c, float ex = EX_PLAIN, bool solid = false) {
        op.orientedBox(P((u0 + u1) / 2, (v0 + v1) / 2, (y0 + y1) / 2), {u1 - u0, y1 - y0, v1 - v0}, b, c, ex);
        if (solid) addBoxCollision(u0, u1, v0, v1, y0, y1);
    }
    void glassBox(float u0, float u1, float v0, float v1, float y0, float y1, bool solid = true) {
        gl.orientedBox(P((u0 + u1) / 2, (v0 + v1) / 2, (y0 + y1) / 2), {u1 - u0, y1 - y0, v1 - v0}, b, GLASS_TINT, EX_GLASS);
        if (solid) addBoxCollision(u0, u1, v0, v1, y0, y1);
    }
    void lightBox(float u0, float u1, float v0, float v1, float y0, float y1, Vec3 c = CEILING_LIGHT) {
        op.orientedBox(P((u0 + u1) / 2, (v0 + v1) / 2, (y0 + y1) / 2), {u1 - u0, y1 - y0, v1 - v0}, b, c, EX_LIGHT);
    }
    // horizontaal vlak (boven of onder zichtbaar)
    void flat(const Rect& r, float y, Vec3 c, float ex, bool up) {
        Vec3 n(0, up ? 1.0f : -1.0f, 0);
        op.quad(P(r.u0, r.v0, y), P(r.u1, r.v0, y), P(r.u1, r.v1, y), P(r.u0, r.v1, y), n, c, ex);
    }
    void floorCollision(const Rect& r, float y) {
        Vec3 c = P((r.u0 + r.u1) / 2, (r.v0 + r.v1) / 2, 0);
        col.addFloor({c.x, c.z, U.x, U.z, (r.u1 - r.u0) / 2, (r.v1 - r.v0) / 2, y, y, 0});
    }
    void sign(const std::string& text, Vec3 bg, Vec3 fg, float u, float v, float y, Vec3 right, float h) {
        SignRect r = atlas.add(text, bg, fg, 72);
        SignAtlas::quad(op, r, P(u, v, y), right, h, true);
    }
};

// Winkelunit: rechthoek (lokaal) met open pui aan zijde 'front' (0: u0, 1: u1, 2: v0, 3: v1)
struct ShopStyle { Vec3 bg, fg, floor, accent; };

void buildShop(SB& s, const std::string& name, Rect r, int front, ShopStyle st, float F, bool furnish = true, bool glassAround = false) {
    const float H = 3.4f;
    // vloer en plafond (lichtpanelen)
    s.flat(r, F + 0.01f, st.floor, EX_PLAIN, true);
    s.flat(r, F + H, WALL_PANEL, EX_PLAIN, false);
    for (float u = r.u0 + 1.0f; u < r.u1 - 0.5f; u += 2.0f)
        s.lightBox(u - 0.3f, u + 0.3f, r.v0 + 0.8f, r.v1 - 0.8f, F + H - 0.03f, F + H - 0.01f);
    // wanden (3 zijden), pui boven de opening
    const float T = 0.15f;
    if (glassAround) {
        // ramen rondom: glas met stalen stijlen om de 1,5 m op een lage borstwering, dichte band erboven
        auto glassWall = [&](float u0, float u1, float v0, float v1) {
            bool alongV = (v1 - v0) > (u1 - u0);
            s.box(u0, u1, v0, v1, F, F + 0.35f, WALL_DARK, EX_PLAIN, true);
            s.glassBox(u0, u1, v0, v1, F + 0.35f, F + 2.8f, true);
            s.box(u0, u1, v0, v1, F + 2.8f, F + H, WALL_PANEL);
            float len = alongV ? v1 - v0 : u1 - u0;
            int n = std::max(1, (int)std::round(len / 1.5f));
            for (int k = 0; k <= n; k++) {
                float t = (alongV ? v0 : u0) + len * k / n;
                if (alongV) s.box(u0 - 0.02f, u1 + 0.02f, t - 0.04f, t + 0.04f, F, F + 2.8f, STEEL_GREY);
                else s.box(t - 0.04f, t + 0.04f, v0 - 0.02f, v1 + 0.02f, F, F + 2.8f, STEEL_GREY);
            }
        };
        if (front != 0) glassWall(r.u0 - T, r.u0, r.v0, r.v1);
        if (front != 1) glassWall(r.u1, r.u1 + T, r.v0, r.v1);
        if (front != 2) glassWall(r.u0, r.u1, r.v0 - T, r.v0);
        if (front != 3) glassWall(r.u0, r.u1, r.v1, r.v1 + T);
    } else {
        if (front != 0) s.box(r.u0 - T, r.u0, r.v0, r.v1, F, F + H, WALL_PANEL, EX_PLAIN, true);
        if (front != 1) s.box(r.u1, r.u1 + T, r.v0, r.v1, F, F + H, WALL_PANEL, EX_PLAIN, true);
        if (front != 2) s.box(r.u0, r.u1, r.v0 - T, r.v0, F, F + H, WALL_PANEL, EX_PLAIN, true);
        if (front != 3) s.box(r.u0, r.u1, r.v1, r.v1 + T, F, F + H, WALL_PANEL, EX_PLAIN, true);
    }
    // gevelband boven de opening + naambord
    float fu = 0, fv = 0;
    Vec3 right, out;
    float width;
    if (front == 0 || front == 1) {
        fu = front == 0 ? r.u0 : r.u1;
        fv = (r.v0 + r.v1) / 2;
        width = r.v1 - r.v0;
        float o = front == 0 ? -1.0f : 1.0f;
        s.box(fu - 0.1f, fu + 0.1f, r.v0, r.v1, F + 2.8f, F + H, st.accent);
        right = s.V * (front == 0 ? -1.0f : 1.0f);
        out = s.U * o;
        fu += o * 0.12f;
    } else {
        fv = front == 2 ? r.v0 : r.v1;
        fu = (r.u0 + r.u1) / 2;
        width = r.u1 - r.u0;
        float o = front == 2 ? -1.0f : 1.0f;
        s.box(r.u0, r.u1, fv - 0.1f, fv + 0.1f, F + 2.8f, F + H, st.accent);
        right = s.U * (front == 2 ? 1.0f : -1.0f);
        out = s.V * o;
        fv += o * 0.12f;
    }
    // glazen pui met een open entree van 2 m in het midden (zoals de winkels in de passage)
    {
        const float GH = 2.8f, DOORW = 1.0f;
        if (front == 0 || front == 1) {
            float u = front == 0 ? r.u0 : r.u1, mid = (r.v0 + r.v1) / 2;
            for (auto [a, b2] : {std::make_pair(r.v0 + 0.05f, mid - DOORW), std::make_pair(mid + DOORW, r.v1 - 0.05f)})
                if (b2 - a > 0.3f) {
                    s.glassBox(u - 0.03f, u + 0.03f, a, b2, F, F + GH, true);
                    s.box(u - 0.05f, u + 0.05f, a, b2, F, F + 0.08f, STEEL_GREY);
                    s.box(u - 0.05f, u + 0.05f, b2 - 0.05f, b2, F, F + GH, STEEL_GREY);
                    s.box(u - 0.05f, u + 0.05f, a, a + 0.05f, F, F + GH, STEEL_GREY);
                }
        } else {
            float v = front == 2 ? r.v0 : r.v1, mid = (r.u0 + r.u1) / 2;
            for (auto [a, b2] : {std::make_pair(r.u0 + 0.05f, mid - DOORW), std::make_pair(mid + DOORW, r.u1 - 0.05f)})
                if (b2 - a > 0.3f) {
                    s.glassBox(a, b2, v - 0.03f, v + 0.03f, F, F + GH, true);
                    s.box(a, b2, v - 0.05f, v + 0.05f, F, F + 0.08f, STEEL_GREY);
                    s.box(b2 - 0.05f, b2, v - 0.05f, v + 0.05f, F, F + GH, STEEL_GREY);
                    s.box(a, a + 0.05f, v - 0.05f, v + 0.05f, F, F + GH, STEEL_GREY);
                }
        }
    }
    SignRect sr = s.atlas.add(name, st.bg, st.fg, 72);
    float sh = std::min(0.48f, (width - 0.6f) / sr.aspect);
    SignAtlas::quad(s.op, sr, s.P(fu, fv, F + 3.1f), right, sh, false);
    (void)out;
    // inrichting: toonbank en schappen tegen de achterwand (eigen inrichting: furnishShop)
    if (!furnish) return;
    float cu = (r.u0 + r.u1) / 2, cv = (r.v0 + r.v1) / 2;
    float du = r.u1 - r.u0, dv = r.v1 - r.v0;
    if (front == 0 || front == 1) {
        float back = front == 0 ? r.u1 - 0.5f : r.u0 + 0.5f;
        float counter = front == 0 ? r.u0 + du * 0.45f : r.u1 - du * 0.45f;
        s.box(counter - 0.35f, counter + 0.35f, cv - dv * 0.25f, cv + dv * 0.3f, F, F + 1.05f, st.accent, EX_PLAIN, true);
        for (int k = 0; k < 4; k++)
            s.box(back - 0.25f, back + 0.25f, r.v0 + 0.5f, r.v1 - 0.5f, F + 0.3f + k * 0.5f, F + 0.36f + k * 0.5f, k % 2 ? st.bg : st.accent);
        s.lightBox(back - 0.26f, back + 0.26f, r.v0 + 0.6f, r.v1 - 0.6f, F + 2.3f, F + 2.5f, Vec3(0.9f, 0.85f, 0.7f));
    } else {
        float back = front == 2 ? r.v1 - 0.5f : r.v0 + 0.5f;
        float counter = front == 2 ? r.v0 + dv * 0.45f : r.v1 - dv * 0.45f;
        s.box(cu - du * 0.25f, cu + du * 0.3f, counter - 0.35f, counter + 0.35f, F, F + 1.05f, st.accent, EX_PLAIN, true);
        for (int k = 0; k < 4; k++)
            s.box(r.u0 + 0.5f, r.u1 - 0.5f, back - 0.25f, back + 0.25f, F + 0.3f + k * 0.5f, F + 0.36f + k * 0.5f, k % 2 ? st.bg : st.accent);
        s.lightBox(r.u0 + 0.6f, r.u1 - 0.6f, back - 0.26f, back + 0.26f, F + 2.3f, F + 2.5f, Vec3(0.9f, 0.85f, 0.7f));
    }
}



// ---------- beeldmerken op de gevelband en binnen ----------
// vlakke figuren in het verticale vlak door c, met 'right' horizontaal en n = voorkant
void fan(MeshBuilder& mb, Vec3 c, Vec3 right, Vec3 n, const std::vector<std::pair<float, float>>& pts, Vec3 col, float ex) {
    uint32_t ic = mb.vert(c, n, col, ex);
    std::vector<uint32_t> ids;
    for (auto& p : pts) ids.push_back(mb.vert(c + right * p.first + Vec3(0, p.second, 0), n, col, ex));
    for (size_t k = 0; k + 1 < ids.size(); k++) mb.i.insert(mb.i.end(), {ic, ids[k], ids[k + 1]});
}
std::vector<std::pair<float, float>> ellipse(float rx, float ry, float a0, float a1, int n) {
    std::vector<std::pair<float, float>> out;
    for (int k = 0; k <= n; k++) {
        float a = a0 + (a1 - a0) * k / n;
        out.push_back({rx * std::cos(a), ry * std::sin(a)});
    }
    return out;
}
// h = totale hoogte van het merk; geeft de breedte terug
float shopEmblem(SB& s, const std::string& name, Vec3 c, Vec3 right, Vec3 n, float h) {
    MeshBuilder& mb = s.op;
    Vec3 off = n * 0.01f;
    if (name == "Burger King") {
        // broodje: twee helften (bruinoranje) met de naam in rood ertussen
        const Vec3 BUN(0.95f, 0.62f, 0.22f), REDT(0.85f, 0.15f, 0.07f);
        float w = h * 1.25f;
        fan(mb, c + Vec3(0, h * 0.12f, 0) + off, right, n, ellipse(w / 2, h * 0.38f, 0.0f, PI, 24), BUN, EX_PLAIN);
        fan(mb, c - Vec3(0, h * 0.12f, 0) + off, right, n, ellipse(w / 2, h * 0.38f, PI, 2 * PI, 24), BUN, EX_PLAIN);
        SignRect r1 = s.atlas.add("BURGER", Vec3(1.0f, 0.97f, 0.9f), REDT, 64, true, 0.05f);
        SignRect r2 = s.atlas.add("KING", Vec3(1.0f, 0.97f, 0.9f), REDT, 64, true, 0.05f);
        SignAtlas::quad(mb, r1, c + Vec3(0, h * 0.11f, 0) + off * 2, right, h * 0.2f, false);
        SignAtlas::quad(mb, r2, c - Vec3(0, h * 0.11f, 0) + off * 2, right, h * 0.2f, false);
        return w;
    }
    if (name == "Starbucks") {
        // rond groen embleem met witte ring, de naam en een ster in het midden
        const Vec3 GRN(0.0f, 0.40f, 0.25f), WH(1, 1, 1);
        float R = h / 2;
        fan(mb, c + off, right, n, ellipse(R, R, 0, 2 * PI, 40), GRN, EX_PLAIN);
        fan(mb, c + off * 2, right, n, ellipse(R * 0.86f, R * 0.86f, 0, 2 * PI, 40), WH, EX_PLAIN);
        fan(mb, c + off * 3, right, n, ellipse(R * 0.8f, R * 0.8f, 0, 2 * PI, 40), GRN, EX_PLAIN);
        std::vector<std::pair<float, float>> star;
        for (int k = 0; k <= 10; k++) {
            float a = PI / 2 + k * PI / 5, rr = (k % 2 ? 0.4f : 1.0f) * R * 0.38f;
            star.push_back({rr * std::cos(a), rr * std::sin(a)});
        }
        fan(mb, c + off * 4 - Vec3(0, R * 0.12f, 0), right, n, star, WH, EX_PLAIN);
        SignRect r = s.atlas.add("STARBUCKS", GRN, WH, 64, true, 0.05f);
        SignAtlas::quad(mb, r, c + Vec3(0, R * 0.48f, 0) + off * 4, right, R * 0.22f, false);
        return h;
    }
    if (name == "Smullers") {
        // rode ovaal met gele rand en de naam in geel
        const Vec3 YEL(1.0f, 0.82f, 0.05f), RED(0.82f, 0.06f, 0.05f);
        float w = h * 2.4f;
        fan(mb, c + off, right, n, ellipse(w / 2, h / 2, 0, 2 * PI, 40), YEL, EX_PLAIN);
        fan(mb, c + off * 2, right, n, ellipse(w / 2 - h * 0.08f, h / 2 - h * 0.08f, 0, 2 * PI, 40), RED, EX_PLAIN);
        SignRect r = s.atlas.add("Smullers", RED, YEL, 72, true, 0.05f);
        SignAtlas::quad(mb, r, c + off * 3, right, h * 0.55f, false);
        return w;
    }
    return 0;
}

std::vector<FoodCounter>* g_food = nullptr;  // tijdens Stations::build: bestelpunten
void addCounter(SB& s, float u, float v, float F, float tu, float tv, const std::string& shop, int kind) {
    if (!g_food) return;
    Vec3 p = s.P(u, v, F), t = s.P(tu, tv, F);
    g_food->push_back({p, normalize(t - p), shop, kind});
}
// ---------- eigen inrichting: Smullers, Burger King, Starbucks ----------
inline float cv0Smul(const Rect& r) { return r.v0 + 6.6f; }
// east: pui op r.u0 (binnen = +u), west: pui op r.u1 (binnen = -u). Alleen tekst, geen logo's.
void furnishShop(SB& s, const std::string& name, Rect r, float F) {
    const float H = 3.4f;
    {   // beeldmerk op de gevelband, links naast de naam, en groot binnen op de achterwand
        bool west = name == "Starbucks";
        float fu = west ? r.u1 + 0.13f : r.u0 - 0.13f;
        Vec3 n = west ? s.U : s.U * -1.0f, right = west ? s.V : s.V * -1.0f;
        float eh = 0.56f;
        float ev = west ? r.v0 + 0.55f : r.v1 - 0.55f;  // links (vanuit de passage gezien)
        if (name == "Smullers") ev = west ? r.v0 + 0.9f : r.v1 - 0.9f;
        shopEmblem(s, name, s.P(fu, ev, F + 3.1f), right, n, eh);
    }
    auto label = [&](const std::string& t, Vec3 bg, Vec3 fg, float u, float v, float y, Vec3 right, float h, int px = 56) {
        SignRect sr = s.atlas.add(t, bg, fg, px, true, 0.2f);
        SignAtlas::quad(s.op, sr, s.P(u, v, y), right, h, false);
    };
    auto pendant = [&](float u, float v, float y, Vec3 c) {
        s.op.tube(s.P(u, v, F + H), s.P(u, v, y + 0.25f), 0.008f, 4, Vec3(0.1f, 0.1f, 0.1f), EX_PLAIN);
        s.box(u - 0.17f, u + 0.17f, v - 0.17f, v + 0.17f, y + 0.08f, y + 0.25f, Vec3(0.12f, 0.12f, 0.12f));
        s.lightBox(u - 0.13f, u + 0.13f, v - 0.13f, v + 0.13f, y, y + 0.08f, c);
    };
    auto chair = [&](float u, float v, float faceU, float faceV, Vec3 c) {  // stoel met rugleuning tegenover de kijkrichting
        s.box(u - 0.21f, u + 0.21f, v - 0.21f, v + 0.21f, F + 0.43f, F + 0.48f, c);
        float bu = u - faceU * 0.19f, bv = v - faceV * 0.19f;
        if (std::fabs(faceU) > 0.5f) s.box(bu - 0.025f, bu + 0.025f, v - 0.21f, v + 0.21f, F + 0.48f, F + 0.95f, c * 0.85f);
        else s.box(u - 0.21f, u + 0.21f, bv - 0.025f, bv + 0.025f, F + 0.48f, F + 0.95f, c * 0.85f);
        for (int a = -1; a <= 1; a += 2)
            for (int b = -1; b <= 1; b += 2) s.box(u + a * 0.18f - 0.015f, u + a * 0.18f + 0.015f, v + b * 0.18f - 0.015f, v + b * 0.18f + 0.015f, F, F + 0.43f, Vec3(0.1f, 0.1f, 0.1f));
    };
    auto table = [&](float u, float v, float hu, float hv, float h, Vec3 top) {
        s.box(u - hu, u + hu, v - hv, v + hv, F + h - 0.04f, F + h, top, EX_PLAIN, true);
        s.box(u - 0.04f, u + 0.04f, v - 0.04f, v + 0.04f, F, F + h - 0.04f, Vec3(0.12f, 0.12f, 0.12f));
        s.box(u - 0.25f, u + 0.25f, v - 0.25f, v + 0.25f, F, F + 0.03f, Vec3(0.12f, 0.12f, 0.12f));
    };
    const Vec3 STEEL(0.70f, 0.71f, 0.72f), DARK(0.10f, 0.10f, 0.11f), WARM(1.0f, 0.86f, 0.62f);
    const Vec3 rightEast = s.V * -1.0f, rightWest = s.V;  // tekst leesbaar vanuit de passage
    if (name == "Smullers") {
        const Vec3 YEL(0.98f, 0.78f, 0.05f), RED(0.80f, 0.06f, 0.05f), WHITE(0.95f, 0.95f, 0.93f);
        float u0 = r.u0, ub = r.u0 + 9.5f;
        // rood-wit geblokte vloer
        for (float u = u0; u < ub - 0.01f; u += 0.6f)
            for (float v = r.v0; v < r.v1 - 0.01f; v += 0.6f) {
                int k = (int)std::round((u - u0) / 0.6f) + (int)std::round((v - r.v0) / 0.6f);
                if (k % 2) s.flat({u, std::min(u + 0.6f, ub), v, std::min(v + 0.6f, r.v1)}, F + 0.015f, RED * 0.85f, EX_PLAIN, true);
            }
        // achterwand (personeel/keuken erachter), gele band en rode streep op de zijwanden
        s.box(ub, ub + 0.2f, r.v0, r.v1, F, F + H, WHITE, EX_PLAIN, true);
        for (float v : {r.v0 + 0.02f, r.v1 - 0.02f}) {
            s.box(u0 + 0.3f, ub, v - 0.02f, v + 0.02f, F + 1.0f, F + 2.5f, YEL);
            s.box(u0 + 0.3f, ub, v - 0.025f, v + 0.025f, F + 2.5f, F + 2.7f, RED);
        }
        // snackmuur: lichtgevende loketjes met snacks achter glas, rvs omlijsting
        float wv0 = r.v0 + 0.5f, wv1 = r.v0 + 5.9f;
        s.box(ub - 0.5f, ub, wv0 - 0.12f, wv1 + 0.12f, F, F + 2.45f, STEEL, EX_PLAIN, true);
        const int COLS = 12, ROWS = 5;
        float cw = (wv1 - wv0) / COLS, ch = 0.34f;
        const Vec3 SNACK[4] = {Vec3(0.55f, 0.30f, 0.12f), Vec3(0.45f, 0.22f, 0.10f), Vec3(0.85f, 0.65f, 0.35f), Vec3(0.62f, 0.38f, 0.16f)};
        for (int c = 0; c < COLS; c++)
            for (int rw = 0; rw < ROWS; rw++) {
                float v = wv0 + (c + 0.5f) * cw, y = F + 0.55f + rw * (ch + 0.05f);
                s.lightBox(ub - 0.52f, ub - 0.505f, v - cw * 0.42f, v + cw * 0.42f, y, y + ch, WARM * 0.75f);
                s.box(ub - 0.535f, ub - 0.52f, v - cw * 0.3f, v + cw * 0.3f, y + 0.08f, y + 0.16f, SNACK[(c * 3 + rw) % 4]);   // snack achter het glas
                s.box(ub - 0.54f, ub - 0.525f, v - cw * 0.06f, v + cw * 0.06f, y + ch - 0.06f, y + ch - 0.03f, DARK);        // knopje
            }
        label("Uit de muur", RED, WHITE, ub - 0.53f, (wv0 + wv1) / 2, F + 2.62f, rightEast, 0.24f);
        shopEmblem(s, "Smullers", s.P(ub - 0.02f, (cv0Smul(r) + r.v1) / 2, F + 2.95f), rightEast, s.U * -1.0f, 0.55f);
        // toonbank met frituren, frietwarmer en kassa
        float cv0 = r.v0 + 6.6f, cv1 = r.v1 - 0.5f, cu = r.u0 + 5.6f;
        s.box(cu, cu + 0.75f, cv0, cv1, F, F + 1.0f, RED, EX_PLAIN, true);
        s.box(cu - 0.05f, cu + 0.8f, cv0 - 0.05f, cv1 + 0.05f, F + 1.0f, F + 1.05f, STEEL);
        s.lightBox(cu + 0.1f, cu + 0.7f, cv0 + 0.3f, cv0 + 1.3f, F + 1.05f, F + 1.3f, WARM);  // frietwarmer
        s.box(cu + 0.2f, cu + 0.45f, cv1 - 0.8f, cv1 - 0.4f, F + 1.05f, F + 1.32f, DARK);       // kassa
        s.box(ub - 0.8f, ub, cv0, cv1, F, F + 0.95f, STEEL, EX_PLAIN, true);                      // frituren
        for (float v = cv0 + 0.2f; v < cv1 - 0.6f; v += 0.7f) s.box(ub - 0.7f, ub - 0.1f, v, v + 0.55f, F + 0.95f, F + 0.97f, Vec3(0.55f, 0.42f, 0.12f));
        s.box(ub - 0.9f, ub, cv0, cv1, F + 2.1f, F + 2.5f, STEEL);                                // afzuigkap
        addCounter(s, cu - 0.55f, (cv0 + cv1) / 2, F, cu, (cv0 + cv1) / 2, "Smullers", 0);
        addCounter(s, ub - 1.1f, (wv0 + wv1) / 2, F, ub, (wv0 + wv1) / 2, "Smullers", 1);
        // menubord boven de toonbank
        float mv = (cv0 + cv1) / 2;
        s.box(cu + 0.7f, cu + 0.76f, cv0 + 0.2f, cv1 - 0.2f, F + 2.05f, F + 3.05f, DARK);
        label("Smullers", DARK, YEL, cu + 0.68f, mv, F + 2.88f, rightEast, 0.22f);
        const char* items[] = {"Patat  2,75", "Kroket  2,95", "Frikandel  2,75", "Kaassouffle  2,95", "Bamischijf  2,95", "Patat speciaal  3,75"};
        for (int k = 0; k < 6; k++)
            label(items[k], DARK, WHITE, cu + 0.68f, mv + (k % 2 ? -1.0f : 1.0f) * 0.0f + ((k % 2) ? 1.0f : -1.0f) * 0.9f, F + 2.62f - (k / 2) * 0.2f, rightEast, 0.14f, 40);
        // statafels
        for (float v : {r.v0 + 1.6f, r.v0 + 4.0f})
            for (float u : {u0 + 1.8f, u0 + 3.8f}) {
                table(u, v, 0.35f, 0.35f, 1.08f, WHITE);
                s.addBoxCollision(u - 0.1f, u + 0.1f, v - 0.1f, v + 0.1f, F, F + 1.1f);
            }
        for (float u = u0 + 1.5f; u < ub - 0.5f; u += 2.5f) pendant(u, r.v0 + 3.0f, F + 2.5f, WARM);
    } else if (name == "Burger King") {
        const Vec3 ORANGE(0.93f, 0.45f, 0.08f), BROWN(0.30f, 0.17f, 0.08f), CREAM(0.96f, 0.90f, 0.78f), REDB(0.72f, 0.12f, 0.06f);
        float u0 = r.u0, ub = r.u0 + 12.0f;
        s.flat({u0, ub, r.v0, r.v1}, F + 0.015f, Vec3(0.24f, 0.18f, 0.14f), EX_PLAIN, true);   // donkere tegelvloer
        s.box(ub, ub + 0.2f, r.v0, r.v1, F, F + H, CREAM, EX_PLAIN, true);
        shopEmblem(s, "Burger King", s.P(ub - 0.02f, r.v1 - 1.2f, F + 2.0f), rightEast, s.U * -1.0f, 1.0f);
        shopEmblem(s, "Burger King", s.P(r.u0 + 3.0f, r.v1 - 0.06f, F + 1.8f), s.U, s.V * -1.0f, 0.8f);  // op de wand bij de bank
        for (float v : {r.v0 + 0.02f, r.v1 - 0.02f}) {  // houten lambrisering en oranje band
            s.box(u0 + 0.3f, ub, v - 0.025f, v + 0.025f, F, F + 1.2f, BROWN);
            s.box(u0 + 0.3f, ub, v - 0.02f, v + 0.02f, F + 2.4f, F + 2.6f, ORANGE);
        }
        // bestelbalie met drie kassa's
        float cu = u0 + 7.6f, cv0 = r.v0 + 0.8f, cv1 = r.v1 - 2.0f;
        s.box(cu, cu + 0.8f, cv0, cv1, F, F + 1.05f, BROWN, EX_PLAIN, true);
        s.box(cu - 0.05f, cu + 0.85f, cv0 - 0.05f, cv1 + 0.05f, F + 1.05f, F + 1.1f, CREAM);
        s.box(cu - 0.01f, cu, cv0, cv1, F + 0.75f, F + 0.95f, ORANGE);
        for (int k = 0; k < 3; k++) {
            float v = cv0 + (cv1 - cv0) * (k + 0.5f) / 3;
            s.box(cu + 0.25f, cu + 0.5f, v - 0.2f, v + 0.2f, F + 1.1f, F + 1.15f, DARK);
            s.box(cu + 0.3f, cu + 0.34f, v - 0.18f, v + 0.18f, F + 1.15f, F + 1.42f, DARK);
            s.lightBox(cu + 0.29f, cu + 0.3f, v - 0.15f, v + 0.15f, F + 1.18f, F + 1.39f, Vec3(0.3f, 0.5f, 0.8f));
        }
        for (int k = 0; k < 3; k++) {
            float v = cv0 + (cv1 - cv0) * (k + 0.5f) / 3;
            addCounter(s, cu - 0.55f, v, F, cu, v, "Burger King", 0);
        }
        // keuken: werkbanken, frituren, grill (broiler), frisdrank
        s.box(ub - 0.9f, ub, r.v0 + 0.5f, r.v1 - 0.5f, F, F + 0.92f, STEEL, EX_PLAIN, true);
        s.box(ub - 1.0f, ub, r.v0 + 1.0f, r.v0 + 3.4f, F + 0.92f, F + 1.7f, DARK);                   // broiler
        s.lightBox(ub - 1.01f, ub - 0.99f, r.v0 + 1.2f, r.v0 + 3.2f, F + 1.15f, F + 1.3f, ORANGE);
        for (float v = r.v0 + 4.0f; v < r.v0 + 6.4f; v += 0.8f) s.box(ub - 0.8f, ub - 0.1f, v, v + 0.65f, F + 0.92f, F + 0.95f, Vec3(0.55f, 0.42f, 0.12f));
        s.box(ub - 0.6f, ub, r.v1 - 1.8f, r.v1 - 0.5f, F + 0.92f, F + 1.6f, STEEL);                   // frisdrank
        for (int k = 0; k < 4; k++) s.box(ub - 0.62f, ub - 0.6f, r.v1 - 1.7f + k * 0.3f, r.v1 - 1.5f + k * 0.3f, F + 1.2f, F + 1.45f, k % 2 ? REDB : DARK);
        s.box(ub - 1.0f, ub, r.v0 + 0.5f, r.v1 - 0.5f, F + 2.2f, F + 2.6f, STEEL);                    // afzuigkap
        for (float v = r.v0 + 1.0f; v < r.v1 - 1.0f; v += 1.6f) s.box(cu + 1.4f, cu + 1.5f, v, v + 1.2f, F + 1.5f, F + 1.55f, STEEL);  // warmhoudrail
        // menuschermen boven de balie
        const char* menu[3][4] = {{"Whopper  6,49", "Whopper Menu  10,49", "Double Whopper  8,49", "Bacon King  9,29"},
                                  {"Long Chicken  6,79", "Crispy Chicken  5,99", "Chicken Nuggets 9st  6,49", "Veggie Whopper  6,49"},
                                  {"King Fries  3,49", "Onion Rings  3,99", "Sundae  2,99", "Coca-Cola  3,29"}};
        for (int k = 0; k < 3; k++) {
            float v0 = cv0 + (cv1 - cv0) * k / 3 + 0.1f, v1 = cv0 + (cv1 - cv0) * (k + 1) / 3 - 0.1f, vm = (v0 + v1) / 2;
            s.box(cu + 0.8f, cu + 0.86f, v0, v1, F + 2.0f, F + 3.1f, DARK);
            int kk = 2 - k;  // vanuit het restaurant gezien van links naar rechts: Burgers, Kip & veggie, Bijgerechten
            label(kk == 0 ? "Burgers" : kk == 1 ? "Kip & veggie" : "Bijgerechten", DARK, ORANGE, cu + 0.78f, vm, F + 2.92f, rightEast, 0.17f, 48);
            for (int i = 0; i < 4; i++) label(menu[kk][i], DARK, CREAM, cu + 0.78f, vm, F + 2.68f - i * 0.17f, rightEast, 0.12f, 40);
        }
        // bestelzuilen langs de zijwand (scherm naar +v)
        for (int k = 0; k < 3; k++) {
            float u = u0 + 3.0f + k * 1.3f, v = r.v0 + 0.35f;
            s.box(u - 0.3f, u + 0.3f, v - 0.2f, v + 0.05f, F, F + 1.9f, CREAM, EX_PLAIN, true);
            s.lightBox(u - 0.25f, u + 0.25f, v + 0.05f, v + 0.07f, F + 1.0f, F + 1.8f, Vec3(0.25f, 0.25f, 0.3f));
            label("Bestel hier", Vec3(0.25f, 0.25f, 0.3f), CREAM, u, v + 0.08f, F + 1.6f, s.U, 0.1f, 40);
            addCounter(s, u, v + 0.7f, F, u, v, "Burger King", 0);
        }
        // zitje: tafels met stoelen, bank langs de andere zijwand
        for (float u : {u0 + 1.6f, u0 + 4.4f})
            for (float v : {r.v0 + 3.6f, r.v0 + 6.2f}) {
                table(u, v, 0.4f, 0.35f, 0.75f, CREAM);
                chair(u - 0.65f, v, 1, 0, ORANGE);
                chair(u + 0.65f, v, -1, 0, ORANGE);
            }
        s.box(u0 + 0.8f, u0 + 6.6f, r.v1 - 0.6f, r.v1 - 0.05f, F, F + 0.45f, BROWN, EX_PLAIN, true);   // bank
        s.box(u0 + 0.8f, u0 + 6.6f, r.v1 - 0.15f, r.v1 - 0.05f, F + 0.45f, F + 1.1f, REDB);
        for (float u : {u0 + 1.8f, u0 + 4.6f}) table(u, r.v1 - 1.2f, 0.45f, 0.35f, 0.75f, CREAM);
        for (float u = u0 + 1.5f; u < u0 + 7.0f; u += 1.4f) pendant(u, r.v0 + 4.9f, F + 2.4f, WARM);
    } else if (name == "Starbucks") {
        const Vec3 GREENB(0.0f, 0.30f, 0.20f), WOOD2(0.45f, 0.30f, 0.18f), WOODL(0.62f, 0.45f, 0.28f), CREAM(0.93f, 0.89f, 0.80f), LEATHER(0.30f, 0.16f, 0.09f);
        float ub = r.u0, uf = r.u1;  // achterwand op u0, pui op u1
        s.flat({ub, uf, r.v0, r.v1}, F + 0.015f, WOODL, EX_PLAIN, true);  // houten vloer
        for (float v = r.v0 + 0.2f; v < r.v1; v += 0.2f) s.flat({ub, uf, v - 0.005f, v + 0.005f}, F + 0.017f, WOOD2, EX_PLAIN, false);
        // (ramen rondom: geen houten wanden)
        // bar met espressomachines en kassa
        float cu = ub + 1.6f, cv0 = r.v0 + 0.5f, cv1 = r.v1 - 1.7f;
        s.box(cu, cu + 0.7f, cv0, cv1, F, F + 1.0f, WOOD2, EX_PLAIN, true);
        s.box(cu - 0.03f, cu + 0.73f, cv0 - 0.03f, cv1 + 0.03f, F + 1.0f, F + 1.05f, Vec3(0.2f, 0.2f, 0.2f));
        for (float v : {cv0 + 0.5f, cv0 + 1.4f}) {
            s.box(cu + 0.1f, cu + 0.55f, v - 0.35f, v + 0.35f, F + 1.05f, F + 1.5f, STEEL);
            s.box(cu + 0.12f, cu + 0.2f, v - 0.25f, v + 0.25f, F + 1.15f, F + 1.2f, DARK);  // uitloop
        }
        s.box(cu + 0.2f, cu + 0.45f, cv1 - 0.6f, cv1 - 0.2f, F + 1.05f, F + 1.32f, DARK);  // kassa
        addCounter(s, cu + 1.25f, cv1 - 0.4f, F, cu + 0.7f, cv1 - 0.4f, "Starbucks", 0);
        addCounter(s, cu + 1.25f, (cv0 + cv1) / 2, F, cu + 0.7f, (cv0 + cv1) / 2, "Starbucks", 0);
        // gebakvitrine (verlicht glas) aan het eind van de bar
        s.box(cu, cu + 0.7f, cv1 + 0.05f, r.v1 - 0.6f, F, F + 0.85f, WOOD2, EX_PLAIN, true);
        s.glassBox(cu, cu + 0.7f, cv1 + 0.05f, r.v1 - 0.6f, F + 0.85f, F + 1.35f, false);
        s.lightBox(cu + 0.05f, cu + 0.65f, cv1 + 0.1f, r.v1 - 0.65f, F + 1.3f, F + 1.33f, WARM);
        const Vec3 CAKE[4] = {Vec3(0.55f, 0.32f, 0.15f), Vec3(0.92f, 0.82f, 0.6f), Vec3(0.75f, 0.25f, 0.3f), Vec3(0.85f, 0.6f, 0.25f)};
        for (int k = 0; k < 6; k++) {
            float v = cv1 + 0.2f + (k % 3) * 0.3f, u = cu + 0.15f + (k / 3) * 0.35f;
            s.box(u, u + 0.18f, v, v + 0.18f, F + 0.88f, F + 0.96f, CAKE[k % 4]);
        }
        // menuborden (groen) en een schap met mokken op de achterwand
        for (int k = 0; k < 2; k++) {
            float v0 = r.v0 + 0.6f + k * 2.3f, v1 = v0 + 2.1f, vm = (v0 + v1) / 2;
            s.box(ub + 0.06f, ub + 0.1f, v0, v1, F + 1.9f, F + 3.0f, GREENB);
            const char* m[2][4] = {{"Caffe Latte  3,95", "Cappuccino  3,85", "Flat White  4,15", "Americano  3,25"},
                                   {"Caramel Macchiato  4,75", "Frappuccino  5,25", "Chai Tea Latte  4,45", "Hot Chocolate  3,95"}};
            label(k == 0 ? "Espresso" : "Specials", GREENB, CREAM, ub + 0.11f, vm, F + 2.82f, rightWest, 0.16f, 48);
            for (int i = 0; i < 4; i++) label(m[k][i], GREENB, CREAM, ub + 0.11f, vm, F + 2.6f - i * 0.17f, rightWest, 0.12f, 40);
        }
        s.box(ub + 0.06f, ub + 0.35f, r.v1 - 1.6f, r.v1 - 0.3f, F + 1.5f, F + 1.53f, WOOD2);
        shopEmblem(s, "Starbucks", s.P(ub + 0.07f, r.v1 - 0.95f, F + 2.45f), rightWest, s.U, 0.85f);
        for (int k = 0; k < 5; k++) {
            float v = r.v1 - 1.5f + k * 0.24f;
            s.op.tube(s.P(ub + 0.2f, v, F + 1.53f), s.P(ub + 0.2f, v, F + 1.66f), 0.045f, 8, k % 2 ? CREAM : GREENB, EX_PLAIN);
        }
        // zitje: twee tafeltjes met stoelen en twee leren fauteuils
        for (float v = r.v0 + 1.0f; v < r.v1 - 2.6f; v += 1.7f) {
            float u = uf - 1.5f;
            table(u, v, 0.32f, 0.32f, 0.74f, WOOD2);
            chair(u - 0.55f, v, 1, 0, Vec3(0.2f, 0.2f, 0.2f));
            chair(u + 0.55f, v, -1, 0, Vec3(0.2f, 0.2f, 0.2f));
        }
        for (float u : {uf - 2.4f, uf - 0.9f}) {
            float face = u < uf - 1.5f ? 1.0f : -1.0f;
            s.box(u - 0.4f, u + 0.4f, r.v1 - 1.3f, r.v1 - 0.5f, F, F + 0.42f, LEATHER, EX_PLAIN, true);
            float bu = u - face * 0.32f;
            s.box(bu - 0.08f, bu + 0.08f, r.v1 - 1.3f, r.v1 - 0.5f, F + 0.42f, F + 0.9f, LEATHER * 0.9f);
            for (float vv : {r.v1 - 1.3f, r.v1 - 0.58f}) s.box(u - 0.4f, u + 0.4f, vv, vv + 0.08f, F + 0.42f, F + 0.62f, LEATHER * 0.9f);
        }
        table(uf - 1.65f, r.v1 - 0.9f, 0.25f, 0.25f, 0.45f, WOOD2);
        for (float v = r.v0 + 1.0f; v < r.v1 - 0.5f; v += 1.6f) pendant(uf - 1.5f, v, F + 2.3f, WARM);
        for (float v = cv0 + 0.4f; v < cv1; v += 1.2f) pendant(cu + 0.35f, v, F + 2.2f, WARM);
    }
}

// ================= STATION EINDHOVEN STRIJP-S =================
struct SSStair { float vc, top, floor; int steps; };

std::vector<SSStair> strijpsStairs(float P) {
    std::vector<SSStair> out;
    for (float vc : SS_STAIR_V) {
        float F = strijpsTunnelFloor(vc);
        int n = (int)std::round((P - F) / 0.18f);
        out.push_back({vc, SS_TUN_U0 - n * 0.30f, F, n});
    }
    return out;
}

bool pointInPoly(const std::vector<std::pair<float, float>>& r, float x, float z) {
    bool in = false;
    for (size_t k = 0, j = r.size() - 1; k < r.size(); j = k++)
        if ((r[k].second > z) != (r[j].second > z) && x < (r[j].first - r[k].first) * (z - r[k].second) / (r[j].second - r[k].second) + r[k].first)
            in = !in;
    return in;
}

void buildStrijpS(SB& s, const World& world, float P) {
    const Vec3 TILE(0.88f, 0.88f, 0.86f), BAND(0.0f, 0.30f, 0.62f);
    const float R = P - 0.8f, C = R - 1.0f;
    const float FA = strijpsTunnelFloor(SS_TUN_V0), FB = strijpsTunnelFloor(SS_TUN_V1);
    const float FMIN = std::min(FA, FB) - 0.3f;
    // ---- tunnel onder de spoordijk ----
    s.op.quad(s.P(SS_TUN_U0, SS_TUN_V0, FA + 0.01f), s.P(SS_TUN_U1, SS_TUN_V0, FA + 0.01f), s.P(SS_TUN_U1, SS_TUN_V1, FB + 0.01f),
              s.P(SS_TUN_U0, SS_TUN_V1, FB + 0.01f), Vec3(0, 1, 0), FLOOR_STONE * 0.9f, EX_PLAIN);
    s.floorSlopeV(SS_TUN_U0, SS_TUN_U1, SS_TUN_V0, SS_TUN_V1, FA, FB);
    s.flat({SS_TUN_U0, SS_TUN_U1, SS_TUN_V0, SS_TUN_V1}, C, WALL_PANEL * 0.95f, EX_PLAIN, false);
    for (float v = SS_TUN_V0 + 2; v < SS_TUN_V1 - 1; v += 4) s.lightBox(SS_TUN_U0 + 1.0f, SS_TUN_U1 - 1.0f, v, v + 0.5f, C - 0.05f, C - 0.01f);
    s.box(SS_TUN_U0 - 0.3f, SS_TUN_U1 + 0.3f, SS_TUN_V0, SS_TUN_V1, C, R - 0.45f, CONCRETE);  // spoordek
    // zuidoostwand (dicht)
    s.box(SS_TUN_U1, SS_TUN_U1 + 0.3f, SS_TUN_V0, SS_TUN_V1, FMIN, P + 0.2f, TILE, EX_PLAIN, true);
    s.box(SS_TUN_U1 - 0.02f, SS_TUN_U1, SS_TUN_V0, SS_TUN_V1, FMIN + 1.4f, FMIN + 1.6f, BAND);
    // noordwestwand met openingen naar de trappen
    std::vector<SSStair> stairs = strijpsStairs(P);
    {
        float v = SS_TUN_V0;
        for (const SSStair& st : stairs) {
            float a = st.vc - SS_STAIR_W / 2 - 0.3f, b2 = st.vc + SS_STAIR_W / 2 + 0.3f;
            s.box(SS_TUN_U0 - 0.3f, SS_TUN_U0, v, a, FMIN, P + 0.2f, TILE, EX_PLAIN, true);
            s.box(SS_TUN_U0, SS_TUN_U0 + 0.02f, v, a, FMIN + 1.4f, FMIN + 1.6f, BAND);
            s.box(SS_TUN_U0 - 0.3f, SS_TUN_U0, a, b2, C, P + 0.2f, TILE);  // latei boven de trapopening
            v = b2;
        }
        s.box(SS_TUN_U0 - 0.3f, SS_TUN_U0, v, SS_TUN_V1, FMIN, P + 0.2f, TILE, EX_PLAIN, true);
        s.box(SS_TUN_U0, SS_TUN_U0 + 0.02f, v, SS_TUN_V1, FMIN + 1.4f, FMIN + 1.6f, BAND);
    }
    // portalen: kader en stationsnaam aan beide kanten
    for (int end = 0; end < 2; end++) {
        float v = end ? SS_TUN_V1 : SS_TUN_V0;
        float o = end ? 0.15f : -0.15f;
        s.box(SS_TUN_U0 - 0.3f, SS_TUN_U1 + 0.3f, std::min(v, v + o), std::max(v, v + o), C - 0.3f, R - 0.3f, BAND);
        SignRect r = s.atlas.add("Eindhoven Strijp-S", NS_BLUE, Vec3(1, 1, 1), 72);
        float h = std::min(0.55f, (R - 0.3f - C) * 0.9f);
        SignAtlas::quad(s.op, r, s.P((SS_TUN_U0 + SS_TUN_U1) / 2, v + o * 1.3f, (C + R - 0.6f) / 2), s.U * (end ? -1.0f : 1.0f), h, true);
    }
    // ---- trappen van de tunnel naar de perrons ----
    const char* labels[3] = {"Spoor 4", "Spoor 2 | 3", "Spoor 1"};
    for (int k = 0; k < 3; k++) {
        const SSStair& st = stairs[k];
        float va = st.vc - SS_STAIR_W / 2, vb = st.vc + SS_STAIR_W / 2;
        float rise = (P - st.floor) / st.steps;
        for (int i = 0; i < st.steps; i++) {
            float ub = SS_TUN_U0 - i * 0.30f, ua = ub - 0.30f;
            s.box(ua, ub + 0.01f, va, vb, st.floor - 0.2f, st.floor + (i + 1) * rise, i % 2 ? STAIR_STEP : STAIR_STEP * 0.92f);
            s.box(ub - 0.05f, ub, va, vb, st.floor + (i + 1) * rise, st.floor + (i + 1) * rise + 0.005f, NS_YELLOW * 0.9f);
        }
        s.floorSlopeU(st.top, SS_TUN_U0, va, vb, P, st.floor);
        // trapgatwanden (beton) met glazen balustrade boven het perron, leuningen
        for (float side : {va - 0.15f, vb + 0.15f}) {
            s.box(st.top - 0.3f, SS_TUN_U0, side - 0.15f, side + 0.15f, st.floor - 0.2f, P, CONCRETE, EX_PLAIN, true);
            s.glassBox(st.top - 0.3f, SS_TUN_U0, side - 0.03f, side + 0.03f, P, P + 1.1f, true);
            Vec3 a = s.P(SS_TUN_U0, side - (side < st.vc ? -0.16f : 0.16f), st.floor + 0.9f);
            Vec3 b2 = s.P(st.top, side - (side < st.vc ? -0.16f : 0.16f), P + 0.9f);
            s.op.tube(a, b2, 0.03f, 6, STEEL_GREY, EX_PLAIN);
        }
        // bord in de tunnel boven de trapopening
        s.sign(labels[k], NS_BLUE, Vec3(1, 1, 1), SS_TUN_U0 + 0.4f, st.vc, C - 0.45f, s.V, 0.42f);
    }
    // ---- trap van perron 1 naar de straat (noordoostzijde) ----
    {
        float F = SS_NE_FLOOR;
        int n = (int)std::round((P - F) / 0.18f);
        float rise = (P - F) / n, run = n * 0.30f;
        float ua = SS_NE_STAIR_U - SS_STAIR_W / 2, ub = SS_NE_STAIR_U + SS_STAIR_W / 2;
        for (int i = 0; i < n; i++) {
            float v0 = SS_NE_STAIR_V0 + i * 0.30f;
            s.box(ua, ub, v0, v0 + 0.31f, F - 0.2f, P - i * rise, i % 2 ? STAIR_STEP : STAIR_STEP * 0.92f);
            s.box(ua, ub, v0, v0 + 0.05f, P - i * rise, P - i * rise + 0.005f, NS_YELLOW * 0.9f);
        }
        s.floorSlopeV(ua, ub, SS_NE_STAIR_V0, SS_NE_STAIR_V0 + run, P, F);
        for (float side : {ua - 0.15f, ub + 0.15f})
            for (int seg = 0; seg < 8; seg++) {
                float v0 = SS_NE_STAIR_V0 + run * seg / 8, v1 = SS_NE_STAIR_V0 + run * (seg + 1) / 8;
                float top = P - (P - F) * seg / 8 + 1.0f;
                s.box(side - 0.15f, side + 0.15f, v0, v1, F - 0.2f, top, CONCRETE, EX_PLAIN, true);
            }
        SignRect r = s.atlas.add("Eindhoven Strijp-S  |  Treinen", NS_BLUE, Vec3(1, 1, 1), 72);
        SignAtlas::quad(s.op, r, s.P(SS_NE_STAIR_U, SS_NE_STAIR_V0 + run + 1.0f, F + 2.6f), s.U * -1.0f, 0.45f, true);
        Vec3 base = s.P(SS_NE_STAIR_U, SS_NE_STAIR_V0 + run + 1.0f, F);
        s.op.tube(base, base + Vec3(0, 2.4f, 0), 0.05f, 6, STEEL_GREY, EX_PLAIN);
    }
    // ---- wachthuisjes op de perrons (posities uit OSM) ----
    const double shelters[][2] = {{159805, 384642}, {159841, 384624}, {159821, 384647}, {159830, 384614}, {159816, 384612}, {159797, 384635}};
    for (auto& sh : shelters) {
        float gx = gameX(sh[0]), gz = gameZ(sh[1]);
        const OsmPlatform* on = nullptr;
        for (const OsmPlatform& p : world.platforms)
            if (pointInPoly(p.pts, gx, gz)) on = &p;
        if (!on) continue;
        float u, v;
        strijpsLocal(sh[0], sh[1], u, v);
        float y = on->height;
        s.glassBox(u - 2.0f, u + 2.0f, v - 0.05f, v + 0.05f, y, y + 2.4f);
        s.glassBox(u - 2.05f, u - 1.95f, v, v + 1.4f, y, y + 2.4f);
        s.glassBox(u + 1.95f, u + 2.05f, v, v + 1.4f, y, y + 2.4f);
        s.box(u - 2.2f, u + 2.2f, v - 0.2f, v + 1.6f, y + 2.4f, y + 2.55f, Vec3(0.25f, 0.27f, 0.30f));
        s.box(u - 1.6f, u + 1.6f, v + 0.15f, v + 0.6f, y + 0.45f, y + 0.5f, WOOD, EX_PLAIN, true);
        s.lightBox(u - 1.5f, u + 1.5f, v + 0.5f, v + 0.7f, y + 2.36f, y + 2.39f);
    }
}

ShopStyle style(Vec3 bg, Vec3 fg) { return {bg, fg, Vec3(0.55f, 0.53f, 0.50f), bg * 0.85f}; }

// Kleine hoogteverschuiving per OSM-perron (0, 1,5 of 3 cm): aangrenzende perronvlakken overlappen in OSM soms een
// stukje; op precies dezelfde hoogte geeft dat op afstand z-fighting (knipperen).
// Snelle opzoektabellen voor het bouwen van de perrons (vroeger: per perronrand het hele land doorlopen)
struct StationLookup {
    const World* w = nullptr;
    size_t nRails = 0, nPoints = 0, nPlat = 0;
    std::unordered_map<long long, std::vector<std::pair<float, float>>> railGrid;  // railpunten (elk 2e, zoals voorheen) per vak van 50 m
    std::vector<const MapPoint*> stations;                                          // alleen stationspunten
    struct Box { float x0, z0, x1, z1; };
    std::vector<Box> platBox;                                                       // omhullende per OSM-perron
};
static long long lkKey(int cx, int cz) { return ((long long)cx << 32) ^ (long long)(unsigned)cz; }
static const StationLookup& stationLookup(const World& world) {
    static StationLookup L;
    if (L.w == &world && L.nRails == world.rails.size() && L.nPoints == world.points.size() && L.nPlat == world.platforms.size()) return L;
    L = StationLookup();
    L.w = &world;
    L.nRails = world.rails.size();
    L.nPoints = world.points.size();
    L.nPlat = world.platforms.size();
    for (const RailLine& r : world.rails)
        for (size_t q = 0; q < r.pts.size(); q += 2)
            L.railGrid[lkKey((int)std::floor(r.pts[q].x / 50.0f), (int)std::floor(r.pts[q].z / 50.0f))].push_back({r.pts[q].x, r.pts[q].z});
    for (const MapPoint& mp : world.points)
        if (mp.kind == POINT_STATION) L.stations.push_back(&mp);
    for (const OsmPlatform& p : world.platforms) {
        StationLookup::Box b{1e9f, 1e9f, -1e9f, -1e9f};
        for (auto& q : p.pts) { b.x0 = std::min(b.x0, q.first); b.z0 = std::min(b.z0, q.second); b.x1 = std::max(b.x1, q.first); b.z1 = std::max(b.z1, q.second); }
        L.platBox.push_back(b);
    }
    return L;
}

float platOffset(const World& w, const OsmPlatform& p) { return (float)((&p - w.platforms.data()) % 3) * 0.015f; }

bool inPassage(float u, float v, float margin) {
    return u > PASSAGE_U0 - margin && u < PASSAGE_U1 + margin && v > PASSAGE_V0 - margin && v < PASSAGE_V1 + margin;
}

// Inrichting van een OSM-perron (Strijp-S, Boxtel, Vught, 's-Hertogenbosch): perronrand met witte geleidelijn,
// banken met afvalbakken, lantaarns en (bij grotere stations) een overkapping met kolommen rond het stationsmidden.
void platformDetails(SB& s, const World& world, const OsmPlatform& p, const std::string& station, Vec3 ax, float cx, float cz) {
    const float y = p.height + platOffset(world, p);
    const auto& P = p.pts;
    Vec3 rx(-ax.z, 0, ax.x);
    float hd = std::atan2(ax.x, ax.z);
    // randen langs het spoor
    for (size_t k = 0; k < P.size(); k++) {
        Vec3 a(P[k].first, 0, P[k].second), b(P[(k + 1) % P.size()].first, 0, P[(k + 1) % P.size()].second);
        Vec3 d = b - a;
        float len = std::hypot(d.x, d.z);
        if (len < 3) continue;
        Vec3 u = d * (1.0f / len), n(-u.z, 0, u.x);
        Vec3 m = (a + b) * 0.5f;
        if (pointInPoly(P, m.x + n.x * 0.5f, m.z + n.z * 0.5f)) n = n * -1.0f;
        float best = 1e9f;
        {
            const StationLookup& L = stationLookup(world);
            float R = len + 10;
            int cx0 = (int)std::floor((m.x - R) / 50.0f), cx1 = (int)std::floor((m.x + R) / 50.0f);
            int cz0 = (int)std::floor((m.z - R) / 50.0f), cz1 = (int)std::floor((m.z + R) / 50.0f);
            for (int gx = cx0; gx <= cx1; gx++)
                for (int gz = cz0; gz <= cz1; gz++) {
                    auto it = L.railGrid.find(lkKey(gx, gz));
                    if (it == L.railGrid.end()) continue;
                    for (const auto& q : it->second) {
                        if (std::fabs(q.first - m.x) > R || std::fabs(q.second - m.z) > R) continue;
                        best = std::min(best, std::hypot(q.first - (m.x + n.x * 1.65f), q.second - (m.z + n.z * 1.65f)));
                    }
                }
        }
        if (best > 2.0f) continue;
        float ehd = std::atan2(u.x, u.z);
        // iets boven het perron (een paar mm gaf op afstand z-fighting); de onderkant zit onder het perronvlak
        s.op.orientedBox(m - n * 0.15f + Vec3(0, y + 0.012f, 0), {0.30f, 0.04f, len}, ehd, Vec3(0.86f, 0.85f, 0.80f), EX_PLAIN);
        s.op.orientedBox(m - n * 0.95f + Vec3(0, y + 0.014f, 0), {0.60f, 0.04f, len}, ehd, Vec3(0.88f, 0.88f, 0.86f), EX_PLAIN);
    }
    // stationsmidden (overkapping)
    Vec3 stc(cx, 0, cz);
    for (const MapPoint* mp : stationLookup(world).stations)
        if (mp->name == station) stc = Vec3(mp->x, 0, mp->z);
    bool canopy = station == "Boxtel" || station == "Vught" || station == "'s-Hertogenbosch";
    float tc = (stc.x - cx) * ax.x + (stc.z - cz) * ax.z;
    float t0 = 1e9f, t1 = -1e9f;
    for (auto& q : P) {
        float t = (q.first - cx) * ax.x + (q.second - cz) * ax.z;
        t0 = std::min(t0, t); t1 = std::max(t1, t);
    }
    float c0 = std::max(t0 + 3, tc - 55), c1 = std::min(t1 - 3, tc + 55);
    auto lateral = [&](float t, float& l0, float& l1) {
        l0 = 1e9f; l1 = -1e9f;
        for (float l = -14; l <= 14; l += 0.25f) {
            Vec3 q = Vec3(cx, 0, cz) + ax * t + rx * l;
            if (pointInPoly(P, q.x, q.z)) { l0 = std::min(l0, l); l1 = std::max(l1, l); }
        }
        return l1 - l0 > 2.4f;
    };
    // Strijp-S: niet bij de trapgaten
    auto nearStairs = [&](Vec3 c) {
        if (station == "Zwolle") {
            float u, v;
            Zwolle::local(rdX(c.x), rdY(c.z), u, v);
            for (float du : {-2.5f, 0.0f, 2.5f})
                if (Zwolle::inOpening(u + du, v) || Zwolle::inOpening(u + du, v - 1.5f) || Zwolle::inOpening(u + du, v + 1.5f)) return true;
            return false;
        }
        if (station != "Eindhoven Strijp-S") return false;
        float u, v;
        strijpsLocal(rdX(c.x), rdY(c.z), u, v);
        return u > SS_STAIR_U0 - 4 || std::fabs(u - SS_NE_STAIR_U) < 4;
    };
    int idx = 0;
    for (float t = t0 + 10; t < t1 - 8; t += 16, idx++) {
        float l0, l1;
        if (!lateral(t, l0, l1)) continue;
        Vec3 c = Vec3(cx, 0, cz) + ax * t + rx * ((l0 + l1) / 2);
        if (nearStairs(c)) continue;
        bool covered = canopy && t > c0 && t < c1;
        if (idx % 2 == 0) {
            s.op.orientedBox(c + Vec3(0, y + 0.45f, 0), {0.48f, 0.06f, 2.0f}, hd, Vec3(0.55f, 0.36f, 0.20f), EX_PLAIN);
            s.op.orientedBox(c + rx * 0.22f + Vec3(0, y + 0.75f, 0), {0.05f, 0.5f, 2.0f}, hd, Vec3(0.55f, 0.36f, 0.20f), EX_PLAIN);
            for (float q : {-0.85f, 0.85f}) s.op.orientedBox(c + ax * q + Vec3(0, y + 0.22f, 0), {0.42f, 0.44f, 0.08f}, hd, Vec3(0.25f, 0.26f, 0.28f), EX_PLAIN);
            s.col.addBox({c.x, c.z, ax.x, ax.z, 1.0f, 0.3f, y, y + 0.5f});
            Vec3 bin = c + ax * 1.6f;
            s.op.tube(bin + Vec3(0, y, 0), bin + Vec3(0, y + 0.85f, 0), 0.22f, 10, Vec3(0.42f, 0.44f, 0.46f), EX_PLAIN);
        } else if (!covered) {
            Vec3 lp = c + rx * ((l1 - l0) / 2 - 1.2f);
            s.op.tube(lp + Vec3(0, y, 0), lp + Vec3(0, y + 5.0f, 0), 0.07f, 8, Vec3(0.35f, 0.36f, 0.38f), EX_PLAIN);
            s.op.box(lp + Vec3(0, y + 5.0f, 0) - rx * 0.35f, {0.7f, 0.08f, 0.25f}, Vec3(0.35f, 0.36f, 0.38f), EX_PLAIN);
            s.op.box(lp + Vec3(0, y + 4.95f, 0) - rx * 0.45f, {0.45f, 0.03f, 0.2f}, Vec3(1.0f, 0.96f, 0.85f), EX_LIGHT);
        }
    }
    // overkapping: dak in stroken (volgt de perronbreedte), kolommen op de middellijn
    if (canopy && c1 > c0 + 10) {
        const float H = y + 3.8f;
        for (float t = c0; t < c1; t += 4.0f) {
            float tb = std::min(c1, t + 4.0f);
            float l0, l1, m0, m1;
            if (!lateral(t + 0.1f, l0, l1) || !lateral(tb - 0.1f, m0, m1)) continue;
            Vec3 A = Vec3(cx, 0, cz) + ax * t + rx * (l0 + 0.4f), B = Vec3(cx, 0, cz) + ax * t + rx * (l1 - 0.4f);
            Vec3 C = Vec3(cx, 0, cz) + ax * tb + rx * (m1 - 0.4f), D = Vec3(cx, 0, cz) + ax * tb + rx * (m0 + 0.4f);
            for (Vec3* v : {&A, &B, &C, &D}) v->y = H;
            s.op.quad(A, B, C, D, Vec3(0, 1, 0), Vec3(0.40f, 0.42f, 0.45f), EX_PLAIN);
            s.op.quad(A + Vec3(0, -0.02f, 0), D + Vec3(0, -0.02f, 0), C + Vec3(0, -0.02f, 0), B + Vec3(0, -0.02f, 0), Vec3(0, -1, 0), Vec3(0.82f, 0.82f, 0.80f), EX_PLAIN);
            // dakrand en lichtlijn
            s.op.box((A + D) * 0.5f, {0.12f, 0.25f, 0.12f}, Vec3(0.35f, 0.36f, 0.38f), EX_PLAIN);
            Vec3 mid = (A + B + C + D) * 0.25f;
            s.op.orientedBox(mid - Vec3(0, 0.05f, 0), {0.25f, 0.03f, 3.6f}, hd, Vec3(1.0f, 0.97f, 0.9f), EX_LIGHT);
            if (((int)((t - c0) / 4.0f)) % 3 == 0) {
                Vec3 col = Vec3(cx, 0, cz) + ax * t + rx * ((l0 + l1) / 2);
                s.op.tube(col + Vec3(0, y, 0), col + Vec3(0, H, 0), 0.14f, 10, Vec3(0.30f, 0.32f, 0.36f), EX_PLAIN);
                s.col.addBox({col.x, col.z, ax.x, ax.z, 0.16f, 0.16f, y, H});
            }
        }
    }
}

}  // namespace

// =====================================================================================
void Stations::build(const World& world, Collision& col, SignAtlas& atlas) {
    auto stT0 = std::chrono::steady_clock::now();
    auto stLog = [&](const char* what) {
        double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - stT0).count();
        printf("[stations] %s %.2f s\n", what, t);
        Loading::tick(std::min(0.95, t / 2.6));  // laadscherm (gemeten totaal ~2,6 s)
    };
    foodCounters.clear();
    g_food = &foodCounters;
    SB s(col, atlas);
    const float F = STATION_FLOOR;

    // Spoorhoogte bij het station meten
    float rsum = 0;
    int rn = 0;
    for (const RailLine& r : world.rails)
        for (const RailPoint& p : r.pts) {
            float u, v;
            gameToStation(p.x, p.z, u, v);
            if (std::fabs(u) < 40 && std::fabs(v) < 35) { rsum += p.y; rn++; }
        }
    const float R = rn ? rsum / rn : 20.35f;
    const float P = R + 0.80f;
    platformY = P;
    const float DECK = R - 0.45f;
    // plafond passage: net onder het spoordek (het spoordek volgt de spoorhoogte; een vast plafond kwam erboven te
    // liggen, waardoor het beton van het dek als een donker dak onder het lichtplafond hing)
    const float C = std::min(19.3f, DECK - 0.08f);
    // Oostzijde passage: de winkelpuien staan in één lijn met het begin van de roltrappen (kop van de balustrade);
    // de trappen liggen in een uitsparing tussen de winkels (zoals in het echt sinds 2018)
    const float FRONT_U = ESC_U1 - Escalators::length(P - F) - Escalators::NEWEL;
    struct Opening { float v0, v1; };
    std::vector<Opening> openings;
    for (const Island& is : ISLANDS) {
        float c = (is.v0 + is.v1) / 2;
        openings.push_back({c - ESC_HALF - 0.15f, c + ESC_HALF + 0.15f});
    }

    // ================= PASSAGE =================
    Rect pass{PASSAGE_U0, PASSAGE_U1, PASSAGE_V0, PASSAGE_V1};
    s.flat(pass, F + 0.005f, Vec3(0.40f, 0.41f, 0.42f), EX_STONEFLOOR, true);
    // vloerlijnen (natuursteen-banen)
    // lichte strook langs de wanden en witte geleidelijnen (ribbels) naar de trappen
    s.flat({PASSAGE_U0, PASSAGE_U0 + 1.2f, PASSAGE_V0, PASSAGE_V1}, F + 0.007f, Vec3(0.80f, 0.79f, 0.76f), EX_TILEFLOOR, true);
    {   // lichte strook langs de winkelpuien (niet in de trapopeningen)
        float v = PASSAGE_V0;
        std::vector<Opening> os = openings;
        os.push_back({PASSAGE_V1, PASSAGE_V1});
        for (const Opening& o : os) {
            if (o.v0 > v) s.flat({FRONT_U - 1.2f, FRONT_U, v, o.v0}, F + 0.007f, Vec3(0.80f, 0.79f, 0.76f), EX_TILEFLOOR, true);
            v = o.v1;
        }
    }
    auto guide = [&](float u0, float u1, float v0, float v1) {  // ribbeltegels: drie witte ribbels
        bool alongV = (v1 - v0) > (u1 - u0);
        for (int r = -1; r <= 1; r++) {
            float o = r * 0.07f;
            Rect g = alongV ? Rect{(u0 + u1) / 2 + o - 0.02f, (u0 + u1) / 2 + o + 0.02f, v0, v1} : Rect{u0, u1, (v0 + v1) / 2 + o - 0.02f, (v0 + v1) / 2 + o + 0.02f};
            s.flat(g, F + 0.011f, Vec3(0.93f, 0.93f, 0.91f), EX_PLAIN, false);
        }
    };
    guide(-0.2f, 0.2f, PASSAGE_V0 + 1, PASSAGE_V1 - 1);
    for (const Island& is : ISLANDS) guide(0.2f, 7.0f, (is.v0 + is.v1) / 2 - 0.2f, (is.v0 + is.v1) / 2 + 0.2f);

    // gaten in plafond/perrons per eiland
    std::vector<Rect> holes;
    for (const Island& is : ISLANDS) {
        float c = (is.v0 + is.v1) / 2;
        holes.push_back({ESC_HOLE_U0, ESC_U1, c - ESC_HALF, c + ESC_HALF});
        holes.push_back({LIFT_U0, LIFT_U1, c - 1.2f, c + 1.2f});
    }
    // lichtgevend folieplafond: lichte vlakken met donkere naden
    for (const Rect& r : subtract(pass, holes)) {
        s.flat(r, C - 0.02f, CEILING_LIGHT * 0.95f, EX_LIGHT, false);
    }
    // diepe witte balken over de volle breedte (zoals het plafond van de tunnel uit 2018), om de 2,4 m
    for (float v = PASSAGE_V0 + 2.4f; v < PASSAGE_V1 - 0.5f; v += 2.4f)
        // diep in het midden; de laatste 6 m voor de winkelpuien ondiep (onderkant boven de naamborden, anders hangen
        // de balken in de zichtlijn naar de borden)
        for (const Rect& r : subtract({PASSAGE_U0, FRONT_U, v - 0.18f, v + 0.18f}, holes)) {
            float deepA = std::max(r.u0, PASSAGE_U0 + 6.0f), deepB = std::min(r.u1, FRONT_U - 6.0f);
            auto beam = [&](float a, float b2, float depth) {
                if (b2 - a < 0.01f) return;
                s.box(a, b2, r.v0, r.v1, C - depth, C - 0.02f, Vec3(0.95f, 0.95f, 0.94f), EX_INDOOR);
                s.flat({a, b2, r.v0 + 0.02f, r.v1 - 0.02f}, C - depth - 0.005f, Vec3(0.78f, 0.78f, 0.77f), EX_INDOOR, false);
            };
            const float shallow = std::max(0.08f, C - (F + 3.45f));
            if (deepB > deepA) {
                beam(deepA, deepB, 0.42f);
                beam(r.u0, deepA, shallow);
                beam(deepB, r.u1, shallow);
            } else {
                beam(r.u0, r.u1, shallow);
            }
        }

    // spoordek tussen de eilanden (boven het plafond)
    std::vector<Rect> deck;
    {
        float vs[] = {PASSAGE_V0, ISLANDS[0].v0, ISLANDS[0].v1, ISLANDS[1].v0, ISLANDS[1].v1, ISLANDS[2].v0, ISLANDS[2].v1, PASSAGE_V1};
        for (int k = 0; k < 8; k += 2) s.box(PASSAGE_U0, PASSAGE_U1, vs[k], vs[k + 1], C, DECK, CONCRETE);
    }

    // zijwanden passage met openingen voor winkels
    struct WallGap { float v0, v1; };
    std::vector<WallGap> westGaps{{-27, -20}, {36, PASSAGE_V1}};
    std::vector<WallGap> eastGaps{{-50, -43}, {-28, -21}, {-7, 0}, {14, 20}, {36, 41}, {41, 46.5f}};
    auto sideWall = [&](float u, float dir, std::vector<WallGap> gaps) {
        std::sort(gaps.begin(), gaps.end(), [](const WallGap& a, const WallGap& b2) { return a.v0 < b2.v0; });
        float v = -56.0f;
        gaps.push_back({PASSAGE_V1 - 1.5f, PASSAGE_V1 + 10});
        for (const WallGap& g : gaps) {
            if (g.v0 > v) {
                s.box(u, u + dir * 0.3f, v, g.v0, F, C, WALL_PANEL, EX_PLAIN, true);
                s.box(u + dir * 0.0f, u + dir * 0.02f, v, g.v0, F, F + 0.25f, WALL_DARK);  // plint
            }
            v = std::max(v, g.v1);
        }
        // boven het plafond tot het spoordek (buitenkant van het viaduct)
        s.box(u, u + dir * 0.6f, PASSAGE_V0, PASSAGE_V1, C, DECK + 0.4f, CONCRETE);
    };
    auto fixU = [](float a, float b2) { return std::make_pair(std::min(a, b2), std::max(a, b2)); };
    (void)fixU;
    // westwand: van u0 naar buiten (-u), oostwand van u1 naar buiten (+u)
    {
        auto mk = [&](float u, float dir, std::vector<WallGap> gaps) {
            std::sort(gaps.begin(), gaps.end(), [](const WallGap& a, const WallGap& b2) { return a.v0 < b2.v0; });
            float v = -56.0f;
            gaps.push_back({PASSAGE_V1 - 1.5f, PASSAGE_V1 + 10});
            for (const WallGap& g : gaps) {
                if (g.v0 > v) {
                    float ua = std::min(u, u + dir * 0.3f), ub = std::max(u, u + dir * 0.3f);
                    s.box(ua, ub, v, g.v0, F, C, WALL_PANEL, EX_PLAIN, true);
                    float pa = std::min(u - dir * 0.02f, u), pb = std::max(u - dir * 0.02f, u);
                    s.box(pa, pb, v, g.v0, F, F + 0.25f, WALL_DARK);
                }
                v = std::max(v, g.v1);
            }
            float ua = std::min(u, u + dir * 0.6f), ub = std::max(u, u + dir * 0.6f);
            s.box(ua, ub, PASSAGE_V0, PASSAGE_V1, C, DECK + 0.4f, CONCRETE);
        };
        mk(PASSAGE_U0, -1, westGaps);
        mk(PASSAGE_U1, 1, {});  // achterwand van de winkels; de puien staan op FRONT_U (hieronder)
        (void)eastGaps;
    }
    (void)sideWall;

    // kolommen in de spoorzones tussen de eilanden
    for (float v : {-9.5f, 10.5f, -33.0f, -45.0f, 35.0f})
        for (float u : {-11.0f, -2.0f}) {  // (verder naar het oosten staan ze in de winkels)
            Vec3 c = s.P(u, v, F);
            s.op.tube(c, c + Vec3(0, C - F - 0.45f, 0), 0.4f, 20, Vec3(0.83f, 0.82f, 0.78f), EX_PLAIN);
            s.op.tube(c + Vec3(0, C - F - 0.45f, 0), c + Vec3(0, C - F - 0.42f, 0), 0.42f, 20, Vec3(0.55f, 0.28f, 0.16f), EX_PLAIN);  // roestbruine kraag
            s.op.tube(c + Vec3(0, C - F - 0.42f, 0), c + Vec3(0, C - F, 0), 0.4f, 20, Vec3(0.83f, 0.82f, 0.78f), EX_PLAIN);
            s.op.tube(c, c + Vec3(0, 0.12f, 0), 0.47f, 20, Vec3(0.75f, 0.74f, 0.70f), EX_PLAIN);  // voet
            s.addBoxCollision(u - 0.4f, u + 0.4f, v - 0.4f, v + 0.4f, F, C);
        }

    // ================= TRAPPEN, ROLTRAPPEN, LIFTEN =================
    const int STEPS = 31;
    for (int k = 0; k < 3; k++) {
        const Island& is = ISLANDS[k];
        float c = (is.v0 + is.v1) / 2;
        std::string label = "Spoor " + std::to_string(is.trackS) + " | " + std::to_string(is.trackN);
        // -- brede vaste trap in het midden van de opening (natuursteen, donkere antisliplijn op elke trede) --
        {
            const int N = (int)MAIN_STAIR_STEPS;
            const float rise = (P - F) / N, run = 0.29f;
            const float ut = ESC_U1, ub = ut - N * run;  // bovenste trede bij de kam van de roltrappen
            const float va = c - MAIN_STAIR_W / 2, vb = c + MAIN_STAIR_W / 2;
            // grijze natuursteen (zoals op de foto's): treden met korrel, donkerdere stootborden, donkere antislipneus
            const Vec3 STONE(0.50f, 0.50f, 0.49f), RISER(0.36f, 0.36f, 0.36f), NOSE(0.16f, 0.16f, 0.17f);
            for (int st = 0; st < N; st++) {
                float u0 = ub + st * run, y1 = F + (st + 1) * rise;
                s.box(u0 + 0.02f, u0 + run + 0.005f, va, vb, y1 - rise - 0.02f, y1, RISER);                      // trede (zijkanten)
                s.flat({u0, u0 + run, va, vb}, y1 + 0.001f, STONE * (st % 2 ? 1.0f : 0.97f), EX_STONEFLOOR, false);  // loopvlak
                s.box(u0, u0 + 0.02f, va, vb, y1 - rise, y1, RISER * 0.8f);                                       // stootbord
                s.box(u0, u0 + 0.06f, va + 0.04f, vb - 0.04f, y1, y1 + 0.012f, NOSE);                               // antislipneus
            }
            // onderkant (schuin, wit gestuct) zodat de trap van onderen niet hol is
            Vec3 a0 = s.P(ub, va, F - 0.25f), a1 = s.P(ut, va, P - 0.3f), b0 = s.P(ub, vb, F - 0.25f), b1 = s.P(ut, vb, P - 0.3f);
            s.op.quad(a0, b0, b1, a1, Vec3(0, -1, 0), WALL_PANEL, EX_PLAIN);
            Vec3 cc = s.P((ub + ut) / 2, c, 0);
            col.addFloor({cc.x, cc.z, s.U.x, s.U.z, (ut - ub) / 2, MAIN_STAIR_W / 2, F, P, 0});
            // glazen balustrade met rvs leuning tussen trap en roltrappen
            for (float side : {va - 0.05f, vb + 0.05f}) {
                const int SEG = 10;
                for (int seg = 0; seg < SEG; seg++) {
                    float ua = ub + (ut - ub) * seg / SEG, ue = ub + (ut - ub) * (seg + 1) / SEG;
                    float ya = F + (P - F) * seg / SEG, ye = F + (P - F) * (seg + 1) / SEG;
                    Vec3 g0 = s.P(ua, side, ya), g1 = s.P(ue, side, ye);
                    s.gl.quad(g0, g1, g1 + Vec3(0, 0.95f, 0), g0 + Vec3(0, 0.95f, 0), s.V, GLASS_TINT, EX_GLASS);
                    s.addBoxCollision(ua, ue, side - 0.04f, side + 0.04f, F, std::max(ya, ye) + 1.0f);
                }
                Vec3 h0 = s.P(ub - 0.3f, side, F + 0.95f), h1 = s.P(ub, side, F + 0.95f), h2 = s.P(ut, side, P + 0.95f), h3 = s.P(ut + 0.3f, side, P + 0.95f);
                s.op.tube(h0, h1, 0.025f, 8, STEEL_GREY * 1.6f, EX_PLAIN);
                s.op.tube(h1, h2, 0.025f, 8, STEEL_GREY * 1.6f, EX_PLAIN);
                s.op.tube(h2, h3, 0.025f, 8, STEEL_GREY * 1.6f, EX_PLAIN);
            }
            // middenleuning
            s.op.tube(s.P(ub - 0.3f, c, F + 0.9f), s.P(ub, c, F + 0.9f), 0.025f, 8, STEEL_GREY * 1.6f, EX_PLAIN);
            s.op.tube(s.P(ub, c, F + 0.9f), s.P(ut, c, P + 0.9f), 0.025f, 8, STEEL_GREY * 1.6f, EX_PLAIN);
            for (float u = ub; u <= ut + 0.01f; u += (ut - ub) / 4) {
                float y = F + (P - F) * (u - ub) / (ut - ub);
                s.op.tube(s.P(u, c, y), s.P(u, c, y + 0.9f), 0.02f, 6, STEEL_GREY * 1.6f, EX_PLAIN);
            }
        }
        // -- roltrappen aan weerszijden (zuid omhoog, noord omlaag) --
        for (int dir = -1; dir <= 1; dir += 2) {
            float ve = c + dir * ESC_OFF;
            float L = Escalators::length(P - F);
            EscalatorDef d;
            d.base = s.P(ESC_U1 - L, ve, F);
            d.heading = std::atan2(s.U.x, s.U.z);
            d.rise = P - F;
            d.up = dir < 0;
            escalators_.add(d, s.op, s.gl, col);
        }
        // -- lift (glazen schacht) --
        s.glassBox(LIFT_U0, LIFT_U1, c - 1.2f, c + 1.2f, F, P + 2.6f, true);
        s.box(LIFT_U0 - 0.05f, LIFT_U1 + 0.05f, c - 1.25f, c + 1.25f, P + 2.6f, P + 2.75f, STEEL_GREY);
        s.box(LIFT_U0 + 0.1f, LIFT_U1 - 0.1f, c - 1.0f, c + 1.0f, F + 0.6f, F + 0.62f, STEEL_GREY);  // liftkooi vloer
        Elevator el;
        el.bottom = s.P(LIFT_U1 + 0.9f, c, F);
        el.top = s.P(LIFT_U1 + 0.9f, c, P);
        el.label = label;
        elevators.push_back(el);

        // -- bewegwijzering in de passage (hangend, dubbelzijdig, leesbaar vanuit noord en zuid) --
        for (float vsg : {is.v0 - 0.8f, is.v1 + 0.8f}) {
            float sy = C - 0.6f;
            SignRect sr = atlas.add(label, NS_BLUE, Vec3(1, 1, 1), 72);
            SignAtlas::quad(s.op, sr, s.P(-4.0f, vsg, sy), s.U, 0.55f, true);
            Vec3 a = s.P(-4.0f - 0.55f * sr.aspect / 2 + 0.2f, vsg, sy + 0.27f), b2 = s.P(-4.0f + 0.55f * sr.aspect / 2 - 0.2f, vsg, sy + 0.27f);
            s.op.tube(a, a + Vec3(0, C - sy - 0.27f, 0), 0.015f, 4, STEEL_GREY, EX_PLAIN);
            s.op.tube(b2, b2 + Vec3(0, C - sy - 0.27f, 0), 0.015f, 4, STEEL_GREY, EX_PLAIN);
        }
    }

    // ================= PERRONS =================
    for (int k = 0; k < 3; k++) {
        const Island& is = ISLANDS[k];
        float c = (is.v0 + is.v1) / 2;
        Rect top{is.u0, is.u1, is.v0, is.v1};
        std::vector<Rect> myHoles;
        for (const Rect& h : holes)
            if (h.v0 >= is.v0 - 0.01f && h.v1 <= is.v1 + 0.01f) myHoles.push_back(h);
        for (const Rect& r : subtract(top, myHoles)) {
            s.flat(r, P, Vec3(0.36f, 0.36f, 0.37f), EX_PAVER, true);
            s.floorCollision(r, P);
        }
        // witte randstreep en geleidelijn
        for (float e : {is.v0, is.v1}) {
            float in = e == is.v0 ? 1.0f : -1.0f;
            float a = std::min(e + in * 0.05f, e + in * 0.15f), b2 = std::max(e + in * 0.05f, e + in * 0.15f);
            s.flat({is.u0, is.u1, a, b2}, P + 0.006f, WHITE_LINE, EX_PLAIN, true);
            float ga = std::min(e + in * 0.8f, e + in * 1.1f), gb = std::max(e + in * 0.8f, e + in * 1.1f);
            s.flat({is.u0 + 2, is.u1 - 2, ga, gb}, P + 0.004f, Vec3(0.78f, 0.78f, 0.76f), EX_PLAIN, true);  // geleidelijn (ribbeltegels)
            for (float gq : {ga + 0.07f, ga + 0.15f, ga + 0.23f}) s.flat({is.u0 + 2, is.u1 - 2, gq - 0.015f, gq + 0.015f}, P + 0.007f, Vec3(0.92f, 0.92f, 0.90f), EX_PLAIN, false);
        }
        // zijkanten: boven de passage tot het plafond, elders tot onder het ballastbed
        s.box(is.u0, is.u1, is.v0 - 0.02f, is.v0, R - 0.6f, P, CONCRETE);
        s.box(is.u0, is.u1, is.v1, is.v1 + 0.02f, R - 0.6f, P, CONCRETE);
        s.box(is.u0 - 0.02f, is.u0, is.v0, is.v1, R - 0.6f, P, CONCRETE);
        s.box(is.u1, is.u1 + 0.02f, is.v0, is.v1, R - 0.6f, P, CONCRETE);
        // onderkant boven de passage + zijwanden van de gaten
        s.box(PASSAGE_U0, PASSAGE_U1, is.v0, is.v0 + 0.02f, C, P, CONCRETE);
        s.box(PASSAGE_U0, PASSAGE_U1, is.v1 - 0.02f, is.v1, C, P, CONCRETE);
        for (const Rect& h : myHoles) {
            s.box(h.u0 - 0.05f, h.u0, h.v0, h.v1, C, P, WALL_PANEL);
            s.box(h.u0, h.u1, h.v0 - 0.05f, h.v0, C, P, WALL_PANEL);
            s.box(h.u0, h.u1, h.v1, h.v1 + 0.05f, C, P, WALL_PANEL);
            // balustrade op het perron rond het gat (open aan de bovenkant van trap/roltrap: +u)
            s.glassBox(h.u0 - 0.06f, h.u0, h.v0, h.v1, P, P + 1.1f);
            s.glassBox(h.u0, h.u1, h.v0 - 0.06f, h.v0, P, P + 1.1f);
            s.glassBox(h.u0, h.u1, h.v1, h.v1 + 0.06f, P, P + 1.1f);
            s.box(h.u0 - 0.06f, h.u1, h.v0 - 0.08f, h.v0 + 0.02f, P + 1.08f, P + 1.13f, STEEL_GREY);
            s.box(h.u0 - 0.06f, h.u1, h.v1 - 0.02f, h.v1 + 0.08f, P + 1.08f, P + 1.13f, STEEL_GREY);
        }
        // overkapping (behalve onder het grote stationsdak): zwartgrijze stalen kolommen, vakwerkliggers langs het perron,
        // spanten om de 4 m, dichte dakvlakken aan de zijkanten en een verhoogde glazen nok in het midden
        const float CH = P + 4.2f;
        float hw = (is.v1 - is.v0) / 2 - 0.4f;
        auto canopy = [&](float ua, float ub, Vec3 steel, bool columns) {
            const float y0 = CH, ridge = CH + 1.1f, gw = 1.6f;  // goot / nok, halve breedte glasstrook
            // vakwerkliggers (Bailey-achtig: onder- en bovenrand met diagonalen) aan weerszijden van de glasstrook
            for (float vg : {c - gw, c + gw}) {
                Vec3 a0 = s.P(ua, vg, ridge - 0.9f), a1 = s.P(ub, vg, ridge - 0.9f);
                s.op.tube(a0, a1, 0.07f, 6, steel, EX_PLAIN);
                s.op.tube(a0 + Vec3(0, 0.9f, 0), a1 + Vec3(0, 0.9f, 0), 0.07f, 6, steel, EX_PLAIN);
                for (float u = ua; u < ub - 0.01f; u += 1.5f) {
                    float u2 = std::min(ub, u + 1.5f);
                    s.op.tube(s.P(u, vg, ridge - 0.9f), s.P(u2, vg, ridge), 0.035f, 4, steel, EX_PLAIN);
                    s.op.tube(s.P(u, vg, ridge), s.P(u2, vg, ridge - 0.9f), 0.035f, 4, steel, EX_PLAIN);
                    s.op.tube(s.P(u, vg, ridge - 0.9f), s.P(u, vg, ridge), 0.035f, 4, steel, EX_PLAIN);
                }
            }
            // spanten (dwars) en dakvlakken
            for (float u = ua; u <= ub + 0.01f; u += 4.0f) {
                for (float sd : {-1.0f, 1.0f}) {
                    s.op.tube(s.P(u, c + sd * gw, ridge - 0.9f), s.P(u, c + sd * hw, y0), 0.06f, 6, steel, EX_PLAIN);
                    s.op.tube(s.P(u, c + sd * gw, ridge - 0.25f), s.P(u, c + sd * hw, y0 + 0.25f), 0.04f, 6, steel, EX_PLAIN);
                    for (float t : {0.25f, 0.5f, 0.75f}) {  // verbindingsstaafjes
                        float vv = c + sd * (gw + (hw - gw) * t), yy = ridge - 0.9f + (y0 - ridge + 0.9f) * t;
                        s.op.tube(s.P(u, vv, yy), s.P(u, vv, yy + 0.25f + (0.65f) * (1 - t) * 0), 0.025f, 4, steel, EX_PLAIN);
                    }
                }
                s.op.tube(s.P(u, c - gw, ridge), s.P(u, c + gw, ridge), 0.05f, 6, steel, EX_PLAIN);
            }
            for (float sd : {-1.0f, 1.0f}) {
                Vec3 p0 = s.P(ua, c + sd * gw, ridge - 0.6f), p1 = s.P(ub, c + sd * gw, ridge - 0.6f), p2 = s.P(ub, c + sd * hw, y0 + 0.3f), p3 = s.P(ua, c + sd * hw, y0 + 0.3f);
                s.op.quad(p0, p1, p2, p3, Vec3(0, 1, 0), Vec3(0.42f, 0.43f, 0.45f), EX_PLAIN);
                s.box(ua, ub, sd < 0 ? c - hw - 0.15f : c + hw, sd < 0 ? c - hw : c + hw + 0.15f, y0 + 0.1f, y0 + 0.45f, steel);  // goot
            }
            // glazen nok
            s.gl.quad(s.P(ua, c - gw, ridge + 0.05f), s.P(ub, c - gw, ridge + 0.05f), s.P(ub, c, ridge + 0.55f), s.P(ua, c, ridge + 0.55f), Vec3(0, 1, 0), GLASS_TINT, EX_GLASS);
            s.gl.quad(s.P(ua, c, ridge + 0.55f), s.P(ub, c, ridge + 0.55f), s.P(ub, c + gw, ridge + 0.05f), s.P(ua, c + gw, ridge + 0.05f), Vec3(0, 1, 0), GLASS_TINT, EX_GLASS);
            // verlichting onder de liggers
            s.lightBox(ua + 1, ub - 1, c - gw - 0.1f, c - gw + 0.1f, ridge - 1.0f, ridge - 0.95f);
            s.lightBox(ua + 1, ub - 1, c + gw - 0.1f, c + gw + 0.1f, ridge - 1.0f, ridge - 0.95f);
            if (!columns) return;
            for (float u = ua + 4; u < ub - 2; u += 16.0f)
                for (float sd : {-1.0f, 1.0f}) {
                    Vec3 base = s.P(u, c + sd * gw, P);
                    s.op.orientedBox(base + Vec3(0, (ridge - 0.9f - P) / 2, 0), {0.3f, ridge - 0.9f - P, 0.22f}, std::atan2(s.U.x, s.U.z), Vec3(0.10f, 0.11f, 0.12f), EX_PLAIN);
                    s.addBoxCollision(u - 0.15f, u + 0.15f, c + sd * gw - 0.11f, c + sd * gw + 0.11f, P, ridge);
                }
        };
        for (auto seg : {std::make_pair(is.u0 + 6.0f, -6.0f), std::make_pair(31.0f, is.u1 - 40.0f)}) {
            if (seg.second <= seg.first) continue;
            canopy(seg.first, seg.second, Vec3(0.16f, 0.17f, 0.19f), true);
        }
        // onder het grote stationsdak: de rode Baileybrug-liggers (gerestaureerd), aan het dak opgehangen
        canopy(-5.0f, 29.5f, Vec3(0.62f, 0.14f, 0.10f), false);
        // banken, stationsnaam- en spoornummerborden
        for (float u = is.u0 + 20; u < is.u1 - 20; u += 40) {
            if (u > -20 && u < 20) continue;  // niet bij de trappen
            s.box(u - 1.0f, u + 1.0f, c - 0.25f, c + 0.25f, P + 0.42f, P + 0.47f, WOOD, EX_PLAIN, true);
            s.box(u - 1.0f, u + 1.0f, c - 0.03f, c + 0.03f, P + 0.47f, P + 0.9f, WOOD);
            s.box(u - 0.9f, u - 0.8f, c - 0.2f, c + 0.2f, P, P + 0.42f, STEEL_GREY);
            s.box(u + 0.8f, u + 0.9f, c - 0.2f, c + 0.2f, P, P + 0.42f, STEEL_GREY);
            bool covered = (u > is.u0 + 6 && u < -6) || (u > -5 && u < 30) || (u > 31 && u < is.u1 - 40);
            float sy = covered ? P + 3.4f : P + 2.6f;
            s.sign("Eindhoven Centraal", NS_BLUE, Vec3(1, 1, 1), u + 8, c, sy, s.U, 0.5f);
            if (!covered) {
                Vec3 base = s.P(u + 8, c, P);
                s.op.tube(base, base + Vec3(0, sy - P + 0.25f, 0), 0.05f, 6, STEEL_GREY, EX_PLAIN);
            } else {
                Vec3 base = s.P(u + 8, c, sy + 0.25f);
                s.op.tube(base, base + Vec3(0, P + 4.2f - sy - 0.25f, 0), 0.015f, 4, STEEL_GREY, EX_PLAIN);
            }
            // spoornummers aan beide randen
            for (int side = 0; side < 2; side++) {
                int tr = side == 0 ? is.trackS : is.trackN;
                float ve = side == 0 ? is.v0 + 1.6f : is.v1 - 1.6f;
                SignRect sr = atlas.add(std::to_string(tr), Vec3(1, 1, 1), NS_BLUE, 96, true, 0.5f);
                SignAtlas::quad(s.op, sr, s.P(u - 6, ve, covered ? P + 3.6f : P + 2.8f), s.V * (side == 0 ? -1.0f : 1.0f), 0.6f, true);
                if (!covered) {
                    Vec3 base = s.P(u - 6, ve, P);
                    s.op.tube(base, base + Vec3(0, 2.5f, 0), 0.04f, 6, STEEL_GREY, EX_PLAIN);
                }
            }
        }
        // spoorinformatie bij de trappen
        for (int side = 0; side < 2; side++) {
            int tr = side == 0 ? is.trackS : is.trackN;
            static const char* INFO[7] = {"", "   IC Heerlen", "   SPR Deurne  IC Venlo", "   SPR Weert  IC Maastricht", "   SPR Tilburg Universiteit",
                                          "   IC Alkmaar  IC Den Haag C", "   SPR 's-Hertogenbosch  IC Dordrecht"};
            std::string txt = "Spoor " + std::to_string(tr) + INFO[tr];
            s.sign(txt, NS_BLUE, Vec3(1, 1, 1), 2.5f, c + (side == 0 ? -2.2f : 2.2f), P + 2.7f, s.V * (side == 0 ? -1.0f : 1.0f) * -1.0f, 0.42f);
            Vec3 base = s.P(2.5f, c + (side == 0 ? -2.2f : 2.2f), P);
            s.op.tube(base, base + Vec3(0, 2.5f, 0), 0.04f, 6, STEEL_GREY, EX_PLAIN);
        }
        for (int side = 0; side < 2; side++) {
            int tr = side == 0 ? is.trackS : is.trackN;
            float ve = side == 0 ? is.v0 : is.v1;
            tracks.push_back({"Eindhoven Centraal", tr, 0, 0});
            stationToGame(40.0f, ve, tracks.back().x, tracks.back().z);
        }
    }

    // ================= GROOT STATIONSDAK (zonnepanelen) =================
    {
        const float RY = 28.6f;
        Rect roof{-5.0f, 29.5f, -33.6f, 35.6f};
        s.box(roof.u0, roof.u1, roof.v0, roof.v1, RY, RY + 0.4f, Vec3(0.30f, 0.31f, 0.33f));
        s.flat(roof, RY - 0.005f, Vec3(0.78f, 0.78f, 0.76f), EX_PLAIN, false);
        for (float v = roof.v0 + 2; v < roof.v1 - 1; v += 2.2f) s.box(roof.u0 + 1, roof.u1 - 1, v, v + 1.7f, RY + 0.4f, RY + 0.48f, Vec3(0.10f, 0.13f, 0.22f));
        for (float v = roof.v0 + 3; v < roof.v1; v += 6) s.lightBox(roof.u0 + 1, roof.u1 - 1, v, v + 0.3f, RY - 0.05f, RY - 0.01f);
        for (int k = 0; k < 3; k++) {
            float c = (ISLANDS[k].v0 + ISLANDS[k].v1) / 2;
            for (float u : {-3.0f, 21.5f, 28.0f})  // niet in de trapopening (koppen roltrappen tot u 16,9)
                for (float sd : {-1.0f, 1.0f}) {  // zwarte stalen kolommen aan weerszijden van de glazen nok
                    float vc = c + sd * 1.6f;
                    Vec3 base = s.P(u, vc, P);
                    s.op.orientedBox(base + Vec3(0, (RY - P) / 2, 0), {0.34f, RY - P, 0.26f}, std::atan2(s.U.x, s.U.z), Vec3(0.10f, 0.11f, 0.12f), EX_PLAIN);
                    s.addBoxCollision(u - 0.17f, u + 0.17f, vc - 0.13f, vc + 0.13f, P, RY);
                }
        }
    }

    // ================= WINKELS =================
    const Vec3 W(1, 1, 1);
    // passage, westzijde (achter de wand: u < -17)
    buildShop(s, "Coffee Fellows", {-23.0f, PASSAGE_U0, -27, -20}, 1, style(Vec3(0.22f, 0.13f, 0.08f), W), F);
    // Starbucks: van v 36 tot het einde van de passage, ramen rondom (voorheen Julia's)
    buildShop(s, "Starbucks", {-23.0f, PASSAGE_U0, 36, PASSAGE_V1 - 0.3f}, 1, style(Vec3(0.0f, 0.38f, 0.24f), W), F, false, true);
    furnishShop(s, "Starbucks", {-23.0f, PASSAGE_U0, 36, PASSAGE_V1 - 0.3f}, F);
    // passage, oostzijde: pui op FRONT_U (begin van de roltrappen), diep tot de achterwand op u 22; winkels die over een
    // trapopening zouden vallen schuiven ernaast (Etos zit direct naast de trap naar spoor 3/4, zoals op de foto's)
    {
        struct EastShop { const char* name; float v0, v1; ShopStyle st; };
        std::vector<EastShop> east{
            {"Albert Heijn to go", -50, -43, style(Vec3(0.0f, 0.44f, 0.78f), W)},
            {"Sissy-Boy", -28, -21, style(Vec3(0.95f, 0.95f, 0.93f), Vec3(0.1f, 0.1f, 0.1f))},
            {"Etos", -7, 0, style(Vec3(0.95f, 0.95f, 0.95f), Vec3(0.0f, 0.35f, 0.65f))},
            {"Bruna", 14, 20, style(Vec3(0.0f, 0.25f, 0.55f), Vec3(1.0f, 0.85f, 0.0f))},
            {"Smullers", 36, 41, style(Vec3(0.95f, 0.75f, 0.0f), Vec3(0.75f, 0.0f, 0.0f))},
            {"Burger King", 41, 46.5f, style(Vec3(0.96f, 0.55f, 0.10f), Vec3(0.45f, 0.12f, 0.04f))},
        };
        std::vector<Opening> taken;  // bezette stukken van de pui (winkels en trapopeningen)
        for (const Opening& o : openings) taken.push_back(o);
        for (EastShop& e : east) {
            for (const Opening& o : openings)
                if (e.v1 > o.v0 && e.v0 < o.v1) {
                    float w = e.v1 - e.v0;
                    float mid = (e.v0 + e.v1) / 2, om = (o.v0 + o.v1) / 2;
                    if (mid < om) { e.v1 = o.v0 - 0.1f; e.v0 = e.v1 - w; }
                    else { e.v0 = o.v1 + 0.1f; e.v1 = e.v0 + w; }
                }
            std::string nm = e.name;
            if (nm == "Smullers" || nm == "Burger King") {
                // samen de hele strook tussen de trap naar spoor 5|6 en het einde van de passage
                float a = openings.back().v1 + 0.1f, b2 = PASSAGE_V1 - 0.2f, mid = a + (b2 - a) * 0.45f;
                if (nm == "Smullers") { e.v0 = a; e.v1 = mid; } else { e.v0 = mid; e.v1 = b2; }
            }
            bool own = nm == "Smullers" || nm == "Burger King";
            buildShop(s, e.name, {FRONT_U, PASSAGE_U1, e.v0, e.v1}, 0, e.st, F, !own);
            if (own) furnishShop(s, nm, {FRONT_U, PASSAGE_U1, e.v0, e.v1}, F);
            taken.push_back({e.v0, e.v1});
        }
        // dichte puidelen (wandpanelen) waar geen winkel of trap is
        std::sort(taken.begin(), taken.end(), [](const Opening& x, const Opening& y) { return x.v0 < y.v0; });
        float v = PASSAGE_V0;
        taken.push_back({PASSAGE_V1, PASSAGE_V1 + 1});
        for (const Opening& o : taken) {
            if (o.v0 > v + 0.05f) {
                s.box(FRONT_U, FRONT_U + 0.3f, v, o.v0, F, C, WALL_PANEL, EX_PLAIN, true);
                s.box(FRONT_U - 0.02f, FRONT_U, v, o.v0, F, F + 0.25f, WALL_DARK);
            }
            v = std::max(v, o.v1);
        }
        // trapopeningen: glazen zijwanden (winkelruiten) langs de roltrappen, achterwand onder de bovenkant van de trap
        for (const Opening& o : openings) {
            for (float vw : {o.v0, o.v1}) {
                float a = vw - 0.04f, b2 = vw + 0.04f;
                s.glassBox(FRONT_U, ESC_U1 + 0.3f, a, b2, F, C, true);
                s.box(FRONT_U, ESC_U1 + 0.3f, a - 0.02f, b2 + 0.02f, C - 0.25f, C, WALL_PANEL);       // bovenband
                s.box(FRONT_U, ESC_U1 + 0.3f, a - 0.02f, b2 + 0.02f, F, F + 0.12f, STEEL_GREY);       // plint
                s.box(FRONT_U - 0.06f, FRONT_U + 0.06f, a - 0.04f, b2 + 0.04f, F, C, STEEL_GREY);     // stijl op de hoek
            }
            s.box(ESC_U1 + 0.3f, ESC_U1 + 0.6f, o.v0, o.v1, F, C, WALL_PANEL, EX_PLAIN, true);
        }
    }
    // Noordhal
    buildShop(s, "Albert Heijn to go", {-72, -62, 56, 63}, 2, style(Vec3(0.0f, 0.44f, 0.78f), W), F);
    buildShop(s, "The Döner Company", {-37, -28, 58, 64}, 2, style(Vec3(0.10f, 0.10f, 0.10f), Vec3(1.0f, 0.8f, 0.2f)), F);
    buildShop(s, "Toiletten", {-25, -19, 59, 64}, 2, style(Vec3(0.30f, 0.32f, 0.35f), W), F);
    buildShop(s, "Dunkin'", {-46, -38, 47.2f, 52}, 3, style(Vec3(1.0f, 0.45f, 0.05f), Vec3(0.85f, 0.10f, 0.50f)), F);
    buildShop(s, "Enterprise", {14.5f, 22, 52, 58}, 0, style(Vec3(0.0f, 0.45f, 0.25f), W), F);
    // NS-servicebalie in de Zuidhal
    buildShop(s, "NS Service", {-12, -2, -80, -74}, 1, style(NS_YELLOW, NS_BLUE), F);

    // incheckpalen (geel) bij beide uiteinden van de passage
    for (float v : {-54.0f, 44.0f})
        for (float u = -14.0f; u < 21.0f; u += 2.5f) {
            if (u > -1.0f && u < 3.0f) continue;
            s.box(u - 0.08f, u + 0.08f, v - 0.08f, v + 0.08f, F, F + 1.15f, Vec3(0.20f, 0.20f, 0.22f));
            s.box(u - 0.12f, u + 0.12f, v - 0.1f, v + 0.1f, F + 1.15f, F + 1.35f, NS_YELLOW);
        }
    // kaartautomaten (geel/blauw) in de Zuidhal
    for (float u = 4.0f; u < 18.0f; u += 1.6f) {
        s.box(u - 0.5f, u + 0.5f, -73.0f, -72.4f, F, F + 1.8f, NS_YELLOW, EX_PLAIN, true);
        s.box(u - 0.35f, u + 0.35f, -73.04f, -73.0f, F + 0.9f, F + 1.5f, Vec3(0.05f, 0.1f, 0.2f));
    }
    // keermuren langs het spoortalud tussen Zuidhal en sporen
    s.box(PASSAGE_U1, 46.0f, -50.6f, -50.0f, F, DECK, CONCRETE, EX_PLAIN, true);
    s.box(-30.0f, PASSAGE_U0, -50.6f, -50.0f, F, DECK, CONCRETE, EX_PLAIN, true);
    s.sign("Treinen", NS_BLUE, W, 2.0f, PASSAGE_V0 + 6.0f, C - 0.5f, s.U, 0.55f);
    s.sign("Treinen  |  Bus", NS_BLUE, W, 2.0f, PASSAGE_V1 - 4.0f, C - 0.5f, s.U, 0.55f);

    stLog("eindhoven");
    // ================= HALLEN: glazen puien met deuren =================
    struct Ent { float u, v; };
    const Ent ents[] = {{10.0f, 65.9f}, {-10.0f, 65.85f}, {5.0f, -91.7f}, {20.0f, -93.3f}};
    for (const HallRing& h : world.halls) {
        // vloer
        {
            using P2 = std::array<float, 2>;
            std::vector<std::vector<P2>> poly(1);
            for (auto& q : h.pts) poly[0].push_back({q.first, q.second});
            std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(poly);
            uint32_t base = (uint32_t)s.op.v.size();
            for (auto& q : h.pts) s.op.vert(Vec3(q.first, F + 0.004f, q.second), Vec3(0, 1, 0), FLOOR_STONE * 0.95f, EX_PLAIN);
            for (uint32_t k : idx) s.op.i.push_back(base + k);
        }
        float top = h.cut;
        for (size_t k = 0; k < h.pts.size(); k++) {
            Vec3 a(h.pts[k].first, F, h.pts[k].second), b2(h.pts[(k + 1) % h.pts.size()].first, F, h.pts[(k + 1) % h.pts.size()].second);
            Vec3 d = b2 - a;
            float len = std::hypot(d.x, d.z);
            if (len < 0.05f) continue;
            Vec3 dir = d * (1.0f / len);
            // deur op deze rand?
            float doorT = -1;
            for (const Ent& e : ents) {
                Vec3 ep = s.P(e.u, e.v, F);
                float t = (ep.x - a.x) * dir.x + (ep.z - a.z) * dir.z;
                float off = std::fabs(-(ep.x - a.x) * dir.z + (ep.z - a.z) * dir.x);
                if (t > 1.8f && t < len - 1.8f && off < 1.5f) doorT = t;
            }
            // in stukjes van max 0,5 m; delen binnen de passage worden overgeslagen
            int n = std::max(1, (int)std::ceil(len / 0.5f));
            int runStart = -1;
            auto flush = [&](int i0, int i1) {
                float t0 = len * i0 / n, t1 = len * i1 / n;
                std::vector<std::pair<float, float>> parts;
                if (doorT > 0 && doorT - 1.6f < t1 && doorT + 1.6f > t0) {
                    if (doorT - 1.6f > t0) parts.push_back({t0, doorT - 1.6f});
                    if (doorT + 1.6f < t1) parts.push_back({doorT + 1.6f, t1});
                } else {
                    parts.push_back({t0, t1});
                }
                for (auto& pr : parts) {
                    Vec3 pa = a + dir * pr.first, pb = a + dir * pr.second;
                    Vec3 nrm(-dir.z, 0, dir.x);
                    float seglen = pr.second - pr.first;
                    // glas
                    s.gl.quad(pa, pb, pb + Vec3(0, top - F, 0), pa + Vec3(0, top - F, 0), nrm, GLASS_TINT, EX_GLASS);
                    // stijlen en regels
                    int m = std::max(1, (int)std::round(seglen / 1.5f));
                    for (int j = 0; j <= m; j++) {
                        Vec3 p = pa + dir * (seglen * j / m);
                        s.op.orientedBox(p + Vec3(0, (top - F) / 2, 0), {0.08f, top - F, 0.12f}, std::atan2(dir.x, dir.z) + PI / 2, WALL_DARK, EX_PLAIN);
                    }
                    Vec3 mid = (pa + pb) * 0.5f;
                    float hd = std::atan2(dir.x, dir.z);
                    s.op.orientedBox(mid + Vec3(0, 2.6f, 0), {0.12f, 0.1f, seglen}, hd, WALL_DARK, EX_PLAIN);
                    s.op.orientedBox(mid + Vec3(0, 0.05f, 0), {0.14f, 0.1f, seglen}, hd, WALL_DARK, EX_PLAIN);
                    col.addBox({mid.x, mid.z, dir.x, dir.z, seglen / 2, 0.1f, F, top});
                }
            };
            for (int j = 0; j < n; j++) {
                Vec3 p = a + dir * (len * (j + 0.5f) / n);
                float u, v;
                gameToStation(p.x, p.z, u, v);
                bool skip = inPassage(u, v, 0.5f);
                if (!skip && runStart < 0) runStart = j;
                if ((skip || j == n - 1) && runStart >= 0) {
                    flush(runStart, skip ? j : j + 1);
                    runStart = -1;
                }
            }
            if (doorT > 0) {
                StationDoor dr;
                dr.center = a + dir * doorT;
                dr.ax = dir.x; dr.az = dir.z;
                dr.width = 3.2f;
                dr.height = 2.6f;
                float hd = std::atan2(dir.x, dir.z);
                MeshBuilder L, Rm;
                L.orientedBox(dr.center - dir * 0.8f + Vec3(0, 1.3f, 0), {0.04f, 2.55f, 1.6f}, hd, GLASS_TINT, EX_GLASS);
                Rm.orientedBox(dr.center + dir * 0.8f + Vec3(0, 1.3f, 0), {0.04f, 2.55f, 1.6f}, hd, GLASS_TINT, EX_GLASS);
                dr.left = L.upload();
                dr.right = Rm.upload();
                // bovenlicht + deurkozijn
                s.op.orientedBox(dr.center + Vec3(0, 2.65f, 0), {0.15f, 0.12f, 3.3f}, hd, WALL_DARK, EX_PLAIN);
                s.gl.quad(dr.center - dir * 1.6f + Vec3(0, 2.7f, 0), dr.center + dir * 1.6f + Vec3(0, 2.7f, 0),
                          dr.center + dir * 1.6f + Vec3(0, top - F, 0), dr.center - dir * 1.6f + Vec3(0, top - F, 0), Vec3(-dir.z, 0, dir.x), GLASS_TINT, EX_GLASS);
                doors_.push_back(dr);
            }
        }
        // plafondverlichting in de hal
        float minu = 1e9f, maxu = -1e9f, minv = 1e9f, maxv = -1e9f;
        for (auto& q : h.pts) {
            float u, v;
            gameToStation(q.first, q.second, u, v);
            minu = std::min(minu, u); maxu = std::max(maxu, u); minv = std::min(minv, v); maxv = std::max(maxv, v);
        }
        for (float u = minu + 3; u < maxu - 2; u += 5)
            for (float v = minv + 3; v < maxv - 2; v += 5) {
                Vec3 p = s.P(u, v, top - 0.05f);
                bool inside = false;
                for (size_t k = 0, j = h.pts.size() - 1; k < h.pts.size(); j = k++) {
                    const auto& a = h.pts[k];
                    const auto& b2 = h.pts[j];
                    if ((a.second > p.z) != (b2.second > p.z) && p.x < (b2.first - a.first) * (p.z - a.second) / (b2.second - a.second) + a.first) inside = !inside;
                }
                if (inside) s.lightBox(u - 0.6f, u + 0.6f, v - 0.6f, v + 0.6f, top - 0.06f, top - 0.02f);
            }
    }
    // naam op de gevels
    s.sign("Eindhoven Centraal", NS_BLUE, W, 0.0f, 66.4f, STATION_FLOOR + STATION_NORTH_HALL_H + 1.0f, s.U * -1.0f, 1.4f);
    s.sign("Eindhoven Centraal", NS_BLUE, W, 12.0f, -93.5f, STATION_FLOOR + STATION_SOUTH_HALL_H + 1.2f, s.U, 1.6f);

    stLog("hallen");
    // ================= ANDERE STATIONS: perrons uit OSM =================
    // Strijp-S: perronhoogte en trapgaten
    SB ss(col, atlas, 1);
    float pss = 0;
    {
        float sum = 0;
        int n = 0;
        for (const OsmPlatform& p : world.platforms) {
            float cx = 0, cz = 0;
            for (auto& q : p.pts) { cx += q.first; cz += q.second; }
            cx /= p.pts.size(); cz /= p.pts.size();
            float u, v;
            strijpsLocal(rdX(cx), rdY(cz), u, v);
            if (std::fabs(u) < 250 && std::fabs(v) < 40) { sum += p.height; n++; }
        }
        pss = n ? sum / n : 25.0f;
    }
    std::vector<SSStair> ssStairs = strijpsStairs(pss);
    std::set<std::string> overviewDone;  // stations die al een vertrekstaat hebben
    for (const OsmPlatform& p : world.platforms) {
        using P2 = std::array<float, 2>;
        std::vector<std::vector<P2>> poly(1);
        std::vector<std::pair<float, float>> flatPts = p.pts;
        for (auto& q : p.pts) poly[0].push_back({q.first, q.second});
        // trapgaten (Strijp-S) uitsparen
        float pumax = -1e9f, pvmin = 1e9f, pvmax = -1e9f;
        for (auto& q : p.pts) {
            float u, v;
            strijpsLocal(rdX(q.first), rdY(q.second), u, v);
            pumax = std::max(pumax, u);
            pvmin = std::min(pvmin, v);
            pvmax = std::max(pvmax, v);
        }
        for (const SSStair& st : ssStairs) {
            Vec3 mid = ss.P((st.top + SS_TUN_U0) / 2, st.vc, 0);
            Vec3 topPt = ss.P(st.top + 0.5f, st.vc, 0);
            if (!pointInPoly(p.pts, topPt.x, topPt.z) && !pointInPoly(p.pts, mid.x, mid.z)) continue;
            float u1 = std::min(SS_TUN_U0, pumax - 0.25f);
            float va = std::max(st.vc - SS_STAIR_W / 2 - 0.15f, pvmin + 0.03f), vb = std::min(st.vc + SS_STAIR_W / 2 + 0.15f, pvmax - 0.03f);
            if (vb - va < 0.2f) continue;
            Vec3 c0 = ss.P(st.top, va, 0), c1 = ss.P(u1, va, 0), c2 = ss.P(u1, vb, 0), c3 = ss.P(st.top, vb, 0);
            poly.push_back({{c0.x, c0.z}, {c1.x, c1.z}, {c2.x, c2.z}, {c3.x, c3.z}});
            for (Vec3 q : {c0, c1, c2, c3}) flatPts.push_back({q.x, q.z});
            Vec3 cc = ss.P((st.top + u1) / 2, st.vc, 0);
            col.addCutout({cc.x, cc.z, ss.U.x, ss.U.z, (u1 - st.top) / 2, (vb - va) / 2, 0, 0});
        }
        std::vector<uint32_t> idx = mapbox::earcut<uint32_t>(poly);
        uint32_t base = (uint32_t)s.op.v.size();
        Vec3 topCol = PLATFORM_TOP;
        float topEx = EX_PLAIN;
        for (const MapPoint* mpp : stationLookup(world).stations)
            if (mpp->name == "Best" && std::hypot(mpp->x - p.pts[0].first, mpp->z - p.pts[0].second) < 350) {
                topCol = Vec3(0.55f, 0.30f, 0.24f);  // rode klinkers (Best)
                topEx = EX_PAVER;
            }
        const float py = p.height + platOffset(world, p);
        for (auto& q : flatPts) s.op.vert(Vec3(q.first, py, q.second), Vec3(0, 1, 0), topCol, topEx);
        for (uint32_t k : idx) s.op.i.push_back(base + k);
        for (size_t k = 0; k < p.pts.size(); k++) {
            auto a = p.pts[k], b2 = p.pts[(k + 1) % p.pts.size()];
            Vec3 A(a.first, py, a.second), B(b2.first, py, b2.second);
            Vec3 d = B - A;
            Vec3 n = normalize(Vec3(-d.z, 0, d.x));
            {
                // binnenrand tussen twee aansluitende perronvlakken (bijv. spoor 2 en 3): geen zijwand
                Vec3 m = (A + B) * 0.5f;
                bool shared = false;
                const StationLookup& L = stationLookup(world);
                for (size_t oi = 0; oi < world.platforms.size() && !shared; oi++) {
                    const OsmPlatform& o = world.platforms[oi];
                    const StationLookup::Box& bb = L.platBox[oi];
                    if (m.x < bb.x0 - 1 || m.x > bb.x1 + 1 || m.z < bb.z0 - 1 || m.z > bb.z1 + 1) continue;  // ver weg: overslaan
                    if (&o != &p && (pointInPoly(o.pts, m.x + n.x * 0.5f, m.z + n.z * 0.5f) || pointInPoly(o.pts, m.x - n.x * 0.5f, m.z - n.z * 0.5f)))
                        shared = true;
                }
                if (shared) continue;
            }
            // in stukjes, niet boven een trapgat (Strijp-S)
            int pieces = std::max(1, (int)std::ceil(length(d) / 0.5f));
            for (int pc = 0; pc < pieces; pc++) {
                Vec3 pa = A + d * ((float)pc / pieces), pb = A + d * ((float)(pc + 1) / pieces);
                Vec3 m = (pa + pb) * 0.5f;
                float mu, mv;
                strijpsLocal(rdX(m.x), rdY(m.z), mu, mv);
                bool overStair = false;
                for (const SSStair& st : ssStairs)
                    if (mu > st.top - 0.3f && mu < SS_TUN_U0 + 0.5f && std::fabs(mv - st.vc) < SS_STAIR_W / 2 + 0.35f) overStair = true;
                {
                    float zu, zv;  // Zwolle: de trappenhuizen hebben eigen wanden
                    Zwolle::local(rdX(m.x), rdY(m.z), zu, zv);
                    if (Zwolle::inOpening(zu, zv) || Zwolle::inOpening(zu + 0.4f, zv) || Zwolle::inOpening(zu - 0.4f, zv) ||
                        Zwolle::inOpening(zu, zv + 0.4f) || Zwolle::inOpening(zu, zv - 0.4f))
                        overStair = true;
                }
                if (!overStair) s.op.quad(pa - Vec3(0, 1.4f, 0), pb - Vec3(0, 1.4f, 0), pb, pa, n, CONCRETE, EX_PLAIN);
            }
        }
        col.addPolyFloor(p.pts, py);
        // naam van het dichtstbijzijnde station + spoornummer
        float cx = 0, cz = 0;
        for (auto& q : p.pts) { cx += q.first; cz += q.second; }
        cx /= p.pts.size(); cz /= p.pts.size();
        std::string st;
        float best = 1e9f;
        for (const MapPoint* mp : stationLookup(world).stations) {
            float d = std::hypot(mp->x - cx, mp->z - cz);
            if (d < best) { best = d; st = mp->name; }
        }
        if (st.empty() || best > 400) continue;
        // hoofdas van het perron
        float sxx = 0, szz = 0, sxz = 0;
        for (auto& q : p.pts) { float dx = q.first - cx, dz = q.second - cz; sxx += dx * dx; szz += dz * dz; sxz += dx * dz; }
        float ang = 0.5f * std::atan2(2 * sxz, sxx - szz);
        Vec3 ax(std::cos(ang), 0, std::sin(ang));
        for (float t : {-30.0f, 0.0f, 30.0f}) {
            Vec3 base(cx + ax.x * t, p.height, cz + ax.z * t);
            SignRect sr = atlas.add(st, NS_BLUE, W, 72);
            SignAtlas::quad(s.op, sr, base + Vec3(0, 2.6f, 0), ax, 0.5f, true);
            s.op.tube(base, base + Vec3(0, 2.4f, 0), 0.05f, 6, STEEL_GREY, EX_PLAIN);
        }
        int trackNo = 0;
        {
            const char* nm = p.name.c_str();
            while (*nm && (*nm < '0' || *nm > '9')) nm++;
            trackNo = atoi(nm);
        }
        if (trackNo > 0) {
            // elektronisch perronbord (PIDS) op twee palen, dwars boven het perron; naam "3/4": voorkant 3, achterkant 4
            {
                int second = 0;
                const char* nm = p.name.c_str();
                while (*nm && (*nm < '0' || *nm > '9')) nm++;
                while (*nm >= '0' && *nm <= '9') nm++;
                while (*nm && (*nm < '0' || *nm > '9')) nm++;
                if (*nm) second = atoi(nm);
                auto addBoard = [&](float t, float w, float h, float yc, bool overview, int a, int b) {
                    BoardSpot bs;
                    bs.station = st;
                    bs.trackA = a;
                    bs.trackB = b;
                    bs.normal = ax;
                    bs.across = Vec3(-ax.z, 0, ax.x);
                    bs.c = Vec3(cx + ax.x * t, p.height + yc, cz + ax.z * t);
                    bs.w = w;
                    bs.h = h;
                    bs.overview = overview;
                    boards.push_back(bs);
                    float hd = std::atan2(ax.x, ax.z);
                    const Vec3 HOUSING(0.12f, 0.12f, 0.13f);
                    s.op.orientedBox(bs.c, {w + 0.12f, h + 0.12f, 0.12f}, hd, HOUSING, EX_PLAIN);
                    s.op.orientedBox(bs.c + Vec3(0, h / 2 + 0.09f, 0), {w + 0.16f, 0.05f, 0.16f}, hd, HOUSING * 1.3f, EX_PLAIN);  // kapje
                    for (int e = -1; e <= 1; e += 2) {
                        Vec3 foot = bs.c + bs.across * (e * (w / 2 - 0.15f));
                        foot.y = p.height;
                        s.op.tube(foot, Vec3(foot.x, bs.c.y - h / 2, foot.z), 0.045f, 8, STEEL_GREY, EX_PLAIN);
                    }
                };
                addBoard(-12.0f, 1.8f, 0.56f, 2.75f, false, trackNo, second);
                if (!overviewDone.count(st)) {  // een vertrekstaat per station, op het eerste perron met een spoornummer
                    overviewDone.insert(st);
                    addBoard(6.0f, 2.3f, 1.15f, 2.55f, true, 0, 0);
                }
            }
            tracks.push_back({st, trackNo, cx, cz});
            Vec3 base(cx + ax.x * 15, p.height, cz + ax.z * 15);
            SignRect sr = atlas.add(std::to_string(trackNo), W, NS_BLUE, 96, true, 0.5f);
            SignAtlas::quad(s.op, sr, base + Vec3(0, 2.8f, 0), ax, 0.6f, true);
            s.op.tube(base, base + Vec3(0, 2.5f, 0), 0.04f, 6, STEEL_GREY, EX_PLAIN);
        }
        if (st != "Best") platformDetails(s, world, p, st, ax, cx, cz);
    }

    stLog("osm-perrons");
    // ================= naar GPU =================
    // in vakken van 400 m opknippen (per driehoek, op het zwaartepunt), zodat alleen wat in beeld en dichtbij is
    // getekend wordt (alle stations langs de lijn zitten anders in een paar enorme meshes)
    auto split = [](MeshBuilder& mb, std::vector<Mesh>& out) {
        const float CELL = 400.0f;
        std::map<std::pair<int, int>, MeshBuilder> cells;
        std::map<std::pair<int, int>, std::unordered_map<uint32_t, uint32_t>> remap;
        std::pair<int, int> lastKey;
        MeshBuilder* lastDst = nullptr;
        std::unordered_map<uint32_t, uint32_t>* lastRm = nullptr;
        for (size_t t = 0; t + 2 < mb.i.size(); t += 3) {
            const Vertex& a = mb.v[mb.i[t]];
            const Vertex& b2 = mb.v[mb.i[t + 1]];
            const Vertex& c = mb.v[mb.i[t + 2]];
            auto key = std::make_pair((int)std::floor((a.px + b2.px + c.px) / 3 / CELL), (int)std::floor((a.pz + b2.pz + c.pz) / 3 / CELL));
            // opeenvolgende driehoeken liggen meestal in hetzelfde vak: dat vak onthouden (scheelt twee map-zoekacties)
            if (!lastDst || key != lastKey) { lastKey = key; lastDst = &cells[key]; lastRm = &remap[key]; }
            if ((t & 0x3ffff) == 0) Loading::tick();
            MeshBuilder& dst = *lastDst;
            auto& rm = *lastRm;
            for (int k = 0; k < 3; k++) {
                uint32_t src = mb.i[t + k];
                auto it = rm.find(src);
                if (it == rm.end()) { it = rm.emplace(src, (uint32_t)dst.v.size()).first; dst.v.push_back(mb.v[src]); }
                dst.i.push_back(it->second);
            }
        }
        for (auto& kv : cells) out.push_back(kv.second.upload());
    };
    stLog("eigen stations + perrons");
    buildStrijpS(ss, world, pss);
    stLog("strijp-s");
    buildBestStation(world, col, atlas, s.op, s.gl, elevators, bestCenter, bestPlatformY, bestHallY);
    stLog("best");
    split(s.op, opaque_);
    stLog("split");
    {
        MeshBuilder uo, ug;  // Utrecht Centraal: eigen meshes (groot)
        buildUtrechtCentraal(world, col, atlas, uo, ug, elevators, utrechtHall, utrechtPlatform, utrechtHallY);
        if (!uo.v.empty()) split(uo, opaque_);
        if (!ug.v.empty()) split(ug, glass_);
    }
    {
        MeshBuilder zo, zg;  // Zwolle: tunnel, opgangen, kappen (zwollestation.cpp)
        stLog("utrecht");
        buildZwolle(world, col, atlas, zo, zg, elevators, escalators_, boards, zwolleTunnel);
        stLog("zwolle");
        if (!zo.v.empty()) split(zo, opaque_);
        if (!zg.v.empty()) split(zg, glass_);
    }
    escalators_.finish();
    split(s.gl, glass_);
    split(ss.op, opaque_);
    split(ss.gl, glass_);
    (void)TRACK_V;
}

std::vector<std::vector<std::pair<float, float>>> Stations::centraalPlatforms() const {
    std::vector<std::vector<std::pair<float, float>>> out;
    for (const Island& is : ISLANDS) {
        std::vector<std::pair<float, float>> r;
        for (auto uv : {std::make_pair(is.u0, is.v0), std::make_pair(is.u1, is.v0), std::make_pair(is.u1, is.v1), std::make_pair(is.u0, is.v1)}) {
            float x, z;
            stationToGame(uv.first, uv.second, x, z);
            r.push_back({x, z});
        }
        out.push_back(r);
    }
    return out;
}

bool Stations::nearCentraal(Vec3 p) const {
    float u, v;
    gameToStation(p.x, p.z, u, v);
    return u > -130 && u < 310 && v > -105 && v < 90;
}

void Stations::update(float dt, Vec3 player, Collision& col) {
    escalators_.update(dt);
    col.clearDynamic();
    for (StationDoor& d : doors_) {
        float dx = player.x - d.center.x, dz = player.z - d.center.z;
        bool want = dx * dx + dz * dz < 4.0f * 4.0f && std::fabs(player.y - d.center.y) < 3.0f;
        d.open = clampf(d.open + (want ? dt * 2.0f : -dt * 1.2f), 0, 1);
        // deurbladen als botsing zolang ze niet open zijn
        float shift = d.open * 1.5f;
        for (int side = -1; side <= 1; side += 2) {
            float off = side * (0.8f + shift);
            col.addDynamicBox({d.center.x + d.ax * off, d.center.z + d.az * off, d.ax, d.az, 0.8f, 0.1f, d.center.y, d.center.y + 2.6f});
        }
    }
}

void Stations::drawOpaque(World& world) const {
    world.setMode(MODE_OBJECT);
    world.setModel(Mat4::identity());
    Vec3 cam = world.camPos();
    for (const Mesh& m : opaque_)
        if (World::boxDistance(cam, m.bmin, m.bmax) < std::min(2500.0f, world.drawDistance + 1000.0f) && world.visible(m.bmin, m.bmax)) drawMesh(m);
    escalators_.draw(world);
}

void Stations::drawGlass(World& world) const {
    Vec3 cam = world.camPos();
    for (const Mesh& m : glass_)
        if (World::boxDistance(cam, m.bmin, m.bmax) < world.drawDistance && world.visible(m.bmin, m.bmax)) drawMesh(m);
    for (const StationDoor& d : doors_) {
        float shift = d.open * 1.5f;
        world.setModel(Mat4::translation(-d.ax * shift, 0, -d.az * shift));
        drawMesh(d.left);
        world.setModel(Mat4::translation(d.ax * shift, 0, d.az * shift));
        drawMesh(d.right);
    }
    world.setModel(Mat4::identity());
}
