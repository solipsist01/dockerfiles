#include "mcdonalds.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../engine/meshbuilder.h"
#include "../common/worldformat.h"
#include "taxi.h"

namespace {
// ---- kleuren ----
const Vec3 CLAD(0.27f, 0.18f, 0.12f);        // donkere houten gevelbekleding
const Vec3 FASCIA(0.17f, 0.17f, 0.18f);      // antraciet boord
const Vec3 PLINTH(0.30f, 0.30f, 0.31f);      // stenen plint
const Vec3 FRAME(0.12f, 0.12f, 0.13f);       // kozijnen
const Vec3 ROOF(0.36f, 0.36f, 0.37f);
const Vec3 TOWER(0.20f, 0.20f, 0.21f);
const Vec3 TILE(0.50f, 0.47f, 0.43f);        // vloertegels
const Vec3 CEIL(0.86f, 0.85f, 0.82f);
const Vec3 WOOD(0.55f, 0.38f, 0.22f);        // tafelbladen, wandpanelen
const Vec3 WOOD_DK(0.34f, 0.23f, 0.14f);
const Vec3 STEEL(0.70f, 0.71f, 0.72f);       // keuken
const Vec3 STEEL_DK(0.32f, 0.33f, 0.34f);
const Vec3 GREEN(0.20f, 0.33f, 0.24f);       // banken / stoelen
const Vec3 GREY(0.42f, 0.43f, 0.45f);
const Vec3 WHITE(0.92f, 0.92f, 0.90f);
const Vec3 YELLOW(1.0f, 0.78f, 0.10f);
const Vec3 RED(0.80f, 0.10f, 0.08f);
const Vec3 SCREEN_BG(0.10f, 0.10f, 0.11f);
const Vec3 GLASS(0.25f, 0.30f, 0.33f);
const float WALL_H = 4.3f, CEIL_H = 3.4f, WIN0 = 0.45f, WIN1 = 3.15f;
// plattegrond (lokaal: a langs de lange gevel naar het zuidoosten, b dwars naar de parkeerplaats)
const float A0 = -18.0f, A1 = 23.0f, B0 = -8.5f, B1 = 8.5f;       // hoofdhal
const float WA0 = -22.8f, WB0 = -8.0f, WB1 = -3.8f;                 // vleugel (keuken, betaalloket)
const float VA0 = 0.1f, VA1 = 3.6f, VB1 = 9.6f;                     // entreeportaal
const float DOOR0 = 0.8f, DOOR1 = 2.8f;                             // schuifdeuren (a)
const float CNT_A = -6.4f;                                          // voorkant toonbank
// Gouden bogen (de "M"): twee hoge bogen die in het midden samenkomen, als vlakke band in het vlak (right, up).
// c = midden onderaan, w = totale breedte, hgt = hoogte, t = banddikte; voorkant kijkt naar n.
void goldenArches(MeshBuilder& mb, Vec3 c, Vec3 right, Vec3 up, Vec3 n, float w, float hgt, Vec3 col, float ex, bool twoSided) {
    float t = w * 0.13f;
    for (int arch = 0; arch < 2; arch++) {
        float cx = (arch == 0 ? -0.25f : 0.25f) * w, half = w * 0.25f - t * 0.5f;
        const int N = 28;
        Vec3 prevL, prevR;
        for (int k = 0; k <= N; k++) {
            float u = -1.0f + 2.0f * k / N;
            float x = cx + u * half;
            // spitse parabool: steile poten, ronde top
            float y = hgt * (1.0f - std::pow(std::fabs(u), 2.2f));
            float dydu = -hgt * 2.2f * std::pow(std::fabs(u), 1.2f) * (u < 0 ? -1.0f : 1.0f);
            Vec3 tang = normalize(right * half + up * dydu);
            Vec3 side = normalize(cross(n, tang));
            Vec3 p = c + right * x + up * y;
            Vec3 L = p + side * (t * 0.5f), R = p - side * (t * 0.5f);
            if (L.y < c.y) L.y = c.y;
            if (R.y < c.y) R.y = c.y;
            if (k > 0) {
                mb.quad(prevR, R, L, prevL, n, col, ex);
                if (twoSided) mb.quad(prevL, L, R, prevR, n * -1.0f, col, ex);
            }
            prevL = L; prevR = R;
        }
    }
}
inline float wrap(float a) { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; }
}  // namespace

// ============================== menu ==============================
void McDonalds::buildMenu() {
    cats_ = {"Menu's", "Burgers", "Kip", "Friet & sauzen", "Dranken", "Desserts"};
    auto add = [&](const char* n, const char* c, float p, int k) { items_.push_back({n, c, p, k}); };
    add("Big Mac Menu", "Menu's", 9.95f, 6);
    add("Quarter Pounder Menu", "Menu's", 10.25f, 6);
    add("McChicken Menu", "Menu's", 9.45f, 6);
    add("McCrispy Menu", "Menu's", 10.45f, 6);
    add("9 Chicken McNuggets Menu", "Menu's", 10.95f, 6);
    add("McKroket Menu", "Menu's", 7.95f, 6);
    add("Filet-O-Fish Menu", "Menu's", 8.95f, 6);
    add("Happy Meal", "Menu's", 5.25f, 6);
    add("Big Mac", "Burgers", 5.95f, 0);
    add("Quarter Pounder", "Burgers", 6.25f, 0);
    add("Double Quarter Pounder", "Burgers", 7.95f, 0);
    add("McChicken", "Burgers", 5.45f, 0);
    add("McCrispy", "Burgers", 6.45f, 0);
    add("Filet-O-Fish", "Burgers", 4.95f, 0);
    add("McKroket", "Burgers", 3.25f, 0);
    add("Cheeseburger", "Burgers", 2.25f, 0);
    add("Double Cheeseburger", "Burgers", 3.75f, 0);
    add("Hamburger", "Burgers", 1.95f, 0);
    add("6 Chicken McNuggets", "Kip", 5.25f, 3);
    add("9 Chicken McNuggets", "Kip", 6.95f, 3);
    add("20 Chicken McNuggets", "Kip", 11.95f, 3);
    add("Chicken Wraps", "Kip", 4.95f, 0);
    add("Friet klein", "Friet & sauzen", 2.45f, 1);
    add("Friet medium", "Friet & sauzen", 3.25f, 1);
    add("Friet groot", "Friet & sauzen", 3.75f, 1);
    add("Mayonaise", "Friet & sauzen", 0.60f, 5);
    add("Curry", "Friet & sauzen", 0.60f, 5);
    add("Barbecuesaus", "Friet & sauzen", 0.60f, 5);
    add("Zoetzure saus", "Friet & sauzen", 0.60f, 5);
    add("Coca-Cola", "Dranken", 2.95f, 2);
    add("Coca-Cola Zero", "Dranken", 2.95f, 2);
    add("Fanta", "Dranken", 2.95f, 2);
    add("Sprite", "Dranken", 2.95f, 2);
    add("Water", "Dranken", 2.45f, 2);
    add("Koffie", "Dranken", 2.25f, 2);
    add("Cappuccino", "Dranken", 2.95f, 2);
    add("Thee", "Dranken", 2.25f, 2);
    add("Milkshake aardbei", "Dranken", 3.45f, 2);
    add("Milkshake chocolade", "Dranken", 3.45f, 2);
    add("Milkshake vanille", "Dranken", 3.45f, 2);
    add("McFlurry Oreo", "Desserts", 3.75f, 4);
    add("McFlurry Stroopwafel", "Desserts", 3.75f, 4);
    add("Sundae karamel", "Desserts", 2.45f, 4);
    add("Sundae aardbei", "Desserts", 2.45f, 4);
    add("Appeltaartje", "Desserts", 1.95f, 4);
}

// menu's uitsplitsen in wat er op het dienblad ligt (burger, friet, drank)
std::vector<int> McDonalds::splitFood(const std::vector<int>& qty) const {
    std::vector<int> out;
    auto find = [&](const char* n) {
        for (size_t i = 0; i < items_.size(); i++) if (items_[i].name == n) return (int)i;
        return -1;
    };
    for (size_t i = 0; i < qty.size(); i++)
        for (int q = 0; q < qty[i]; q++) {
            const Item& it = items_[i];
            if (it.kind != 6) { out.push_back((int)i); continue; }
            std::string base = it.name.substr(0, it.name.size() - 5);  // " Menu"
            if (it.name == "Happy Meal") base = "Hamburger";
            int b = find(base.c_str());
            if (b >= 0) out.push_back(b);
            int f = find(it.name == "Happy Meal" ? "Friet klein" : "Friet medium");
            if (f >= 0) out.push_back(f);
            int d = find("Coca-Cola");
            if (d >= 0) out.push_back(d);
        }
    return out;
}

