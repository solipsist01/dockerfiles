#pragma once
// Taxi's bij de stations: geparkeerd op de taxistandplaatsen uit OpenStreetMap (data/bus/taxi.txt, gemaakt door
// tools/taxi_stands.py); grotere stations zonder standplaats in OSM krijgen er twee aan de weg vlak bij het station.
// Ze rijden niet vanzelf en hebben geen chauffeur: je stapt aan de bestuurderskant in (E / klik op het portier) en
// rijdt zelf (W gas, S rem / achteruit, A/D sturen). E: uitstappen; de taxi blijft dan staan waar je hem achterlaat.
#include <memory>
#include <string>
#include <vector>
#include "../engine/renderer.h"
#include "collision.h"
#include "vehicle.h"
#include "world.h"

class TaxiFleet;
class RoadDressing;

class Taxi : public Vehicle {
public:
    // Vehicle: je kunt er niet in rondlopen, alleen achter het stuur zitten
    int carCount() const override { return 1; }
    float carLen(int) const override { return LEN; }
    CarPose carPose(int) const override { return pose_; }
    float floorAt(int, float) const override { return 0.35f; }
    bool walkable(int, float, float) const override { return false; }
    bool inDoorway(int, float, int) const override { return false; }
    float doorOpen() const override { return 0; }
    int doorSide() const override { return 1; }
    float halfWidth() const override { return HW; }
    float jointGap() const override { return 0; }
    float floorHeight() const override { return 0.35f; }
    bool driverEye(float& lx, float& ly, float& lz) const override { lx = 0.37f; ly = 1.17f; lz = -0.30f; return true; }
    void setDriver(bool on) override;
    void drive(const DriveControls& c) override { ctl_ = c; }
    bool entryPoint(Vec3& p) const override;   // bestuurdersportier (van buitenaf instappen)
    bool exitPoint(Vec3& p) const override;    // naast het bestuurdersportier

    float speed() const { return v_; }
    float wheelAngle() const { return steer_; }
    bool driven() const { return driver_; }
    void placeAt(Vec3 center, float h) { h_ = h; rear_ = center - Vec3(std::sin(h), 0, std::cos(h)) * 1.40f; v_ = 0; computePose(); }  // test

    static const RoadDressing* decks;  // brugdekken (hoogte op bruggen)
    static constexpr float LEN = 4.90f, HW = 0.92f, WB = 2.85f;  // lengte, halve breedte, wielbasis

private:
    friend class TaxiFleet;
    const World* world_ = nullptr;
    CarPose pose_{};
    Vec3 rear_;              // midden achteras (grond)
    float h_ = 0, v_ = 0, steer_ = 0, roll_ = 0, reverseHold_ = 0;
    bool driver_ = false;
    DriveControls ctl_;
    void update(float dt);
    void computePose();
};

class TaxiFleet {
public:
    void build(const World& world, const std::string& dataDir);
    void update(float dt);
    void addCollision(Collision& col, Vec3 playerPos, const Vehicle* playerVehicle) const;
    void drawOpaque(World& world, Vec3 cam) const;
    void drawGlass(World& world, Vec3 cam) const;
    std::vector<Taxi*> taxis();
    Taxi* find(const Vehicle* v) const;

private:
    std::vector<std::unique_ptr<Taxi>> taxis_;
    Mesh body_, glass_, wheel_, steering_;
    void buildModel();
};
