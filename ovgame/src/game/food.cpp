#include "food.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

void FoodOrder::buildMenus() {
    if (!menus_.empty()) return;
    auto add = [](Menu& m, const char* n, const char* c, float p) { m.items.push_back({n, c, p}); };
    Menu bk{"Burger King", {"Burgers", "Kip & veggie", "Menu's", "Bijgerechten", "Dranken", "Desserts"}, {}, 0.93f, 0.45f, 0.08f};
    add(bk, "Whopper", "Burgers", 6.49f);
    add(bk, "Double Whopper", "Burgers", 8.49f);
    add(bk, "Whopper Jr.", "Burgers", 4.29f);
    add(bk, "Bacon King", "Burgers", 9.29f);
    add(bk, "Steakhouse", "Burgers", 8.79f);
    add(bk, "Cheeseburger", "Burgers", 2.49f);
    add(bk, "Long Chicken", "Kip & veggie", 6.79f);
    add(bk, "Crispy Chicken", "Kip & veggie", 5.99f);
    add(bk, "Chicken Nuggets 9 st.", "Kip & veggie", 6.49f);
    add(bk, "Veggie Whopper", "Kip & veggie", 6.49f);
    add(bk, "Whopper Menu", "Menu's", 10.49f);
    add(bk, "Long Chicken Menu", "Menu's", 10.79f);
    add(bk, "Bacon King Menu", "Menu's", 13.29f);
    add(bk, "King Junior Meal", "Menu's", 5.49f);
    add(bk, "King Fries", "Bijgerechten", 3.49f);
    add(bk, "Onion Rings", "Bijgerechten", 3.99f);
    add(bk, "Chili Cheese Bites", "Bijgerechten", 4.29f);
    add(bk, "Coca-Cola", "Dranken", 3.29f);
    add(bk, "Fanta", "Dranken", 3.29f);
    add(bk, "Ice Tea", "Dranken", 3.29f);
    add(bk, "Milkshake", "Dranken", 3.79f);
    add(bk, "Sundae", "Desserts", 2.99f);
    add(bk, "King Fusion", "Desserts", 3.99f);
    menus_.push_back(bk);
    Menu sm{"Smullers", {"Friet", "Snacks", "Combi's", "Sauzen", "Dranken"}, {}, 0.82f, 0.06f, 0.05f};
    add(sm, "Patat klein", "Friet", 2.75f);
    add(sm, "Patat groot", "Friet", 3.50f);
    add(sm, "Patat speciaal", "Friet", 3.95f);
    add(sm, "Patat oorlog", "Friet", 3.95f);
    add(sm, "Kroket", "Snacks", 2.95f);
    add(sm, "Frikandel", "Snacks", 2.75f);
    add(sm, "Kaassouffle", "Snacks", 2.95f);
    add(sm, "Bamischijf", "Snacks", 2.95f);
    add(sm, "Goulashkroket", "Snacks", 3.25f);
    add(sm, "Kipcorn", "Snacks", 3.25f);
    add(sm, "Patat met kroket", "Combi's", 5.95f);
    add(sm, "Patat met frikandel", "Combi's", 5.75f);
    add(sm, "Broodje kroket", "Combi's", 3.75f);
    add(sm, "Mayonaise", "Sauzen", 0.60f);
    add(sm, "Curry", "Sauzen", 0.60f);
    add(sm, "Pindasaus", "Sauzen", 0.75f);
    add(sm, "Joppiesaus", "Sauzen", 0.75f);
    add(sm, "Coca-Cola", "Dranken", 2.75f);
    add(sm, "Fanta", "Dranken", 2.75f);
    add(sm, "Water", "Dranken", 2.25f);
    menus_.push_back(sm);
    Menu sb{"Starbucks", {"Espresso", "Specials", "Frappuccino", "Thee", "Eten"}, {}, 0.0f, 0.40f, 0.25f};
    add(sb, "Caffe Latte", "Espresso", 3.95f);
    add(sb, "Cappuccino", "Espresso", 3.85f);
    add(sb, "Flat White", "Espresso", 4.15f);
    add(sb, "Americano", "Espresso", 3.25f);
    add(sb, "Espresso", "Espresso", 2.65f);
    add(sb, "Caramel Macchiato", "Specials", 4.75f);
    add(sb, "White Chocolate Mocha", "Specials", 4.95f);
    add(sb, "Hot Chocolate", "Specials", 3.95f);
    add(sb, "Caramel Frappuccino", "Frappuccino", 5.25f);
    add(sb, "Mocha Frappuccino", "Frappuccino", 5.25f);
    add(sb, "Strawberry Creme Frappuccino", "Frappuccino", 5.45f);
    add(sb, "Chai Tea Latte", "Thee", 4.45f);
    add(sb, "Green Tea", "Thee", 2.95f);
    add(sb, "Chocolate Chip Cookie", "Eten", 2.45f);
    add(sb, "Blueberry Muffin", "Eten", 2.95f);
    add(sb, "Croissant", "Eten", 2.25f);
    add(sb, "Tosti ham kaas", "Eten", 4.95f);
    menus_.push_back(sb);
    // cafetaria's in Bergeijk (gewone snackbarkaart)
    for (int k = 0; k < 2; k++) {
        Menu c{k == 0 ? "De Eetage" : "Cafetaria D'n Bol", {"Friet", "Snacks", "Broodjes & schotels", "Sauzen", "Dranken & ijs"}, {}, k == 0 ? 0.10f : 0.75f, k == 0 ? 0.22f : 0.08f,
               k == 0 ? 0.45f : 0.06f};
        float d = k == 0 ? 0.0f : -0.10f;
        add(c, "Friet klein", "Friet", 2.60f + d);
        add(c, "Friet middel", "Friet", 3.10f + d);
        add(c, "Friet groot", "Friet", 3.40f + d);
        add(c, "Friet speciaal", "Friet", 3.90f + d);
        add(c, "Friet oorlog", "Friet", 3.90f + d);
        add(c, "Friet stoofvlees", "Friet", 6.50f + d);
        add(c, "Kroket", "Snacks", 2.80f + d);
        add(c, "Frikandel", "Snacks", 2.50f + d);
        add(c, "Frikandel speciaal", "Snacks", 3.50f + d);
        add(c, "Frikandel XXL", "Snacks", 4.25f + d);
        add(c, "Frikandel XXL speciaal", "Snacks", 5.25f + d);
        add(c, "Kaassouffle", "Snacks", 2.80f + d);
        add(c, "Bamischijf", "Snacks", 2.80f + d);
        add(c, "Kipcorn", "Snacks", 3.20f + d);
        add(c, "Mexicano", "Snacks", 3.25f + d);
        add(c, "Bitterballen 8 st.", "Snacks", 5.25f + d);
        add(c, "Gehaktbal", "Snacks", 3.95f + d);
        add(c, "Broodje kroket", "Broodjes & schotels", 3.75f + d);
        add(c, "Broodje bal", "Broodjes & schotels", 4.25f + d);
        add(c, "Broodje shoarma", "Broodjes & schotels", 6.95f + d);
        add(c, "Schnitzel met friet", "Broodjes & schotels", 12.50f + d);
        add(c, "Lekkerbek met friet", "Broodjes & schotels", 10.95f + d);
        add(c, "Mayonaise", "Sauzen", 0.60f);
        add(c, "Curry", "Sauzen", 0.60f);
        add(c, "Pindasaus", "Sauzen", 0.75f);
        add(c, "Joppiesaus", "Sauzen", 0.75f);
        add(c, "Knoflooksaus", "Sauzen", 0.75f);
        add(c, "Coca-Cola", "Dranken & ijs", 2.50f);
        add(c, "Fanta", "Dranken & ijs", 2.50f);
        add(c, "Chocomel", "Dranken & ijs", 2.50f);
        add(c, "Spa rood", "Dranken & ijs", 2.25f);
        add(c, "Softijs", "Dranken & ijs", 2.25f);
        add(c, "Milkshake", "Dranken & ijs", 3.50f);
        menus_.push_back(c);
    }
}