// ============================== bouwen ==============================
void McDonalds::build(const World& world, Collision& col) {
    world_ = &world;
    double rx = 157436.3, ry = 383009.0;
    O_ = Vec3(WorldFormat::gameX(rx), 0, WorldFormat::gameZ(ry));
    O_.y = world.heightAt(O_.x + 2, O_.z - 4);
    // lange gevel: RD-richting (0,5503, -0,8350) -> game (0,5503, +0,8350)
    h_ = std::atan2(0.5503f, 0.8350f);
    pose_ = {O_.x, O_.y, O_.z, h_};
    buildMenu();
    // ---- tafels: 6 kolommen x 3 rijen (4 stoelen) en een bartafel langs het raam ----
    const float cols[] = {2.0f, 6.0f, 10.0f, 14.0f, 18.0f, 21.6f};
    const float rows[] = {-6.6f, -2.6f, 1.4f};
    for (float b : rows)
        for (float a : cols) {
            int t = (int)tables_.size();
            tables_.push_back({a, b, false});
            blocks_.push_back({a - 0.78f, a + 0.78f, b - 0.46f, b + 0.46f});
            for (int sa = -1; sa <= 1; sa += 2)
                for (int sb = -1; sb <= 1; sb += 2) {
                    Seat s;
                    s.s = {0, b + sb * 0.80f, a + sa * 0.36f, sb > 0 ? -PI / 2 : PI / 2, -1, 0.47f};
                    s.table = t;
                    seats_.push_back(s);
                }
        }
    {
        int t = (int)tables_.size();
        tables_.push_back({17.25f, 7.5f, true});
        blocks_.push_back({12.9f, 21.6f, 7.15f, 8.5f});
        for (float a : {13.8f, 15.6f, 17.4f, 19.2f, 21.0f}) {
            Seat s;
            s.s = {0, 6.72f, a, PI / 2, -1, 0.78f};
            s.table = t;
            seats_.push_back(s);
        }
    }
    // zuilen en rek met tafelbordjes
    for (float a : {5.4f, 7.0f, 8.6f, 10.2f}) {
        kiosks_.push_back(Vec3(a, 0, 7.95f));
        blocks_.push_back({a - 0.42f, a + 0.42f, 7.45f, 8.5f});
    }
    rackA_ = 11.6f; rackB_ = 8.05f;
    blocks_.push_back({11.2f, 12.0f, 7.6f, 8.5f});
    // gasten (vaste plekken)
    const int guestSeats[] = {5, 9, 14, 22, 27, 30, 41, 46, 60, 63, 73};
    for (int k = 0; k < (int)(sizeof guestSeats / sizeof guestSeats[0]); k++) {
        int si = guestSeats[k];
        if (si >= (int)seats_.size()) continue;
        seats_[si].guest = k;
        guests_.push_back({7 + k * 5, 0, 0, 0, ANIM_SIT, si});
    }
    // personeel: kassa, afhaalbalie, keuken, drive-loketten
    staff_.push_back({2, -7.6f, 0.0f, 0, ANIM_IDLE});
    staff_.push_back({11, -7.6f, -5.0f, 0, ANIM_IDLE});
    staff_.push_back({17, -13.0f, -1.5f, PI, ANIM_IDLE});
    staff_.push_back({23, -15.5f, 3.0f, -PI / 2, ANIM_IDLE});
    staff_.push_back({29, -20.5f, -7.2f, -PI / 2, ANIM_IDLE});
    staff_.push_back({31, -13.0f, -7.8f, -PI / 2, ANIM_IDLE});
    // drive-thru (lokaal), uit de OSM-banen
    speaker_[0] = Vec3(-26.0f, 0, 4.0f);
    speaker_[1] = Vec3(-19.7f, 0, 5.0f);
    payWin_ = Vec3(-20.5f, 0, WB0);
    pickWin_ = Vec3(-13.0f, 0, B0);
    buildModel(world, col);
    printf("McDonald's Noord Brabantlaan: %zu tafels, %zu stoelen, %zu menu-items\n", tables_.size(), seats_.size(), items_.size());
}

