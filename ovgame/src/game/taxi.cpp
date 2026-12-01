#include "taxi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include "../engine/meshbuilder.h"
#include "bus.h"
#include "roads.h"

const RoadDressing* Taxi::decks = nullptr;

namespace {
const Vec3 PAINT(0.035f, 0.036f, 0.040f);  // zwart
const Vec3 TRIM(0.012f, 0.012f, 0.014f);
const Vec3 GLASS(0.16f, 0.19f, 0.21f);
const Vec3 TINT(0.05f, 0.06f, 0.07f);
const Vec3 TYRE(0.025f, 0.025f, 0.025f);
const Vec3 RIM(0.38f, 0.39f, 0.41f);
const Vec3 HEAD(1.0f, 1.0f, 0.95f);
const Vec3 TAIL(0.85f, 0.05f, 0.03f);
const Vec3 PLATE(0.10f, 0.26f, 0.78f);     // blauw taxikenteken
const Vec3 SIGN(1.0f, 0.82f, 0.12f);       // daklicht TAXI
const Vec3 INT_DARK(0.09f, 0.09f, 0.10f);
const Vec3 INT_SEAT(0.13f, 0.12f, 0.12f);
const Vec3 INT_LINER(0.62f, 0.61f, 0.58f);

// carrosserie (onderkant) als doorsneden langs z: hoogte bovenkant (gordellijn/motorkap/kofferdeksel), halve breedte, onderkant
struct LowSec { float z, top, hw, bot; };
const LowSec LOW[] = {
    {2.45f, 0.62f, 0.78f, 0.28f}, {2.36f, 0.76f, 0.87f, 0.22f}, {2.15f, 0.85f, 0.91f, 0.19f}, {1.60f, 0.92f, 0.92f, 0.18f},
    {0.95f, 0.99f, 0.92f, 0.18f}, {-1.80f, 1.03f, 0.92f, 0.18f}, {-2.20f, 1.01f, 0.91f, 0.19f}, {-2.40f, 0.90f, 0.86f, 0.22f},
    {-2.45f, 0.62f, 0.80f, 0.30f},
};
const int NLOW = sizeof(LOW) / sizeof(LOW[0]);
float beltAt(float z) {
    for (int k = 0; k + 1 < NLOW; k++)
        if (z <= LOW[k].z && z >= LOW[k + 1].z) {
            float t = (LOW[k].z - z) / (LOW[k].z - LOW[k + 1].z);
            return LOW[k].top + (LOW[k + 1].top - LOW[k].top) * t;
        }
    return 1.0f;
}
// cabine: doorsneden (z, dakhoogte, halve dakbreedte)
struct CabSec { float z, roof, hw; };
const CabSec CAB[] = {{0.95f, 1.01f, 0.84f}, {0.08f, 1.47f, 0.70f}, {-1.02f, 1.47f, 0.70f}, {-1.80f, 1.04f, 0.84f}};
const float BELT_HW = 0.86f;
}  // namespace

