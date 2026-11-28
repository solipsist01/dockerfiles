// Roltrappen: zie escalator.h.
#include "escalator.h"
#include <algorithm>
#include <cmath>
#include "world.h"

namespace {
const float TAN30 = 0.57735f;
const float FLAT = 1.0f;    // vlakke treden voorbij de kam
const float T1 = 1.2f;      // onderste overgangsboog (horizontaal)
const float T2 = 1.8f;      // bovenste overgangsboog
const float PITCH = 0.40f;  // tredediepte
const float STEP_W = 1.0f;  // tredebreedte
const float SKIRT_X = 0.52f, GLASS_X = 0.62f, OUT_X = Escalators::HALF_W;
const float DECK_Y = 0.40f, RAIL_Y = 0.95f, TRUSS = 1.05f;
const float NEWEL_R = 0.30f;  // straal van de leuning om de kop

const Vec3 STAINLESS(0.74f, 0.75f, 0.77f);
const Vec3 STAINLESS_DK(0.55f, 0.56f, 0.58f);
const Vec3 CLADDING(0.66f, 0.67f, 0.69f);
const Vec3 RUBBER(0.05f, 0.05f, 0.055f);
const Vec3 BRUSH(0.08f, 0.08f, 0.09f);
const Vec3 ALU(0.62f, 0.63f, 0.64f);
const Vec3 ALU_DK(0.38f, 0.39f, 0.40f);
const Vec3 STEP_BASE(0.16f, 0.16f, 0.17f);
const Vec3 STEP_RIB(0.55f, 0.56f, 0.57f);
const Vec3 YELLOW(1.0f, 0.80f, 0.0f);
const Vec3 GLASS(0.62f, 0.72f, 0.74f);
const Vec3 GREEN_LED(0.25f, 1.0f, 0.45f);
const Vec3 RED_LED(1.0f, 0.12f, 0.08f);

// Lokaal assenstelsel van een roltrap: x dwars, y omhoog, z = s langs de rijrichting (naar boven)
struct Frame {
    Vec3 o, ax, az;
    Vec3 P(float x, float y, float z) const { return o + ax * x + Vec3(0, y, 0) + az * z; }
};

// Balk tussen twee punten met dwarsrichting 'side' (horizontaal) en doorsnede w (dwars) x h (loodrecht daarop)
void beam(MeshBuilder& mb, Vec3 a, Vec3 b, Vec3 side, float w, float h, Vec3 col, float ex) {
    Vec3 d = b - a;
    float len = length(d);
    if (len < 1e-4f) return;
    d = d * (1.0f / len);
    Vec3 up = normalize(cross(side, d));
    Vec3 sx = side * (w / 2), sy = up * (h / 2);
    auto Q = [&](Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n) { mb.quad(p0, p1, p2, p3, n, col, ex); };
    Q(a + sx + sy, b + sx + sy, b - sx + sy, a - sx + sy, up);
    Q(a - sx - sy, b - sx - sy, b + sx - sy, a + sx - sy, up * -1.0f);
    Q(a + sx - sy, b + sx - sy, b + sx + sy, a + sx + sy, side);
    Q(a - sx + sy, b - sx + sy, b - sx - sy, a - sx - sy, side * -1.0f);
    Q(a - sx - sy, a + sx - sy, a + sx + sy, a - sx + sy, d * -1.0f);
    Q(b + sx - sy, b - sx - sy, b - sx + sy, b + sx + sy, d);
}

// Rubberen leuning: ronde bovenkant (C-profiel dat om het glas valt), met een zachte glans bovenop
void railSeg(MeshBuilder& mb, Vec3 a, Vec3 b, Vec3 side, Vec3 ua, Vec3 ub) {
    const int K = 10;
    auto pt = [&](Vec3 c, Vec3 up, int k, Vec3& n) {
        float t = -0.62f * PI + 1.24f * PI * k / K;  // van onder links over de top naar onder rechts
        n = normalize(side * (std::sin(t) / 0.042f) + up * (std::cos(t) / 0.024f));
        return c + side * (std::sin(t) * 0.042f) + up * (std::cos(t) * 0.024f);
    };
    for (int k = 0; k < K; k++) {
        Vec3 n0, n1, n2, n3;
        Vec3 p0 = pt(a, ua, k, n0), p1 = pt(b, ub, k, n1), p2 = pt(b, ub, k + 1, n2), p3 = pt(a, ua, k + 1, n3);
        float sh = 1.0f + 2.2f * std::max(0.0f, 1.0f - std::fabs(k + 0.5f - K * 0.42f) / 1.6f);  // glansstreep
        mb.quad(p0, p1, p2, p3, n0, n1, n2, n3, RUBBER * sh, EX_PLAIN);
    }
    mb.quad(a - side * 0.039f - ua * 0.009f, a + side * 0.039f - ua * 0.009f, b + side * 0.039f - ub * 0.009f, b - side * 0.039f - ub * 0.009f, ua * -1.0f, RUBBER * 0.6f, EX_PLAIN);
}

// Geborsteld rvs: vlak van (a0,b0) onder naar (a1,b1) boven in banen met een verloop (lichte baan = weerspiegeling)
void steel(MeshBuilder& mb, Vec3 a0, Vec3 b0, Vec3 b1, Vec3 a1, Vec3 n, Vec3 col) {
    static const float SH[6] = {0.80f, 0.90f, 1.02f, 1.22f, 1.08f, 0.94f};
    for (int k = 0; k < 6; k++) {
        float t0 = k / 6.0f, t1 = (k + 1) / 6.0f;
        mb.quad(a0 + (a1 - a0) * t0, b0 + (b1 - b0) * t0, b0 + (b1 - b0) * t1, a0 + (a1 - a0) * t1, n, col * SH[k], EX_PLAIN);
    }
}

void addBoxLocal(MeshBuilder& mb, float x0, float x1, float y0, float y1, float z0, float z1, Vec3 col, float ex) {
    mb.orientedBox(Vec3((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2), {x1 - x0, y1 - y0, z1 - z0}, 0, col, ex);
}
}  // namespace

float Escalators::length(float rise) {
    float lm = std::max(0.0f, rise / TAN30 - (T1 + T2) / 2);
    return 2 * FLAT + T1 + lm + T2;
}

float Escalators::heightAt(float rise, float s) {
    Esc e;
    e.d.rise = rise;
    e.Lm = std::max(0.0f, rise / TAN30 - (T1 + T2) / 2);
    e.L = length(rise);
    return profile(e, std::max(0.0f, std::min(e.L, s)));
}

float Escalators::profile(const Esc& e, float s) {
    const float s1 = FLAT, s2 = FLAT + T1, s3 = s2 + e.Lm, s4 = s3 + T2;
    if (s <= s1) return 0;
    if (s <= s2) { float x = s - s1; return TAN30 * x * x / (2 * T1); }
    if (s <= s3) return TAN30 * (T1 / 2 + (s - s2));
    if (s <= s4) { float x = s - s3; return TAN30 * (T1 / 2 + e.Lm + x - x * x / (2 * T2)); }
    return e.d.rise;
}

void Escalators::add(const EscalatorDef& d, MeshBuilder& op, MeshBuilder& gl, Collision& col) {
    Esc e;
    e.d = d;
    e.Lm = std::max(0.0f, d.rise / TAN30 - (T1 + T2) / 2);
    e.L = length(d.rise);
    // hoogteverschil precies: schaal de helling zodat de bovenkant klopt (afrondingsvrij)
    Frame F{d.base, Vec3(std::cos(d.heading), 0, -std::sin(d.heading)), Vec3(std::sin(d.heading), 0, std::cos(d.heading))};
    const float L = e.L, N = NEWEL;
    auto Y = [&](float s) { return profile(e, std::max(0.0f, std::min(L, s))); };

    // bemonstering langs s: fijn in de bogen, grof op de helling
    std::vector<float> S;
    for (float s = -N; s < 0; s += 0.25f) S.push_back(s);
    for (float s = 0; s < FLAT; s += 0.25f) S.push_back(s);
    for (float s = FLAT; s < FLAT + T1; s += 0.1f) S.push_back(s);
    {
        int n = std::max(1, (int)std::ceil(e.Lm / 1.2f));
        for (int k = 0; k < n; k++) S.push_back(FLAT + T1 + e.Lm * k / n);
    }
    for (float s = FLAT + T1 + e.Lm; s < L - FLAT; s += 0.1f) S.push_back(s);
    for (float s = L - FLAT; s < L; s += 0.25f) S.push_back(s);
    for (float s = L; s < L + N; s += 0.25f) S.push_back(s);
    S.push_back(L + N);

    for (int side = -1; side <= 1; side += 2) {
        const float sx = (float)side;
        const Vec3 nOut = F.ax * sx;
        for (size_t k = 0; k + 1 < S.size(); k++) {
            float a = S[k], b = S[k + 1];
            float ya = Y(a), yb = Y(b);
            bool inside = b > 0.02f && a < L - 0.02f;  // langs de treden (niet bij de koppen)
            // plint (rvs) met borstel
            if (inside) {
                steel(op, F.P(sx * SKIRT_X, ya - 0.05f, a), F.P(sx * SKIRT_X, yb - 0.05f, b), F.P(sx * SKIRT_X, yb + 0.30f, b),
                      F.P(sx * SKIRT_X, ya + 0.30f, a), nOut * -1.0f, STAINLESS);
                // borstel: aluminium houder met zwarte haren die schuin naar beneden wijzen
                beam(op, F.P(sx * (SKIRT_X - 0.008f), ya + 0.155f, a), F.P(sx * (SKIRT_X - 0.008f), yb + 0.155f, b), F.ax, 0.018f, 0.03f, ALU, EX_PLAIN);
                op.quad(F.P(sx * (SKIRT_X - 0.015f), ya + 0.15f, a), F.P(sx * (SKIRT_X - 0.015f), yb + 0.15f, b), F.P(sx * (SKIRT_X - 0.05f), yb + 0.105f, b),
                        F.P(sx * (SKIRT_X - 0.05f), ya + 0.105f, a), normalize(nOut * -0.6f + Vec3(0, 0.8f, 0)), BRUSH, EX_PLAIN);
                // groene ledstrook onder de borstel bij de in- en uitstap
                if (a < FLAT + 0.6f || b > L - FLAT - 0.6f)
                    beam(op, F.P(sx * (SKIRT_X - 0.006f), ya + 0.04f, a), F.P(sx * (SKIRT_X - 0.006f), yb + 0.04f, b), F.ax, 0.012f, 0.02f, GREEN_LED, EX_LIGHT);
            }
            // binnendek (schuin van plint naar balustradevoet)
            steel(op, F.P(sx * SKIRT_X, ya + 0.30f, a), F.P(sx * SKIRT_X, yb + 0.30f, b), F.P(sx * (GLASS_X - 0.03f), yb + DECK_Y, b),
                  F.P(sx * (GLASS_X - 0.03f), ya + DECK_Y, a), normalize(nOut * -0.7f + Vec3(0, 0.7f, 0)), STAINLESS_DK * 1.15f);
            // klemprofiel onder het glas
            beam(op, F.P(sx * GLASS_X, ya + DECK_Y + 0.02f, a), F.P(sx * GLASS_X, yb + DECK_Y + 0.02f, b), F.ax, 0.07f, 0.06f, STAINLESS, EX_PLAIN);
            // buitendek en buitenbekleding (tot onder de vakwerkligger)
            op.quad(F.P(sx * (GLASS_X + 0.035f), ya + DECK_Y, a), F.P(sx * (GLASS_X + 0.035f), yb + DECK_Y, b), F.P(sx * OUT_X, yb + DECK_Y, b),
                    F.P(sx * OUT_X, ya + DECK_Y, a), Vec3(0, 1, 0), STAINLESS, EX_PLAIN);
            float da = a < 0 || a > L ? -0.05f : -TRUSS, db = b < 0 || b > L ? -0.05f : -TRUSS;
            if (a < 0 && b > 0) db = -TRUSS;
            steel(op, F.P(sx * OUT_X, ya + da, a), F.P(sx * OUT_X, yb + db, b), F.P(sx * OUT_X, yb + DECK_Y, b), F.P(sx * OUT_X, ya + DECK_Y, a), nOut, CLADDING);
            // glas
            gl.quad(F.P(sx * GLASS_X, ya + DECK_Y + 0.05f, a), F.P(sx * GLASS_X, yb + DECK_Y + 0.05f, b), F.P(sx * GLASS_X, yb + RAIL_Y - 0.03f, b),
                    F.P(sx * GLASS_X, ya + RAIL_Y - 0.03f, a), nOut, GLASS, EX_GLASS);
            // leuning (zwart rubber) op het glas
            auto upAt = [&](float q) { float sl = (Y(q + 0.05f) - Y(q - 0.05f)) / 0.1f; return normalize(Vec3(0, 1, 0) - F.az * sl); };
            railSeg(op, F.P(sx * GLASS_X, ya + RAIL_Y, a), F.P(sx * GLASS_X, yb + RAIL_Y, b), F.ax, upAt(a), upAt(b));
            // geleideprofiel en ledlijn onder de leuning
            beam(op, F.P(sx * GLASS_X, ya + RAIL_Y - 0.022f, a), F.P(sx * GLASS_X, yb + RAIL_Y - 0.022f, b), F.ax, 0.036f, 0.022f, STAINLESS, EX_PLAIN);
            beam(op, F.P(sx * (GLASS_X - 0.02f), ya + RAIL_Y - 0.03f, a), F.P(sx * (GLASS_X - 0.02f), yb + RAIL_Y - 0.03f, b), F.ax, 0.008f, 0.01f, Vec3(1.0f, 0.97f, 0.88f), EX_LIGHT);
            // botsing: balustrade
            Vec3 m = (F.P(sx * GLASS_X, 0, a) + F.P(sx * GLASS_X, 0, b)) * 0.5f;
            col.addBox({m.x, m.z, F.az.x, F.az.z, (b - a) / 2 + 0.02f, 0.06f, std::min(ya, yb) - 0.2f, std::max(ya, yb) + RAIL_Y + 0.05f});
        }
        // naden: glaspanelen om de 1,25 m, bekledingsplaten om de 2,5 m
        for (float q = -N + 1.25f; q < L + N - 0.3f; q += 1.25f) {
            float y = Y(q);
            op.orientedBox(F.P(sx * GLASS_X, y + (DECK_Y + RAIL_Y) / 2 + 0.01f, q), {0.016f, RAIL_Y - DECK_Y - 0.08f, 0.008f}, d.heading, Vec3(0.30f, 0.36f, 0.36f), EX_PLAIN);
        }
        for (float q = 1.25f; q < L - 0.5f; q += 2.5f)
            op.orientedBox(F.P(sx * (OUT_X + 0.001f), Y(q) + (DECK_Y - TRUSS) / 2, q), {0.004f, DECK_Y + TRUSS, 0.01f}, d.heading, Vec3(0.22f, 0.22f, 0.23f), EX_PLAIN);
        // koppen: leuning in een ruime halve cirkel omlaag en terug het dek in, glas als waaier, afgeronde rvs neus
        for (int end = 0; end < 2; end++) {
            float s0 = end ? L + N : -N;
            float dir = end ? 1.0f : -1.0f;
            float yb = end ? d.rise : 0.0f;
            const float R = NEWEL_R;
            Vec3 c = F.P(sx * GLASS_X, yb + RAIL_Y - R, s0);
            const int Q = 20;
            for (int q = 0; q < Q; q++) {
                float a0 = PI * q / Q, a1 = PI * (q + 1) / Q;
                Vec3 u0 = F.az * (dir * std::sin(a0)) + Vec3(0, std::cos(a0), 0), u1 = F.az * (dir * std::sin(a1)) + Vec3(0, std::cos(a1), 0);
                railSeg(op, c + u0 * R, c + u1 * R, F.ax, u0, u1);
                beam(op, c + u0 * (R - 0.022f), c + u1 * (R - 0.022f), F.ax, 0.036f, 0.022f, STAINLESS, EX_PLAIN);
                gl.quad(c, c + u0 * (R - 0.03f), c + u1 * (R - 0.03f), c, nOut, GLASS, EX_GLASS);
            }
            // onderstuk: de leuning loopt terug en verdwijnt door een zwarte borstelkap in de neus
            Vec3 lo0 = c - Vec3(0, R, 0), lo1 = lo0 - F.az * (dir * 0.22f);
            railSeg(op, lo0, lo1, F.ax, Vec3(0, -1, 0), Vec3(0, -1, 0));
            op.orientedBox(lo1 - F.az * (dir * 0.03f), {0.088f, 0.075f, 0.05f}, d.heading, BRUSH, EX_PLAIN);
            // afgeronde neus (kwart cilinder) van binnenplint tot buitenbekleding
            const float NR = 0.16f;
            float xi = sx * SKIRT_X, xo = sx * OUT_X;
            for (int q = 0; q < 6; q++) {
                float a0 = PI / 2 * q / 6, a1 = PI / 2 * (q + 1) / 6;
                auto NP = [&](float x, float ang, float top) { return F.P(x, yb + top - NR + NR * std::cos(ang), s0 + dir * NR * std::sin(ang)); };
                Vec3 n0 = F.az * (dir * std::sin(a0)) + Vec3(0, std::cos(a0), 0), n1 = F.az * (dir * std::sin(a1)) + Vec3(0, std::cos(a1), 0);
                op.quad(NP(xi, a0, 0.34f), NP(xi, a1, 0.34f), NP(xo, a1, 0.34f), NP(xo, a0, 0.34f), n0, n1, n1, n0, STAINLESS * (1.12f - 0.05f * q), EX_PLAIN);
                for (float x : {xi, xo})
                    op.quad(NP(x, a0, 0.34f), NP(x, a1, 0.34f), F.P(x, yb - 0.05f, s0 + dir * NR * std::sin(a1)), F.P(x, yb - 0.05f, s0 + dir * NR * std::sin(a0)),
                            x == xi ? nOut * -1.0f : nOut, STAINLESS, EX_PLAIN);
            }
            steel(op, F.P(xi, yb - 0.05f, s0 + dir * NR), F.P(xo, yb - 0.05f, s0 + dir * NR), F.P(xo, yb + 0.34f - NR, s0 + dir * NR), F.P(xi, yb + 0.34f - NR, s0 + dir * NR), F.az * dir, STAINLESS);
            op.quad(F.P(xi, yb + 0.34f, s0), F.P(xo, yb + 0.34f, s0), F.P(xo, yb + DECK_Y, s0 - dir * 0.12f), F.P(xi, yb + DECK_Y - 0.1f, s0 - dir * 0.12f),
                    normalize(F.az * (dir * 0.4f) + Vec3(0, 1, 0)), STAINLESS, EX_PLAIN);
            // noodstop (rood) op het buitendek
            float sb = end ? L + 0.45f : -0.45f;
            Vec3 bp = F.P(sx * (OUT_X - 0.09f), yb + DECK_Y + 0.025f, sb);
            op.orientedBox(bp, {0.07f, 0.05f, 0.07f}, d.heading, Vec3(0.85f, 0.05f, 0.04f), EX_PLAIN);
            op.orientedBox(bp - Vec3(0, 0.015f, 0), {0.11f, 0.03f, 0.11f}, d.heading, YELLOW, EX_PLAIN);
        }
    }

    // plinten langs de koppen (vlak, tussen kamplaat en eindkap) + vloerplaten en kammen
    for (int end = 0; end < 2; end++) {
        float yb = end ? d.rise : 0.0f;
        float dir = end ? 1.0f : -1.0f;
        float sc = end ? L : 0.0f;  // kamrand
        // kamplaat (aluminium) met gele kamtanden
        float k0 = std::min(sc, sc + dir * 0.35f), k1 = std::max(sc, sc + dir * 0.35f);
        op.orientedBox(F.P(0, yb + 0.012f, (k0 + k1) / 2), {SKIRT_X * 2, 0.024f, k1 - k0}, d.heading, ALU, EX_PLAIN);
        float y0 = std::min(sc, sc + dir * 0.07f), y1 = std::max(sc, sc + dir * 0.07f);
        op.orientedBox(F.P(0, yb + 0.014f, (y0 + y1) / 2), {SKIRT_X * 2 - 0.02f, 0.026f, y1 - y0}, d.heading, YELLOW, EX_PLAIN);
        for (int k = 0; k < 48; k++) {  // kamtanden: grijpen in de groeven van de treden
            float x = -0.47f + 0.94f * (k + 0.5f) / 48;
            Vec3 t0 = F.P(x - 0.006f, yb + 0.027f, sc), t1 = F.P(x + 0.006f, yb + 0.027f, sc), tip = F.P(x, yb + 0.014f, sc - dir * 0.075f);
            op.quad(t0, t1, tip, tip, Vec3(0, 1, 0), YELLOW * 0.95f, EX_PLAIN);
            op.quad(t1, t0, tip, tip, Vec3(0, 1, 0), YELLOW * 0.95f, EX_PLAIN);
        }
        // geribbelde vloerplaat
        float f0 = std::min(sc + dir * 0.35f, sc + dir * (N - 0.3f)), f1 = std::max(sc + dir * 0.35f, sc + dir * (N - 0.3f));
        op.orientedBox(F.P(0, yb + 0.01f, (f0 + f1) / 2), {SKIRT_X * 2, 0.02f, f1 - f0}, d.heading, ALU_DK, EX_PLAIN);
        for (float s = f0 + 0.04f; s < f1 - 0.02f; s += 0.06f)
            op.orientedBox(F.P(0, yb + 0.021f, s), {SKIRT_X * 2 - 0.04f, 0.004f, 0.025f}, d.heading, ALU, EX_PLAIN);
        // vlakke plinten langs de vloerplaat
        for (int side = -1; side <= 1; side += 2) {
            float sx = (float)side;
            op.quad(F.P(sx * SKIRT_X, yb - 0.02f, f0), F.P(sx * SKIRT_X, yb - 0.02f, f1), F.P(sx * SKIRT_X, yb + 0.30f, f1),
                    F.P(sx * SKIRT_X, yb + 0.30f, f0), F.ax * -sx, STAINLESS, EX_PLAIN);
        }
        // richtingslampje in de kop: groen = instappen, rood = verboden in te gaan
        bool entry = (end == 0) == d.up;
        for (int side = -1; side <= 1; side += 2) {
            Vec3 lp = F.P(side * (SKIRT_X + 0.002f), yb + 0.22f, sc + dir * (N - 0.55f));
            op.orientedBox(lp, {0.008f, 0.12f, 0.12f}, d.heading, Vec3(0.02f, 0.02f, 0.02f), EX_PLAIN);
            if (!entry) {  // rood bord met witte balk: hier niet instappen
                for (int k = 0; k < 12; k++) {
                    float a0 = 2 * PI * k / 12, a1 = 2 * PI * (k + 1) / 12;
                    Vec3 cc = lp - F.ax * (side * 0.006f);
                    auto RP = [&](float a) { return cc + F.az * (0.048f * std::cos(a)) + Vec3(0, 0.048f * std::sin(a), 0); };
                    op.quad(cc, RP(a0), RP(a1), cc, F.ax * (float)-side, RED_LED, EX_LIGHT);
                    op.quad(cc, RP(a1), RP(a0), cc, F.ax * (float)-side, RED_LED, EX_LIGHT);
                }
                op.orientedBox(lp - F.ax * (side * 0.0075f), {0.002f, 0.016f, 0.066f}, d.heading, Vec3(1, 1, 1), EX_LIGHT);
            }
        }
        // groene tredeverlichting onder de kam (zichtbaar tussen kam en eerste trede)
        float g0 = std::min(sc, sc - dir * 0.45f), g1 = std::max(sc, sc - dir * 0.45f);
        op.orientedBox(F.P(0, yb - 0.30f, (g0 + g1) / 2), {STEP_W, 0.02f, g1 - g0}, d.heading, GREEN_LED * 0.8f, EX_LIGHT);
        // put onder de treden bij de kop (donker), zodat je niet in het niets kijkt
        op.orientedBox(F.P(0, yb - 0.33f, (g0 + g1) / 2 - dir * 0.2f), {SKIRT_X * 2, 0.02f, 1.6f}, d.heading, Vec3(0.05f, 0.05f, 0.05f), EX_PLAIN);
    }
    // onderkant van de vakwerkligger (bekleed) langs de helling
    for (size_t k = 0; k + 1 < S.size(); k++) {
        float a = S[k], b = S[k + 1];
        if (b <= 0 || a >= L) continue;
        float ya = Y(a) - TRUSS, yb = Y(b) - TRUSS;
        op.quad(F.P(-OUT_X, ya, a), F.P(-OUT_X, yb, b), F.P(OUT_X, yb, b), F.P(OUT_X, ya, a), Vec3(0, -1, 0), CLADDING * 0.9f, EX_PLAIN);
        // binnenkant: donkere bak onder de treden (gezien door de spleten)
        op.quad(F.P(-SKIRT_X, Y(a) - 0.32f, a), F.P(-SKIRT_X, Y(b) - 0.32f, b), F.P(SKIRT_X, Y(b) - 0.32f, b), F.P(SKIRT_X, Y(a) - 0.32f, a),
                Vec3(0, 1, 0), Vec3(0.07f, 0.07f, 0.075f), EX_PLAIN);
    }

    // botsing: loopvloer met lopende band langs het tredeprofiel, vaste vloerplaten aan de koppen
    float sp = d.up ? d.speed : -d.speed;
    for (size_t k = 0; k + 1 < S.size(); k++) {
        float a = S[k], b = S[k + 1];
        Vec3 m = (F.P(0, 0, a) + F.P(0, 0, b)) * 0.5f;
        bool moving = a >= -0.01f && b <= L + 0.01f;
        col.addFloor({m.x, m.z, F.az.x, F.az.z, (b - a) / 2 + 0.01f, SKIRT_X, d.base.y + Y(a), d.base.y + Y(b), moving ? sp : 0.0f});
    }

    // begrenzing voor het tekenen
    Vec3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
    for (float s : {-N, L + N})
        for (float x : {-OUT_X, OUT_X})
            for (float y : {-TRUSS, d.rise + RAIL_Y}) {
                Vec3 p = F.P(x, y, s);
                lo = Vec3(std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z));
                hi = Vec3(std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z));
            }
    e.bmin = lo;
    e.bmax = hi;
    list_.push_back(e);
}