void McDonalds::buildModel(const World& world, Collision& col) {
    (void)world;
    MeshBuilder b, g, s, tr, bg;
    atlas_.begin();
    auto box = [&](MeshBuilder& mb, float a0, float a1, float b0, float b1, float y0, float y1, Vec3 c, float ex) {
        mb.orientedBox(W((a0 + a1) / 2, (y0 + y1) / 2, (b0 + b1) / 2), {b1 - b0, y1 - y0, a1 - a0}, h_, c, ex);
    };
    auto glassQ = [&](float a0, float b0, float a1, float b1, float y0, float y1) {
        Vec3 p0 = W(a0, y0, b0), p1 = W(a1, y0, b1), p2 = W(a1, y1, b1), p3 = W(a0, y1, b0);
        Vec3 n = normalize(cross(p1 - p0, p3 - p0));
        g.quad(p0, p1, p2, p3, n, GLASS, EX_GLASS);
    };
    Vec3 A(std::sin(h_), 0, std::cos(h_)), Bv(std::cos(h_), 0, -std::sin(h_));
    // botsing buiten: muurstuk in lokale coordinaten (as-parallel)
    auto wallCol = [&](float a0, float a1, float b0, float b1) {
        Vec3 c = W((a0 + a1) / 2, 0, (b0 + b1) / 2);
        col.addBox({c.x, c.z, A.x, A.z, (a1 - a0) / 2, (b1 - b0) / 2, O_.y - 1, O_.y + WALL_H});
    };
    MeshBuilder& B = b;
    auto facA = [&](float bb, float a0, float a1, bool window, float outSign) {
        float t0 = outSign > 0 ? bb - 0.3f : bb, t1 = outSign > 0 ? bb : bb + 0.3f;
        wallCol(a0, a1, t0, t1);
        if (!window) {
            box(B, a0, a1, t0, t1, 0, 0.45f, PLINTH, EX_PLAIN);
            box(B, a0, a1, t0, t1, 0.45f, 3.4f, CLAD, EX_PLAIN);
            box(B, a0, a1, t0, t1, 3.4f, WALL_H, FASCIA, EX_PLAIN);
            return;
        }
        box(B, a0, a1, t0, t1, 0, WIN0, PLINTH, EX_PLAIN);
        box(B, a0, a1, t0, t1, WIN1, WALL_H, FASCIA, EX_PLAIN);
        int n = std::max(1, (int)std::round((a1 - a0) / 1.8f));
        for (int k = 0; k <= n; k++) {
            float a = a0 + (a1 - a0) * k / n;
            box(B, std::max(a0, a - 0.05f), std::min(a1, a + 0.05f), t0, t1, WIN0, WIN1, FRAME, EX_PLAIN);
        }
        glassQ(a0, (t0 + t1) / 2, a1, (t0 + t1) / 2, WIN0, WIN1);
    };
    auto facB = [&](float aa, float b0, float b1, bool window, float outSign) {
        float t0 = outSign > 0 ? aa - 0.3f : aa, t1 = outSign > 0 ? aa : aa + 0.3f;
        wallCol(t0, t1, b0, b1);
        if (!window) {
            box(B, t0, t1, b0, b1, 0, 0.45f, PLINTH, EX_PLAIN);
            box(B, t0, t1, b0, b1, 0.45f, 3.4f, CLAD, EX_PLAIN);
            box(B, t0, t1, b0, b1, 3.4f, WALL_H, FASCIA, EX_PLAIN);
            return;
        }
        box(B, t0, t1, b0, b1, 0, WIN0, PLINTH, EX_PLAIN);
        box(B, t0, t1, b0, b1, WIN1, WALL_H, FASCIA, EX_PLAIN);
        int n = std::max(1, (int)std::round((b1 - b0) / 1.8f));
        for (int k = 0; k <= n; k++) {
            float bb = b0 + (b1 - b0) * k / n;
            box(B, t0, t1, std::max(b0, bb - 0.05f), std::min(b1, bb + 0.05f), WIN0, WIN1, FRAME, EX_PLAIN);
        }
        glassQ((t0 + t1) / 2, b0, (t0 + t1) / 2, b1, WIN0, WIN1);
    };
    // ---- gevels ----
    // noordoost (parkeerkant): keuken dicht, restaurant glas, onderbroken door het entreeportaal
    facA(B1, A0, -6.8f, false, 1);
    facA(B1, -6.8f, VA0, true, 1);
    facA(B1, VA1, A1, true, 1);
    // zuidoost (kopgevel restaurant): glas
    facB(A1, B0, B1, true, 1);
    // zuidwest: keuken dicht met het afhaalloket, restaurant glas
    facA(B0, A0, -13.8f, false, -1);
    facA(B0, -12.2f, -4.0f, false, -1);
    facA(B0, -4.0f, A1, true, -1);
    {   // afhaalloket (a -13,8 .. -12,2)
        float t0 = B0, t1 = B0 + 0.3f;
        wallCol(-13.8f, -12.2f, t0, t1);
        box(B, -13.8f, -12.2f, t0, t1, 0, 0.95f, CLAD, EX_PLAIN);
        box(B, -13.8f, -12.2f, t0, t1, 2.1f, WALL_H, CLAD, EX_PLAIN);
        box(B, -13.9f, -12.1f, t0 - 0.35f, t1, 0.92f, 1.0f, STEEL, EX_PLAIN);  // vensterbank
        box(B, -13.9f, -12.1f, t0 - 0.6f, t0, 2.15f, 2.25f, FASCIA, EX_PLAIN);  // luifeltje
        glassQ(-13.8f, t0 + 0.15f, -13.0f, t0 + 0.15f, 1.0f, 2.1f);             // halve schuifruit
    }
    // noordwest (kop keuken) en de vleugel
    facB(A0, WB1, B1, false, -1);
    facB(WA0, WB0, WB1, false, -1);
    facA(WB1, WA0, A0, false, 1);
    facA(WB0, WA0, -21.3f, false, -1);
    facA(WB0, -19.7f, A0, false, -1);
    {   // betaalloket (a -21,3 .. -19,7) in de vleugel
        float t0 = WB0, t1 = WB0 + 0.3f;
        wallCol(-21.3f, -19.7f, t0, t1);
        box(B, -21.3f, -19.7f, t0, t1, 0, 0.95f, CLAD, EX_PLAIN);
        box(B, -21.3f, -19.7f, t0, t1, 2.1f, WALL_H, CLAD, EX_PLAIN);
        box(B, -21.4f, -19.6f, t0 - 0.35f, t1, 0.92f, 1.0f, STEEL, EX_PLAIN);
        box(B, -21.4f, -19.6f, t0 - 0.6f, t0, 2.15f, 2.25f, FASCIA, EX_PLAIN);
        glassQ(-21.3f, t0 + 0.15f, -20.5f, t0 + 0.15f, 1.0f, 2.1f);
    }
    // entreeportaal met schuifdeuren (de deurbladen staan open; glazen zijwanden)
    facB(VA0, B1, VB1, true, -1);
    facB(VA1, B1, VB1, true, 1);
    {
        float t0 = VB1 - 0.3f, t1 = VB1;
        wallCol(VA0, DOOR0, t0, t1);
        wallCol(DOOR1, VA1, t0, t1);
        box(B, VA0, DOOR0, t0, t1, 0, 3.0f, FRAME, EX_PLAIN);
        box(B, DOOR1, VA1, t0, t1, 0, 3.0f, FRAME, EX_PLAIN);
        box(B, VA0, VA1, t0, t1, 2.6f, 3.2f, FRAME, EX_PLAIN);
        // open schuifdeuren: glas achter de vaste delen
        glassQ(VA0 + 0.05f, t0 - 0.05f, DOOR0 + 0.2f, t0 - 0.05f, 0.02f, 2.6f);
        glassQ(DOOR1 - 0.2f, t0 - 0.05f, VA1 - 0.05f, t0 - 0.05f, 0.02f, 2.6f);
        box(B, VA0, VA1, B1 - 0.2f, VB1 + 0.6f, 3.0f, 3.35f, FASCIA, EX_PLAIN);  // luifel
        // deurmat
        box(B, DOOR0 - 0.2f, DOOR1 + 0.2f, B1 + 0.1f, VB1 - 0.35f, 0.0f, FLOOR + 0.012f, Vec3(0.12f, 0.12f, 0.12f), EX_PLAIN);
    }
    // toren boven de entree (naam)
    box(B, -1.6f, 5.3f, 6.6f, B1, WALL_H, 6.3f, TOWER, EX_PLAIN);
    box(B, -1.7f, 5.4f, 6.5f, B1 + 0.05f, 6.3f, 6.45f, FASCIA, EX_PLAIN);
    // dak met dakrand
    box(B, A0, A1, B0, B1, WALL_H - 0.15f, WALL_H - 0.05f, ROOF, EX_PLAIN);
    box(B, WA0, A0, WB0, WB1, WALL_H - 0.15f, WALL_H - 0.05f, ROOF, EX_PLAIN);
    box(B, VA0, VA1, B1, VB1, 3.35f, 3.45f, ROOF, EX_PLAIN);
    for (int k = 0; k < 4; k++) {  // installaties op het dak
        float a = -16.0f + k * 3.0f;
        box(B, a, a + 1.8f, -3.0f, -1.2f, WALL_H - 0.05f, WALL_H + 0.9f, STEEL_DK, EX_PLAIN);
    }
    // ---- binnen ----
    // vloer (tegels) en plafond
    box(B, A0 + 0.3f, A1 - 0.3f, B0 + 0.3f, B1 - 0.3f, 0.0f, FLOOR, TILE, EX_TILEFLOOR);
    box(B, VA0 + 0.3f, VA1 - 0.3f, B1 - 0.3f, VB1 - 0.3f, 0.0f, FLOOR, TILE, EX_TILEFLOOR);
    box(B, WA0 + 0.3f, A0 + 0.3f, WB0 + 0.3f, WB1 - 0.3f, 0.0f, FLOOR, STEEL_DK, EX_TILEFLOOR);
    box(B, A0 + 0.3f, A1 - 0.3f, B0 + 0.3f, B1 - 0.3f, CEIL_H, CEIL_H + 0.05f, CEIL, EX_INDOOR);
    box(B, WA0 + 0.3f, A0 + 0.3f, WB0 + 0.3f, WB1 - 0.3f, CEIL_H, CEIL_H + 0.05f, CEIL, EX_INDOOR);
    // houten lamellen onder het plafond boven het restaurant, lampen
    for (float a = -5.5f; a < A1 - 0.5f; a += 0.6f) box(B, a, a + 0.12f, B0 + 0.4f, B1 - 0.4f, CEIL_H - 0.25f, CEIL_H, WOOD_DK, EX_PLAIN);
    for (float a = 0.0f; a < A1 - 1; a += 4.0f)
        for (float bb : {-4.6f, -0.6f, 3.4f}) {
            b.tube(W(a + 2, CEIL_H - 0.25f, bb), W(a + 2, CEIL_H - 1.0f, bb), 0.01f, 4, FRAME, EX_PLAIN);
            box(B, a + 1.85f, a + 2.15f, bb - 0.15f, bb + 0.15f, CEIL_H - 1.25f, CEIL_H - 1.0f, YELLOW * 0.9f, EX_LIGHT);
        }
    // binnenwand achter de zuilen niet (glas); scheidingswand keuken/restaurant naast de toonbank (personeel, toiletten)
    box(B, CNT_A - 0.9f, CNT_A - 0.7f, 4.8f, B1 - 0.3f, 0, CEIL_H, WOOD * 0.8f, EX_PLAIN);
    box(B, CNT_A - 0.68f, CNT_A - 0.66f, 5.4f, 6.4f, 0, 2.1f, GREY, EX_PLAIN);    // deur personeel
    box(B, CNT_A - 0.68f, CNT_A - 0.66f, 6.9f, 7.9f, 0, 2.1f, GREY, EX_PLAIN);    // deur toiletten
    // toonbank (hout met rvs-blad), met een klep bij b 3,4..4,8 (personeel)
    box(B, CNT_A - 0.75f, CNT_A, -6.8f, 3.4f, 0, 1.0f, WOOD, EX_PLAIN);
    box(B, CNT_A - 0.8f, CNT_A + 0.05f, -6.85f, 3.45f, 1.0f, 1.05f, STEEL, EX_PLAIN);
    box(B, CNT_A - 0.8f, CNT_A + 0.05f, -6.85f, -3.6f, 1.05f, 1.08f, Vec3(0.2f, 0.2f, 0.2f), EX_PLAIN);  // afhaalbalie
    box(B, CNT_A - 0.5f, CNT_A - 0.3f, -0.6f, 0.6f, 1.05f, 1.3f, SCREEN_BG, EX_PLAIN);                  // kassa
    // menuborden boven de toonbank (aan het plafond)
    for (int k = 0; k < 3; k++) {
        float b0 = -2.6f + k * 2.0f;
        box(B, CNT_A - 0.95f, CNT_A - 0.85f, b0, b0 + 1.9f, 2.05f, 3.15f, SCREEN_BG, EX_PLAIN);
    }
    box(B, CNT_A - 0.95f, CNT_A - 0.85f, -6.7f, -3.0f, 2.05f, 3.15f, SCREEN_BG, EX_PLAIN);  // statusscherm afhalen
    // keuken: werkbanken, frituren, grill, warmhoudlampen, frisdrank, koelcellen
    box(B, -10.8f, -9.9f, -7.6f, 3.0f, 0, 0.92f, STEEL, EX_PLAIN);          // uitgifte
    box(B, -10.85f, -9.85f, -7.65f, 3.05f, 0.92f, 0.95f, STEEL * 1.1f, EX_PLAIN);
    for (float bb = -7.0f; bb < 2.5f; bb += 1.6f) box(B, -10.7f, -10.0f, bb, bb + 1.2f, 1.75f, 1.85f, Vec3(1.0f, 0.5f, 0.2f), EX_LIGHT);  // warmhoudlampen
    box(B, -10.7f, -10.0f, -7.4f, 2.8f, 1.85f, 1.95f, STEEL_DK, EX_PLAIN);
    box(B, -15.0f, -14.0f, -7.8f, -3.0f, 0, 1.0f, STEEL_DK, EX_PLAIN);     // frituren
    for (float bb = -7.6f; bb < -3.2f; bb += 1.1f) box(B, -14.9f, -14.1f, bb, bb + 0.9f, 1.0f, 1.03f, Vec3(0.55f, 0.42f, 0.12f), EX_PLAIN);
    box(B, -15.0f, -14.0f, -1.5f, 2.5f, 0, 0.95f, STEEL_DK, EX_PLAIN);     // grill
    box(B, -14.95f, -14.05f, -1.45f, 2.45f, 0.95f, 0.98f, Vec3(0.1f, 0.1f, 0.1f), EX_PLAIN);
    box(B, -15.4f, -13.6f, -1.6f, 2.6f, 2.3f, 3.2f, STEEL, EX_PLAIN);      // afzuigkap
    box(B, -17.7f, -16.6f, -7.6f, 6.0f, 0, 2.2f, STEEL, EX_PLAIN);          // koelcellen / kasten
    box(B, -9.6f, -8.9f, 5.0f, 8.0f, 0, 1.6f, STEEL, EX_PLAIN);             // frisdrankautomaat
    for (int k = 0; k < 6; k++) box(B, -8.92f, -8.88f, 5.3f + k * 0.45f, 5.55f + k * 0.45f, 1.0f, 1.3f, k % 2 ? RED : Vec3(0.1f, 0.1f, 0.1f), EX_PLAIN);
    box(B, -21.8f, -19.0f, -7.6f, -6.9f, 0, 1.0f, STEEL, EX_PLAIN);        // betaalloket binnen
    box(B, -14.5f, -11.5f, -8.1f, -7.4f, 0, 1.0f, STEEL, EX_PLAIN);        // afhaalloket binnen
    // ---- tafels en stoelen ----
    for (const Table& t : tables_) {
        if (t.bar) {
            box(B, 12.9f, 21.6f, 7.2f, 7.9f, 1.05f, 1.1f, WOOD, EX_PLAIN);
            for (float a : {13.2f, 17.2f, 21.3f}) box(B, a - 0.05f, a + 0.05f, 7.5f, 7.6f, 0, 1.05f, FRAME, EX_PLAIN);
            continue;
        }
        box(B, t.a - 0.7f, t.a + 0.7f, t.b - 0.4f, t.b + 0.4f, 0.72f, 0.76f, WOOD, EX_PLAIN);
        box(B, t.a - 0.05f, t.a + 0.05f, t.b - 0.05f, t.b + 0.05f, 0, 0.72f, FRAME, EX_PLAIN);
        box(B, t.a - 0.35f, t.a + 0.35f, t.b - 0.25f, t.b + 0.25f, 0, 0.03f, FRAME, EX_PLAIN);
    }
    for (const Seat& st : seats_) {
        float a = st.s.lz, bb = st.s.lx;
        float back = st.s.facing > 0 ? -1.0f : 1.0f;  // rugleuning aan de kant van de stoel weg van de tafel
        if (st.s.top > 0.6f) {  // barkruk
            b.tube(W(a, 0, bb), W(a, 0.74f, bb), 0.03f, 6, FRAME, EX_PLAIN);
            box(B, a - 0.19f, a + 0.19f, bb - 0.19f, bb + 0.19f, 0.74f, 0.78f, GREEN, EX_PLAIN);
            continue;
        }
        box(B, a - 0.21f, a + 0.21f, bb - 0.21f, bb + 0.21f, 0.42f, 0.47f, GREEN, EX_PLAIN);
        box(B, a - 0.21f, a + 0.21f, bb + back * 0.19f - 0.025f, bb + back * 0.19f + 0.025f, 0.47f, 0.95f, GREEN * 0.85f, EX_PLAIN);
        for (int sa = -1; sa <= 1; sa += 2)
            for (int sb = -1; sb <= 1; sb += 2) box(B, a + sa * 0.18f - 0.015f, a + sa * 0.18f + 0.015f, bb + sb * 0.18f - 0.015f, bb + sb * 0.18f + 0.015f, 0, 0.42f, FRAME, EX_PLAIN);
    }
    // ---- bestelzuilen en het rek met tafelbordjes ----
    for (const Vec3& k : kiosks_) {
        box(B, k.x - 0.32f, k.x + 0.32f, 8.05f, 8.25f, 0, 0.12f, GREY, EX_PLAIN);
        box(B, k.x - 0.06f, k.x + 0.06f, 8.12f, 8.2f, 0.1f, 0.9f, GREY, EX_PLAIN);
        box(B, k.x - 0.33f, k.x + 0.33f, 7.95f, 8.2f, 0.9f, 2.0f, WHITE, EX_PLAIN);
        box(B, k.x - 0.33f, k.x + 0.33f, 7.88f, 7.95f, 0.85f, 1.0f, GREY, EX_PLAIN);  // betaalautomaat
        box(B, k.x - 0.28f, k.x + 0.28f, 7.93f, 7.95f, 1.08f, 1.92f, SCREEN_BG, EX_PLAIN);
    }
    box(B, rackA_ - 0.4f, rackA_ + 0.4f, 7.75f, 8.25f, 0, 1.0f, WOOD_DK, EX_PLAIN);
    for (int k = 0; k < 8; k++) {  // tafelbordjes in het rek
        float a = rackA_ - 0.32f + k * 0.09f;
        box(B, a - 0.02f, a + 0.02f, 7.85f, 8.05f, 1.0f, 1.16f, k % 2 ? YELLOW : WHITE, EX_PLAIN);
    }
    // ---- drive-thru buiten: bestelpalen met menubord, borden, rijbaanpijlen ----
    for (int k = 0; k < 2; k++) {
        Vec3 sp = speaker_[k];
        box(B, sp.x - 0.15f, sp.x + 0.15f, sp.z - 0.15f, sp.z + 0.15f, 0, 1.45f, FASCIA, EX_PLAIN);
        box(B, sp.x - 0.22f, sp.x + 0.22f, sp.z - 0.18f, sp.z + 0.18f, 1.45f, 1.75f, TOWER, EX_PLAIN);
        box(B, sp.x - 0.18f, sp.x + 0.18f, sp.z + 0.18f, sp.z + 0.2f, 1.5f, 1.7f, SCREEN_BG, EX_PLAIN);
        wallCol(sp.x - 0.2f, sp.x + 0.2f, sp.z - 0.2f, sp.z + 0.2f);
        // menubord (dubbel paneel) iets voor de paal
        float mb0 = sp.z + 2.6f;
        box(B, sp.x + 0.2f, sp.x + 0.6f, mb0 - 0.05f, mb0 + 0.05f, 0, 0.6f, FASCIA, EX_PLAIN);
        box(B, sp.x - 1.4f, sp.x + 1.6f, mb0 - 0.08f, mb0 + 0.02f, 0.6f, 2.4f, TOWER, EX_PLAIN);
        wallCol(sp.x - 1.4f, sp.x + 1.6f, mb0 - 0.1f, mb0 + 0.05f);
    }
    // ---- teksten (eigen atlas) ----
    auto text = [&](const std::string& str, Vec3 bgc, Vec3 fg, Vec3 c, Vec3 n, float hgt, int px = 64) {
        SignRect r = atlas_.add(str, bgc, fg, px, true, 0.25f);
        SignAtlas::quad(s, r, c, Vec3(n.z, 0, -n.x), hgt, false);
    };
    Vec3 nNE = Bv, nSE = A, nNW = A * -1.0f, nIn = A;  // nIn: naar het restaurant (vanaf de toonbank)
    text("McDonald's", TOWER, WHITE, W(1.85f, 4.8f, B1 + 0.07f), nNE, 0.62f, 96);
    text("McDonald's", FASCIA, WHITE, W(A1 + 0.02f, 3.85f, 0.6f), nSE, 0.75f, 96);
    text("McDonald's", FASCIA, WHITE, W(A0 - 0.32f, 3.85f, 3.1f), nNW, 0.75f, 96);
    text("McDrive", FASCIA, YELLOW, W(WA0 - 0.32f, 3.85f, -5.3f), nNW, 0.6f);
    // gouden bogen (eigen kleur, zelf-oplichtend) op de toren, de kopgevels en bij de McDrive
    {
        const Vec3 GOLD(1.0f, 0.74f, 0.05f), UP(0, 1, 0);
        auto rightOf = [](Vec3 n) { return Vec3(n.z, 0, -n.x); };
        goldenArches(b, W(1.85f, 5.2f, B1 + 0.08f), rightOf(nNE), UP, nNE, 1.5f, 1.0f, GOLD, EX_LIGHT, false);
        goldenArches(b, W(A1 + 0.04f, 3.47f, -2.6f), rightOf(nSE), UP, nSE, 0.95f, 0.72f, GOLD, EX_LIGHT, false);
        goldenArches(b, W(A0 - 0.34f, 3.47f, 0.0f), rightOf(nNW), UP, nNW, 0.95f, 0.72f, GOLD, EX_LIGHT, false);
        goldenArches(b, W(WA0 - 0.34f, 3.5f, -7.2f), rightOf(nNW), UP, nNW, 0.75f, 0.6f, GOLD, EX_LIGHT, false);
        // reclamezuil langs de Noord Brabantlaan (zichtbaar vanaf de weg, beide kanten)
        float pa = 30.0f, pb = -12.0f;
        box(B, pa - 0.3f, pa + 0.3f, pb - 0.3f, pb + 0.3f, 0, 9.0f, GREY, EX_PLAIN);
        box(B, pa - 1.5f, pa + 1.5f, pb - 1.5f, pb + 1.5f, 9.0f, 12.0f, RED, EX_PLAIN);
        wallCol(pa - 0.3f, pa + 0.3f, pb - 0.3f, pb + 0.3f);
        for (int sd = -1; sd <= 1; sd += 2) {  // op alle vier de zijden
            Vec3 n = A * (float)sd;
            goldenArches(b, W(pa + sd * 1.52f, 9.4f, pb), rightOf(n), UP, n, 2.4f, 2.2f, GOLD, EX_LIGHT, false);
            Vec3 m = Bv * (float)sd;
            goldenArches(b, W(pa, 9.4f, pb + sd * 1.52f), rightOf(m), UP, m, 2.4f, 2.2f, GOLD, EX_LIGHT, false);
        }
        // McDrive-bord bij de inrit van de drive (paal met rood bord)
        float da = -14.0f, db = 20.0f;
        box(B, da - 0.08f, da + 0.08f, db - 0.08f, db + 0.08f, 0, 2.2f, GREY, EX_PLAIN);
        box(B, da - 0.06f, da + 0.06f, db - 0.7f, db + 0.7f, 2.2f, 3.2f, RED, EX_PLAIN);
        for (int sd = -1; sd <= 1; sd += 2) {
            Vec3 n = A * (float)sd;
            goldenArches(b, W(da + sd * 0.07f, 2.75f, db), rightOf(n), UP, n, 0.6f, 0.38f, GOLD, EX_LIGHT, false);
            text("McDrive", RED, WHITE, W(da + sd * 0.07f, 2.45f, db), n, 0.22f, 48);
        }
    }
    text("Ingang", FRAME, WHITE, W(1.8f, 2.9f, VB1 + 0.02f), nNE, 0.22f);
    text("Betalen", FASCIA, WHITE, W(-20.5f, 2.42f, WB0 - 0.62f), Bv * -1.0f, 0.2f);
    text("Afhalen", FASCIA, WHITE, W(-13.0f, 2.42f, B0 - 0.62f), Bv * -1.0f, 0.2f);
    for (const Vec3& k : kiosks_) {
        text("Bestel hier", SCREEN_BG, WHITE, W(k.x, 1.7f, 7.92f), Bv * -1.0f, 0.14f, 48);
        text("Hier opeten  |  Meenemen", SCREEN_BG, YELLOW, W(k.x, 1.45f, 7.92f), Bv * -1.0f, 0.07f, 40);
        text("Tik om te beginnen", SCREEN_BG, Vec3(0.7f, 0.7f, 0.7f), W(k.x, 1.25f, 7.92f), Bv * -1.0f, 0.06f, 40);
    }
    text("Tafelbordjes", WOOD_DK, WHITE, W(rackA_, 0.75f, 7.73f), Bv * -1.0f, 0.12f, 40);
    text("Afhalen", SCREEN_BG, YELLOW, W(CNT_A - 0.86f, 3.0f, -5.2f), nIn, 0.22f);
    // menuborden: per bord een categorie met prijzen
    {
        const char* boards[3][2] = {{"Menu's", "Burgers"}, {"Kip", "Friet & sauzen"}, {"Dranken", "Desserts"}};
        for (int k = 0; k < 3; k++) {
            float bmid = -2.6f + k * 2.0f + 0.95f;
            float y = 3.05f;
            for (int c = 0; c < 2; c++) {
                text(boards[k][c], SCREEN_BG, YELLOW, W(CNT_A - 0.83f, y, bmid), nIn, 0.13f, 48);
                y -= 0.15f;
                int shown = 0;
                for (const Item& it : items_) {
                    if (it.cat != boards[k][c] || shown >= 4) continue;
                    char buf[96];
                    snprintf(buf, sizeof buf, "%s   %.2f", it.name.c_str(), it.price);
                    for (char& ch : buf) if (ch == '.') ch = ',';
                    text(buf, SCREEN_BG, WHITE, W(CNT_A - 0.83f, y, bmid), nIn, 0.085f, 40);
                    y -= 0.105f;
                    shown++;
                }
                y -= 0.05f;
            }
        }
    }
    // drive: menuborden
    for (int k = 0; k < 2; k++) {
        Vec3 sp = speaker_[k];
        float y = 2.25f;
        text("McDrive menu", TOWER, YELLOW, W(sp.x + 0.1f, y, sp.z + 2.66f), nNE, 0.2f, 48);
        y -= 0.24f;
        int shown = 0;
        for (const Item& it : items_) {
            if ((it.kind != 6 && it.kind != 0) || shown >= 10) continue;
            char buf[96];
            snprintf(buf, sizeof buf, "%s   %.2f", it.name.c_str(), it.price);
            for (char& ch : buf) if (ch == '.') ch = ',';
            text(buf, TOWER, WHITE, W(sp.x + 0.1f, y, sp.z + 2.66f), nNE, 0.13f, 40);
            y -= 0.155f;
            shown++;
        }
    }
    // cijfers voor het statusscherm en de tafelbordjes (dynamisch samengesteld)
    for (int d = 0; d < 10; d++) atlas_.add(std::string(1, (char)('0' + d)), SCREEN_BG, WHITE, 48, true, 0.05f);
    for (int d = 0; d < 10; d++) atlas_.add(std::string(1, (char)('0' + d)), WHITE, FRAME, 48, true, 0.05f);
    atlas_.add("In bereiding", SCREEN_BG, Vec3(0.7f, 0.7f, 0.7f), 48, true, 0.2f);
    atlas_.add("Klaar", SCREEN_BG, YELLOW, 48, true, 0.2f);
    // ---- dienblad (lokaal: midden op tafelhoogte), zak, tafelbordje ----
    auto lbox = [](MeshBuilder& mb, float x0, float x1, float y0, float y1, float z0, float z1, Vec3 c) {
        mb.box(Vec3((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2), Vec3(x1 - x0, y1 - y0, z1 - z0), c, EX_PLAIN);
    };
    lbox(tr, -0.23f, 0.23f, 0, 0.02f, -0.17f, 0.17f, Vec3(0.45f, 0.12f, 0.08f));   // dienblad
    lbox(tr, -0.20f, 0.20f, 0.02f, 0.022f, -0.14f, 0.14f, Vec3(0.9f, 0.88f, 0.8f)); // papier
    lbox(tr, -0.16f, -0.02f, 0.022f, 0.09f, -0.10f, 0.04f, Vec3(0.88f, 0.84f, 0.72f));  // burgerdoos
    lbox(tr, 0.02f, 0.11f, 0.022f, 0.14f, -0.12f, -0.07f, RED);                     // friet
    for (int k = 0; k < 5; k++) lbox(tr, 0.03f + k * 0.016f, 0.04f + k * 0.016f, 0.13f, 0.19f, -0.11f, -0.08f, Vec3(0.95f, 0.78f, 0.3f));
    tr.tube(Vec3(0.12f, 0.022f, 0.07f), Vec3(0.12f, 0.19f, 0.07f), 0.042f, 10, WHITE, EX_PLAIN);  // beker
    goldenArches(tr, Vec3(0.12f, 0.09f, 0.113f), Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), 0.05f, 0.04f, YELLOW, EX_PLAIN, false);
    goldenArches(tr, Vec3(0.065f, 0.07f, -0.071f), Vec3(-1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, -1), 0.05f, 0.04f, YELLOW, EX_PLAIN, false);  // frietbakje
    lbox(tr, 0.08f, 0.16f, 0.19f, 0.2f, 0.03f, 0.11f, WHITE * 0.9f);
    tr.tube(Vec3(0.125f, 0.2f, 0.07f), Vec3(0.13f, 0.27f, 0.075f), 0.004f, 4, RED, EX_PLAIN);
    tray_ = tr.upload();
    lbox(bg, -0.13f, 0.13f, 0, 0.32f, -0.09f, 0.09f, Vec3(0.62f, 0.45f, 0.28f));   // papieren zak
    lbox(bg, -0.13f, 0.13f, 0.32f, 0.36f, -0.02f, 0.02f, Vec3(0.55f, 0.40f, 0.25f));
    for (int sd = -1; sd <= 1; sd += 2)
        goldenArches(bg, Vec3(0, 0.12f, sd * 0.092f), Vec3(-(float)sd, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, (float)sd), 0.14f, 0.1f, YELLOW, EX_PLAIN, false);
    bag_ = bg.upload();
    body_ = b.upload();
    glass_ = g.upload();
    signs_ = s.upload();
    atlasTex_ = atlas_.finish();
}

