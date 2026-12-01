#pragma once
// Een woonbuurt in detail (data/bus/buurt.txt, gemaakt door tools/extract_buurt.py):
//   - woonhuizen uit de 3D BAG met echte raamopeningen, voordeur aan de straatkant en een interieur waar je in kunt:
//     woonkamer en keuken beneden, trap naar boven, slaapkamers (bij twee bouwlagen); per huis andere kleuren
//   - bomen in vier soorten (rond, slank, naaldboom, berk), heesters, grassprieten rond de speler
//   - speeltuin en trapveldje (zandbak, schommels, nestschommel, glijbaan, wip, tafeltennistafel, doeltjes), bankjes
// De converter laat deze panden en bomen weg (data/raw/buurt_exclude.txt).
#include <string>
#include <unordered_map>
#include <vector>
#include "../engine/renderer.h"
#include "collision.h"
#include "world.h"

class Buurt {
public:
    void build(const World& world, Collision& col, const std::string& dataDir);
    void update(const World& world, Vec3 cam);   // grassprieten rond de speler aanmaken/opruimen
    void drawOpaque(World& world, Vec3 cam) const;
    void drawGlass(World& world, Vec3 cam) const;
    bool loaded() const { return !houses_.empty(); }
    Vec3 houseDoor(int k) const { return k < (int)houses_.size() ? houses_[k].door : Vec3(); }  // test
    float houseFacing(int k) const { return k < (int)houses_.size() ? houses_[k].face : 0; }
    int houseCount() const { return (int)houses_.size(); }

private:
    struct House { Vec3 center, door; float face = 0; Mesh interior, interiorGlass; };
    std::vector<House> houses_;
    struct Chunk { Mesh mesh; Vec3 mn, mx; };
    std::vector<Chunk> chunks_;
    Mesh glass_;
    Vec3 center_;
    float radius_ = 0;
    // gras: polygonen per cel van 8 m; sprieten pas maken als de speler dichtbij is
    struct GrassCell { std::vector<int> polys; Mesh mesh; bool built = false; };
    std::vector<std::vector<std::pair<float, float>>> grassPolys_;
    std::unordered_map<int64_t, GrassCell> grass_;
};
