#pragma once
// Cafetaria's in Bergeijk: De Eetage (Hof 21) en Cafetaria D'n Bol (Eykereind 8).
// Gevels en daken uit de 3D BAG (cafetaria_data.inc, tools/extract_cafetarias.py); de converter laat deze panden weg.
// Op de begane grond aan de straatkant een glazen winkelpui met deur en naambord; binnen een toonbank met
// warmhoudvitrine, frituren, verlichte menuborden, een koelkast met frisdrank en tafeltjes. Bestellen via FoodOrder
// (E bij de toonbank), personeel achter de toonbank.
#include <string>
#include <vector>
#include "../engine/renderer.h"
#include "character.h"
#include "collision.h"
#include "mapview.h"
#include "signs.h"
#include "station.h"
#include "world.h"

class Cafetarias {
public:
    void build(const World& world, Collision& col, std::vector<FoodCounter>& counters);
    void addToMap(MapView& map) const { for (const MapPoi& p : pois_) map.addPoi(p); }
    void drawOpaque(World& world, Vec3 cam) const;
    void drawGlass(World& world, Vec3 cam) const;
    void collectPeople(std::vector<PersonDraw>& out, Vec3 cam, int lookCount) const;
    Vec3 entrance(int k) const { return k < (int)shops_.size() ? shops_[k].door : Vec3(); }  // test

private:
    struct Shop { Vec3 center, door; float h; Vec3 staff; float staffH; };
    std::vector<Shop> shops_;
    std::vector<MapPoi> pois_;
    Mesh body_, glass_, signs_;
    SignAtlas atlas_;
    GLuint atlasTex_ = 0;
};