// ============================== model ==============================
void TaxiFleet::buildModel() {
    MeshBuilder b, g, w, s;
    // ---- carrosserie: ring van 6 punten per doorsnede ----
    auto ring = [](const LowSec& L, Vec3* p) {
        p[0] = {L.hw, L.bot, L.z};
        p[1] = {L.hw, L.top - 0.12f, L.z};
        p[2] = {L.hw - 0.07f, L.top, L.z};
        p[3] = {-(L.hw - 0.07f), L.top, L.z};
        p[4] = {-L.hw, L.top - 0.12f, L.z};
        p[5] = {-L.hw, L.bot, L.z};
    };
    for (int k = 0; k + 1 < NLOW; k++) {
        Vec3 a[6], c[6];
        ring(LOW[k], a);
        ring(LOW[k + 1], c);
        for (int e = 0; e < 6; e++) {
            int f = (e + 1) % 6;
            Vec3 n = normalize(cross(c[e] - a[e], a[f] - a[e]));
            if (e == 5) n = Vec3(0, -1, 0);
            b.quad(a[e], c[e], c[f], a[f], n, e == 5 ? TRIM : PAINT, MAT_PAINT);
        }
    }
    // kopse kanten
    for (int end = 0; end < 2; end++) {
        Vec3 p[6];
        ring(LOW[end ? NLOW - 1 : 0], p);
        Vec3 n(0, 0, end ? -1.0f : 1.0f);
        b.quad(p[0], p[1], p[4], p[5], n, PAINT, MAT_PAINT);
        b.quad(p[1], p[2], p[3], p[4], n, PAINT, MAT_PAINT);
    }
    // ---- cabine: zijruiten, voorruit, dak, achterruit ----
    const int NC = sizeof(CAB) / sizeof(CAB[0]);
    for (int k = 0; k + 1 < NC; k++) {
        const CabSec &A = CAB[k], &C = CAB[k + 1];
        float ba = beltAt(A.z), bc = beltAt(C.z);
        for (int side = -1; side <= 1; side += 2) {
            Vec3 p0(side * BELT_HW, ba, A.z), p1(side * BELT_HW, bc, C.z), p2(side * C.hw, C.roof, C.z), p3(side * A.hw, A.roof, A.z);
            Vec3 n = normalize(Vec3(side * 0.8f, 0.5f, 0));
            g.quad(p0, p1, p2, p3, n, k == NC - 2 ? TINT : GLASS, EX_GLASS);
        }
        Vec3 l0(A.hw, A.roof, A.z), r0(-A.hw, A.roof, A.z), l1(C.hw, C.roof, C.z), r1(-C.hw, C.roof, C.z);
        Vec3 n = normalize(cross(r0 - l0, l1 - l0));
        if (n.y < 0) n = n * -1.0f;
        if (k == 1) {
            b.quad(l0, l1, r1, r0, n, PAINT, MAT_PAINT);
            b.quad(l0 + Vec3(0, -0.04f, 0), l1 + Vec3(0, -0.04f, 0), r1 + Vec3(0, -0.04f, 0), r0 + Vec3(0, -0.04f, 0), {0, -1, 0}, INT_LINER, MAT_INTERIOR);
        } else {
            g.quad(l0, l1, r1, r0, n, GLASS, EX_GLASS);
        }
    }
    // stijlen (A, B, C) en dakranden
    auto bar = [&](Vec3 p, Vec3 q, float r, Vec3 col) { b.tube(p, q, r, 6, col, MAT_PAINT); };
    for (int side = -1; side <= 1; side += 2) {
        float sx = (float)side;
        bar({sx * BELT_HW, beltAt(0.95f), 0.95f}, {sx * 0.70f, 1.47f, 0.08f}, 0.045f, PAINT);
        bar({sx * 0.70f, 1.47f, 0.08f}, {sx * 0.70f, 1.47f, -1.02f}, 0.04f, PAINT);
        bar({sx * 0.70f, 1.47f, -1.02f}, {sx * BELT_HW, beltAt(-1.80f), -1.80f}, 0.07f, PAINT);
        b.box({sx * 0.79f, 1.24f, -0.45f}, {0.07f, 0.48f, 0.12f}, TRIM, MAT_PAINT);   // B-stijl
        b.box({sx * 0.89f, beltAt(-0.4f) + 0.005f, -0.4f}, {0.07f, 0.02f, 2.7f}, TRIM, MAT_PAINT);  // raamlijst
        // spiegels
        b.box({sx * 1.00f, 1.05f, 0.78f}, {0.18f, 0.11f, 0.05f}, PAINT, MAT_PAINT);
        b.box({sx * 0.93f, 1.03f, 0.80f}, {0.10f, 0.04f, 0.04f}, PAINT, MAT_PAINT);
        // portiergrepen
        for (float z : {0.15f, -1.0f}) b.box({sx * 0.925f, 0.88f, z}, {0.02f, 0.03f, 0.16f}, RIM * 0.8f, MAT_METAL);
        // deurnaden
        for (float z : {0.93f, -0.45f, -1.72f}) b.box({sx * 0.922f, 0.58f, z}, {0.006f, 0.70f, 0.008f}, TRIM, MAT_PAINT);
    }
    // wielen met wielkasten
    for (float az : {1.45f, -1.40f})
        for (int side = -1; side <= 1; side += 2) {
            b.cylX({side * 0.80f, 0.33f, az}, 0.33f, 0.23f, 22, TYRE, MAT_RUBBER, RIM, 0.21f, MAT_METAL);
            b.box({side * 0.80f, 0.55f, az}, {0.26f, 0.12f, 0.80f}, TRIM, MAT_RUBBER);
        }
    // lampen, grille, kentekens, daklicht
    for (int side = -1; side <= 1; side += 2) {
        b.box({side * 0.60f, 0.72f, 2.40f}, {0.36f, 0.09f, 0.08f}, HEAD, MAT_LIGHT);
        b.box({side * 0.66f, 0.88f, -2.40f}, {0.30f, 0.10f, 0.08f}, TAIL, MAT_LIGHT);
    }
    b.box({0, 0.52f, 2.455f}, {0.72f, 0.16f, 0.03f}, TRIM, MAT_PAINT);
    b.box({0, 0.36f, 2.47f}, {0.52f, 0.11f, 0.02f}, PLATE, MAT_PAINT);
    b.box({0, 0.62f, -2.47f}, {0.52f, 0.11f, 0.02f}, PLATE, MAT_PAINT);
    b.box({0, 1.55f, -0.45f}, {0.60f, 0.15f, 0.17f}, SIGN, MAT_LIGHT);
    b.box({0, 1.48f, -0.45f}, {0.64f, 0.03f, 0.20f}, TRIM, MAT_PAINT);
    // ---- interieur ----
    b.box({0, 0.30f, -0.45f}, {1.72f, 0.04f, 2.70f}, INT_DARK, MAT_INTERIOR);                       // vloer
    b.box({0, 0.86f, 0.78f}, {1.74f, 0.24f, 0.42f}, INT_DARK, MAT_INTERIOR);                        // dashboard
    b.box({0, 0.99f, 0.86f}, {1.70f, 0.03f, 0.30f}, INT_DARK * 1.2f, MAT_INTERIOR);
    b.box({0.37f, 1.00f, 0.60f}, {0.34f, 0.08f, 0.06f}, Vec3(0.02f, 0.02f, 0.02f), MAT_INTERIOR);     // instrumenten
    b.box({0.37f, 1.00f, 0.575f}, {0.28f, 0.05f, 0.01f}, Vec3(0.15f, 0.35f, 0.55f), MAT_LIGHT);
    b.box({0, 0.92f, 0.58f}, {0.24f, 0.14f, 0.02f}, Vec3(0.10f, 0.18f, 0.25f), MAT_LIGHT);           // middenscherm
    b.box({0, 0.55f, 0.15f}, {0.26f, 0.32f, 0.80f}, INT_DARK, MAT_INTERIOR);                        // middenconsole
    for (int side = -1; side <= 1; side += 2) {
        float x = side * 0.37f;
        b.box({x, 0.50f, -0.32f}, {0.50f, 0.14f, 0.52f}, INT_SEAT, MAT_INTERIOR);
        b.box({x, 0.86f, -0.62f}, {0.50f, 0.62f, 0.12f}, INT_SEAT, MAT_INTERIOR);
        b.box({x, 1.26f, -0.64f}, {0.26f, 0.18f, 0.10f}, INT_SEAT, MAT_INTERIOR);
        b.box({side * 0.86f, 0.70f, -0.40f}, {0.04f, 0.62f, 2.60f}, INT_DARK * 1.3f, MAT_INTERIOR);  // portierpanelen
    }
    b.box({0, 0.50f, -1.28f}, {1.48f, 0.14f, 0.50f}, INT_SEAT, MAT_INTERIOR);                      // achterbank
    b.box({0, 0.84f, -1.58f}, {1.48f, 0.58f, 0.12f}, INT_SEAT, MAT_INTERIOR);
    b.box({0, 1.06f, -1.95f}, {1.60f, 0.03f, 0.40f}, INT_DARK, MAT_INTERIOR);                       // hoedenplank
    b.tube({0.37f, 0.80f, 0.60f}, {0.37f, 0.90f, 0.20f}, 0.035f, 6, INT_DARK, MAT_INTERIOR);       // stuurkolom
    body_ = b.upload();
    glass_ = g.upload();
    // ---- stuur (draait mee), midden in de oorsprong, in het xy-vlak ----
    const float R = 0.19f;
    for (int k = 0; k < 24; k++) {
        float a0 = 2 * PI * k / 24, a1 = 2 * PI * (k + 1) / 24;
        s.tube({R * std::cos(a0), R * std::sin(a0), 0}, {R * std::cos(a1), R * std::sin(a1), 0}, 0.018f, 6, INT_DARK, MAT_INTERIOR);
    }
    s.tube({-R, 0, 0}, {R, 0, 0}, 0.014f, 5, INT_DARK, MAT_INTERIOR);
    s.tube({0, 0, 0}, {0, -R, 0}, 0.014f, 5, INT_DARK, MAT_INTERIOR);
    s.box({0, 0, 0.02f}, {0.11f, 0.09f, 0.05f}, INT_DARK * 1.4f, MAT_INTERIOR);
    steering_ = s.upload();
    (void)w;
}