void Escalators::finish() {
    if (built_) return;
    built_ = true;
    // Trede in lokale coordinaten: oorsprong = midden bovenkant tredevloer, +z = naar boven (rijrichting omhoog)
    MeshBuilder mb;
    const float hw = STEP_W / 2, hd = PITCH / 2;
    // donkere basis met aluminium ribbels in de looprichting (ribbels als losse vlakjes: weinig hoekpunten)
    addBoxLocal(mb, -hw, hw, -0.035f, -0.006f, -hd, hd, STEP_BASE, EX_PLAIN);
    for (int k = 0; k < 48; k++) {
        float x = -0.47f + 0.94f * k / 48 + 0.0098f;
        mb.quad(Vec3(x - 0.0055f, -0.001f, -hd), Vec3(x - 0.0055f, -0.001f, hd - 0.02f), Vec3(x + 0.0055f, -0.001f, hd - 0.02f),
                Vec3(x + 0.0055f, -0.001f, -hd), Vec3(0, 1, 0), STEP_RIB * (k % 2 ? 1.0f : 1.12f), EX_PLAIN);
    }
    // gele afbakening: zijkanten en achterrand (bovenkant van de trede)
    auto yellowTop = [&](MeshBuilder& m) {
        m.quad(Vec3(-hw, 0.001f, -hd), Vec3(-hw, 0.001f, hd), Vec3(-hw + 0.03f, 0.001f, hd), Vec3(-hw + 0.03f, 0.001f, -hd), Vec3(0, 1, 0), YELLOW, EX_PLAIN);
        m.quad(Vec3(hw - 0.03f, 0.001f, -hd), Vec3(hw - 0.03f, 0.001f, hd), Vec3(hw, 0.001f, hd), Vec3(hw, 0.001f, -hd), Vec3(0, 1, 0), YELLOW, EX_PLAIN);
        m.quad(Vec3(-hw, 0.0015f, hd - 0.02f), Vec3(-hw, 0.0015f, hd), Vec3(hw, 0.0015f, hd), Vec3(hw, 0.0015f, hd - 0.02f), Vec3(0, 1, 0), YELLOW, EX_PLAIN);
    };
    yellowTop(mb);
    // stootbord (geribbeld) aan de onderkant: van de tredevloer naar beneden
    // gebogen (hol) zoals bij echte treden, met verticale ribbels die doorlopen in de groeven van de tredevloer
    auto RZ = [&](float t) { return -hd - 0.003f + 0.045f * t * t; };  // t = 0 boven .. 1 onder
    for (int q = 0; q < 6; q++) {
        float t0 = q / 6.0f, t1 = (q + 1) / 6.0f, y0 = -0.004f - 0.24f * t0, y1 = -0.004f - 0.24f * t1;
        Vec3 n = normalize(Vec3(0, -0.375f * (t0 + t1) / 2 * 1.0f, -1));
        float sh = 1.0f - 0.45f * (t0 + t1) / 2;  // donkerder naar onderen
        mb.quad(Vec3(hw - 0.01f, y1, RZ(t1)), Vec3(hw - 0.01f, y0, RZ(t0)), Vec3(-hw + 0.01f, y0, RZ(t0)), Vec3(-hw + 0.01f, y1, RZ(t1)), n, Vec3(0.17f, 0.17f, 0.18f) * sh, EX_PLAIN);
        for (int k = 0; k < 48; k++) {
            float x = -0.47f + 0.94f * k / 48 + 0.0098f;
            mb.quad(Vec3(x + 0.0055f, y1, RZ(t1) - 0.004f), Vec3(x + 0.0055f, y0, RZ(t0) - 0.004f), Vec3(x - 0.0055f, y0, RZ(t0) - 0.004f), Vec3(x - 0.0055f, y1, RZ(t1) - 0.004f),
                    n, STEP_RIB * (1.05f * sh), EX_PLAIN);
        }
    }
    // gele neuslijn aan de voorkant van de trede
    mb.quad(Vec3(-hw, 0.0015f, -hd), Vec3(-hw, 0.0015f, -hd + 0.028f), Vec3(hw, 0.0015f, -hd + 0.028f), Vec3(hw, 0.0015f, -hd), Vec3(0, 1, 0), YELLOW, EX_PLAIN);
    // tredeframe (zijwangen) zodat de trede van opzij massief oogt
    addBoxLocal(mb, -hw, -hw + 0.02f, -0.23f, -0.03f, -hd, hd - 0.05f, Vec3(0.12f, 0.12f, 0.13f), EX_PLAIN);
    addBoxLocal(mb, hw - 0.02f, hw, -0.23f, -0.03f, -hd, hd - 0.05f, Vec3(0.12f, 0.12f, 0.13f), EX_PLAIN);
    // eenvoudige trede voor op afstand: grijze vloer met gele randen en een stootbord
    {
        MeshBuilder lo;
        addBoxLocal(lo, -hw, hw, -0.035f, 0.0f, -hd, hd, (STEP_BASE + STEP_RIB) * 0.5f, EX_PLAIN);
        yellowTop(lo);
        addBoxLocal(lo, -hw + 0.01f, hw - 0.01f, -0.245f, -0.01f, -hd, -hd + 0.012f, Vec3(0.40f, 0.41f, 0.42f), EX_PLAIN);
        stepLo_ = lo.upload();
    }
    step_ = mb.upload();
    // merkjes op de leuning (lopen mee): een doffe dwarsband en af en toe een wit logostreepje; +z = langs de leuning
    {
        MeshBuilder g, w, a;
        g.quad(Vec3(-0.036f, 0.0f, -0.05f), Vec3(-0.036f, 0.0f, 0.05f), Vec3(0.0f, 0.0262f, 0.05f), Vec3(0.0f, 0.0262f, -0.05f), normalize(Vec3(-0.6f, 0.8f, 0)), Vec3(0.17f, 0.17f, 0.18f), EX_PLAIN);
        g.quad(Vec3(0.0f, 0.0262f, -0.05f), Vec3(0.0f, 0.0262f, 0.05f), Vec3(0.036f, 0.0f, 0.05f), Vec3(0.036f, 0.0f, -0.05f), normalize(Vec3(0.6f, 0.8f, 0)), Vec3(0.13f, 0.13f, 0.14f), EX_PLAIN);
        w.quad(Vec3(-0.012f, 0.0266f, -0.07f), Vec3(-0.012f, 0.0266f, 0.07f), Vec3(0.012f, 0.0266f, 0.07f), Vec3(0.012f, 0.0266f, -0.07f), Vec3(0, 1, 0), Vec3(0.85f, 0.85f, 0.85f), EX_PLAIN);
        // pijlpunt (groen) in het vlak x = 0, wijst naar +z, van twee kanten zichtbaar
        for (int f = 0; f < 2; f++) {
            Vec3 n(f ? 1.0f : -1.0f, 0, 0);
            Vec3 p0(0, 0.034f, -0.012f), p1(0, 0.0f, 0.022f), p2(0, 0.0f, 0.004f), p3(0, 0.034f, -0.030f), q0(0, -0.034f, -0.012f), q3(0, -0.034f, -0.030f);
            if (f) { a.quad(p0, p1, p2, p3, n, GREEN_LED, EX_LIGHT); a.quad(p1, q0, q3, p2, n, GREEN_LED, EX_LIGHT); }
            else { a.quad(p3, p2, p1, p0, n, GREEN_LED, EX_LIGHT); a.quad(p2, q3, q0, p1, n, GREEN_LED, EX_LIGHT); }
        }
        railMark_ = g.upload();
        railLogo_ = w.upload();
        arrow_ = a.upload();
    }
}

