#pragma once
// Treinmaterieel: vorm, maten, deuren en meshes van een treintype (gedeeld door alle treinen van dat type).
//  - FLIRT (NS Sprinter, 4-delig)      flirt.cpp
//  - VIRM  (NS Intercity dubbeldekker)  virm.cpp
//  - ICNG  (NS Intercity Nieuwe Generatie, 5-delig)  icng.cpp
// Lokale assen per rijtuig zoals in vehicle.h: +z = voorkant, y = 0 op spoorhoogte. Rijtuig 0 rijdt voorop
// (cabine aan +z), het laatste rijtuig heeft de cabine aan -z (wordt gedraaid getekend).
#include <array>
#include <cmath>
#include <string>
#include <vector>
#include "../engine/renderer.h"
#include "signs.h"
#include "vehicle.h"
#include "world.h"

// Wat de trein op dit moment toont (per frame)
struct StockDraw {
    const Vehicle* v;
    float doorOpen;   // 0..1
    int doorSide;     // +1 / -1 (wereldzijde t.o.v. rijtuig-assen van een niet-gedraaid rijtuig)
    int dest;         // index in de namenlijst (frontdisplay)
    int next;         // index in de namenlijst (binnenschermen: volgende station)
    int lead = 0;     // 0: rijtuig 0 rijdt voorop, 1: het laatste rijtuig rijdt voorop (koplampen / sluitseinen)
    const float* gang = nullptr;  // tussendeuren per doorloop i (tussen rijtuig i en i+1): 0 dicht .. 1 open
    float cabDoor[2] = {0, 0};    // cabinedeuren (rijtuig 0 / laatste rijtuig): 0 dicht .. 1 open
    float lever = 0;              // rijremschakelaar in de voorste cabine: -1 (snelrem) .. 1 (vol vermogen)
    float travel = 0;             // afgelegde weg (m), voor draaiende wielen
    const float* doors = nullptr; // per deur (rijtuig*2+k, canonieke volgorde van het model): 0 dicht .. 1 open; nullptr = doorOpen
    float doorFor(int car, int dk, int worldSide) const {
        if (worldSide != doorSide) return 0.0f;
        if (!doors) return doorOpen;
        return doors[car * 2 + (dk < 1 ? 0 : 1)];
    }
};

// Cabine in canonieke coordinaten van een eindrijtuig (cabine aan +z)
struct CabInfo {
    float wallZ;        // cabinewand (passagierskant)
    float doorX, doorW; // deur in de wand (midden, breedte)
    float floorY;       // cabinevloer
    float deskZ;        // achterkant van de lessenaar (verder kun je niet lopen)
    float seatX, seatZ; // bestuurdersstoel (midden zitting)
    float seatTop;      // hoogte zitting
    float leverX, leverY, leverZ;  // draaipunt van de rijremschakelaar
    float passFloor;    // vloer aan de passagierskant van de wand
};

class RollingStock {
public:
    virtual ~RollingStock() {}
    std::string product = "Sprinter";  // getoond op displays en in de HUD
    std::string typeName = "FLIRT";
    std::string soundSet;              // opgenomen geluid in data/audio/<soundSet> (leeg = gesynthetiseerd, TrainSound)
    bool tsWalk = false;               // looplogica volgt de loopvloer van het TS-model (dubbeldekkers)
    std::string tsModel;               // model uit Train Simulator in data/trains/<tsModel> (leeg = alleen het eigen model)
    // bestemmingsborden op het TS-model (per naam: voor en zijkant), zie buildTsSigns (tsmodel.cpp)
    std::vector<Mesh> tsSignFront, tsSignSide;
    void buildTsSigns(SignAtlas& atlas, const std::vector<std::string>& names);
    // zitplaatsen uit het TS-interieur (tslayout.h) in plaats van de eigen stoelen (na build)
    void applyTsSeats();
    // cabine zoals in het TS-cabine-interieur: wand, vloer, oog en lessenaar van de machinist (na de constructor)
    void applyTsCab();
    int cars = 4;
    std::vector<float> len;                    // lengte per rijtuig
    std::vector<std::array<float, 2>> doorZ;   // deurposities per rijtuig (lokale z)
    float halfW = 1.41f, gap = 0.6f, floorY = 0.80f, doorW = 1.30f, height = 4.12f, nose = 2.4f;
    // deurknop buiten (als het Train Simulator-model er geen herkenbare heeft): hoogte boven het spoor (-1 = floorY + 0,40)
    // en verschuiving langs de deur (canoniek z, aan de +x-kant; aan de -x-kant gespiegeld: model is 180 graden symmetrisch)
    float buttonY = -1, buttonOff = 0.13f;
    float buttonYm = -999, buttonOffm = -999;  // -x-kant apart (niet-symmetrisch model, DDZ); -999 = gespiegeld van +x
    float vmax = 26.0f, acc = 0.9f, dec = 0.8f;  // m/s, m/s2

    int cabSign(int car) const { return car == 0 ? 1 : (car == cars - 1 ? -1 : 0); }
    float totalLength() const {
        float t = gap * (cars - 1);
        for (float l : len) t += l;
        return t;
    }
    // rijtuig zonder deuren (aandrijfmodule van de GTW): doorZ ligt dan ver buiten de bak (NO_DOOR)
    static constexpr float NO_DOOR = 999.0f;
    bool hasDoors(int car) const { return car >= 0 && car < (int)doorZ.size() && std::fabs(doorZ[car][0]) < NO_DOOR / 2; }
    bool inDoorway(int car, float lz) const {
        for (float dz : doorZ[car])
            if (std::fabs(lz - dz) < doorW / 2 - 0.25f) return true;
        return false;
    }
    virtual float floorAt(int car, float lz) const = 0;
    virtual bool walkable(int car, float lx, float lz) const = 0;
    // dubbeldekker: vloer/beloopbaarheid afhankelijk van de huidige hoogte (zie Vehicle::floorAt3)
    virtual float floorAt3(int car, float lx, float lz, float curY) const { (void)lx; (void)curY; return floorAt(car, lz); }
    virtual bool walkable3(int car, float lx, float lz, float curY) const { (void)curY; return walkable(car, lx, lz); }
    std::vector<SeatInfo> seats;  // zitplaatsen (lokale rijtuigcoordinaten)
    bool gangwayDoors = false;    // tussendeuren in de kopwanden (VIRM); anders open doorloop (FLIRT)
    CabInfo cab{};                // cabine van de eindrijtuigen (canoniek)
    float screenY = 2.80f;        // hoogte van de binnenschermen boven de deuren (midden), op doorZ
    // Meshes bouwen; names = alle teksten voor front- en binnendisplays (index = StockDraw::dest/next)
    virtual void build(SignAtlas& atlas, const std::vector<std::string>& names) = 0;
    virtual void drawOpaque(World& w, const StockDraw& s) const = 0;
    virtual void drawGlass(World& w, const StockDraw& s) const = 0;
};

RollingStock* makeFlirt();
RollingStock* makeVirm();
RollingStock* makeIcng();
RollingStock* makeDdz();
