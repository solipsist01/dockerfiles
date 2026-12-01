#pragma once
// Bestellen bij de zaken in de passage van Eindhoven Centraal (Burger King, Smullers, Starbucks).
// Bij een balie of bestelzuil (Stations::foodCounters): E opent het bestelscherm (muis) met het menu van die zaak;
// na betalen wordt de bestelling klaargemaakt, je haalt hem op bij de balie (E) en eet/drinkt hem lopend op (F).
// Smullers: bij de snackmuur kies je een snack en pak je hem meteen uit het loketje.
#include <string>
#include <vector>
#include "../engine/platform.h"
#include "../engine/text.h"
#include "station.h"

class FoodOrder {
public:
    void setCounters(const std::vector<FoodCounter>& c) { counters_ = c; }
    const std::vector<FoodCounter>& counters() const { return counters_; }
    // per frame (lopend, niet in een voertuig): melding bij een balie; E opent het scherm / haalt op, F eet
    std::string update(float dt, Vec3 pos, Vec3 fwd, const Input& in, bool walking);
    bool uiOpen() const { return ui_.open; }
    void closeUI() { ui_.open = false; }
    void drawUI(TextRenderer& t, int w, int h, float sc, const Input& in);
    // test
    void testOrder(const std::string& shop, const std::vector<std::string>& names);
    std::string state() const;

private:
    struct Item { std::string name, cat; float price; };
    struct Menu { std::string shop; std::vector<std::string> cats; std::vector<Item> items; float r, g, b; };
    std::vector<Menu> menus_;
    std::vector<FoodCounter> counters_;
    const Menu* menu(const std::string& shop) const;
    struct UI { bool open = false, wall = false; std::string shop; int step = 1, cat = 0; std::vector<int> cart; float doneT = 0; } ui_;
    struct Order {
        enum Stage { NONE, WAIT, READY, CARRY } stage = NONE;
        std::string shop;
        int number = 0;
        float ready = 0;
        std::vector<std::string> food;  // nog op te eten / drinken
        float total = 0;
    } order_;
    int nextNumber_ = 412;
    std::string msg_;
    float msgT_ = 0;
    void note(const std::string& s, float t = 5) { msg_ = s; msgT_ = t; }
    void buildMenus();
    void pay();
};