// ============================== lopen binnen ==============================
bool McDonalds::canBoardAt(int, float lx, float lz) const {
    float a = lz, bb = lx;
    return (a > CNT_A + 0.1f && a < A1 - 0.5f && bb > B0 + 0.4f && bb < B1 - 0.4f) || (a > VA0 + 0.35f && a < VA1 - 0.35f && bb >= B1 - 0.4f && bb < VB1);
}

bool McDonalds::walkable(int, float lx, float lz) const {
    float a = lz, bb = lx;
    bool in = (a > CNT_A + 0.15f && a < A1 - 0.55f && bb > B0 + 0.45f && bb < B1 - 0.45f) ||
              (a > VA0 + 0.4f && a < VA1 - 0.4f && bb >= B1 - 0.45f && bb < VB1 + 0.5f);
    if (!in) return false;
    for (const Box& k : blocks_)
        if (a > k.a0 - 0.2f && a < k.a1 + 0.2f && bb > k.b0 - 0.2f && bb < k.b1 + 0.2f) return false;
    return true;
}

bool McDonalds::inDoorway(int, float lz, int side) const { return side > 0 && lz > DOOR0 + 0.1f && lz < DOOR1 - 0.1f; }

void McDonalds::hotspots(std::vector<Hotspot>& out) const {
    for (size_t k = 0; k < kiosks_.size(); k++)
        out.push_back({Hotspot::DOOR, 0, 7.9f, 1.5f, kiosks_[k].x, 0.45f, (int)k, "E / klik: bestellen"});
    if (order_.stage == Order::PAID) {
        char buf[80];
        snprintf(buf, sizeof buf, "E / klik: tafelbordje %d pakken", order_.sign);
        out.push_back({Hotspot::DOOR, 0, rackB_, 1.1f, rackA_, 0.45f, 10, buf});
    }
    if (order_.stage == Order::READY) {
        char buf[80];
        snprintf(buf, sizeof buf, "E / klik: bestelling %d ophalen", order_.number);
        out.push_back({Hotspot::DOOR, 0, -5.2f, 1.15f, CNT_A - 0.3f, 0.6f, 11, buf});
    }
}