// ============================== rijden ==============================
void Taxi::setDriver(bool on) {
    driver_ = on;
    ctl_ = DriveControls();
    reverseHold_ = 0;
}

bool Taxi::entryPoint(Vec3& p) const {
    if (driver_) return false;
    p = carToWorld(0, HW + 0.02f, 0.95f, -0.1f);
    return true;
}

bool Taxi::exitPoint(Vec3& p) const {
    if (std::fabs(v_) > 1.0f) return false;  // eerst stoppen
    p = carToWorld(0, HW + 0.55f, 0, -0.3f);
    p.y = world_->heightAt(p.x, p.z);
    return true;
}

void Taxi::computePose() {
    Vec3 d(std::sin(h_), 0, std::cos(h_));
    Vec3 f = rear_ + d * WB;
    float prevY = pose_.y;
    bool first = pose_.x == 0 && pose_.z == 0;
    auto ground = [&](Vec3 p) {
        float g = world_->heightAt(p.x, p.z);
        if (decks) {  // brugdek (alleen als de taxi al op die hoogte rijdt, niet eronderdoor)
            float dk = decks->deckAt(p.x, p.z, first ? g : prevY, 1.5f);
            if (dk > -1e8f) g = std::max(g, dk);
        }
        return g;
    };
    rear_.y = ground(rear_);
    f.y = ground(f);
    Vec3 c = rear_ + d * 1.40f;
    pose_ = {c.x, (rear_.y + f.y) / 2, c.z, h_};
}

