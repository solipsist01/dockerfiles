#include "spawner.h"
#include <algorithm>
#include <cmath>
#include "../engine/meshbuilder.h"
#include "railways.h"

bool Spawner::drawMenu(TextRenderer& t, int w, int h, float sc, const Input& in) {
    if (!menu_) return false;
    float W0 = std::min(w * 0.9f, 560 * sc), H0 = std::min(h * 0.9f, (110 + 52 * (choices_.size() + 1)) * sc);
    float x0 = (w - W0) / 2, y0 = (h - H0) / 2;
    auto hit = [&](float x, float y, float bw, float bh) { return in.mouseX >= x && in.mouseX <= x + bw && in.mouseY >= y && in.mouseY <= y + bh; };
    auto button = [&](float x, float y, float bw, float bh, const std::string& label, Color4 bg, Color4 fg) {
        bool over = hit(x, y, bw, bh);
        Color4 c = bg;
        if (over) { c.r = std::min(1.0f, c.r + 0.1f); c.g = std::min(1.0f, c.g + 0.1f); c.b = std::min(1.0f, c.b + 0.1f); }
        t.rect(x, y, bw, bh, c);
        t.text(x + 16 * sc, y + (bh - 22 * sc) / 2, label, 19 * sc, fg);
        return over && in.lClick;
    };
    t.rect(x0 - 6 * sc, y0 - 6 * sc, W0 + 12 * sc, H0 + 12 * sc, {0, 0, 0, 0.55f});
    t.rect(x0, y0, W0, H0, {0.10f, 0.12f, 0.17f, 0.97f});
    t.text(x0 + 20 * sc, y0 + 14 * sc, "Voertuig neerzetten", 26 * sc, {1.0f, 0.82f, 0.2f, 1});
    t.text(x0 + 20 * sc, y0 + 50 * sc, "Zonder machinist of chauffeur - je rijdt zelf. Esc = sluiten", 15 * sc, {0.75f, 0.78f, 0.85f, 1});
    float y = y0 + 80 * sc;
    for (size_t i = 0; i < choices_.size(); i++) {
        const Choice& c = choices_[i];
        Color4 bg = c.kind == 0 ? Color4{0.15f, 0.25f, 0.50f, 1} : Color4{0.50f, 0.15f, 0.15f, 1};
        if (button(x0 + 16 * sc, y, W0 - 32 * sc, 44 * sc, (c.kind == 0 ? "Trein:  " : "Bus:  ") + c.label, bg, {1, 1, 1, 1})) {
            sel_ = (int)i;
            menu_ = false;
            placing_ = true;
            flipped_ = false;
        }
        y += 52 * sc;
    }
    bool rem = button(x0 + 16 * sc, y, W0 - 32 * sc, 44 * sc, "Mijn neergezette voertuigen weghalen", {0.30f, 0.30f, 0.33f, 1}, {1, 1, 1, 1});
    if (rem) menu_ = false;
    return rem;
}

void Spawner::preview(const World& world, const Railways& rail, Vec3 eye, Vec3 fwd, float trainLen, float busLen) {
    valid_ = false;
    line_.clear();
    if (!placing_) return;
    // waar kijk je naar: stappen langs de kijkrichting tot onder het maaiveld (max 300 m)
    Vec3 hitP;
    bool hit = false;
    for (float d = 1.0f; d < 300.0f; d += 0.5f) {
        Vec3 q = eye + fwd * d;
        if (q.y <= world.heightAt(q.x, q.z) + 0.3f) { hitP = q; hit = true; break; }
    }
    if (!hit) return;
    Vec3 look = normalize(Vec3(fwd.x, 0, fwd.z));
    if (flipped_) look = look * -1.0f;
    if (choice().kind == 0) {
        // trein: dichtstbijzijnd spoor, richting langs het spoor (de kant waar je naar kijkt)
        Vec3 d = rail.trackDir(hitP, look);
        std::vector<Vec3> f, b;
        if (!rail.followStraight(hitP, d, trainLen / 2 + 2, f, 30.0f) || !rail.followStraight(hitP, d * -1.0f, trainLen / 2 + 2, b, 30.0f)) return;
        line_.assign(b.rbegin(), b.rend());
        for (size_t k = 1; k < f.size(); k++) line_.push_back(f[k]);
        spot_ = f[0];
        dir_ = d;
        float lf = 0, lb = 0;
        for (size_t k = 1; k < f.size(); k++) lf += std::hypot(f[k].x - f[k - 1].x, f[k].z - f[k - 1].z);
        for (size_t k = 1; k < b.size(); k++) lb += std::hypot(b[k].x - b[k - 1].x, b[k].z - b[k - 1].z);
        valid_ = lf >= trainLen / 2 && lb >= trainLen / 2;
    } else {
        spot_ = Vec3(hitP.x, world.heightAt(hitP.x, hitP.z), hitP.z);
        dir_ = look;
        for (int k = -1; k <= 1; k += 2) {
            Vec3 p = spot_ + dir_ * (k * busLen / 2);
            p.y = world.heightAt(p.x, p.z);
            line_.push_back(p);
        }
        valid_ = true;
    }
}

void Spawner::draw(World& world) const {
    if (!placing_ || line_.size() < 2) return;
    MeshBuilder mb;
    Vec3 col = valid_ ? Vec3(0.2f, 1.0f, 0.35f) : Vec3(1.0f, 0.25f, 0.2f);
    float hw = choice().kind == 0 ? 1.45f : 1.3f;
    for (size_t k = 0; k + 1 < line_.size(); k++) {
        Vec3 a = line_[k], b = line_[k + 1];
        Vec3 d = b - a;
        float l = std::hypot(d.x, d.z);
        if (l < 0.01f) continue;
        Vec3 s(-d.z / l * hw, 0, d.x / l * hw), up(0, 0.25f, 0);
        mb.quad(a - s + up, b - s + up, b + s + up, a + s + up, Vec3(0, 1, 0), col * 0.6f, EX_LIGHT);
        for (int sd = -1; sd <= 1; sd += 2) mb.quad(a + s * (float)sd, b + s * (float)sd, b + s * (float)sd + Vec3(0, 1.2f, 0), a + s * (float)sd + Vec3(0, 1.2f, 0), Vec3(0, 1, 0), col, EX_LIGHT);
    }
    // pijl voor de rijrichting boven het midden
    Vec3 c = spot_ + Vec3(0, 4.5f, 0), f = normalize(Vec3(dir_.x, 0, dir_.z)), s(-f.z, 0, f.x);
    mb.quad(c - s * 0.4f - f * 2.0f, c + s * 0.4f - f * 2.0f, c + s * 0.4f + f * 0.5f, c - s * 0.4f + f * 0.5f, Vec3(0, 1, 0), col, EX_LIGHT);
    uint32_t i0 = mb.vert(c - s * 1.2f + f * 0.5f, Vec3(0, 1, 0), col, EX_LIGHT), i1 = mb.vert(c + s * 1.2f + f * 0.5f, Vec3(0, 1, 0), col, EX_LIGHT),
             i2 = mb.vert(c + f * 2.2f, Vec3(0, 1, 0), col, EX_LIGHT);
    mb.i.insert(mb.i.end(), {i0, i1, i2, i0, i2, i1});
    Mesh m = mb.upload();
    world.setMode(MODE_OBJECT);
    world.setModel(Mat4::identity());
    drawMesh(m);
    destroyMesh(m);
}