void McDonalds::activate(const Hotspot& h) {
    if (h.id >= 0 && h.id < 4) {
        if (order_.stage != Order::NONE && order_.stage != Order::CARRY && !(order_.stage == Order::SERVED && order_.food.empty())) {
            note("Je hebt al een bestelling lopen");
            return;
        }
        ui_ = UI();
        ui_.open = true;
        ui_.cart.assign(items_.size(), 0);
    } else if (h.id == 10 && order_.stage == Order::PAID) {
        order_.stage = Order::SIGN;
        char buf[120];
        snprintf(buf, sizeof buf, "Je hebt tafelbordje %d. Ga ergens zitten: je bestelling wordt aan tafel gebracht.", order_.sign);
        note(buf, 7);
    } else if (h.id == 11 && order_.stage == Order::READY) {
        order_.stage = Order::CARRY;
        order_.ready = 10;
        note("Je hebt je bestelling in een zak bij je. Eet smakelijk!", 7);
    }
}

void McDonalds::placeOrder(bool eatIn, bool drive) {
    int n = 0;
    float total = 0;
    for (size_t i = 0; i < ui_.cart.size(); i++) { n += ui_.cart[i]; total += ui_.cart[i] * items_[i].price; }
    float prep = std::min(75.0f, 20.0f + 4.0f * n);
    if (drive) {
        dtQty_ = ui_.cart;
        dtTotal_ = total;
        dtReady_ = prep;
        dt_ = DT_ORDERED;
        return;
    }
    order_ = Order();
    order_.qty = ui_.cart;
    order_.total = total;
    order_.number = nextNumber_;
    nextNumber_ += 1 + (int)(clock_ * 7) % 4;
    order_.ready = prep;
    if (eatIn) {
        order_.stage = Order::PAID;
        order_.sign = 3 + (order_.number * 37) % 57;
    } else {
        order_.stage = Order::TAKEAWAY;
    }
}