const FoodOrder::Menu* FoodOrder::menu(const std::string& shop) const {
    for (const Menu& m : menus_) if (m.shop == shop) return &m;
    return nullptr;
}

void FoodOrder::pay() {
    const Menu* m = menu(ui_.shop);
    if (!m) return;
    order_ = Order();
    order_.shop = ui_.shop;
    int n = 0;
    for (size_t i = 0; i < ui_.cart.size(); i++)
        for (int q = 0; q < ui_.cart[i]; q++) { order_.food.push_back(m->items[i].name); order_.total += m->items[i].price; n++; }
    if (ui_.wall) {  // snackmuur: meteen uit het loketje
        order_.stage = Order::CARRY;
        return;
    }
    order_.number = nextNumber_;
    nextNumber_ += 3;
    order_.ready = std::min(60.0f, 12.0f + 4.0f * n);
    order_.stage = Order::WAIT;
}

std::string FoodOrder::update(float dt, Vec3 pos, Vec3 fwd, const Input& in, bool walking) {
    buildMenus();
    if (msgT_ > 0) msgT_ -= dt;
    if (ui_.open && ui_.step == 2) { ui_.doneT -= dt; if (ui_.doneT <= 0) ui_.open = false; }
    if (order_.stage == Order::WAIT) {
        order_.ready -= dt;
        if (order_.ready <= 0) {
            order_.stage = Order::READY;
            char b[120];
            snprintf(b, sizeof b, "%s: bestelling %d is klaar! Haal hem op bij de balie.", order_.shop.c_str(), order_.number);
            note(b, 6);
        }
    }
    if (!walking || ui_.open) return "";
    // eten / drinken onderweg
    if (order_.stage == Order::CARRY && !order_.food.empty() && in.pressed['F']) {
        std::string it = order_.food.front();
        order_.food.erase(order_.food.begin());
        note("Mmm, " + it + (order_.food.empty() ? " - alles op!" : ""), 4);
        if (order_.food.empty()) order_ = Order();
    }
    // dichtstbijzijnde balie waar je naar kijkt
    const FoodCounter* best = nullptr;
    float bd = 1.8f;
    for (const FoodCounter& c : counters_) {
        float d = std::hypot(c.pos.x - pos.x, c.pos.z - pos.z);
        if (d > bd || std::fabs(c.pos.y - pos.y) > 1.0f) continue;
        Vec3 f2 = normalize(Vec3(fwd.x, 0, fwd.z));
        if (f2.x * c.face.x + f2.z * c.face.z < 0.4f) continue;
        bd = d;
        best = &c;
    }
    if (best) {
        bool busy = order_.stage == Order::WAIT || order_.stage == Order::READY;
        if (order_.stage == Order::READY && order_.shop == best->shop && best->kind == 0) {
            if (in.pressed['E']) {
                order_.stage = Order::CARRY;
                note("Alsjeblieft, eet smakelijk! (F = eten/drinken)", 6);
                return msg_;
            }
            char b[96];
            snprintf(b, sizeof b, "E: bestelling %d ophalen", order_.number);
            return b;
        }
        if (busy && order_.shop == best->shop) {
            char b[96];
            snprintf(b, sizeof b, "Bestelling %d wordt klaargemaakt... (nog %d s)", order_.number, (int)std::ceil(std::max(0.0f, order_.ready)));
            return b;
        }
        if (in.pressed['E']) {
            if (busy) { note("Je hebt nog een bestelling lopen bij " + order_.shop, 4); return msg_; }
            ui_ = UI();
            ui_.open = true;
            ui_.shop = best->shop;
            ui_.wall = best->kind == 1;
            ui_.cat = ui_.wall ? 1 : 0;  // snackmuur: meteen de snacks
            const Menu* m = menu(best->shop);
            ui_.cart.assign(m ? m->items.size() : 0, 0);
            return "";
        }
        if (best->kind == 1) return "E: snack uit de muur kiezen (Smullers)";
        return "E: bestellen bij " + best->shop;
    }
    if (msgT_ > 0) return msg_;
    if (order_.stage == Order::CARRY && !order_.food.empty()) return "F: eten/drinken (" + order_.food.front() + ")";
    if (order_.stage == Order::WAIT) {
        char b[120];
        snprintf(b, sizeof b, "%s: bestelling %d wordt klaargemaakt (nog %d s)", order_.shop.c_str(), order_.number, (int)std::ceil(std::max(0.0f, order_.ready)));
        return b;
    }
    if (order_.stage == Order::READY) {
        char b[120];
        snprintf(b, sizeof b, "%s: bestelling %d is klaar - haal hem op bij de balie", order_.shop.c_str(), order_.number);
        return b;
    }
    return "";
}