void Taxi::update(float dt) {
    DriveControls c = driver_ ? ctl_ : DriveControls();
    if (!driver_) c.brake = 1;
    float va = std::fabs(v_);
    float maxSteer = 0.58f / (1.0f + va * va / 110.0f);
    float target = clampf(c.steer, -1, 1) * maxSteer;
    float rate = (std::fabs(target) < std::fabs(steer_) ? 2.2f : 1.4f) * dt;
    steer_ += clampf(target - steer_, -rate, rate);
    const float VMAX = 130 / 3.6f, VREV = 15 / 3.6f;
    bool rev = false;
    if (c.brake > 0 && v_ <= 0.05f && driver_) {
        reverseHold_ += dt;
        rev = reverseHold_ > 0.4f;
    } else if (c.brake <= 0) {
        reverseHold_ = 0;
    }
    if (rev) v_ = std::max(-VREV, v_ - 2.2f * dt);
    else if (c.brake > 0) v_ = v_ > 0 ? std::max(0.0f, v_ - 8.0f * dt) : std::min(0.0f, v_ + 8.0f * dt);
    else if (c.throttle > 0) v_ = v_ < -0.05f ? std::min(0.0f, v_ + 6.0f * dt) : std::min(VMAX, v_ + 3.4f * c.throttle * (1.0f - 0.85f * v_ / VMAX) * dt);
    else v_ = v_ > 0 ? std::max(0.0f, v_ - (0.35f + 0.0006f * v_ * v_) * dt) : std::min(0.0f, v_ + 0.5f * dt);
    float ds = v_ * dt;
    if (std::fabs(ds) < 1e-6f) return;
    float k = std::tan(steer_) / WB;
    float hm = h_ + 0.5f * ds * k;
    rear_ = rear_ + Vec3(std::sin(hm), 0, std::cos(hm)) * ds;
    h_ = wrapAngle(h_ + ds * k);
    computePose();
}