// route van de medewerker: van achter de toonbank via de klep en het middenpad naar de tafel (lokaal a, 0, b)
std::vector<Vec3> McDonalds::routeTo(int table) const {
    std::vector<Vec3> p;
    const Table& t = tables_[table];
    p.push_back(Vec3(-8.2f, 0, 1.0f));
    p.push_back(Vec3(-8.2f, 0, 4.1f));
    p.push_back(Vec3(CNT_A + 0.6f, 0, 4.1f));
    if (t.bar) {
        p.push_back(Vec3(t.a, 0, 4.1f));
        p.push_back(Vec3(t.a, 0, 6.0f));
    } else {
        p.push_back(Vec3(t.a + 1.15f, 0, 4.1f));
        p.push_back(Vec3(t.a + 1.15f, 0, t.b));
    }
    return p;
}

// ============================== tijdstap ==============================
void McDonalds::update(float dt, const Input& in, bool uiBlocked, bool playerIn, int playerSeat, Vec3 playerPos) {
    (void)playerPos;
    clock_ += dt;
    if (msgT_ > 0) msgT_ -= dt;
    if (ui_.open && ui_.step == 2) {
        ui_.doneT -= dt;
        if (ui_.doneT <= 0) ui_.open = false;
    }
    if (order_.ready > 0) order_.ready -= dt;
    if (dtReady_ > 0) dtReady_ -= dt;
    switch (order_.stage) {
        case Order::SIGN:
            if (playerIn && playerSeat >= 0 && playerSeat < (int)seats_.size()) {
                order_.table = seats_[playerSeat].table;
                order_.stage = Order::WAIT;
                note("Je tafelbordje staat op tafel. Je bestelling wordt zo gebracht.", 6);
            }
            break;
        case Order::WAIT:
            if (order_.ready <= 0 && !server_.active) {
                server_ = Walker();
                server_.active = true;
                server_.carrying = true;
                server_.path = routeTo(order_.table);
                server_.look = 3;
                order_.stage = Order::DELIVER;
            }
            break;
        case Order::TAKEAWAY:
            if (order_.ready <= 0) {
                order_.stage = Order::READY;
                char buf[96];
                snprintf(buf, sizeof buf, "Bestelling %d is klaar! Haal hem op bij de afhaalbalie.", order_.number);
                note(buf, 6);
            }
            break;
        case Order::CARRY:
            if (order_.ready <= 0) order_ = Order();
            break;
        default: break;
    }
    // medewerker met het dienblad
    if (server_.active) {
        Walker& w = server_;
        if (w.wait > 0) {
            w.wait -= dt;
            if (w.wait <= 0) {
                if (w.carrying) {
                    // dienblad neergezet, bordje mee terug
                    w.carrying = false;
                    order_.stage = Order::SERVED;
                    order_.food = splitFood(order_.qty);
                    note("Alsjeblieft, je bestelling! Eet smakelijk. (F = eten)", 7);
                    std::reverse(w.path.begin(), w.path.end());
                    w.s = 0;
                } else {
                    w.active = false;
                }
            }
        } else {
            float total = 0;
            for (size_t k = 1; k < w.path.size(); k++) total += length(w.path[k] - w.path[k - 1]);
            w.s += 1.25f * dt;
            w.phase = std::fmod(w.phase + 1.25f * dt / 1.35f, 1.0f);
            if (w.s >= total) {
                w.s = total;
                w.wait = w.carrying ? 1.6f : 0.01f;
                if (!w.carrying && w.path.size() && length(w.path.back() - Vec3(-8.2f, 0, 1.0f)) < 0.1f) w.wait = 0.01f;
            }
        }
        // positie langs het pad
        float d = w.s;
        Vec3 p = w.path.front(), dir(1, 0, 0);
        for (size_t k = 1; k < w.path.size(); k++) {
            Vec3 seg = w.path[k] - w.path[k - 1];
            float l = length(seg);
            if (l < 1e-4f) continue;
            dir = seg * (1.0f / l);
            if (d <= l) { p = w.path[k - 1] + dir * d; break; }
            d -= l;
            p = w.path[k];
        }
        w.pos = p;
        w.h = std::atan2(dir.x, dir.z);  // lokaal: richting in (a, b) -> hoek t.o.v. +a
        if (w.wait > 0 && w.carrying) {   // naar de tafel draaien
            const Table& t = tables_[std::max(0, order_.table)];
            w.h = std::atan2(t.a - p.x, t.b - p.z);
        }
    }
    // eten
    bool atTable = playerIn && playerSeat >= 0 && playerSeat < (int)seats_.size() && seats_[playerSeat].table == order_.table;
    if (order_.stage == Order::SERVED && atTable && !uiBlocked && in.pressed['F'] && !order_.food.empty()) {
        int it = order_.food.front();
        order_.food.erase(order_.food.begin());
        const char* say[] = {"Mmm, ", "Lekker: ", "Smullen: "};
        note(std::string(say[(int)clock_ % 3]) + items_[it].name + (order_.food.empty() ? " - alles op!" : ""), 4);
    }
    // weggegaan: dienblad wordt opgeruimd
    if (!playerIn && (order_.stage == Order::SERVED)) order_ = Order();
    if (!playerIn && (order_.stage == Order::SIGN || order_.stage == Order::PAID) && !isNear(playerPos, 60)) order_ = Order();
}

std::string McDonalds::prompt(bool seated) const {
    if (msgT_ > 0) return msg_;
    char buf[160];
    switch (order_.stage) {
        case Order::PAID: snprintf(buf, sizeof buf, "Pak tafelbordje %d uit het rek naast de bestelzuilen", order_.sign); return buf;
        case Order::SIGN: snprintf(buf, sizeof buf, "Ga ergens zitten met tafelbordje %d", order_.sign); return buf;
        case Order::WAIT: snprintf(buf, sizeof buf, "Bestelling %d wordt klaargemaakt en aan tafel gebracht...", order_.number); return buf;
        case Order::DELIVER: return "Je bestelling komt eraan";
        case Order::SERVED:
            if (seated && !order_.food.empty()) return "F: eten (" + items_[order_.food.front()].name + ")    E / klik: opstaan";
            return seated ? "E / klik: opstaan" : "";
        case Order::TAKEAWAY: snprintf(buf, sizeof buf, "Bestelling %d: wacht tot je nummer bij Klaar staat (scherm boven de afhaalbalie)", order_.number); return buf;
        case Order::READY: snprintf(buf, sizeof buf, "Bestelling %d is klaar: haal hem op bij de afhaalbalie", order_.number); return buf;
        default: break;
    }
    return seated ? "E / klik: opstaan" : "";
}