void Escalators::draw(World& world) const {
    if (list_.empty() || !built_) return;
    Vec3 cam = world.camPos();
    world.setMode(MODE_OBJECT);
    for (const Esc& e : list_) {
        if (World::boxDistance(cam, e.bmin, e.bmax) > 90.0f || !world.visible(e.bmin, e.bmax)) continue;
        const float L = e.L;
        const float span = L + 2 * PITCH;  // van onder de onderste kam tot onder de bovenste kam
        int n = (int)std::ceil(span / PITCH);
        float loop = n * PITCH;
        float phase = (float)std::fmod(time_ * e.d.speed, (double)loop);
        if (!e.d.up) phase = loop - phase;
        Vec3 ax(std::cos(e.d.heading), 0, -std::sin(e.d.heading)), az(std::sin(e.d.heading), 0, std::cos(e.d.heading));
        (void)ax;
        for (int k = 0; k < n; k++) {
            float s = std::fmod(k * PITCH + phase, loop) - PITCH;
            if (s < -PITCH * 0.9f || s > L + PITCH * 0.9f) continue;
            float y = profile(e, std::max(0.0f, std::min(L, s)));
            // onder de kamplaat net iets zakken zodat de trede er netjes onder verdwijnt
            if (s < 0) y += s * 0.08f;
            if (s > L) y -= (s - L) * 0.08f;
            Vec3 p = e.d.base + az * s + Vec3(0, y + 0.012f, 0);  // net boven de vloertegels
            world.setModel(Mat4::pose(p.x, p.y, p.z, e.d.heading));
            drawMesh(::length(p - cam) < 22.0f ? step_ : stepLo_);
        }
        if (World::boxDistance(cam, e.bmin, e.bmax) > 30.0f) continue;
        // leuning loopt mee: merkjes over de hele zichtbare lus (kop - helling - kop), even snel als de treden
        std::vector<float> cum{0};  // booglengte langs het profiel, om de 0,25 m
        const float s0 = -NEWEL, s1 = L + NEWEL;
        auto Yc = [&](float q) { return profile(e, std::max(0.0f, std::min(L, q))); };
        int ns = (int)std::ceil((s1 - s0) / 0.25f);
        for (int k = 0; k < ns; k++) cum.push_back(cum.back() + std::hypot((s1 - s0) / ns, Yc(s0 + (s1 - s0) * (k + 1) / ns) - Yc(s0 + (s1 - s0) * k / ns)));
        const float arc = PI * NEWEL_R, total = cum.back() + 2 * arc, gapM = 0.6f;
        int nm = (int)(total / gapM);
        float step = total / nm;
        double run = time_ * e.d.speed * 1.12 * (e.d.up ? 1 : -1);  // langs de helling gemeten iets langer dan horizontaal
        for (int side = -1; side <= 1; side += 2)
            for (int k = -1; k < nm; k++) {
                long idx = k - (long)std::floor(run / step);
                float q = (float)(k * step + (run / step - std::floor(run / step)) * step);
                if (q < 0.05f || q > total - 0.05f) continue;
                Vec3 pos, fwd;
                if (q < arc) {  // onderste kop: van onder naar boven
                    float a = PI * (1 - q / arc);
                    Vec3 c = e.d.base + ax * (side * GLASS_X) + az * s0 + Vec3(0, RAIL_Y - NEWEL_R, 0);
                    pos = c + (az * -std::sin(a) + Vec3(0, std::cos(a), 0)) * NEWEL_R;
                    fwd = az * std::cos(a) + Vec3(0, std::sin(a), 0);
                } else if (q > total - arc) {
                    float a = PI * (q - (total - arc)) / arc;
                    Vec3 c = e.d.base + ax * (side * GLASS_X) + az * s1 + Vec3(0, e.d.rise + RAIL_Y - NEWEL_R, 0);
                    pos = c + (az * std::sin(a) + Vec3(0, std::cos(a), 0)) * NEWEL_R;
                    fwd = az * std::cos(a) - Vec3(0, std::sin(a), 0);
                } else {
                    float w = q - arc;
                    int i = (int)(std::upper_bound(cum.begin(), cum.end(), w) - cum.begin()) - 1;
                    i = std::max(0, std::min(ns - 1, i));
                    float t = (w - cum[i]) / std::max(1e-4f, cum[i + 1] - cum[i]);
                    float sa = s0 + (s1 - s0) * (i + t) / ns;
                    pos = e.d.base + ax * (side * GLASS_X) + az * sa + Vec3(0, Yc(sa) + RAIL_Y, 0);
                    fwd = normalize(az + Vec3(0, (Yc(sa + 0.05f) - Yc(sa - 0.05f)) / 0.1f, 0));
                }
                Vec3 up = normalize(cross(fwd, ax));
                Mat4 m = Mat4::identity();
                m.m[0] = ax.x; m.m[1] = ax.y; m.m[2] = ax.z;
                m.m[4] = up.x; m.m[5] = up.y; m.m[6] = up.z;
                m.m[8] = fwd.x; m.m[9] = fwd.y; m.m[10] = fwd.z;
                m.m[12] = pos.x; m.m[13] = pos.y; m.m[14] = pos.z;
                world.setModel(m);
                drawMesh(((idx % 5) + 5) % 5 == 0 ? railLogo_ : railMark_);
            }
        // groene pijltjes bij de instap: lopen in de rijrichting
        {
            int end = e.d.up ? 0 : 1;
            float dir = end ? 1.0f : -1.0f, sc = end ? L : 0.0f, yb = end ? e.d.rise : 0.0f;
            float ph = (float)std::fmod(time_ * 0.06, 0.04);
            for (int side = -1; side <= 1; side += 2)
                for (int k = 0; k < 3; k++) {
                    float off = -0.035f + k * 0.04f + ph;
                    if (off > 0.04f) continue;
                    Vec3 p = e.d.base + ax * (side * (SKIRT_X - 0.006f)) + az * (sc + dir * (NEWEL - 0.55f) - dir * off) + Vec3(0, yb + 0.22f, 0);
                    world.setModel(Mat4::pose(p.x, p.y, p.z, e.d.heading + (dir > 0 ? PI : 0)));
                    drawMesh(arrow_);
                }
        }
    }
    world.setModel(Mat4::identity());
}