// ============================== vloot ==============================
void TaxiFleet::build(const World& world, const std::string& dataDir) {
    buildModel();
    taxis_.clear();
    auto place = [&](Vec3 p, Vec3 d) {
        for (const auto& t : taxis_)
            if (std::hypot(t->pose_.x - p.x, t->pose_.z - p.z) < 4.5f) return;
        auto t = std::make_unique<Taxi>();
        t->world_ = &world;
        t->h_ = std::atan2(d.x, d.z);
        t->rear_ = p - d * 1.40f;
        t->computePose();
        taxis_.push_back(std::move(t));
    };
    // rijen uit tools/taxi_stands.py: x0 z0 x1 z1 aantal (rijrichting van 0 naar 1)
    std::ifstream in(dataDir + "/bus/taxi.txt");
    std::string line;
    int rows = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        float x0, z0, x1, z1;
        int n = 0;
        if (!(ls >> x0 >> z0 >> x1 >> z1 >> n) || n < 1) continue;
        Vec3 a(x0, 0, z0), b(x1, 0, z1);
        float L = std::hypot(b.x - a.x, b.z - a.z);
        Vec3 d = L > 0.1f ? (b - a) * (1.0f / L) : Vec3(0, 0, 1);
        for (int k = 0; k < n; k++) place(n == 1 ? (a + b) * 0.5f : a + (b - a) * ((float)k / (n - 1)), d);
        rows++;
    }
    printf("Taxi's: %zu op %d standplaatsen\n", taxis_.size(), rows);
}

void TaxiFleet::update(float dt) {
    for (auto& t : taxis_)
        if (t->driver_ || std::fabs(t->v_) > 0.001f) t->update(dt);
}

std::vector<Taxi*> TaxiFleet::taxis() {
    std::vector<Taxi*> v;
    for (auto& t : taxis_) v.push_back(t.get());
    return v;
}

Taxi* TaxiFleet::find(const Vehicle* v) const {
    for (auto& t : taxis_)
        if (t.get() == v) return t.get();
    return nullptr;
}

void TaxiFleet::addCollision(Collision& col, Vec3 p, const Vehicle* playerVehicle) const {
    for (const auto& tp : taxis_) {
        const Taxi& t = *tp;
        if (&t == playerVehicle || std::hypot(t.pose_.x - p.x, t.pose_.z - p.z) > 30) continue;
        col.addDynamicBox({t.pose_.x, t.pose_.z, std::sin(t.pose_.h), std::cos(t.pose_.h), Taxi::LEN / 2, Taxi::HW, t.pose_.y + 0.2f, t.pose_.y + 1.5f});
    }
}

void TaxiFleet::drawOpaque(World& world, Vec3 cam) const {
    world.setMode(MODE_VEHICLE);
    float maxD = std::min(900.0f, world.drawDistance);
    for (const auto& tp : taxis_) {
        const Taxi& t = *tp;
        const CarPose& p = t.pose_;
        float d = std::hypot(p.x - cam.x, p.z - cam.z);
        if (d > maxD || !world.visible(Vec3(p.x - 3, p.y - 1, p.z - 3), Vec3(p.x + 3, p.y + 2.5f, p.z + 3))) continue;
        Mat4 m = Mat4::pose(p.x, p.y, p.z, p.h);
        world.setModel(m);
        drawMesh(body_);
        if (d < 60) {
            world.setModel(m * Mat4::translation(0.37f, 0.92f, 0.17f) * Mat4::rotX(-0.40f) * Mat4::rotZ(-t.steer_ * 8.0f));
            drawMesh(steering_);
        }
    }
    world.setMode(MODE_OBJECT);
    world.setModel(Mat4::identity());
}

void TaxiFleet::drawGlass(World& world, Vec3 cam) const {
    float maxD = std::min(900.0f, world.drawDistance);
    for (const auto& tp : taxis_) {
        const CarPose& p = tp->pose_;
        if (std::hypot(p.x - cam.x, p.z - cam.z) > maxD) continue;
        world.setModel(Mat4::pose(p.x, p.y, p.z, p.h));
        drawMesh(glass_);
    }
    world.setModel(Mat4::identity());
}