void FoodOrder::drawUI(TextRenderer& t, int w, int h, float sc, const Input& in) {
    if (!ui_.open) return;
    const Menu* m = menu(ui_.shop);
    if (!m) { ui_.open = false; return; }
    float W0 = std::min(w * 0.9f, 1000 * sc), H0 = std::min(h * 0.9f, 660 * sc);
    float x0 = (w - W0) / 2, y0 = (h - H0) / 2;
    bool click = in.lClick;
    auto hit = [&](float x, float y, float bw, float bh) { return in.mouseX >= x && in.mouseX <= x + bw && in.mouseY >= y && in.mouseY <= y + bh; };
    auto button = [&](float x, float y, float bw, float bh, const std::string& label, Color4 bg, Color4 fg, float fs) {
        bool over = hit(x, y, bw, bh);
        Color4 c = bg;
        if (over) { c.r = std::min(1.0f, c.r + 0.08f); c.g = std::min(1.0f, c.g + 0.08f); c.b = std::min(1.0f, c.b + 0.08f); }
        t.rect(x, y, bw, bh, c);
        float tw = t.measure(label, fs);
        t.text(x + (bw - tw) / 2, y + (bh - fs * 1.2f) / 2, label, fs, fg);
        return over && click;
    };
    const Color4 BG{0.97f, 0.96f, 0.94f, 0.98f}, DARK{0.15f, 0.15f, 0.16f, 1}, ACC{m->r, m->g, m->b, 1}, WH{1, 1, 1, 1}, GRY{0.85f, 0.85f, 0.83f, 1},
                 MUTE{0.45f, 0.45f, 0.45f, 1}, HI{1.0f, 0.80f, 0.2f, 1};
    auto money = [](float v) { char b[32]; snprintf(b, sizeof b, "EUR %.2f", v); for (char* p = b; *p; p++) if (*p == '.') *p = ','; return std::string(b); };
    t.rect(x0 - 6 * sc, y0 - 6 * sc, W0 + 12 * sc, H0 + 12 * sc, {0, 0, 0, 0.55f});
    t.rect(x0, y0, W0, H0, BG);
    t.rect(x0, y0, W0, 54 * sc, ACC);
    t.text(x0 + 20 * sc, y0 + 12 * sc, ui_.wall ? "Smullers - uit de muur" : ui_.shop + " - bestellen", 26 * sc, WH);
    if (button(x0 + W0 - 150 * sc, y0 + 10 * sc, 136 * sc, 34 * sc, "Annuleren", DARK, WH, 18 * sc)) { ui_.open = false; return; }
    if (ui_.step == 2) {
        t.text(x0 + 40 * sc, y0 + 110 * sc, "Bedankt! Je hebt betaald (pin).", 32 * sc, DARK);
        char buf[200];
        if (ui_.wall) snprintf(buf, sizeof buf, "Je pakt je snack uit het loketje. F = eten.");
        else snprintf(buf, sizeof buf, "Bestelnummer %d - je hoort het als hij klaar is; haal hem op bij de balie.", order_.number);
        t.text(x0 + 40 * sc, y0 + 170 * sc, buf, 20 * sc, DARK);
        if (button(x0 + W0 / 2 - 100 * sc, y0 + 260 * sc, 200 * sc, 56 * sc, "Sluiten", HI, DARK, 22 * sc)) ui_.open = false;
        return;
    }
    // categorieen (snackmuur: alleen snacks)
    float cy = y0 + 70 * sc;
    for (int c = 0; c < (int)m->cats.size(); c++) {
        if (ui_.wall && m->cats[c] != "Snacks") continue;
        bool sel = c == ui_.cat;
        if (button(x0 + 14 * sc, cy, 170 * sc, 50 * sc, m->cats[c], sel ? HI : GRY, DARK, 18 * sc)) ui_.cat = c;
        cy += 58 * sc;
    }
    float gx = x0 + 200 * sc, gy = y0 + 70 * sc, tw = 250 * sc, th = 78 * sc;
    int idx = 0;
    for (size_t i = 0; i < m->items.size(); i++) {
        if (m->items[i].cat != m->cats[ui_.cat]) continue;
        float x = gx + (idx % 2) * (tw + 12 * sc), y = gy + (idx / 2) * (th + 10 * sc);
        idx++;
        t.rect(x, y, tw, th, WH);
        t.rect(x, y, 6 * sc, th, ACC);
        t.text(x + 14 * sc, y + 8 * sc, m->items[i].name, 17 * sc, DARK);
        t.text(x + 14 * sc, y + 34 * sc, money(m->items[i].price), 16 * sc, MUTE);
        float bx = x + tw - 120 * sc, by = y + th - 40 * sc;
        if (button(bx, by, 34 * sc, 30 * sc, "-", GRY, DARK, 20 * sc) && ui_.cart[i] > 0) ui_.cart[i]--;
        std::string q = std::to_string(ui_.cart[i]);
        t.text(bx + 48 * sc - t.measure(q, 18 * sc) / 2, by + 4 * sc, q, 18 * sc, DARK);
        if (button(bx + 64 * sc, by, 34 * sc, 30 * sc, "+", HI, DARK, 20 * sc) && ui_.cart[i] < 9) ui_.cart[i]++;
    }
    float kx = x0 + W0 - 240 * sc, ky = y0 + 70 * sc;
    t.rect(kx, ky, 226 * sc, H0 - 84 * sc, WH);
    t.text(kx + 12 * sc, ky + 8 * sc, "Jouw bestelling", 18 * sc, DARK);
    float total = 0, ly = ky + 40 * sc;
    for (size_t i = 0; i < m->items.size(); i++) {
        if (!ui_.cart[i]) continue;
        total += ui_.cart[i] * m->items[i].price;
        if (ly < ky + H0 - 200 * sc) {
            std::string l = std::to_string(ui_.cart[i]) + "x " + m->items[i].name;
            if (l.size() > 26) l = l.substr(0, 25) + ".";
            t.text(kx + 12 * sc, ly, l, 14 * sc, DARK);
            ly += 20 * sc;
        }
    }
    t.text(kx + 12 * sc, ky + H0 - 190 * sc, "Totaal", 18 * sc, MUTE);
    t.text(kx + 12 * sc, ky + H0 - 166 * sc, money(total), 26 * sc, DARK);
    bool can = total > 0;
    if (button(kx + 10 * sc, ky + H0 - 130 * sc, 206 * sc, 52 * sc, "Afrekenen (pin)", can ? ACC : GRY, WH, 20 * sc) && can) {
        pay();
        ui_.step = 2;
        ui_.doneT = 10;
    }
}

void FoodOrder::testOrder(const std::string& shop, const std::vector<std::string>& names) {
    buildMenus();
    const Menu* m = menu(shop);
    if (!m) return;
    ui_ = UI();
    ui_.shop = shop;
    ui_.cart.assign(m->items.size(), 0);
    for (const std::string& n : names)
        for (size_t i = 0; i < m->items.size(); i++) if (m->items[i].name == n) ui_.cart[i]++;
    pay();
}

std::string FoodOrder::state() const {
    static const char* n[] = {"NONE", "WAIT", "READY", "CARRY"};
    return std::string(n[order_.stage]) + " " + order_.shop + " nr " + std::to_string(order_.number) + " eten:" + std::to_string(order_.food.size());
}
