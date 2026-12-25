#pragma once
// Spawnmenu (J): een trein of bus kiezen en zelf neerzetten. Na de keuze zie je een groene markering op het spoor
// (trein, over de lengte van de trein) of de weg (bus) waar je naar kijkt, met een pijl voor de rijrichting;
// R = andere richting, E / klik = neerzetten, Esc = annuleren. Eigen voertuigen hebben geen machinist of chauffeur
// en blijven staan; na het neerzetten zit je zelf aan de knoppen.
#include <string>
#include <vector>
#include "../engine/platform.h"
#include "../engine/renderer.h"
#include "../engine/text.h"
#include "world.h"

class Railways;

class Spawner {
public:
    struct Choice { std::string label; int kind; int index; };  // kind 0 trein (index = materieel), 1 bus (index 0 = 12 m, 1 = 18 m)
    void setChoices(const std::vector<Choice>& c) { choices_ = c; }
    bool menuOpen() const { return menu_; }
    void openMenu() { menu_ = true; placing_ = false; }
    void closeMenu() { menu_ = false; }
    bool placing() const { return placing_; }
    void cancel() { placing_ = false; }
    void startPlacingFirst() { sel_ = 0; menu_ = false; placing_ = true; flipped_ = false; }  // test
    void setTab(int k) { tab_ = k; scroll_ = 0; }                                             // test
    // menu tekenen; geeft true als "weghalen" is gekozen
    bool drawMenu(TextRenderer& t, int w, int h, float sc, const Input& in);
    const Choice& choice() const { return choices_[sel_]; }
    // plaatsen: voorbeeld bijwerken (oog, kijkrichting); trainLen = lengte van de gekozen trein
    void preview(const World& world, const Railways& rail, Vec3 eye, Vec3 fwd, float trainLen, float busLen);
    void flip() { flipped_ = !flipped_; }
    bool valid() const { return valid_; }
    Vec3 spot() const { return spot_; }   // midden van het voertuig
    Vec3 dir() const { return dir_; }     // rijrichting
    void draw(World& world) const;
    std::string msg;
    float msgT = 0;

private:
    std::vector<Choice> choices_;
    bool menu_ = false, placing_ = false, flipped_ = false, valid_ = false;
    int sel_ = 0, tab_ = 0, scroll_ = 0;
    Vec3 spot_, dir_;
    std::vector<Vec3> line_;  // voorbeeld langs het spoor / de weg
};