// ============================== tekenen ==============================
void McDonalds::drawOpaque(World& world, Vec3 cam) const {
    float d = std::hypot(cam.x - O_.x, cam.z - O_.z);
    if (d > world.drawDistance + 100) return;
    world.setMode(MODE_OBJECT);
    world.setModel(Mat4::identity());
    drawMesh(body_);
    auto onTable = [&](int table, float off) {
        const Table& t = tables_[table];
        Vec3 p = t.bar ? W(17.25f + off, 1.1f, 7.55f) : W(t.a + off, 0.76f, t.b);
        world.setModel(Mat4::pose(p.x, p.y, p.z, h_));
    };
    if (d < 120) {
        // dienbladen bij de gasten en bij de speler
        for (const Npc& g : guests_) {
            const Seat& s = seats_[g.seat];
            const Table& t = tables_[s.table];
            Vec3 p = t.bar ? W(s.s.lz, 1.1f, 7.5f) : W(s.s.lz, 0.76f, t.b + (s.s.lx - t.b) * 0.45f);
            world.setModel(Mat4::pose(p.x, p.y, p.z, h_ + s.s.facing));
            drawMesh(tray_);
        }
        if (order_.stage == Order::SERVED && order_.table >= 0) {
            onTable(order_.table, 0.2f);
            if (!order_.food.empty()) drawMesh(tray_);
            else drawMesh(bag_);
        }
        if (server_.active && server_.carrying) {
            Vec3 lp = server_.pos;
            float hh = server_.h;
            Vec3 p = W(lp.x + std::sin(hh) * 0.38f, 1.02f, lp.z + std::cos(hh) * 0.38f);
            world.setModel(Mat4::pose(p.x, p.y, p.z, h_ + PI / 2 - hh));
            drawMesh(tray_);
        }
        if (order_.stage == Order::READY) {
            Vec3 p = W(CNT_A - 0.35f, 1.08f, -5.2f);
            world.setModel(Mat4::pose(p.x, p.y, p.z, h_));
            drawMesh(bag_);
        }
    }
    if (bagTaxi_) {
        Vec3 p = bagTaxi_->carToWorld(0, -0.37f, 0.5f, -0.25f);
        world.setModel(Mat4::pose(p.x, p.y, p.z, bagTaxi_->carPose(0).h));
        drawMesh(bag_);
    }
    world.setModel(Mat4::identity());
    // teksten, het statusscherm en tafelbordjes (cijfers dynamisch)
    world.bindSignTexture(atlasTex_);
    drawMesh(signs_);
    if (d < 80) {
        MeshBuilder dyn;
        SignAtlas& at = const_cast<SignAtlas&>(atlas_);
        auto num = [&](int n, Vec3 c, Vec3 right, float hgt, bool dark) {
            std::string str = std::to_string(n);
            float w = 0;
            std::vector<SignRect> rs;
            for (char ch : str) { rs.push_back(at.add(std::string(1, ch), dark ? SCREEN_BG : WHITE, dark ? WHITE : FRAME, 48, true, 0.05f)); w += rs.back().aspect * hgt; }
            float x = -w / 2;
            for (const SignRect& r : rs) {
                float cw = r.aspect * hgt;
                SignAtlas::quad(dyn, r, c + right * (x + cw / 2), right, hgt, false);
                x += cw;
            }
        };
        Vec3 A(std::sin(h_), 0, std::cos(h_)), Bv(std::cos(h_), 0, -std::sin(h_));
        Vec3 rightIn(A.z, 0, -A.x);  // tekst leesbaar vanuit het restaurant (bord kijkt naar +a)
        // statusscherm boven de afhaalbalie: In bereiding | Klaar
        SignRect prep = at.add("In bereiding", SCREEN_BG, Vec3(0.7f, 0.7f, 0.7f), 48, true, 0.2f);
        SignRect done = at.add("Klaar", SCREEN_BG, YELLOW, 48, true, 0.2f);
        Vec3 sc = W(CNT_A - 0.83f, 2.8f, -4.85f);
        SignAtlas::quad(dyn, prep, sc + rightIn * -0.6f, rightIn, 0.1f, false);
        SignAtlas::quad(dyn, done, sc + rightIn * 0.6f, rightIn, 0.1f, false);
        int base = nextNumber_ - 9;
        int k1 = 0, k2 = 0;
        for (int n = base; n < nextNumber_; n += 2) {
            bool ready = n % 3 == 0;
            if (n == order_.number && (order_.stage == Order::TAKEAWAY)) ready = false;
            Vec3 c = sc + rightIn * (ready ? 0.6f : -0.6f) + Vec3(0, -0.16f - 0.13f * (ready ? k2++ : k1++), 0);
            num(n, c, rightIn, 0.11f, true);
        }
        if (order_.stage == Order::TAKEAWAY) num(order_.number, sc + rightIn * -0.6f + Vec3(0, -0.16f - 0.13f * k1, 0), rightIn, 0.11f, true);
        if (order_.stage == Order::READY) num(order_.number, sc + rightIn * 0.6f + Vec3(0, -0.16f - 0.13f * k2, 0), rightIn, 0.11f, true);
        // tafelbordje op de tafel van de speler
        if ((order_.stage == Order::WAIT || order_.stage == Order::DELIVER) && order_.table >= 0) {
            const Table& t = tables_[order_.table];
            Vec3 c = t.bar ? W(17.25f, 1.2f, 7.55f) : W(t.a - 0.3f, 0.84f, t.b);
            num(order_.sign, c + A * 0.012f, Vec3(A.z, 0, -A.x), 0.1f, false);
            num(order_.sign, c - A * 0.012f, Vec3(-A.z, 0, A.x), 0.1f, false);
        }
        (void)Bv;
        if (!dyn.v.empty()) {
            Mesh m = dyn.upload();
            drawMesh(m);
            destroyMesh(m);
        }
    }
    world.bindSignTexture(0);
    // het tafelbordje zelf (geel standaardje)
    if ((order_.stage == Order::WAIT || order_.stage == Order::DELIVER) && order_.table >= 0) {
        static Mesh stand;
        if (!stand.count) {
            MeshBuilder mb;
            mb.box(Vec3(0, 0.08f, 0), Vec3(0.13f, 0.16f, 0.02f), YELLOW, EX_PLAIN);
            mb.box(Vec3(0, 0.005f, 0), Vec3(0.1f, 0.01f, 0.08f), FRAME, EX_PLAIN);
            stand = mb.upload();
        }
        onTable(order_.table, -0.3f);
        drawMesh(stand);
        world.setModel(Mat4::identity());
    }
}

void McDonalds::drawGlass(World& world, Vec3 cam) const {
    if (std::hypot(cam.x - O_.x, cam.z - O_.z) > world.drawDistance + 100) return;
    world.setModel(Mat4::identity());
    drawMesh(glass_);
}

void McDonalds::collectPeople(std::vector<PersonDraw>& out, Vec3 cam, int lookCount) const {
    if (std::hypot(cam.x - O_.x, cam.z - O_.z) > 150) return;
    auto look = [&](int l) { return lookCount > 0 ? l % lookCount : 0; };
    for (const Npc& n : staff_) {
        PersonDraw pd;
        pd.look = look(n.look);
        pd.pos = W(n.a, FLOOR, n.b);
        pd.h = h_ + n.h;
        pd.interior = true;
        pd.anim.kind = ANIM_IDLE;
        pd.anim.variant = n.look % 3;
        pd.anim.t = n.look * 1.7f;
        out.push_back(pd);
    }
    for (const Npc& g : guests_) {
        const SeatInfo& si = seats_[g.seat].s;
        PersonDraw pd;
        pd.look = look(g.look);
        pd.pos = W(si.lz - std::cos(si.facing) * 0.10f, si.top + 0.09f, si.lx - std::sin(si.facing) * 0.10f);
        pd.h = h_ + si.facing;
        pd.sitting = true;
        pd.interior = true;
        pd.anim.kind = (g.look % 4 == 1) ? ANIM_SIT_PHONE : ANIM_SIT;
        pd.anim.t = g.look * 2.3f;
        pd.anim.headPitch = 0.25f;
        out.push_back(pd);
    }
    if (server_.active) {
        PersonDraw pd;
        pd.look = look(server_.look);
        pd.pos = W(server_.pos.x, FLOOR, server_.pos.z);
        pd.h = h_ + PI / 2 - server_.h;
        pd.interior = true;
        if (server_.wait <= 0) {
            pd.anim.kind = ANIM_WALK;
            pd.anim.speed = 1.25f;
            pd.anim.phase = server_.phase;
        }
        out.push_back(pd);
    }
}

