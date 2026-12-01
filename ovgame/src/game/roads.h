#pragma once
// Aankleding van wegen (data/bus/wegen.txt, gemaakt door tools/road_dressing.py uit OpenStreetMap):
//   - snelwegen en autowegen: witte belijning (kantstrepen, deelstrepen 3 m / 9 m), vangrails
//   - portalen met blauwe bewegwijzering ~250 m voor elke afrit (bestemmingen rechtdoor en de afrit, afritnummer)
//   - verkeerslichten op de kruispunten uit OSM (paal rechts, lampen in een vaste cyclus per richting)
//   - wegbruggen (ook fiets- en grachtenbruggen): dek met asfalt, borstwering en pijlers; deckAt() geeft de hoogte
//     van het brugdek (taxi's rijden eroverheen in plaats van door het water)
#include <unordered_map>
#include <vector>
#include "../engine/renderer.h"
#include "signs.h"
#include "world.h"

class RoadDressing {
public:
    void build(const World& world, const std::string& dataDir);
    void draw(World& world, Vec3 cam, double clock) const;
    // hoogte van een brugdek bij (x, z) dat niet meer dan 'reach' boven/onder y ligt; -1e9 = geen brug
    float deckAt(float x, float z, float y, float reach = 2.5f) const;

private:
    struct Chunk { Mesh mesh, signs; Vec3 mn, mx; };
    std::unordered_map<int64_t, MeshBuilder> build_, buildSigns_;
    std::vector<Chunk> chunks_;
    // verkeerslichten: per groep (0 = noord-zuid, 1 = oost-west) en kleur (0 rood, 1 geel, 2 groen) de brandende lampen
    Mesh lit_[2][3];
    SignAtlas atlas_;
    GLuint atlasTex_ = 0;
    // brugdekken: stukken met hoogte aan beide uiteinden en halve breedte
    struct Deck { float ax, az, ay, bx, bz, by, hw; };
    std::vector<Deck> decks_;
    std::unordered_map<int64_t, std::vector<int>> deckCells_;
    MeshBuilder& chunkFor(Vec3 p, bool signs = false);
};
