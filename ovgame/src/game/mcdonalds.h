#pragma once
// McDonald's Noord Brabantlaan 350 (Eindhoven, bij P+R Meerhoven), nagebouwd op de plattegrond uit de 3D BAG
// (pand 0772100000282691; de converter laat dat pand weg) en de drive-thru-banen uit OpenStreetMap.
//
// Binnen (je loopt erin door de schuifdeuren aan de parkeerkant, zoals in een trein: Vehicle):
//   - bestelzuilen: E op het scherm opent het bestelscherm (muis): het hele menu, Hier opeten of Meenemen, betalen
//   - hier opeten: neem het tafelbordje met jouw nummer uit het rek naast de zuilen, ga ergens zitten; als de
//     bestelling klaar is brengt een medewerker het dienblad naar je tafel en neemt het bordje mee. F = eten.
//   - meenemen: wacht tot je nummer op het scherm boven de afhaalbalie op Klaar staat en haal de zak op (E)
//   - personeel achter de toonbank, in de keuken en aan de drive-loketten; een paar gasten aan tafels
// Drive-thru (met een taxi): stop bij een bestelpaal (B = bestellen), rij naar het eerste loket (betalen) en het
// tweede loket (B = bestelling aannemen); de zak ligt daarna op de bijrijdersstoel.
// Geen logo's of beeldmerken: alleen de naam en de menunamen als tekst.
#include <string>
#include <vector>
#include "../engine/platform.h"
#include "../engine/renderer.h"
#include "../engine/text.h"
#include "character.h"
#include "collision.h"
#include "signs.h"
#include "vehicle.h"
#include "world.h"

class Taxi;

class McDonalds : public Vehicle {
public:
    void build(const World& world, Collision& col);
    // tijdstap; playerIn: de speler is binnen (dit voertuig), seat = zitplaats van de speler (-1 = staat)
    void update(float dt, const Input& in, bool uiBlocked, bool playerIn, int playerSeat, Vec3 playerPos);
    void drawOpaque(World& world, Vec3 cam) const;
    void drawGlass(World& world, Vec3 cam) const;
    void collectPeople(std::vector<PersonDraw>& out, Vec3 cam, int lookCount) const;
    // tekst voor de HUD als de speler binnen is ("" = niets)
    std::string prompt(bool seated) const;
    // bestelscherm (zuil of drive): open, tekenen + muisklikken afhandelen
    bool uiOpen() const { return ui_.open; }
    void closeUI() { ui_.open = false; }
    void drawUI(TextRenderer& t, int w, int h, float scale, const Input& in);
    // drive-thru met een taxi die de speler bestuurt: geeft een melding terug ("" = niets)
    std::string driveThru(Taxi* taxi, const Input& in, float dt);
    // test: bestelling zonder scherm (cart per item-naam), stadium als tekst, plekken
    void testOrder(const std::vector<std::string>& names, int mode);  // mode 0 hier opeten, 1 meenemen, 2 drive
    std::string stageName() const;
    void testUI(int step, int cat) { ui_ = UI(); ui_.open = true; ui_.step = step; ui_.cat = cat; ui_.doneT = 1; ui_.cart.assign(items_.size(), 0); if (items_.size() > 8) { ui_.cart[0] = 1; ui_.cart[8] = 2; } }
    Vec3 local(float a, float y, float b) const { return W(a, y, b); }
    Vec3 kioskStand(int k) const { return W(kiosks_[k].x, FLOOR, 7.0f); }
    Vec3 kioskScreenPos(int k) const { return W(kiosks_[k].x, 1.5f, 7.9f); }
    Vec3 rackPos() const { return W(rackA_, 1.1f, rackB_); }
    Vec3 speakerWorld(int k) const { return W(speaker_[k].x, 0, speaker_[k].z); }
    Vec3 payWorld() const { return W(payWin_.x, 0, payWin_.z - 2.4f); }
    Vec3 pickWorld() const { return W(pickWin_.x, 0, pickWin_.z - 2.4f); }
    float heading() const { return h_; }
    bool isNear(Vec3 p, float r) const { return std::hypot(p.x - O_.x, p.z - O_.z) < r; }