// ============================== bestelscherm ==============================
void McDonalds::drawUI(TextRenderer& t, int w, int h, float sc, const Input& in) {
    if (!ui_.open) return;
    float W0 = std::min(w * 0.9f, 1000 * sc), H0 = std::min(h * 0.9f, 660 * sc);
    float x0 = (w - W0) / 2, y0 = (h - H0) / 2;
    bool click = in.lClick;
    float mx = in.mouseX, my = in.mouseY;
    auto hit = [&](float x, float y, float bw, float bh) { return mx >= x && mx <= x + bw && my >= y && my <= y + bh; };
    auto button = [&](float x, float y, float bw, float bh, const std::string& label, Color4 bg, Color4 fg, float fs) {
        bool over = hit(x, y, bw, bh);
        Color4 c = bg;
        if (over) { c.r = std::min(1.0f, c.r + 0.08f); c.g = std::min(1.0f, c.g + 0.08f); c.b = std::min(1.0f, c.b + 0.08f); }
        t.rect(x, y, bw, bh, c);
        float tw = t.measure(label, fs);
        t.text(x + (bw - tw) / 2, y + (bh - fs * 1.2f) / 2, label, fs, fg);
        return over && click;
    };
    const Color4 BG{0.97f, 0.96f, 0.94f, 0.98f}, DARK{0.15f, 0.15f, 0.16f, 1}, YEL{1.0f, 0.78f, 0.1f, 1}, REDC{0.80f, 0.10f, 0.08f, 1},
                 WH{1, 1, 1, 1}, GRY{0.85f, 0.85f, 0.83f, 1}, MUTE{0.45f, 0.45f, 0.45f, 1};
    t.rect(x0 - 6 * sc, y0 - 6 * sc, W0 + 12 * sc, H0 + 12 * sc, {0, 0, 0, 0.55f});
    t.rect(x0, y0, W0, H0, BG);
    t.rect(x0, y0, W0, 54 * sc, REDC);
    t.text(x0 + 18 * sc, y0 + 4 * sc, "M", 40 * sc, YEL);
    t.text(x0 + 62 * sc, y0 + 12 * sc, ui_.drive ? "McDrive - bestellen" : "McDonald's - bestellen", 26 * sc, WH);
    if (button(x0 + W0 - 150 * sc, y0 + 10 * sc, 136 * sc, 34 * sc, "Annuleren", DARK, WH, 18 * sc)) { ui_.open = false; return; }
    auto money = [](float v) { char b[32]; snprintf(b, sizeof b, "EUR %.2f", v); for (char* p = b; *p; p++) if (*p == '.') *p = ','; return std::string(b); };
    if (ui_.step == 0) {
        t.text(x0 + 40 * sc, y0 + 100 * sc, "Waar eet je vandaag?", 30 * sc, DARK);
        if (button(x0 + 40 * sc, y0 + 170 * sc, W0 / 2 - 60 * sc, 260 * sc, "Hier opeten", YEL, DARK, 32 * sc)) { ui_.step = 1; ui_.drive = false; ui_.doneT = 1; }
        if (button(x0 + W0 / 2 + 20 * sc, y0 + 170 * sc, W0 / 2 - 60 * sc, 260 * sc, "Meenemen", GRY, DARK, 32 * sc)) { ui_.step = 1; ui_.doneT = 0; }
        t.text(x0 + 40 * sc, y0 + H0 - 50 * sc, "Klik op een keuze. Esc = annuleren.", 18 * sc, MUTE);
        return;
    }
    if (ui_.step == 2) {
        t.text(x0 + 40 * sc, y0 + 110 * sc, "Bedankt! Je hebt betaald.", 32 * sc, DARK);
        char buf[200];
        if (ui_.drive) snprintf(buf, sizeof buf, "Rij door naar het eerste loket om te betalen (%s).", money(dtTotal_).c_str());
        else if (order_.stage == Order::PAID) snprintf(buf, sizeof buf, "Bestelnummer %d. Neem tafelbordje %d uit het rek naast de zuilen en ga zitten.", order_.number, order_.sign);
        else snprintf(buf, sizeof buf, "Bestelnummer %d. Je nummer verschijnt bij Klaar op het scherm boven de afhaalbalie.", order_.number);
        t.text(x0 + 40 * sc, y0 + 170 * sc, buf, 20 * sc, DARK);
        if (button(x0 + W0 / 2 - 100 * sc, y0 + 260 * sc, 200 * sc, 56 * sc, "Sluiten", YEL, DARK, 22 * sc)) ui_.open = false;
        return;
    }
    // ---- stap 1: menu ----
    float cx = x0 + 14 * sc, cy = y0 + 70 * sc;
    for (int c = 0; c < (int)cats_.size(); c++) {
        bool sel = c == ui_.cat;
        if (button(cx, cy + c * 58 * sc, 170 * sc, 50 * sc, cats_[c], sel ? YEL : GRY, DARK, 18 * sc)) ui_.cat = c;
    }
    // artikelen van de categorie (tegels)
    float gx = x0 + 200 * sc, gy = y0 + 70 * sc, tw = 250 * sc, th = 78 * sc;
    int idx = 0;
    for (size_t i = 0; i < items_.size(); i++) {
        if (items_[i].cat != cats_[ui_.cat]) continue;
        float x = gx + (idx % 2) * (tw + 12 * sc), y = gy + (idx / 2) * (th + 10 * sc);
        idx++;
        t.rect(x, y, tw, th, WH);
        t.rect(x, y, 6 * sc, th, items_[i].kind == 6 ? REDC : YEL);
        t.text(x + 14 * sc, y + 8 * sc, items_[i].name, 17 * sc, DARK);
        t.text(x + 14 * sc, y + 34 * sc, money(items_[i].price), 16 * sc, MUTE);
        float bx = x + tw - 120 * sc, by = y + th - 40 * sc;
        if (button(bx, by, 34 * sc, 30 * sc, "-", GRY, DARK, 20 * sc) && ui_.cart[i] > 0) ui_.cart[i]--;
        std::string q = std::to_string(ui_.cart[i]);
        t.text(bx + 48 * sc - t.measure(q, 18 * sc) / 2, by + 4 * sc, q, 18 * sc, DARK);
        if (button(bx + 64 * sc, by, 34 * sc, 30 * sc, "+", YEL, DARK, 20 * sc) && ui_.cart[i] < 9) ui_.cart[i]++;
    }
    // winkelmand
    float kx = x0 + W0 - 240 * sc, ky = y0 + 70 * sc;
    t.rect(kx, ky, 226 * sc, H0 - 84 * sc, WH);
    t.text(kx + 12 * sc, ky + 8 * sc, ui_.drive ? "Jouw bestelling" : (ui_.doneT > 0 ? "Hier opeten" : "Meenemen"), 18 * sc, DARK);
    float total = 0;
    float ly = ky + 40 * sc;
    for (size_t i = 0; i < items_.size(); i++) {
        if (!ui_.cart[i]) continue;
        total += ui_.cart[i] * items_[i].price;
        if (ly < ky + H0 - 200 * sc) {
            std::string l = std::to_string(ui_.cart[i]) + "x " + items_[i].name;
            if (l.size() > 26) l = l.substr(0, 25) + ".";
            t.text(kx + 12 * sc, ly, l, 14 * sc, DARK);
            ly += 20 * sc;
        }
    }
    t.text(kx + 12 * sc, ky + H0 - 190 * sc, "Totaal", 18 * sc, MUTE);
    t.text(kx + 12 * sc, ky + H0 - 166 * sc, money(total), 26 * sc, DARK);
    bool can = total > 0;
    if (button(kx + 10 * sc, ky + H0 - 130 * sc, 206 * sc, 52 * sc, ui_.drive ? "Bestellen" : "Afrekenen (pin)", can ? REDC : GRY, WH, 20 * sc) && can) {
        placeOrder(ui_.doneT > 0, ui_.drive);
        ui_.step = 2;
        ui_.doneT = 12;
    }
}

// ============================== drive-thru ==============================
std::string McDonalds::driveThru(Taxi* taxi, const Input& in, float dt) {
    (void)dt;
    if (!taxi || !isNear(Vec3(taxi->carPose(0).x, 0, taxi->carPose(0).z), 80)) return "";
    Vec3 drv = taxi->carToWorld(0, 0.37f, 1.1f, -0.3f);
    float lx, lz;
    worldToCar(0, drv, lx, lz);
    Vec3 p(lz, 0, lx);  // lokaal (a, 0, b)
    bool still = std::fabs(taxi->speed()) < 1.0f;
    auto at = [&](Vec3 q, float r) { return std::hypot(p.x - q.x, p.z - q.z) < r; };
    char buf[160];
    auto money = [](float v) { char b[32]; snprintf(b, sizeof b, "EUR %.2f", v); for (char* c = b; *c; c++) if (*c == '.') *c = ','; return std::string(b); };
    bool atSpeaker = at(speaker_[0], 3.2f) || at(speaker_[1], 3.2f);
    if ((dt_ == DT_NONE || dt_ == DT_DONE) && atSpeaker) {
        if (!still) return "McDrive: stop bij de bestelpaal";
        if (in.pressed['B']) {
            ui_ = UI();
            ui_.open = true;
            ui_.drive = true;
            ui_.step = 1;
            ui_.cart.assign(items_.size(), 0);
            if (dt_ == DT_DONE) bagTaxi_ = nullptr;
            return "";
        }
        return "Goedendag, wat mag het zijn?   B: bestellen bij de McDrive";
    }
    if (dt_ == DT_ORDERED) {
        if (at(payWin_, 3.0f) && still) {
            dt_ = DT_PAID;
            snprintf(buf, sizeof buf, "Betaald: %s (pin). Rij door naar het volgende loket.", money(dtTotal_).c_str());
            note(buf, 5);
        }
        if (msgT_ > 0) return msg_;
        return "Rij door naar het eerste loket om te betalen";
    }
    if (dt_ == DT_PAID) {
        if (at(pickWin_, 3.0f) && still) {
            if (dtReady_ > 0) {
                snprintf(buf, sizeof buf, "Je bestelling wordt klaargemaakt... (nog %d s)", (int)std::ceil(dtReady_));
                return buf;
            }
            if (in.pressed['B']) {
                dt_ = DT_DONE;
                bagTaxi_ = taxi;
                note("Alsjeblieft, je bestelling ligt naast je. Eet smakelijk en tot ziens!", 6);
                return msg_;
            }
            return "Je bestelling is klaar!   B: bestelling aannemen";
        }
        if (msgT_ > 0) return msg_;
        return "Rij door naar het afhaalloket";
    }
    if (msgT_ > 0 && dt_ == DT_DONE && isNear(drv, 60)) return msg_;
    return "";
}

// ============================== test ==============================
void McDonalds::testOrder(const std::vector<std::string>& names, int mode) {
    ui_ = UI();
    ui_.cart.assign(items_.size(), 0);
    for (const std::string& n : names)
        for (size_t i = 0; i < items_.size(); i++)
            if (items_[i].name == n) ui_.cart[i]++;
    placeOrder(mode == 0, mode == 2);
}

std::string McDonalds::stageName() const {
    static const char* n[] = {"NONE", "PAID", "SIGN", "WAIT", "DELIVER", "SERVED", "TAKEAWAY", "READY", "CARRY"};
    static const char* d[] = {"DT_NONE", "DT_ORDERED", "DT_PAID", "DT_DONE"};
    return std::string(n[order_.stage]) + " " + d[dt_] + " eten:" + std::to_string(order_.food.size());
}