    // ---- Vehicle ----
    int carCount() const override { return 1; }
    float carLen(int) const override { return 46.0f; }
    CarPose carPose(int) const override { return pose_; }
    float floorAt(int, float) const override { return FLOOR; }
    bool walkable(int car, float lx, float lz) const override;
    bool inDoorway(int car, float lz, int side) const override;
    float doorOpen() const override { return 1.0f; }
    int doorSide() const override { return 1; }
    float halfWidth() const override { return 9.6f; }
    float jointGap() const override { return 0; }
    float floorHeight() const override { return FLOOR; }
    int seatCount() const override { return (int)seats_.size(); }
    SeatInfo seat(int i) const override { return seats_[i].s; }
    float seatHeight() const override { return 0.46f; }
    bool seatTaken(int i) const override { return i >= 0 && i < (int)seats_.size() && seats_[i].guest >= 0; }
    void hotspots(std::vector<Hotspot>& out) const override;
    void activate(const Hotspot& h) override;
    bool canBoardAt(int car, float lx, float lz) const override;

    static constexpr float FLOOR = 0.05f;

private:
    // ---- plek ----
    Vec3 O_;            // oorsprong (OSM-punt van het restaurant), y = vloer buiten (maaiveld)
    float h_ = 0;       // richting van de lange gevel (lokale +a)
    CarPose pose_{};
    const World* world_ = nullptr;
    Vec3 W(float a, float y, float b) const { return carToWorld(0, b, y, a); }  // lokaal (a langs, b dwars) -> wereld
    // ---- meshes ----
    Mesh body_, glass_, signs_, tray_, bag_, sign_[4], kioskScreen_;
    SignAtlas atlas_;
    GLuint atlasTex_ = 0;
    // ---- menu ----
    struct Item { std::string name, cat; float price; int kind; };  // kind: 0 burger, 1 friet, 2 drank, 3 nuggets, 4 dessert, 5 saus, 6 menu
    std::vector<Item> items_;
    std::vector<std::string> cats_;
    // ---- meubels ----
    struct Table { float a, b; bool bar; };
    std::vector<Table> tables_;
    struct Seat { SeatInfo s; int table; int guest = -1; };
    std::vector<Seat> seats_;
    struct Box { float a0, a1, b0, b1; };  // niet beloopbaar
    std::vector<Box> blocks_;
    std::vector<Vec3> kiosks_;              // (a, 0, b) van elke zuil
    float rackA_ = 0, rackB_ = 0;           // rek met tafelbordjes
    // ---- bestelling van de speler ----
    struct Order {
        enum Stage { NONE, PAID, SIGN, WAIT, DELIVER, SERVED, TAKEAWAY, READY, CARRY } stage = NONE;
        std::vector<int> qty;               // per menu-item
        float total = 0;
        int number = 0;                     // bestelnummer (scherm)
        int sign = 0;                       // tafelbordje
        int table = -1;
        float ready = 0;                    // seconden tot klaar
        std::vector<int> food;              // nog op het dienblad (item-indices, menu's uitgesplitst)
    } order_;
    int nextNumber_ = 137;
    std::string msg_;
    float msgT_ = 0;
    void note(const std::string& s, float t = 6) { msg_ = s; msgT_ = t; }
    void placeOrder(bool eatIn, bool drive);
    std::vector<int> splitFood(const std::vector<int>& qty) const;
    // ---- medewerker die het dienblad brengt ----
    struct Walker { std::vector<Vec3> path; float s = 0, phase = 0; bool active = false, carrying = false; int look = 3; Vec3 pos; float h = 0; float wait = 0; };
    Walker server_;
    std::vector<Vec3> routeTo(int table) const;  // (a, 0, b)
    // gasten (zitten, eten) en personeel
    struct Npc { int look; float a, b, h; int anim; int seat = -1; };
    std::vector<Npc> staff_, guests_;
    float clock_ = 0;
    // ---- bestelscherm ----
    struct UI {
        bool open = false, drive = false;
        int step = 0;          // 0 hier/meenemen, 1 menu, 2 bevestigd
        int cat = 0;
        std::vector<int> cart;
        float doneT = 0;
    } ui_;
    // ---- drive-thru ----
    enum DtStage { DT_NONE, DT_ORDERED, DT_PAID, DT_DONE };
    DtStage dt_ = DT_NONE;
    float dtReady_ = 0, dtTotal_ = 0;
    std::vector<int> dtQty_;
    Taxi* bagTaxi_ = nullptr;
    Vec3 speaker_[2], payWin_, pickWin_;   // lokaal (a, y, b)
    void buildModel(const World& world, Collision& col);
    void buildMenu();
};
