#include <atomic>
#include <chrono>
#include <thread>
// OV Game - Eindhoven
// Hoofdprogramma: opstarten, hoofdmenu, game-loop, interactie, kaart en HUD.
//
// Opties (handig om te testen; met een van deze opties start het spel meteen, zonder menu):
//   --pos X Z        startpositie (game-coordinaten, meters t.o.v. Eindhoven Centraal)
//   --spawn N        startpunt 1..9 (zie toetsen 1-9)
//   --time HH:MM     kloktijd (dienstregeling en daglicht)
//   --yaw GRADEN     kijkrichting (0 = noord, 90 = oost)
//   --pitch GRADEN
//   --height M       start vliegend op M meter boven het maaiveld
//   --sim S          laat de wereld eerst S seconden doorlopen (treinen en bussen rijden)
//   --ride N         meteen in rijdende trein N (volgorde van binnenkomst) of --bus N in bus N
//   --ridedest NAAM  meteen in de eerstvolgende trein met deze bestemming die op Centraal staat
//   --shot BESTAND   maak na --frames frames een screenshot (PNG) en sluit af (wacht tot alles geladen is)
//   --frames N
//   --menu           (met --shot) het hoofdmenu fotograferen;  --newgame: het scherm 'Nieuw spel'
//   --nohud          geen HUD en minimap (artwork)
//   --map            (met --shot) de kaart open;  --aerial: luchtfoto als ondergrond
//   --dumprail BESTAND   routes en tijden van de dienstregeling wegschrijven
//   --trafficlog BESTAND 20 uur treinverkeer simuleren en controleren (beveiliging, wachttijden)
//   --server URL     wereld van een OV Game server streamen en daar multiplayer spelen (de launcher geeft dit mee)
//   --connect        (met --server) meteen verbinden en spelen;  --password WACHTWOORD
//   --quality Q S    kwaliteit (0 laag..3 ultra) en resolutie-index (0 = 50%..3 = 100%) voor deze keer
#include <algorithm>
#include <map>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../engine/audio.h"
#include "../engine/meshbuilder.h"
#include "../engine/platform.h"
#include "../engine/renderer.h"
#include "../engine/text.h"
#include "busstation.h"
#include "announcer.h"
#include "boards.h"
#include "omroep.h"
#include "character.h"
#include "citybus.h"
#include "buslayout.h"
#include "taxi.h"
#include "roads.h"
#include "mcdonalds.h"
#include "food.h"
#include "cafetaria.h"
#include "spawner.h"
#include "buurt.h"
#include "people.h"
#include <mmsystem.h>
#include "collision.h"
#include "prof.h"
#include "mapview.h"
#include "menu.h"
#include "datastore.h"
#include "netplay.h"
#include "player.h"
#include "railways.h"
#include "signs.h"
#include "sky.h"
#include "station.h"
#include "traffic.h"
#include "train.h"
#include "trainsound.h"
#include "tslayout.h"
#include "tsmodel.h"
#include "world.h"
#include "loading.h"

using namespace WorldFormat;

static std::string exeDir() {
    char buf[MAX_PATH];
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string s(buf);
    return s.substr(0, s.find_last_of("\\/"));
}

static std::string findDataDir() {
    std::string d = exeDir();
    for (int i = 0; i < 3; i++) {
        std::string c = d + "\\data";
        if (GetFileAttributesA((c + "\\world\\world.bin").c_str()) != INVALID_FILE_ATTRIBUTES) return c;
        d = d.substr(0, d.find_last_of("\\/"));
    }
    return exeDir() + "\\data";
}

static std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return buf;
}

static std::string mmss(float s) {
    int t = (int)std::max(0.0f, s + 0.5f);
    return fmt("%d:%02d", t / 60, t % 60);
}
static std::string hhmm(double clock) {
    int m = (int)std::floor(clock / 60.0);
    m = ((m % 1440) + 1440) % 1440;
    return fmt("%02d:%02d", m / 60, m % 60);
}

// Vaste startpunten. frame: 0 = Centraal (u, v), 1 = Strijp-S (u, v), 2 = Best (level 0 hal / 1 perron), 3 = busstation
struct Spawn { const char* name; float u, v; int level; float yawDeg; int frame; };
static const Spawn SPAWNS[] = {
    {"Eindhoven Centraal - Stationsplein Noord", 10.0f, 76.0f, 0, 168, 0},
    {"Eindhoven Centraal - Passage", 2.0f, 35.0f, 0, 168, 0},
    {"Eindhoven Centraal - Perron 3/4", 45.0f, 0.4f, 1, 258, 0},
    {"Eindhoven Centraal - Zuidhal", 8.0f, -84.0f, 0, -12, 0},
    {"Eindhoven Strijp-S - Tunnel", 108.5f, -22.0f, 0, 49, 1},
    {"Eindhoven Strijp-S - Perron 2/3", 40.0f, -0.3f, 1, -41, 1},
    {"Best - Perron", 0, 0, 1, 150, 2},
    {"Best - Stationshal", 0, 0, 0, 150, 2},
    {"Busstation Eindhoven Centraal", 0, 0, 0, 0, 3},
    {"Boxtel - Perron", 0, 0, 1, 0, 4},
    {"Vught - Perron", 0, 0, 1, 0, 4},
    {"'s-Hertogenbosch - Perron", 0, 0, 1, 0, 4},
    {"Zaltbommel - Perron", 0, 0, 1, 0, 4},
    {"Geldermalsen - Perron", 0, 0, 1, 0, 4},
    {"Culemborg - Perron", 0, 0, 1, 0, 4},
    {"Houten Castellum - Perron", 0, 0, 1, 0, 4},
    {"Houten - Perron", 0, 0, 1, 0, 4},
    {"Utrecht Lunetten - Perron", 0, 0, 1, 0, 4},
    {"Utrecht Vaartsche Rijn - Perron", 0, 0, 1, 0, 4},
    {"Utrecht Centraal - Stationshal", 0, 0, 0, 0, 5},
    {"Utrecht Centraal - Perron 18/19", 0, 0, 1, 0, 5},
    {"Utrecht Overvecht - Perron", 0, 0, 1, 0, 4},
    {"Bilthoven - Perron", 0, 0, 1, 0, 4},
    {"Den Dolder - Perron", 0, 0, 1, 0, 4},
    {"Amersfoort Centraal - Perron", 0, 0, 1, 0, 4},
    {"Amersfoort Schothorst - Perron", 0, 0, 1, 0, 4},
    {"Amersfoort Vathorst - Perron", 0, 0, 1, 0, 4},
    {"Nijkerk - Perron", 0, 0, 1, 0, 4},
    {"Putten - Perron", 0, 0, 1, 0, 4},
    {"Ermelo - Perron", 0, 0, 1, 0, 4},
    {"Harderwijk - Perron", 0, 0, 1, 0, 4},
    {"Nunspeet - Perron", 0, 0, 1, 0, 4},
    {"'t Harde - Perron", 0, 0, 1, 0, 4},
    {"Wezep - Perron", 0, 0, 1, 0, 4},
    {"Zwolle - Perron", 0, 0, 1, 0, 4},
    {"Helmond Brandevoort - Perron", 0, 0, 1, 0, 4},
    {"Helmond 't Hout - Perron", 0, 0, 1, 0, 4},
    {"Helmond - Perron", 0, 0, 1, 0, 4},
    {"Helmond Brouwhuis - Perron", 0, 0, 1, 0, 4},
    {"Utrecht Zuilen - Perron", 0, 0, 1, 0, 4},
    {"Maarssen - Perron", 0, 0, 1, 0, 4},
    {"Breukelen - Perron", 0, 0, 1, 0, 4},
    {"Abcoude - Perron", 0, 0, 1, 0, 4},
    {"Amsterdam Holendrecht - Perron", 0, 0, 1, 0, 4},
    {"Amsterdam Bijlmer ArenA - Perron", 0, 0, 1, 0, 4},
    {"Duivendrecht - Perron", 0, 0, 1, 0, 4},
    {"Amsterdam Amstel - Perron", 0, 0, 1, 0, 4},
    {"Amsterdam Muiderpoort - Perron", 0, 0, 1, 0, 4},
    {"Amsterdam Centraal - Perron", 0, 0, 1, 0, 4},
    {"Amsterdam Sloterdijk - Perron", 0, 0, 1, 0, 4},
    {"Zaandam - Perron", 0, 0, 1, 0, 4},
    {"Koog aan de Zaan - Perron", 0, 0, 1, 0, 4},
    {"Zaandijk Zaanse Schans - Perron", 0, 0, 1, 0, 4},
    {"Wormerveer - Perron", 0, 0, 1, 0, 4},
    {"Krommenie-Assendelft - Perron", 0, 0, 1, 0, 4},
    {"Uitgeest - Perron", 0, 0, 1, 0, 4},
    {"Castricum - Perron", 0, 0, 1, 0, 4},
    {"Heiloo - Perron", 0, 0, 1, 0, 4},
    {"Alkmaar - Perron", 0, 0, 1, 0, 4},
    {"Zwolle - Reizigerstunnel", 0, 0, 0, 0, 6},
};
static const int NSPAWN = sizeof(SPAWNS) / sizeof(SPAWNS[0]);


// Laptops met twee videokaarten (NVIDIA Optimus / AMD Switchable Graphics): zonder deze exports start Windows het spel
// op de zuinige ingebouwde Intel/AMD-graphics in plaats van de echte videokaart (bijv. RTX 3050 Laptop). De drivers
// kijken bij het starten van het proces of het .exe deze symbolen exporteert.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

// grafische kwaliteit (Opties): renderresolutie en fps-limiet per keuze, en het raden van een startwaarde
static const int SCALE_PCT[4] = {50, 67, 75, 100};
static const int FPS_LIMIT[4] = {30, 40, 60, 0};
static int guessQuality(std::string gpu) {
    for (char& c : gpu) c = (char)tolower((unsigned char)c);
    auto has = [&](const char* k) { return gpu.find(k) != std::string::npos; };
    if (has("llvmpipe") || has("softpipe") || has("swiftshader") || has("gdi generic") || has("microsoft basic")) return 0;
    // Steam Deck (AMD Custom GPU 0405 / Van Gogh), Intel en AMD ingebouwde graphics
    if (has("custom gpu") || has("vangogh") || has("van gogh") || has("intel") || has("vega 8") || has("vega 6") || has("vega 3") ||
        has("radeon(tm) graphics") || has("radeon graphics") || has("mali") || has("adreno"))
        return 1;
    return 2;
}

std::function<void(float)> Loading::hook;
static const auto g_t0 = std::chrono::steady_clock::now();  // opstarttijd ([tijd]-regels)
static void tlog(const char* what) {
    printf("[tijd] %s: %.2f s sinds start\n", what, std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count());
    fflush(stdout);
}

int main(int argc, char** argv) {
    float startX = 0, startZ = 0, startYaw = 0, startPitch = 0, startHeight = -1, simTime = 0;
    bool noHud = false;  // --nohud: geen HUD/minimap (screenshots voor artwork)
    bool customPos = false, yawSet = false, direct = false, shotMenu = false, shotNewGame = false, shotMap = false, shotAerial = false, shotHover = false;
    int spawn = 1, rideTrain = 0, rideBus = 0, startMinutes = -1;
    float mapScale = 0, forceY = -1e9f;
    float tv[6] = {-1, 0, 0, 10, 0, 2};  // --tv trein rijtuig lz afstand hoek hoogte (testcamera)
    std::string tvType;
    bool tvIn = false;
    Train* tvTrain = nullptr;            // testcamera: deze trein krijgt de binnenschermen (alsof de speler erin zit)
    const char* shotPath = nullptr;
    const char* rideDest = nullptr;
    std::string serverArg, passwordArg;
    bool noStations = false;  // test: stationsmodellen niet tekenen
    bool autoConnect = false;
    int shotFrames = 30;
    for (int i = 1; i < argc; i++) {
        auto arg = [&](const char* n) { return strcmp(argv[i], n) == 0 && i + 1 < argc; };
        if (arg("--pos") && i + 2 < argc) { startX = (float)atof(argv[++i]); startZ = (float)atof(argv[++i]); customPos = direct = true; }
        else if (arg("--spawn")) { spawn = atoi(argv[++i]); direct = true; }
        else if (arg("--yaw")) { startYaw = (float)atof(argv[++i]); yawSet = true; }
        else if (arg("--pitch")) startPitch = (float)atof(argv[++i]);
        else if (arg("--height")) startHeight = (float)atof(argv[++i]);
        else if (arg("--sim")) simTime = (float)atof(argv[++i]);
        else if (arg("--ride")) { rideTrain = atoi(argv[++i]); direct = true; }
        else if (arg("--ridedest")) { rideDest = argv[++i]; direct = true; }
        else if (arg("--bus")) { rideBus = atoi(argv[++i]); direct = true; }
        else if (arg("--shot")) shotPath = argv[++i];
        else if (arg("--frames")) shotFrames = atoi(argv[++i]);
        else if (arg("--time")) {
            int h = 0, m = 0;
            sscanf(argv[++i], "%d:%d", &h, &m);
            startMinutes = h * 60 + m;
        }
        else if (arg("--server")) serverArg = argv[++i];
        else if (arg("--password")) passwordArg = argv[++i];
        else if (strcmp(argv[i], "--connect") == 0) autoConnect = true;
        else if (strcmp(argv[i], "--nostations") == 0) noStations = true;
        else if (strcmp(argv[i], "--menu") == 0) shotMenu = true;
        else if (strcmp(argv[i], "--nohud") == 0) noHud = true;
        else if (strcmp(argv[i], "--newgame") == 0) shotMenu = shotNewGame = true;
        else if (strcmp(argv[i], "--map") == 0) shotMap = true;
        else if (strcmp(argv[i], "--aerial") == 0) shotAerial = true;
        else if (strcmp(argv[i], "--hover") == 0) shotHover = true;  // test: muis op het voertuig het dichtst bij het kaartmidden
        else if (arg("--mapscale")) mapScale = (float)atof(argv[++i]);
        else if (arg("--y")) forceY = (float)atof(argv[++i]);
        else if (strcmp(argv[i], "--tv") == 0 && i + 6 < argc) { for (int k = 0; k < 6; k++) tv[k] = (float)atof(argv[++i]); direct = true; }
        else if (arg("--tvtype")) { tvType = argv[++i]; direct = true; }
        else if (strcmp(argv[i], "--tvin") == 0) tvIn = true;  // met --tvtype/--tv: in de trein (rijtuig, lz), kijkhoek = hoek
    }
    if (shotPath && !shotMenu) direct = true;

    if (!Platform::init("OV Game - Eindhoven", 1600, 900)) {
        MessageBoxA(nullptr, "OpenGL 3.3 kon niet worden gestart.", "OV Game", MB_OK | MB_ICONERROR);
        return 1;
    }
    // instellingen (data\instellingen.txt): venstermodus en vsync; testopnames (--shot) altijd in een venster
    const std::string settingsPath = findDataDir() + "\\instellingen.txt";
    int setWindowMode = 0, setRealism = 1;
    std::string setServer;
    bool setVsync = true;
    int setQuality = -1, setScale = -1, setFps = 3;
    bool setAlwaysLight = false;  // daglicht: altijd licht
    bool setQualityLock = false; // vinkje "vastzetten": anders past de kwaliteit zich aan om 60 fps te halen
    int setQualityAuto = 1;      // 1 = kwaliteit is door het spel gekozen (niet zelf aangepast): opnieuw kiezen als de videokaart wisselt
    std::string setGpu;          // videokaart waarvoor die keuze gemaakt is  // -1 = nog niet gekozen: bij de eerste start raden aan de hand van de videokaart
    if (FILE* f = fopen(settingsPath.c_str(), "r")) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            int v;
            if (sscanf(line, "venster = %d", &v) == 1) setWindowMode = std::max(0, std::min(2, v));
            else if (sscanf(line, "vsync = %d", &v) == 1) setVsync = v != 0;
            else if (sscanf(line, "kwaliteitauto = %d", &v) == 1) setQualityAuto = v != 0;
            else if (sscanf(line, "kwaliteitvast = %d", &v) == 1) setQualityLock = v != 0;
            else if (strncmp(line, "videokaart = ", 13) == 0) {
                setGpu = line + 13;
                while (!setGpu.empty() && (setGpu.back() == '\n' || setGpu.back() == '\r' || setGpu.back() == ' ')) setGpu.pop_back();
            }
            else if (sscanf(line, "kwaliteit = %d", &v) == 1) setQuality = std::max(0, std::min(3, v));
            else if (sscanf(line, "resolutie = %d", &v) == 1) setScale = v <= 50 ? 0 : v <= 67 ? 1 : v <= 75 ? 2 : 3;
            else if (sscanf(line, "fpslimiet = %d", &v) == 1) setFps = v <= 0 ? 3 : v <= 30 ? 0 : v <= 40 ? 1 : v <= 60 ? 2 : 3;
            else if (sscanf(line, "altijdlicht = %d", &v) == 1) setAlwaysLight = v != 0;
            else if (sscanf(line, "treinrealisme = %d", &v) == 1) setRealism = std::max(0, std::min(2, v));
            else if (strncmp(line, "server = ", 9) == 0) {
                setServer = line + 9;
                while (!setServer.empty() && (setServer.back() == '\n' || setServer.back() == '\r' || setServer.back() == ' ')) setServer.pop_back();
            }
        }
        fclose(f);
    }
    auto saveSettings = [&]() {
        if (FILE* f = fopen(settingsPath.c_str(), "w")) {
            fprintf(f, "# OV Game instellingen\n# venster: 0 = venster, 1 = volledig scherm (venster), 2 = volledig scherm\nvenster = %d\nvsync = %d\n"
                       "# kwaliteit: 0 = laag, 1 = middel, 2 = hoog, 3 = ultra; resolutie van de 3D-wereld in procenten (50/67/75/100)\n"
                       "kwaliteit = %d\nresolutie = %d\n# kwaliteitauto = 1: door het spel gekozen voor deze videokaart (wisselt mee met de videokaart)\n"
                       "kwaliteitauto = %d\nvideokaart = %s\n# kwaliteitvast = 0: kwaliteit en resolutie passen zich vanzelf aan om 60 fps te halen; 1 = vast\nkwaliteitvast = %d\n# fpslimiet: 30, 40, 60 of 0 (geen)\nfpslimiet = %d\n# altijdlicht: 1 = het blijft licht (de klok loopt wel door)\naltijdlicht = %d\n"
                       "# treinrealisme: 0 = simpel, 1 = middel, 2 = zo echt mogelijk\ntreinrealisme = %d\n"
                       "# laatst gebruikte multiplayer-server\nserver = %s\n",
                    setWindowMode, setVsync ? 1 : 0, std::max(0, setQuality), SCALE_PCT[std::max(0, setScale)], setQualityAuto, setGpu.c_str(), setQualityLock ? 1 : 0, FPS_LIMIT[setFps], setAlwaysLight ? 1 : 0, setRealism, setServer.c_str());
            fclose(f);
        }
    };
    Train::defaultRealism = setRealism;
    // personages (data\personages.txt): een regel per personage, "actief=N" kiest het jouwe
    const std::string charPath = findDataDir() + "\\personages.txt";
    std::vector<Appearance> chars;
    int activeChar = 0;
    if (FILE* f = fopen(charPath.c_str(), "r")) {
        char line[1024];
        while (fgets(line, sizeof line, f)) {
            std::string l(line);
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            if (l.rfind("actief=", 0) == 0) activeChar = atoi(l.c_str() + 7);
            else if (!l.empty() && l[0] != '#') {
                Appearance a;
                if (a.parse(l)) chars.push_back(a);
            }
        }
        fclose(f);
    }
    if (chars.empty()) {
        Appearance a = Appearance::random(20261117);
        a.age = 2;
        a.name = "Speler";
        chars.push_back(a);
    }
    activeChar = std::max(0, std::min(activeChar, (int)chars.size() - 1));
    auto saveChars = [&]() {
        if (FILE* f = fopen(charPath.c_str(), "w")) {
            fprintf(f, "# OV Game personages (personage-editor in het hoofdmenu)\nactief=%d\n", activeChar);
            for (const Appearance& a : chars) fprintf(f, "%s\n", a.serialize().c_str());
            fclose(f);
        }
    };
    if (!shotPath) Platform::setWindowMode(setWindowMode);
    for (int i = 1; i + 1 < argc; i++)  // test: venstermodus forceren (ook bij --shot), wordt niet opgeslagen
        if (strcmp(argv[i], "--windowmode") == 0) Platform::setWindowMode(atoi(argv[i + 1]));
    Platform::setVSync(setVsync);
    timeBeginPeriod(1);  // Sleep(1) = 1 ms (fps-limiet)
    Renderer renderer;
    renderer.init();
    // eerste start: kwaliteit raden aan de hand van de videokaart (Steam Deck, ingebouwde graphics, software-OpenGL)
    std::string gpuName = (const char*)glGetString(GL_RENDERER);
    if (setQuality < 0 || setScale < 0 || (setQualityAuto && setGpu != gpuName)) {
        int gq = guessQuality(gpuName);
        if (setQuality < 0 || setQualityAuto) setQuality = gq;
        if (setScale < 0 || setQualityAuto) setScale = gq == 0 ? 1 : 3;
        setGpu = gpuName;
        if (!shotPath) saveSettings();
    }
    for (int i = 1; i + 2 < argc; i++)  // test: --quality Q S (kwaliteit 0..3, resolutie-index 0..3), wordt niet opgeslagen
        if (strcmp(argv[i], "--quality") == 0) { setQuality = std::max(0, std::min(3, atoi(argv[i + 1]))); setScale = std::max(0, std::min(3, atoi(argv[i + 2]))); }
    TextRenderer text;
    text.init();
    // ---- laadscherm: stappen met een gewicht (ongeveer de duur in seconden), een balk voor alles en een voor de stap ----
    struct LoadStep { const char* label; float weight; };
    static const LoadStep LOAD_STEPS[] = {{"Wereld laden", 1.2f}, {"Stations bouwen", 4.8f}, {"Spoor en bovenleiding aanleggen", 5.0f},
                                          {"Bussen, wegen en gebouwen", 2.2f}, {"Dienstregeling laden", 0.3f}, {"Borden en kaart", 1.1f},
                                          {"Treinen klaarzetten", 0.6f}, {"Personages en menu", 2.2f}};
    const int NLOAD = (int)(sizeof LOAD_STEPS / sizeof LOAD_STEPS[0]);
    int loadStep = -1;        // >= 0: bezig met opstarten (laadscherm met balken)
    float loadFrac = 0;       // voortgang binnen de stap
    double loadLastDraw = -1, loadLastTick = -1;
    std::string loadNote;     // extra regel (bijv. downloaden)
    const bool loadGapLog = getenv("OV_LOADGAP") != nullptr;  // test: gaten zonder tick melden (venster zou haperen)
    auto loadingScreen = [&](const std::string& s) {
        int w = Platform::width(), h = Platform::height();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, w, h);
        glClearColor(0.05f, 0.07f, 0.11f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        text.begin(w, h);
        float ui = h / 900.0f;
        text.text((w - text.measure("OV Game", 64 * ui)) / 2, h / 2.0f - 110 * ui, "OV Game", 64 * ui, {1, 0.8f, 0.1f, 1});
        if (loadStep >= 0) {
            float total = 0, done = 0;
            for (int k = 0; k < NLOAD; k++) {
                total += LOAD_STEPS[k].weight;
                if (k < loadStep) done += LOAD_STEPS[k].weight;
            }
            done += LOAD_STEPS[loadStep].weight * loadFrac;
            float all = clampf(done / total, 0, 1);
            float bw = std::min(720 * ui, w * 0.8f), bx = (w - bw) / 2, by = h / 2.0f;
            std::string l1 = fmt("%s...", LOAD_STEPS[loadStep].label);
            text.text((w - text.measure(l1, 28 * ui)) / 2, by - 6 * ui, l1, 28 * ui, {1, 1, 1, 1});
            // balk voor alles
            float y1 = by + 34 * ui;
            text.rect(bx, y1, bw, 22 * ui, {1, 1, 1, 0.12f});
            text.rect(bx, y1, bw * all, 22 * ui, {1, 0.8f, 0.1f, 1});
            std::string pc = fmt("%d%%", (int)(all * 100 + 0.5f));
            text.text(bx + bw + 12 * ui, y1 + 1 * ui, pc, 18 * ui, {1, 1, 1, 0.8f});
            // balk voor de stap
            float y2 = y1 + 34 * ui;
            text.rect(bx, y2, bw, 8 * ui, {1, 1, 1, 0.12f});
            text.rect(bx, y2, bw * clampf(loadFrac, 0, 1), 8 * ui, {0.45f, 0.7f, 1, 1});
            std::string st = fmt("Stap %d van %d", loadStep + 1, NLOAD);
            text.text((w - text.measure(st, 18 * ui)) / 2, y2 + 22 * ui, st, 18 * ui, {1, 1, 1, 0.6f});
            std::string note = !s.empty() ? s : loadNote;
            if (!note.empty()) text.text((w - text.measure(note, 18 * ui)) / 2, y2 + 48 * ui, note, 18 * ui, {1, 1, 1, 0.6f});
        } else {
            text.text((w - text.measure(s, 28 * ui)) / 2, h / 2.0f, s, 28 * ui, {1, 1, 1, 1});
        }
        text.end();
        Platform::swap();
    };
    // tick tijdens het opstarten: berichten verwerken (venster blijft reageren) en hooguit 25x per seconde tekenen
    Loading::hook = [&](float f) {
        if (loadStep < 0) return;
        if (f >= 0) loadFrac = std::max(loadFrac, std::min(1.0f, f));
        double now = Platform::time();
        if (loadGapLog && loadLastTick >= 0 && now - loadLastTick > 0.3)
            printf("[laden] %.2f s zonder tick (stap %d %s, %.0f%%)\n", now - loadLastTick, loadStep, LOAD_STEPS[loadStep].label, loadFrac * 100);
        loadLastTick = now;
        if (now - loadLastDraw < 0.04) return;
        loadLastDraw = now;
        if (!Platform::pump()) ExitProcess(0);  // venster gesloten tijdens het laden
        loadingScreen("");
    };
    auto loadingStep = [&](int k) {
        loadStep = k;
        loadFrac = 0;
        loadLastDraw = -1;  // meteen tekenen
        Loading::tick(0);
    };
    loadingStep(0);

    World world;
    // grafische kwaliteit toepassen (bij de start en na een wijziging in Opties)
    auto applyQuality = [&]() {
        static const int SAMPLES[4] = {0, 2, 4, 8};
        static const float MAXDD[4] = {700, 1100, 1500, 1500};
        static const float DETAIL[4] = {0.45f, 0.6f, 0.7f, 0.85f};
        static const float NEAR_[4] = {70, 110, 150, 220};
        renderer.setQuality(SAMPLES[setQuality], SCALE_PCT[setScale] / 100.0f);
        world.maxDrawDistance = MAXDD[setQuality];
        world.detailFactor = DETAIL[setQuality];
        world.nearDistance = NEAR_[setQuality];
        world.drawDistance = std::min(world.drawDistance, world.maxDrawDistance);
        world.fogDistance = 1300.0f * clampf(world.drawDistance / 1500.0f, 0.35f, 1.0f);
    };
    applyQuality();
    std::string err;
    std::string dataDir = findDataDir();
    // wereldbestanden: van de server (streaming) of lokaal
    std::string streamError;
    if (!serverArg.empty()) {
        loadingScreen("Verbinden met " + Net::normalizeBase(serverArg) + "...");
        if (!DataStore::initRemote(serverArg, dataDir, streamError)) {
            DataStore::initLocal(dataDir);
            if (GetFileAttributesA((dataDir + "\\world\\tiles").c_str()) == INVALID_FILE_ATTRIBUTES)
                Platform::showError((streamError + "\n\nZonder server is er geen wereld om te laden.").c_str());
        }
        if (setServer != Net::normalizeBase(serverArg)) { setServer = Net::normalizeBase(serverArg); saveSettings(); }
    } else {
        DataStore::initLocal(dataDir);
    }
    World::preloadTick = [&]() {
        Platform::pump();
        DataStore::Stats st = DataStore::stats();
        if (DataStore::remote() && st.active > 0) {
            if (loadStep >= 0) loadNote = fmt("Omgeving wordt gedownload...  %.1f MB", st.bytes / 1048576.0);
            else loadingScreen(fmt("Omgeving wordt gedownload...  %.1f MB", st.bytes / 1048576.0));
        }
    };
    tlog("voor wereld");
    if (!world.load(dataDir, err)) { Platform::showError(err.c_str()); return 1; }
    tlog("wereld geladen");

    Collision collision;
    SignAtlas atlas;
    atlas.begin();
    auto tStart = std::chrono::steady_clock::now();
    auto since = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - tStart).count(); };
    // spoornet (alleen rekenwerk) in een tweede thread, tegelijk met de stations (OpenGL: hoofdthread)
    Railways railways;
    std::thread railThread([&]() { railways.build(world); });
    Stations stations;
    loadingStep(1);
    stations.build(world, collision, atlas);
    if (const char* sc = getenv("OV_TERRSCAN")) {
        // test: plekken waar het terrein net boven een beloopbare vloer ligt (daar loop je onzichtbaar omhoog)
        float cx = 0, cz = 0, r = 60;
        sscanf(sc, "%f %f %f", &cx, &cz, &r);
        for (float x = cx - r; x <= cx + r; x += 0.5f)
            for (float z = cz - r; z <= cz + r; z += 0.5f) {
                float fl = collision.floorAt(x, z, 40.0f);
                if (fl < -1e8f) continue;
                float lowest = collision.floorAt(x, z, fl - 0.5f);  // ook een lagere vloer (perron onder de hal)?
                float g = world.heightAt(x, z);
                for (float f : {fl, lowest})
                    if (f > -1e8f && g > f + 0.03f && g < f + 2.5f) printf("TERRSCAN %.1f %.1f vloer %.2f terrein %.2f\n", x, z, f, g);
            }
        for (float x = cx - r; x <= cx + r; x += 0.25f)
            for (float z = cz - r; z <= cz + r; z += 0.25f) {
                // gat: op perronhoogte geen vloer en geen grond (daar val je door)
                float f = collision.floorAt(x, z, 11.0f), g = world.heightAt(x, z);
                if (f < 8.0f && g < 8.0f) printf("GATSCAN %.2f %.2f\n", x, z);
            }
        fflush(stdout);
    }
    printf("[tijd] stations %.1f s\n", since());
    loadingStep(2);
    while (railways.progress() < 1.0f) {  // wachten op het spoor, ondertussen het laadscherm bijwerken
        Loading::tick(railways.progress());
        Sleep(10);
    }
    railThread.join();
    railways.upload();
    printf("[tijd] spoor %.1f s\n", since());
    loadingStep(3);
    BusStation busStation;
    busStation.build(world);
    Loading::tick(0.15f);
    BusFleet buses;
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        buses.build(world, atlas, dataDir, st.wDayOfWeek);  // dienstregeling van vandaag (ma-vr / za / zo)
    }
    Loading::tick(0.35f);
    RoadDressing roads;
    roads.build(world, dataDir);
    Loading::tick(0.6f);
    printf("[tijd] wegen %.1f s\n", since());
    Taxi::decks = &roads;
    TaxiFleet taxis;
    taxis.build(world, dataDir);
    Buurt buurt;  // woonbuurt in detail (data/bus/buurt.txt)
    buurt.build(world, collision, dataDir);
    Spawner spawner;  // spawnmenu (J): eigen treinen en bussen neerzetten
    FoodOrder food;  // bestellen bij Burger King, Smullers en Starbucks (Eindhoven Centraal) en de cafetaria's in Bergeijk
    Cafetarias cafetarias;
    {
        std::vector<FoodCounter> counters = stations.foodCounters;
        cafetarias.build(world, collision, counters);
        food.setCounters(counters);
    }
    McDonalds mcd;  // McDonald's Noord Brabantlaan (binnen lopen, bestelzuilen, bediening aan tafel, McDrive)
    mcd.build(world, collision);
    Omroep omroep;                // treinomroep: station en trein (fragmenten uit audio/trein)
    Announcer announcer;          // bus: fragmenten uit audio/bus, op aanvraag van de server (DataStore)
    announcer.setDir("audio/bus");
    buses.setAnnouncer(&announcer);
    for (int i = 1; i < argc; i++)  // test: omroep (met gong en filter) naar een WAV-bestand: --dumpclip naam bestand
        if (strcmp(argv[i], "--dumpclip") == 0 && i + 2 < argc) {
            // fragment (of "deel1|deel2|..." als treinomroep, paden relatief aan data\\) ophalen en afspelen
            std::string a = argv[i + 1];
            if (a.find('/') == std::string::npos) announcer.say(a);
            else {
                std::vector<std::string> parts;
                for (size_t q = 0, e; q <= a.size(); q = e + 1) { e = a.find('|', q); if (e == std::string::npos) e = a.size(); parts.push_back(a.substr(q, e - q)); }
                announcer.sayParts(parts);
            }
            for (int w = 0; w < 600 && !announcer.busy(); w++) { announcer.update(0.0f); Sleep(20); }
            std::vector<float> buf;
            std::vector<float> blk(2 * 1024);
            while (announcer.busy() && buf.size() < 44100 * 2 * 30) {
                std::fill(blk.begin(), blk.end(), 0.0f);
                announcer.mix(blk.data(), 1024);
                buf.insert(buf.end(), blk.begin(), blk.end());
            }
            FILE* wf = fopen(argv[i + 2], "wb");
            if (wf) {
                uint32_t n = (uint32_t)buf.size(), bytes = n * 2, v32;
                uint16_t v16;
                fwrite("RIFF", 1, 4, wf); v32 = 36 + bytes; fwrite(&v32, 4, 1, wf); fwrite("WAVEfmt ", 1, 8, wf);
                v32 = 16; fwrite(&v32, 4, 1, wf); v16 = 1; fwrite(&v16, 2, 1, wf); v16 = 2; fwrite(&v16, 2, 1, wf);
                v32 = 44100; fwrite(&v32, 4, 1, wf); v32 = 44100 * 4; fwrite(&v32, 4, 1, wf); v16 = 4; fwrite(&v16, 2, 1, wf); v16 = 16; fwrite(&v16, 2, 1, wf);
                fwrite("data", 1, 4, wf); fwrite(&bytes, 4, 1, wf);
                for (float x : buf) { int16_t s = (int16_t)std::max(-32767.0f, std::min(32767.0f, x * 32767.0f)); fwrite(&s, 2, 1, wf); }
                fclose(wf);
            }
            return 0;
        }
    for (int i = 1; i < argc; i++)  // test: treingeluid van een rit (staan, deuren dicht, optrekken, remmen) naar WAV
        if (strcmp(argv[i], "--dumptrainsound") == 0 && i + 3 < argc) {
            // --dumptrainsound SET|synth in|out bestand.wav
            const SoundSet* rec = strcmp(argv[i + 1], "synth") ? SoundSet::loadNow(argv[i + 1]) : nullptr;
            if (strcmp(argv[i + 1], "synth") && !rec) { fprintf(stderr, "geluidsset %s niet gevonden\n", argv[i + 1]); return 1; }
            bool in = !strcmp(argv[i + 2], "in");
            TrainSound ts;
            TrainSoundState st;
            st.id = 1;
            st.soundSet = argv[i + 1];
            st.doors = 1;
            float v = 0;
            const int BLK = 1024;
            std::vector<float> buf, blk(2 * BLK);
            double t = 0;
            for (int b = 0; t < 132.0; b++, t += (double)BLK / 44100) {
                float dt = (float)BLK / 44100;
                if (t < 15) { st.effort = 0; v = 0; }
                else if (t < 58) { st.effort = 1; v = std::min(38.9f, v + 0.9f * dt); }
                else if (t < 75) st.effort = 0.12f;
                else if (v > 0) { st.effort = v > 0.3f ? -0.8f : -0.3f; v = std::max(0.0f, v - 0.8f * dt); if (v <= 0) st.effort = 0; }
                st.speed = v;
                if (t >= 9 && st.whistleEvents == 0) st.whistleEvents = 1;
                st.beeping = t >= 8 && t < 13.3;
                if (t >= 10.5 && t < 15) st.doors = std::max(0.0f, st.doors - dt / 2.8f);
                if (t >= 125) st.doors = std::min(1.0f, st.doors + dt / 2.5f);
                st.doorMove = st.doors > 0 && st.doors < 1 ? 1.0f : 0.0f;
                ts.set(st, in ? 1.0f : 0.45f, 0.0f, in, rec);
                std::fill(blk.begin(), blk.end(), 0.0f);
                ts.mix(blk.data(), BLK);
                buf.insert(buf.end(), blk.begin(), blk.end());
            }
            FILE* wf = fopen(argv[i + 3], "wb");
            if (wf) {
                uint32_t n = (uint32_t)buf.size(), bytes = n * 2, v32;
                uint16_t v16;
                fwrite("RIFF", 1, 4, wf); v32 = 36 + bytes; fwrite(&v32, 4, 1, wf); fwrite("WAVEfmt ", 1, 8, wf);
                v32 = 16; fwrite(&v32, 4, 1, wf); v16 = 1; fwrite(&v16, 2, 1, wf); v16 = 2; fwrite(&v16, 2, 1, wf);
                v32 = 44100; fwrite(&v32, 4, 1, wf); v32 = 44100 * 4; fwrite(&v32, 4, 1, wf); v16 = 4; fwrite(&v16, 2, 1, wf); v16 = 16; fwrite(&v16, 2, 1, wf);
                fwrite("data", 1, 4, wf); fwrite(&bytes, 4, 1, wf);
                for (float x : buf) { int16_t s = (int16_t)std::max(-32767.0f, std::min(32767.0f, x * 32767.0f)); fwrite(&s, 2, 1, wf); }
                fclose(wf);
            }
            return 0;
        }
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--dumprail") || !strcmp(argv[i], "--trafficlog")) Traffic::verbose = true;
    // Dienstregeling: materieel en borden nu (hoofdthread); de routes en tijden komen uit de vooraf berekende cache
    // (data/world/timetable.bin, meegeleverd en voor elke release opnieuw gemaakt met --buildtimetable) of, als die er niet
    // is of niet bij deze spoordata hoort, worden ze in de achtergrond uitgerekend terwijl het menu al te zien is.
    Traffic traffic;
    traffic.prepare(atlas);
    const std::string ttFile = dataDir + "\\world\\timetable.bin", ttLocal = dataDir + "\\world\\timetable.local.bin";
    bool buildTT = false;
    bool asyncTT = !shotPath && !direct;  // gewoon opstarten naar het menu; tests en directe starts wachten
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--buildtimetable")) buildTT = true;
        static const char* OK[] = {"--server", "--password", "--connect", "--windowmode", "--quality"};
        if (argv[i][0] == '-' && argv[i][1] == '-') {
            bool ok = false;
            for (const char* o : OK) if (!strcmp(argv[i], o)) ok = true;
            if (!ok) asyncTT = false;
        }
    }
    printf("[tijd] voor dienstregeling %.1f s\n", since());
    bool trainOk = false;
    std::atomic<bool> ttDone{false};
    bool ttResult = false;
    std::thread ttThread;
    auto ttWork = [&]() {
        // eerst de meegeleverde cache, dan een eigen (lokaal opgebouwde); anders uitrekenen en lokaal bewaren
        std::string e;
        bool ok = traffic.build(world, railways, stations, e, buildTT ? "" : ttFile + "|" + ttLocal, buildTT ? ttFile : ttLocal);
        if (!ok) err = e;
        ttResult = ok;
        ttDone = true;
    };
    loadingStep(4);
    if (asyncTT && !buildTT) {
        ttThread = std::thread(ttWork);
    } else {
        if (loadStep < 0) loadingScreen("Dienstregeling wordt opgebouwd...");
        ttWork();
        trainOk = ttResult;
        printf("[tijd] dienstregeling klaar %.1f s\n", since());
        if (buildTT) {
            printf("%s\n", trainOk ? "Dienstregeling opgebouwd." : ("FOUT: " + err).c_str());
            return trainOk ? 0 : 1;
        }
        if (!trainOk && !shotPath) Platform::showError(err.c_str());
    }
    fflush(stdout);
    loadingStep(5);
    world.setSignTexture(atlas.finish());
    tlog("bordenatlas");
    Boards boards;  // elektronische NS-borden en binnenschermen (dynamische textuur)
    if (!boards.init()) printf("Borden: framebuffer niet compleet\n");
    world.setBoardTexture(boards.texture());
    tlog("lcd-borden");
    MapView map;
    map.init(dataDir, world);
    map.addPoi({"McDonald's", WorldFormat::gameX(157436.3), WorldFormat::gameZ(383009.0), 0});
    cafetarias.addToMap(map);
    tlog("kaart init");
    map.addPlatforms(stations.centraalPlatforms());
    tlog("dienstregeling + borden + kaart");
    loadingStep(6);
    People people;
    people.init(64);
    people.setPlayer(chars[activeChar]);
    CharacterRenderer charR;
    charR.init();
    buses.setLookCount(people.poolSize());
    TrainPeople tpeople;
    CharModel preview;  // voorbeeld in de personage-editor
    int camMode = 0;    // F5: 0 eerste persoon, 1 achter je, 2 voor je, 3 reizigerscamera, 4 raamcamera (trein)
    bool passCamOk = false;  // reizigers-/raamcamera mogelijk (in een trein met TS-interieur)
    float passYaw0 = 0;      // kijkrichting bij het kiezen van de camera (de muis draait vanaf daar)
    Vec3 swayP, swayV;       // meedeinen in de trein (rijtuigassen: x opzij, y omhoog, z vooruit)
    float swayLastV = 0, swayLastH = 0, swayNextJ = 20;
    double swayDist = 0;
    const Train* swayTrain = nullptr;
    bool navLine = true;
    DutyStats trainDuty;

    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--dumppaths") == 0 && i + 1 < argc) {  // test: paden en tijden (cache of berekend)
            if (FILE* df = fopen(argv[i + 1], "w")) {
                fputs(traffic.pathsInfo().c_str(), df);
                for (const Traffic::DutyOption& o : traffic.dutyOptions(0, 2 * 86400.0)) fprintf(df, "%d %d %.1f %.1f %s\n", o.serviceId, o.stop, o.arr, o.dep, o.label.c_str());
                fclose(df);
            }
        }
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--dumprail") == 0 && i + 1 < argc) {
            FILE* df = fopen(argv[i + 1], "w");
            if (df) {
                fputs(traffic.debugInfo().c_str(), df);
                fputs(traffic.pathsInfo().c_str(), df);
                if (!trainOk) fprintf(df, "FOUT: %s\n", err.c_str());
                for (const OsmPlatform& op : world.platforms) {
                    float cx = 0, cz = 0;
                    for (auto& q : op.pts) { cx += q.first; cz += q.second; }
                    fprintf(df, "perron '%s' RD %.0f %.0f hoogte %.1f\n", op.name.c_str(), rdX(cx / op.pts.size()), rdY(cz / op.pts.size()), op.height);
                }
                fclose(df);
            }
        }

    // geluid: een paar synthesizerkanalen voor de dichtstbijzijnde treinen
    const int SOUND_SLOTS = 4;
    TrainSound trainSound[SOUND_SLOTS];
    // bussen: eigen kanalen met het opgenomen geluid uit Bus Simulator 21 (data/audio/bus_byd, bus_citea)
    const int BUS_SOUND_SLOTS = 3;
    TrainSound busSound[BUS_SOUND_SLOTS];
    std::map<int, std::pair<float, float>> busSpeed;  // bus-id -> (vorige snelheid, afgevlakte versnelling)
    auto mixAll = [&](float* o, int n) {
        for (int k = 0; k < SOUND_SLOTS; k++) trainSound[k].mix(o, n);
        for (int k = 0; k < BUS_SOUND_SLOTS; k++) busSound[k].mix(o, n);
        announcer.mix(o, n);
        omroep.mix(o, n);
    };
    // test: OV_AUDIODUMP=bestand schrijft de geluidsmix (stereo s16le, 44,1 kHz) per frame weg, ook zonder geluidskaart/met --shot
    FILE* audioDump = getenv("OV_AUDIODUMP") ? fopen(getenv("OV_AUDIODUMP"), "wb") : nullptr;
    bool audioOn = audioDump || (!shotPath && Audio::init(mixAll));

    Player player;
    auto applyLook = [&]() {
        const CharModel& m = people.player();
        player.eyeH = m.eyeY;
        player.sitEye = m.eyeY - m.hipY + 0.09f;
    };
    applyLook();
    auto computeSpawn = [&](int n, Player& p) {
        n = std::max(1, std::min(n, NSPAWN));
        const Spawn& s = SPAWNS[n - 1];
        float x = 0, z = 0, y = 0;
        p.vehicle = nullptr;
        p.seat = -1;
        p.fly = false;
        if (s.frame == 0) {
            stationToGame(s.u, s.v, x, z);
            y = s.level ? stations.platformY : std::max(world.heightAt(x, z), STATION_FLOOR);
        } else if (s.frame == 1) {
            double rx, ry;
            strijpsToRd(s.u, s.v, rx, ry);
            x = gameX(rx);
            z = gameZ(ry);
            y = collision.floorAt(x, z, s.level ? 1e9f : 22.0f);
        } else if (s.frame == 2) {
            x = stations.bestCenter.x;
            z = stations.bestCenter.z;
            if (!s.level)
                for (const WorldFeature& f : world.features)
                    if (f.kind == FEAT_STATION_HALL && !f.pts.empty()) {
                        float cx = 0, cz = 0;
                        for (const Vec3& q : f.pts) { cx += q.x; cz += q.z; }
                        x = cx / f.pts.size();
                        z = cz / f.pts.size();
                    }
            float want = s.level ? stations.bestPlatformY : stations.bestHallY;
            y = collision.floorAt(x, z, want + 0.5f);
            if (y < want - 1.0f) y = want;
        } else if (s.frame == 5) {
            // Utrecht Centraal: in de stationshal of op perron 18/19 (utrechtstation.cpp)
            Vec3 q = s.level == 0 ? stations.utrechtHall : stations.utrechtPlatform;
            x = q.x; z = q.z; y = q.y;
            p.yaw = s.level == 0 ? -2.62f : 0.52f;
        } else if (s.frame == 6) {
            // Zwolle: in de reizigerstunnel (zwollestation.cpp), kijkend naar het zuiden
            Vec3 q = stations.zwolleTunnel;
            x = q.x; z = q.z; y = q.y;
            p.yaw = 210.0f * PI / 180.0f;
        } else if (s.frame == 4) {
            // station langs de lijn: op het grootste perron, bij het punt dat het dichtst bij het stationsmidden ligt
            std::string st = std::string(s.name).substr(0, std::string(s.name).find(" - "));
            Vec3 c;
            for (const MapPoint& mp : world.points)
                if (mp.kind == POINT_STATION && mp.name == st) c = Vec3(mp.x, 0, mp.z);
            const OsmPlatform* big = nullptr;
            float bigA = 0;
            for (const OsmPlatform& op : world.platforms) {
                if (op.pts.empty() || std::hypot(op.pts[0].first - c.x, op.pts[0].second - c.z) > 400) continue;
                float a = 0;
                for (size_t k = 0; k < op.pts.size(); k++) { auto q = op.pts[k], r = op.pts[(k + 1) % op.pts.size()]; a += q.first * r.second - r.first * q.second; }
                if (std::fabs(a) > bigA) { bigA = std::fabs(a); big = &op; }
            }
            x = c.x; z = c.z; y = world.heightAt(x, z);
            if (big) {
                float bd = 1e9f;
                for (size_t k = 0; k < big->pts.size(); k++)
                    for (size_t j = k + 1; j < big->pts.size(); j++) {
                        float mx = (big->pts[k].first + big->pts[j].first) / 2, mz = (big->pts[k].second + big->pts[j].second) / 2;
                        float d = std::hypot(mx - c.x, mz - c.z);
                        bool in = false;
                        for (size_t a = 0, b = big->pts.size() - 1; a < big->pts.size(); b = a++)
                            if ((big->pts[a].second > mz) != (big->pts[b].second > mz) && mx < (big->pts[b].first - big->pts[a].first) * (mz - big->pts[a].second) / (big->pts[b].second - big->pts[a].second) + big->pts[a].first) in = !in;
                        if (in && d < bd) { bd = d; x = mx; z = mz; }
                    }
                y = big->height;
                // kijkrichting langs het perron
                float sxx = 0, szz = 0, sxz = 0, ccx = 0, ccz = 0;
                for (auto& q : big->pts) { ccx += q.first; ccz += q.second; }
                ccx /= big->pts.size(); ccz /= big->pts.size();
                for (auto& q : big->pts) { float dx = q.first - ccx, dz = q.second - ccz; sxx += dx * dx; szz += dz * dz; sxz += dx * dz; }
                float ang = 0.5f * std::atan2(2 * sxz, sxx - szz);
                p.yaw = std::atan2(std::cos(ang), -std::sin(ang));
            }
        } else {
            if (!buses.bays().empty()) {
                const BusBay& b = buses.bays()[buses.bays().size() / 2];
                x = b.x + std::cos(b.heading) * 3.2f;
                z = b.z - std::sin(b.heading) * 3.2f;
                y = std::max(world.heightAt(x, z), collision.floorAt(x, z, world.heightAt(x, z) + 0.5f));
                p.yaw = std::atan2(-std::cos(b.heading), std::sin(b.heading));
            }
        }
        p.pos = Vec3(x, y, z);
        if (s.frame != 3 && s.frame != 4 && s.frame != 5) p.yaw = s.yawDeg * PI / 180;
        p.pitch = 0;
    };
    auto doSpawn = [&](int n) { computeSpawn(n, player); };
    // plaatsen op de kaart
    {
        const struct { const char* name; int spawn; } places[] = {
            {"Eindhoven Centraal", 3}, {"Busstation Centraal", 9}, {"Eindhoven Strijp-S", 6}, {"Best", 7},
            {"Boxtel", 10}, {"Vught", 11}, {"'s-Hertogenbosch", 12}, {"Zaltbommel", 13}, {"Geldermalsen", 14}, {"Culemborg", 15},
            {"Houten Castellum", 16}, {"Houten", 17}, {"Utrecht Lunetten", 18}, {"Utrecht Vaartsche Rijn", 19}, {"Utrecht Centraal", 20},
            {"Utrecht Overvecht", 22}, {"Bilthoven", 23}, {"Den Dolder", 24}, {"Amersfoort Centraal", 25}, {"Amersfoort Schothorst", 26}, {"Amersfoort Vathorst", 27}, {"Nijkerk", 28}, {"Putten", 29}, {"Ermelo", 30}, {"Harderwijk", 31}, {"Nunspeet", 32}, {"'t Harde", 33}, {"Wezep", 34}, {"Zwolle", 35},
            {"Helmond Brandevoort", 36}, {"Helmond 't Hout", 37}, {"Helmond", 38}, {"Helmond Brouwhuis", 39},
            {"Utrecht Zuilen", 40}, {"Maarssen", 41}, {"Breukelen", 42}, {"Abcoude", 43}, {"Amsterdam Holendrecht", 44}, {"Amsterdam Bijlmer ArenA", 45}, {"Duivendrecht", 46}, {"Amsterdam Amstel", 47}, {"Amsterdam Muiderpoort", 48}, {"Amsterdam Centraal", 49}, {"Amsterdam Sloterdijk", 50}, {"Zaandam", 51}, {"Koog aan de Zaan", 52}, {"Zaandijk Zaanse Schans", 53}, {"Wormerveer", 54}, {"Krommenie-Assendelft", 55}, {"Uitgeest", 56}, {"Castricum", 57}, {"Heiloo", 58}, {"Alkmaar", 59}};
        for (auto& pl : places) {
            Player tmp;
            computeSpawn(pl.spawn, tmp);
            map.addPlace({pl.name, tmp.pos.x, tmp.pos.z, pl.spawn});
        }
    }
    // teleporteren naar een willekeurig punt (kaart)
    auto teleport = [&](float x, float z) {
        player.vehicle = nullptr;
        player.seat = -1; player.driving = false;
        player.fly = false;
        float g = world.heightAt(x, z);
        float f = collision.floorAt(x, z, g + 3.0f);
        player.pos = Vec3(x, std::max(g, f), z);
    };

    // melding op het scherm (bijv. uitstappen aan de rand van de wereld)
    std::string notice;
    float noticeT = 0;
    traffic.onLeave = [&](Train* t) {
        if (t->duty && !t->duty->finished) {
            t->duty->finished = true;
            t->duty->note("Dienst voltooid: de trein rijdt verder buiten de spelwereld.");
        }
        if (player.vehicle != t) return;
        const Service& s = t->service();
        int li = t->lastStopIndex();
        std::string st = li >= 0 ? s.stops[li].station : "Eindhoven Centraal";
        int track = li >= 0 ? s.stops[li].track : 3;
        // op het perron van het laatste station
        bool placed = false;
        for (const PlatformInfo& pi : stations.tracks)
            if (pi.station == st && pi.track == track) {
                float x = pi.x, z = pi.z;
                if (st == "Eindhoven Centraal") {
                    float u, v;
                    gameToStation(x, z, u, v);
                    stationToGame(u, v + (track % 2 ? 2.0f : -2.0f), x, z);  // iets van de perronrand af
                }
                float y = collision.floorAt(x, z, 1e9f);
                if (y < -1e8f) y = world.heightAt(x, z);
                player.vehicle = nullptr;
                player.seat = -1; player.driving = false;
                player.pos = Vec3(x, y, z);
                placed = true;
                break;
            }
        if (!placed) doSpawn(st == "Best" ? 7 : st == "Eindhoven Strijp-S" ? 6 : 3);
        notice = "Deze trein rijdt verder naar " + s.dest + " (buiten de spelwereld). Je bent uitgestapt in " + st + ".";
        noticeT = 9.0f;
    };

    int dayOfYear = dayOfYearToday();
    SYSTEMTIME nowSt;
    GetLocalTime(&nowSt);
    int defaultMinutes = startMinutes >= 0 ? startMinutes : nowSt.wHour * 60 + nowSt.wMinute;
    double fallbackClock = defaultMinutes * 60.0;  // klok voor de bussen als er geen treinen zijn
    // dienstregeling uit de achtergrond overnemen (wait: erop wachten, bijv. bij het starten van het spel)
    auto ttFinish = [&](bool wait) {
        if (!ttThread.joinable()) return;
        if (!wait && !ttDone) return;
        if (!ttDone) loadingScreen("Dienstregeling wordt opgebouwd...");
        ttThread.join();
        trainOk = ttResult;
        if (trainOk) traffic.reset(fallbackClock, collision);
        else printf("Dienstregeling: %s\n", err.c_str());
        tlog("dienstregeling (achtergrond) klaar");
    };

    // verkeerstest: veel uren simuleren en de beveiliging controleren
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--trafficlog") == 0 && i + 1 < argc && trainOk) {
            FILE* lf = fopen(argv[i + 1], "w");
            traffic.reset(5.5 * 3600, collision);
            double maxWait = 0;
            std::string maxInfo;
            std::vector<std::pair<const Train*, double>> waits;
            int minDistViol = 0, maxActive = 0;
            std::map<int, std::pair<std::string, float>> delays;  // per rit (id): grootste vertraging
            for (double t = 0; t < 14 * 3600; t += 0.5) {
                traffic.update(0.5f, collision);
                const auto& tr = traffic.trains();
                maxActive = std::max(maxActive, (int)tr.size());
                for (const Train* a : tr) {
                    auto& dl = delays[a->service().id];
                    dl.first = a->label() + " (" + hhmm(a->service().stops[0].dep) + ")";
                    dl.second = std::max(dl.second, a->maxDelay());
                    double* w = nullptr;
                    for (auto& p : waits) if (p.first == a) w = &p.second;
                    if (!w) { waits.push_back({a, 0}); w = &waits.back().second; }
                    if (a->waitingForSignal()) *w += 0.5; else *w = 0;
                    if (*w > maxWait) { maxWait = *w; maxInfo = a->label() + " om " + hhmm(traffic.clock()); }
                    // eerste keer > 60 s te laat (per serie): waar, en wie hem ophoudt
                    static std::map<std::string, int> firstLate;
                    for (int thr : {60, 120, 300, 600}) {
                    std::string key = a->label() + "#" + std::to_string(thr);
                    if (a->maxDelay() > thr && firstLate[key] < 1 && traffic.clock() > 5 * 3600) {
                        static std::map<std::pair<int, int>, bool> seen;
                        if (!seen[{a->service().id, thr}]) {
                            seen[{a->service().id, thr}] = true;
                            firstLate[key]++;
                            std::string all = traffic.trainsInfo(), line;
                            size_t at = all.find(a->label());
                            if (at != std::string::npos) line = all.substr(at, all.find('\n', at) - at);
                            fprintf(lf, "VERTRAAGD >%d s: %s om %s | %s\n", thr, a->label().c_str(), hhmm(traffic.clock()).c_str(), line.c_str());
                        }
                    }
                    }
                    static std::map<int, bool> lateLogged;
                    if (a->maxDelay() > 300 && !lateLogged[a->service().id] && lateLogged.size() < 12) {
                        lateLogged[a->service().id] = true;
                        fprintf(lf, "TE LAAT GERAAKT: %s om %s: %.0f s, laatste halte %s, snelheid %.1f m/s%s\n", a->label().c_str(), hhmm(traffic.clock()).c_str(),
                                a->maxDelay(), a->lastStopIndex() >= 0 ? a->service().stops[a->lastStopIndex()].station.c_str() : "-", a->speed(),
                                a->waitingForSignal() ? " (wacht voor sein)" : "");
                    }
                    static bool dumped = false;
                    if (*w > 900 && !dumped) {  // eerste vastloper: toestand van alle treinen
                        dumped = true;
                        fprintf(lf, "VASTLOPER: %s wacht al %.0f s om %s\n%s\n", a->label().c_str(), *w, hhmm(traffic.clock()).c_str(), traffic.trainsInfo().c_str());
                    }
                }
                // controle: geen twee treinen dichter dan 2,5 m bij elkaar (rijtuigmiddens/einden)
                if (((int)(t * 2)) % 20 == 0)
                    for (size_t p = 0; p < tr.size(); p++)
                        for (size_t q = p + 1; q < tr.size(); q++) {
                            CarPose ca = tr[p]->carPose(tr[p]->carCount() / 2), cb = tr[q]->carPose(tr[q]->carCount() / 2);
                            if (std::hypot(ca.x - cb.x, ca.z - cb.z) > 200) continue;
                            for (int c = 0; c < tr[p]->carCount(); c++)
                                for (int e = 0; e < tr[q]->carCount(); e++) {
                                    for (float fa : {-0.45f, 0.0f, 0.45f})
                                        for (float fb : {-0.45f, 0.0f, 0.45f}) {
                                            Vec3 a = tr[p]->carToWorld(c, 0, 0, fa * tr[p]->carLen(c));
                                            Vec3 b = tr[q]->carToWorld(e, 0, 0, fb * tr[q]->carLen(e));
                                            if (std::hypot(a.x - b.x, a.z - b.z) < 2.5f && std::fabs(a.y - b.y) < 4) {
                                                if (minDistViol < 20)
                                                    fprintf(lf, "BOTSING? %s en %s om %s bij RD %.0f,%.0f\n", tr[p]->label().c_str(), tr[q]->label().c_str(), hhmm(traffic.clock()).c_str(), a.x + 161420.0, 383770.0 - a.z);
                                                minDistViol++;
                                            }
                                        }
                                }
                        }
                waits.erase(std::remove_if(waits.begin(), waits.end(), [&](auto& p) { return std::find(tr.begin(), tr.end(), p.first) == tr.end(); }), waits.end());
            }
            int late60 = 0, late180 = 0;
            float worst = 0;
            std::string worstName;
            for (auto& d : delays) {
                if (d.second.second > 60) late60++;
                if (d.second.second > 180) late180++;
                if (d.second.second > worst) { worst = d.second.second; worstName = d.second.first; }
            }
            fprintf(lf, "ritten gereden: %zu\nmeer dan 1 min te laat: %d\nmeer dan 3 min te laat: %d\ngrootste vertraging: %.0f s (%s)\n", delays.size(), late60, late180, worst, worstName.c_str());
            for (auto& d : delays) if (d.second.second > 60) fprintf(lf, "  te laat: %s  %.0f s\n", d.second.first.c_str(), d.second.second);
            fprintf(lf, "max. treinen tegelijk: %d\nlangste wachttijd voor sein: %.0f s (%s)\nbijna-botsingen: %d\n%s", maxActive, maxWait, maxInfo.c_str(),
                    minDistViol, traffic.debugInfo().c_str());
            fclose(lf);
            return 0;
        }

    // ---------- toestand ----------
    enum State { MENU, PLAYING } state = direct ? PLAYING : MENU;
    Menu menu;
    for (const Spawn& s : SPAWNS) menu.starts.push_back(s.name);
    menu.minutes = defaultMinutes;
    menu.startChoice = 2;
    if (shotNewGame) menu.screen = Menu::NEW_GAME;
    menu.windowMode = setWindowMode;
    menu.vsync = setVsync;
    menu.quality = setQuality;
    menu.scaleIdx = setScale;
    menu.qualityLock = setQualityLock;
    menu.fpsIdx = setFps;
    menu.gpuName = gpuName;
    menu.realism = setRealism;
    menu.alwaysLight = setAlwaysLight;
    menu.chars = chars;
    menu.activeChar = activeChar;
    {
        std::vector<std::string> refs;
        for (const BusLine& l : buses.lines()) refs.push_back(l.ref);
        std::sort(refs.begin(), refs.end(), [](const std::string& a, const std::string& b) { return atoi(a.c_str()) < atoi(b.c_str()); });
        menu.busLines = refs;
    }
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--options") == 0) menu.screen = Menu::OPTIONS;  // test: opties-scherm
        if (strcmp(argv[i], "--charmenu") == 0) { menu.screen = Menu::CHARACTER; menu.editIndex = menu.activeChar; menu.edit = chars[activeChar]; }
        if (strcmp(argv[i], "--dutymenu") == 0) { menu.screen = Menu::DUTY; menu.dutyKind = i + 1 < argc && strcmp(argv[i + 1], "trein") == 0 ? 1 : 0; }
        if (strcmp(argv[i], "--cam") == 0 && i + 1 < argc) camMode = atoi(argv[i + 1]) % 5;
    }
    tlog("voor traffic.reset");
    if (trainOk) traffic.reset(defaultMinutes * 60.0, collision);
    tlog("na traffic.reset");
    loadingStep(7);

    auto startGame = [&](int spawnNo, int minutes, double clockSec = -1) {
        ttFinish(true);
        double c0 = clockSec >= 0 ? clockSec : minutes * 60.0;
        if (trainOk) traffic.reset(c0, collision);
        fallbackClock = c0;
        player.vehicle = nullptr; player.seat = -1; player.driving = false;
        buses.reset();
        tpeople.reset();
        trainDuty = DutyStats();
        doSpawn(spawnNo);
        loadingScreen("Omgeving wordt geladen...");
        world.preload(player.eye());
        state = PLAYING;
        menu.gameRunning = true;
        map.close();
    };
    // lijst met ritten voor het scherm "Dienst rijden"
    auto hm = [](double t) { return hhmm(t); };
    auto fillDuty = [&]() {
        ttFinish(true);
        menu.dutyItems.clear();
        double t0 = menu.minutes * 60.0, t1 = t0 + 3 * 3600.0;
        if (menu.dutyKind == 0) {
            if (menu.busLines.empty()) return;
            std::string ref = menu.busLines[std::max(0, std::min(menu.dutyLine, (int)menu.busLines.size() - 1))];
            const auto& trips = buses.trips();
            const auto& dirs = buses.dirs();
            std::vector<int> idx;
            for (size_t i = 0; i < trips.size(); i++) {
                const LineTrip& T = trips[i];
                if (dirs[T.dir].ref != ref) continue;
                double dep = T.plan[T.first];
                if (dep >= t0 && dep <= t1) idx.push_back((int)i);
            }
            std::sort(idx.begin(), idx.end(), [&](int a, int b) { return trips[a].plan[trips[a].first] < trips[b].plan[trips[b].first]; });
            for (int i : idx) {
                const LineTrip& T = trips[i];
                const LineDir& D = dirs[T.dir];
                std::string dest = T.dest.empty() ? D.dest : T.dest;
                DutyItem it;
                it.id = i;
                it.time = T.plan[T.first];
                it.label = hm(T.plan[T.first]) + "  Lijn " + D.ref + "  " + D.stops[T.first].name + " - " + dest;
                std::string route;
                int n = 0;
                for (int k = T.first; k <= T.last; k++) {
                    if (T.plan[k] < 0) continue;
                    n++;
                    if (k == T.first || k == T.last || n % 4 == 0) route += (route.empty() ? "" : ", ") + D.stops[k].name;
                }
                const BusLine& L = buses.lines()[D.line];
                it.info = std::to_string(n) + " haltes, rijtijd " + std::to_string((int)((T.plan[T.last] - T.plan[T.first]) / 60)) + " min, aankomst " +
                          hm(T.plan[T.last]) + ".\nBus: " + buses.modelOf(buses.lineBusType(D.line))->title +
                          ", vervoerder " + L.operatorName + ".\nRoute: " + route + ".";
                menu.dutyItems.push_back(it);
            }
        } else if (trainOk) {
            for (const Traffic::DutyOption& o : traffic.dutyOptions(t0, t1)) {
                DutyItem it;
                it.id = o.serviceId;
                it.stop = o.stop;
                it.time = o.dep;
                it.label = o.label;
                it.info = o.info;
                menu.dutyItems.push_back(it);
            }
        }
        menu.dutyDirty = false;
    };
    // dienst beginnen: bus of trein klaarzetten, jij achter het stuur / de lessenaar
    auto startDuty = [&](int kind, int id, int stopIdx, double dep) {
        ttFinish(true);
        player.vehicle = nullptr; player.seat = -1; player.driving = false; player.fly = false;
        tpeople.reset();
        trainDuty = DutyStats();
        if (kind == 0) {
            const LineTrip& T = buses.trips()[id];
            double clock = T.plan[T.first] - 150;
            loadingScreen("Dienst wordt klaargezet...");
            if (trainOk) traffic.reset(clock, collision);
            fallbackClock = clock;
            buses.reset();
            CityBus* b = buses.startDuty(id, clock);
            if (!b) return false;
            float ex, ey, ez;
            b->driverEye(ex, ey, ez);
            player.board(b, 0, 0.0f, ez);
            player.driving = true;
            b->setDriver(true);
            player.pos = b->carToWorld(0, ex, ey - player.eyeH, ez);
            player.yaw = PI - b->carPose(0).h;
            player.pitch = -0.10f;
            buses.update(0.0f, clock, player.pos, b, true);
        } else {
            if (!trainOk) return false;
            const Traffic::DutyOption* opt = nullptr;
            auto opts = traffic.dutyOptions(dep - 1, dep + 1);
            for (auto& o : opts) if (o.serviceId == id) opt = &o;
            double arr = opt ? opt->arr : dep;
            double clock = std::max(arr + 8.0, dep - 100.0);
            loadingScreen("Dienst wordt klaargezet...");
            traffic.reset(clock, collision);
            fallbackClock = clock;
            buses.reset();
            Train* t = traffic.trainOf(id);
            for (int k = 0; k < 600 && (!t || !t->dwelling() || t->atIndex() != stopIdx); k++) {
                traffic.update(0.5f, collision);
                t = traffic.trainOf(id);
            }
            if (!t) return false;
            trainDuty.active = true;
            trainDuty.title = t->label() + ", vertrek " + hm(dep) + " van " + t->service().stops[stopIdx].station;
            trainDuty.note("Dienst begonnen: " + trainDuty.title);
            t->setManual(true, setRealism, true);
            t->duty = &trainDuty;
            int lc = t->leadCar();
            float ex, ey, ez;
            t->driverEye(ex, ey, ez);
            player.board(t, lc, ex, ez);
            player.driving = true;
            t->setDriver(true);
            player.car = lc;
            player.pos = t->carToWorld(lc, ex, ey - player.eyeH, ez);
            float fh = t->carPose(lc).h + (t->stock().cabSign(lc) < 0 ? PI : 0.0f);
            player.yaw = PI - fh;
            player.pitch = -0.10f;
        }
        loadingScreen("Omgeving wordt geladen...");
        world.preload(player.eye());
        state = PLAYING;
        menu.gameRunning = true;
        map.close();
        return true;
    };

    // test: meteen een dienst rijden (--dutybus LIJN UU:MM / --dutytrain UU:MM)
    bool dutyStarted = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--dutybus") == 0 && i + 2 < argc) {
            int hh = 0, mm = 0;
            sscanf(argv[i + 2], "%d:%d", &hh, &mm);
            double t0 = hh * 3600.0 + mm * 60.0;
            int best = -1;
            const auto& trips = buses.trips();
            for (size_t k = 0; k < trips.size(); k++)
                if ((buses.dirs()[trips[k].dir].ref == argv[i + 1] || buses.lines()[buses.dirs()[trips[k].dir].line].routeKey == argv[i + 1]) && trips[k].plan[trips[k].first] >= t0 &&
                    (best < 0 || trips[k].plan[trips[k].first] < trips[best].plan[trips[best].first]))
                    best = (int)k;
            if (best >= 0) dutyStarted = startDuty(0, best, 0, 0);
        }
        if (strcmp(argv[i], "--dutytrain") == 0 && i + 1 < argc && trainOk) {
            int hh = 0, mm = 0;
            sscanf(argv[i + 1], "%d:%d", &hh, &mm);
            auto opts = traffic.dutyOptions(hh * 3600.0 + mm * 60.0, hh * 3600.0 + mm * 60.0 + 7200);
            int pick = 0;
            for (int k = 1; k < argc; k++) if (strcmp(argv[k], "--dutypick") == 0 && k + 1 < argc) pick = atoi(argv[k + 1]);
            if (!opts.empty()) {
                const auto& o = opts[std::min(pick, (int)opts.size() - 1)];
                dutyStarted = startDuty(1, o.serviceId, o.stop, o.dep);
            }
        }
    }
    if (direct) {
        if (customPos) {
            player.pos = Vec3(startX, std::max(world.heightAt(startX, startZ), collision.floorAt(startX, startZ, 1e9f)), startZ);
            player.yaw = startYaw * PI / 180;
            player.pitch = startPitch * PI / 180;
            if (startHeight >= 0) { player.fly = true; player.pos.y += startHeight; }
        } else if (!dutyStarted) {
            doSpawn(spawn);
            if (yawSet) player.yaw = startYaw * PI / 180;
            player.pitch = startPitch * PI / 180;
            if (startHeight >= 0) { player.fly = true; player.pos.y += startHeight; }
        }
        if (forceY > -1e8f) { player.pos.y = forceY; player.fly = false; }
        menu.gameRunning = true;
    }

    // wereld vooruitspoelen / tests
    Input noInput;
    auto vehicles = [&]() {
        std::vector<Vehicle*> v;
        for (Train* t : traffic.trains()) v.push_back(t);
        for (CityBus* b : buses.buses()) v.push_back(b);
        for (Taxi* t : taxis.taxis()) v.push_back(t);
        v.push_back(&mcd);
        return v;
    };
    float worldDt = -1;  // multiplayer: tijdstap voor treinen en bussen (echte frametijd + bijsturen naar de serverklok)
    auto simulate = [&](float dt, const Input& in) {
        { Prof::Scope ps("sim stations"); stations.update(dt, player.pos, collision); }  // wist ook de bewegende botsingsobjecten
        float wdt = worldDt >= 0 ? worldDt : dt;
        if (trainOk) {
            { Prof::Scope ps("sim treinen"); traffic.update(wdt, collision); }
            Prof::Scope ps("sim treinbotsing");
            for (Train* t : traffic.trains()) t->addCollision(collision);
        }
        fallbackClock += wdt;
        { Prof::Scope ps("sim bussen"); buses.update(wdt, trainOk ? traffic.clock() : fallbackClock, player.pos, player.vehicle, player.seat >= 0); }
        announcer.update(wdt);
        if (trainOk) {
            Prof::Scope ps("sim reizigers");
            tpeople.update(dt, traffic.trains(), traffic.clock(), player.pos, player.vehicle, player.car, player.lx, player.lz, collision, people.poolSize());
        }
        Prof::Scope ps("sim rest");
        buses.addCollision(collision, player.pos);
        taxis.update(wdt);
        taxis.addCollision(collision, player.pos, player.vehicle);
        player.update(dt, in, world, collision, vehicles());
        mcd.update(dt, in, mcd.uiOpen(), player.vehicle == &mcd, player.vehicle == &mcd ? player.seat : -1, player.pos);
    };
    if (direct) {
        buses.update(0.0f, trainOk ? traffic.clock() : fallbackClock, player.pos, player.vehicle, player.seat >= 0);  // bussen die nu rijden (eigen dienst blijft bestuurd)
        if (rideTrain >= 1 && rideTrain <= (int)traffic.trains().size()) player.board(traffic.trains()[rideTrain - 1], 1, 0.0f, 0.0f);
        if (rideDest)
            for (Train* t : traffic.trains())
                if (t->destination().find(rideDest) != std::string::npos) { player.board(t, 1, 0.0f, 0.0f); break; }
        if (rideBus >= 1 && rideBus <= (int)buses.buses().size()) player.board(buses.buses()[rideBus - 1], 0, 0.0f, 0.0f);
        if (player.vehicle && yawSet) player.yaw = startYaw * PI / 180;
        for (int i = 1; i < argc; i++)  // test: in de trein op een bepaalde plek/hoogte (rijtuig lx lz y)
            if (strcmp(argv[i], "--inside") == 0 && i + 4 < argc && player.vehicle) {
                player.car = atoi(argv[i + 1]);
                player.lx = (float)atof(argv[i + 2]);
                player.lz = (float)atof(argv[i + 3]);
                player.pos = player.vehicle->carToWorld(player.car, player.lx, (float)atof(argv[i + 4]), player.lz);
            }
        for (float t = 0; t < simTime; t += 0.05f) simulate(0.05f, noInput);
        for (int i = 1; i < argc; i++)  // test: bij een bushalte staan (naam richting afstand hoek): camera op de haltepaal
            if (strcmp(argv[i], "--athalte") == 0 && i + 4 < argc) {
                const auto& dirs = buses.dirs();
                int d = atoi(argv[i + 2]);
                if (d < 0 || d >= (int)dirs.size()) break;
                for (const LineStop& st : dirs[d].stops)
                    if (st.name == argv[i + 1]) {
                        const LineDir& D = dirs[d];
                        size_t k = std::upper_bound(D.cum.begin(), D.cum.end(), st.s) - D.cum.begin();
                        k = std::max<size_t>(1, std::min(k, D.pts.size() - 1));
                        Vec3 t = normalize(Vec3(D.pts[k].x - D.pts[k - 1].x, 0, D.pts[k].z - D.pts[k - 1].z));
                        float dist = (float)atof(argv[i + 3]), ang = (float)atof(argv[i + 4]) * PI / 180;
                        Vec3 r(-t.z, 0, t.x);
                        Vec3 dir = t * std::cos(ang) + r * std::sin(ang);  // 0 = vanaf voren langs de weg
                        Vec3 eye = Vec3(st.x, 0, st.z) + dir * dist;
                        player.vehicle = nullptr;
                        player.fly = true;
                        player.pos = Vec3(eye.x, world.heightAt(eye.x, eye.z) + 0.2f, eye.z);
                        Vec3 to = Vec3(st.x, 0, st.z) - eye;
                        player.yaw = std::atan2(to.x, -to.z);
                        player.pitch = -0.05f;
                        world.preload(player.eye());
                        break;
                    }
            }
        for (int i = 1; i < argc; i++)  // test: treindienst rijden: wachten op vertrekgereed, optrekken, S seconden rijden, remmen, deuren
            if (strcmp(argv[i], "--traindrive") == 0 && i + 2 < argc) {
                Train* t = nullptr;
                for (Train* tr : traffic.trains()) if (player.vehicle == tr) t = tr;
                FILE* wf = fopen(argv[i + 2], "w");
                if (t && wf) {
                    Input fake;
                    fake.captured = true;
                    float S = (float)atof(argv[i + 1]);
                    int phase = 0;
                    float tp = 0;
                    for (float tt = 0; tt < S + 400 && phase < 5; tt += 0.05f) {
                        for (auto& p : fake.pressed) p = false;
                        Train::CabState cs = t->cabState();
                        tp += 0.05f;
                        if (phase == 0 && cs.departReady) { phase = 1; tp = 0; fprintf(wf, "[%s] vertrekgereed\n", hhmm(traffic.clock()).c_str()); }
                        if (phase == 1 && std::fmod(tp, 1.0f) < 0.05f) fake.pressed['W'] = cs.notch < 4;
                        if (phase == 1 && tp > S) { phase = 2; tp = 0; }
                        if (phase == 2 && std::fmod(tp, 0.5f) < 0.05f && cs.notch > -6) fake.pressed['S'] = true;
                        if (phase == 2 && t->speed() < 0.05f) { phase = 3; tp = 0; fake.pressed['T'] = true; }
                        if (phase == 3 && tp > 2) { phase = 4; tp = 0; }
                        if (phase == 4 && tp > 3) phase = 5;
                        if (cs.bell || cs.vigilance) fake.pressed[VK_SPACE] = true;
                        simulate(0.05f, fake);
                        static std::string lastMsg;
                        bool newMsg = cs.msg != lastMsg;
                        lastMsg = cs.msg;
                        if (std::fmod(tt, 4.0f) < 0.05f || (newMsg && !cs.msg.empty()))
                            fprintf(wf, "t=%.1f fase %d v=%.0f km/u stand %d toegestaan %.0f sein %.0f m halte %.0f m deur %.2f %s\n", tt, phase, t->speed() * 3.6f, cs.notch,
                                    cs.vPerm * 3.6f, cs.distAuth, cs.distStop, t->doorOpen(), cs.msg.c_str());
                    }
                    for (auto& l : trainDuty.log) fprintf(wf, "LOG %s\n", l.c_str());
                }
                if (wf) fclose(wf);
            }
        for (int i = 1; i < argc; i++)  // test: camera op de conducteur op het perron (afstand hoek)
            if (strcmp(argv[i], "--atconductor") == 0 && i + 2 < argc) {
                Vec3 P;
                float ch;
                if (tpeople.conductorNear(player.pos, P, ch)) {
                    float dist = (float)atof(argv[i + 1]), ang = ch + (float)atof(argv[i + 2]) * PI / 180;
                    Vec3 e = P + Vec3(std::sin(ang), 0, std::cos(ang)) * dist;
                    player.vehicle = nullptr;
                    player.fly = true;
                    player.pos = Vec3(e.x, P.y + 1.6f - player.eyeH, e.z);
                    Vec3 to = P + Vec3(0, 1.1f, 0) - player.eye();
                    player.yaw = std::atan2(to.x, -to.z);
                    player.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
                    world.preload(player.eye());
                }
            }
        for (int i = 1; i < argc; i++)  // test: camera bij de halte met de meeste wachtende reizigers (afstand hoek hoogte)
            if (strcmp(argv[i], "--atwaiting") == 0 && i + 3 < argc) {
                Vec3 P, t, r;
                if (buses.busiestStop(P, t, r)) {
                    float dist = (float)atof(argv[i + 1]), ang = (float)atof(argv[i + 2]) * PI / 180, hgt = (float)atof(argv[i + 3]);
                    Vec3 c = P + r * 2.0f;
                    Vec3 e = c + (t * std::cos(ang) - r * std::sin(ang)) * dist;
                    player.vehicle = nullptr;
                    player.fly = true;
                    player.pos = Vec3(e.x, world.heightAt(e.x, e.z) + hgt - player.eyeH, e.z);
                    Vec3 to = c + Vec3(0, 1.0f, 0) - player.eye();
                    player.yaw = std::atan2(to.x, -to.z);
                    player.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
                    world.preload(player.eye());
                }
            }
        for (int i = 1; i < argc; i++)  // test: S seconden meerijden/wachten, elke 20 s de bussen loggen (met stopknop op elke 3e halte)
            if (strcmp(argv[i], "--bustrace") == 0 && i + 2 < argc) {
                FILE* wf = fopen(argv[i + 2], "w");
                float S = (float)atof(argv[i + 1]);
                Input none;
                std::string lastNext;
                int n = 0;
                for (int k = 1; k < argc; k++)
                    if (strcmp(argv[k], "--boardat") == 0 && k + 1 < argc)
                        for (CityBus* b : buses.buses())
                            if (b->currentStop() == argv[k + 1] && (!getenv("OV_BOARDTRAM") || b->isTram())) { player.board(b, 0, 0.0f, 0.0f); break; }  // OV_BOARDTRAM=1: alleen een tram
                for (float t = 0; t < S; t += 0.05f) {
                    none.pressed['B'] = false;
                    CityBus* mine = nullptr;
                    for (CityBus* b : buses.buses()) if (player.vehicle == b) mine = b;
                    if (mine && mine->nextStop() != lastNext) {
                        lastNext = mine->nextStop();
                        if (++n % 3 == 0) none.pressed['B'] = true;
                        if (wf) fprintf(wf, "[%s] volgende halte %s%s\n", hhmm(trainOk ? traffic.clock() : fallbackClock).c_str(), lastNext.c_str(), none.pressed['B'] ? "  (stopknop)" : "");
                    }
                    simulate(0.05f, none);
                    if (wf && std::fmod(t, 20.0f) < 0.05f) fputs(buses.debugInfo(trainOk ? traffic.clock() : fallbackClock).c_str(), wf);
                }
                if (wf) fclose(wf);
                for (int k = 1; k < argc; k++)  // plek in de bus (lx lz) voor de schermafbeelding
                    if (strcmp(argv[k], "--buspos") == 0 && k + 2 < argc && player.vehicle) { player.car = 0; player.lx = (float)atof(argv[k + 1]); player.lz = (float)atof(argv[k + 2]); }
                if (player.vehicle && yawSet) {  // kijkrichting t.o.v. de bus (0 = naar voren)
                    player.yaw = PI - player.vehicle->carPose(player.car).h + startYaw * PI / 180;
                    player.pitch = startPitch * PI / 180;
                    simulate(0.05f, noInput);
                }
            }
        for (int i = 1; i < argc; i++)  // test McDonald's: binnenlopen, zuil (E), bestellen, bordje, zitten, bediening, eten
            if (strcmp(argv[i], "--mcdtest") == 0 && i + 1 < argc) {
                FILE* wf = fopen(argv[i + 1], "w");
                Input fake;
                fake.captured = true;
                auto log = [&](const char* what) {
                    if (wf) fprintf(wf, "%-28s binnen=%d zit=%d stoel=%d stadium=%s doel='%s' melding='%s'\n", what, (int)(player.vehicle == &mcd), (int)(player.seat >= 0),
                                    player.seat, mcd.stageName().c_str(), player.targetLabel.c_str(), mcd.prompt(player.seat >= 0).c_str());
                };
                auto lookAt = [&](Vec3 p) {
                    Vec3 to = p - player.eye();
                    player.yaw = std::atan2(to.x, -to.z);
                    player.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
                };
                auto walkTo = [&](Vec3 target, float maxT) {
                    for (float t = 0; t < maxT; t += 0.05f) {
                        Vec3 d = target - player.pos;
                        if (std::hypot(d.x, d.z) < 0.25f) break;
                        player.yaw = std::atan2(d.x, -d.z);
                        player.pitch = 0;
                        fake.down['W'] = true;
                        simulate(0.05f, fake);
                    }
                    fake.down['W'] = false;
                    simulate(0.05f, fake);
                };
                auto press = [&](int key) { fake.pressed[key] = true; simulate(0.05f, fake); fake.pressed[key] = false; simulate(0.05f, fake); };
                // buiten voor de deur, naar binnen lopen
                player.fly = false;
                player.vehicle = nullptr;
                player.pos = mcd.local(1.8f, 0, 13.0f);
                player.pos.y = world.heightAt(player.pos.x, player.pos.z);
                log("start buiten");
                walkTo(mcd.local(1.8f, 0, 7.0f), 20);
                log("na de deur");
                walkTo(mcd.kioskStand(1), 20);
                lookAt(mcd.kioskScreenPos(1));
                simulate(0.05f, fake);
                log("voor de zuil");
                press('E');
                if (wf) fprintf(wf, "bestelscherm open: %d\n", (int)mcd.uiOpen());
                mcd.closeUI();
                bool takeaway = false;
                for (int k = 1; k < argc; k++) if (strcmp(argv[k], "--meenemen") == 0) takeaway = true;
                mcd.testOrder({"Big Mac Menu", "McFlurry Oreo"}, takeaway ? 1 : 0);
                log("besteld");
                if (!takeaway) {
                    walkTo(mcd.local(11.6f, 0, 7.0f), 20);
                    lookAt(mcd.rackPos());
                    simulate(0.05f, fake);
                    log("bij het rek");
                    press('E');
                    log("bordje gepakt");
                    // naar tafel (kolom 2, rij 3) en gaan zitten
                    walkTo(mcd.local(6.0f, 0, 3.0f), 30);
                    lookAt(mcd.local(6.36f, 0.6f, 2.2f));
                    simulate(0.05f, fake);
                    log("bij de tafel");
                    press('E');
                    log("gaan zitten");
                    for (float t = 0; t < 150; t += 0.05f) {
                        simulate(0.05f, fake);
                        if (std::fmod(t, 10.0f) < 0.05f) log("wachten");
                        if (mcd.stageName().rfind("SERVED", 0) == 0) break;
                    }
                    log("geserveerd");
                    for (int k = 0; k < 4; k++) press('F');
                    log("gegeten");
                } else {
                    for (float t = 0; t < 120; t += 0.05f) {
                        simulate(0.05f, fake);
                        if (mcd.stageName().rfind("READY", 0) == 0) break;
                    }
                    log("klaar");
                    walkTo(mcd.local(-5.6f, 0, -5.2f), 30);
                    lookAt(mcd.local(-6.7f, 1.15f, -5.2f));
                    simulate(0.05f, fake);
                    log("bij de afhaalbalie");
                    press('E');
                    log("opgehaald");
                }
                for (int k = 1; k < argc; k++)  // daarna kijken (lokaal a b y yaw pitch t.o.v. de lange gevel)
                    if (strcmp(argv[k], "--mcdview") == 0 && k + 5 < argc) {
                        if (player.vehicle == &mcd && player.seat < 0) {
                            player.lz = (float)atof(argv[k + 1]); player.lx = (float)atof(argv[k + 2]);
                        }
                        player.yaw = PI - mcd.heading() + (float)atof(argv[k + 4]) * PI / 180;
                        player.pitch = (float)atof(argv[k + 5]) * PI / 180;
                        simulate(0.05f, noInput);
                    }
                for (int k = 1; k < argc; k++)
                    if (strcmp(argv[k], "--mcdui") == 0 && k + 2 < argc) mcd.testUI(atoi(argv[k + 1]), atoi(argv[k + 2]));
                if (wf) fclose(wf);
            }
        for (int i = 1; i < argc; i++)  // test bestellen in de passage: --foodtest winkel bestand [item ...]
            if (strcmp(argv[i], "--foodtest") == 0 && i + 2 < argc) {
                FILE* wf = fopen(argv[i + 2], "w");
                std::string shop = argv[i + 1];
                const FoodCounter* fc = nullptr;
                for (const FoodCounter& c : food.counters()) if (c.shop == shop && c.kind == 0) { fc = &c; break; }
                if (wf) fprintf(wf, "bestelpunten: %zu\n", food.counters().size());
                if (fc) {
                    player.fly = false;
                    player.vehicle = nullptr;
                    player.pos = fc->pos;
                    player.yaw = std::atan2(fc->face.x, -fc->face.z);
                    player.pitch = 0;
                    Input fake;
                    fake.captured = true;
                    simulate(0.05f, fake);
                    if (wf) fprintf(wf, "melding: '%s'\n", food.update(0.05f, player.pos, player.forward(), fake, true).c_str());
                    fake.pressed['E'] = true;
                    food.update(0.05f, player.pos, player.forward(), fake, true);
                    fake.pressed['E'] = false;
                    if (wf) fprintf(wf, "scherm open: %d\n", (int)food.uiOpen());
                    food.closeUI();
                    std::vector<std::string> names;
                    for (int k = i + 3; k < argc && argv[k][0] != '-'; k++) names.push_back(argv[k]);
                    food.testOrder(shop, names);
                    if (wf) fprintf(wf, "besteld: %s\n", food.state().c_str());
                    for (float t = 0; t < 70; t += 0.05f) food.update(0.05f, player.pos, player.forward(), fake, true);
                    if (wf) fprintf(wf, "na wachten: '%s' %s\n", food.update(0.05f, player.pos, player.forward(), fake, true).c_str(), food.state().c_str());
                    fake.pressed['E'] = true;
                    if (wf) fprintf(wf, "ophalen: '%s' %s\n", food.update(0.05f, player.pos, player.forward(), fake, true).c_str(), food.state().c_str());
                    fake.pressed['E'] = false;
                    fake.pressed['F'] = true;
                    for (int k = 0; k < 4; k++) food.update(0.05f, player.pos, player.forward(), fake, true);
                    if (wf) fprintf(wf, "gegeten: %s\n", food.state().c_str());
                }
                if (wf) fclose(wf);
            }
        if (const char* wp = getenv("OV_QUEUELOG")) {
            // test: opstelplaats (NTV Boxtel) versneld naspelen vanaf --time, OV_QUEUEMIN minuten: vertrekken, bezetting, botsingen, sprongen
            FILE* wf = fopen(wp, "w");
            const float DT = 0.1f;
            const int mins = getenv("OV_QUEUEMIN") ? atoi(getenv("OV_QUEUEMIN")) : 75;
            double c0 = trainOk ? traffic.clock() : fallbackClock;
            Vec3 at(-11190, 12, -15575);  // bij de rij
            struct Last { Vec3 p; int stop = -1; int trip = -1; float still = 0; };
            std::map<int, Last> last;
            int hits = 0, jumps = 0;
            auto hms = [](double t) { char q[16]; int v = (int)std::fmod(t, 86400.0); snprintf(q, sizeof q, "%02d:%02d:%02d", v / 3600, v / 60 % 60, v % 60); return std::string(q); };
            for (int i = 0; i < mins * 600; i++) {
                double c = c0 + i * (double)DT;
                buses.update(DT, c, at, nullptr, false);
                std::vector<CityBus*> q;
                for (CityBus* b : buses.buses())
                    if (b->inService() && buses.lines()[b->dir().line].queueEvery) q.push_back(b);
                for (CityBus* b : q) {
                    Vec3 p(b->carPose(0).x, 0, b->carPose(0).z);
                    Last& l = last[b->id];
                    const bool first = l.trip < 0;
                    if (!first && length(p - l.p) > 3.5f) { jumps++; fprintf(wf, "%s SPRONG bus %d %.1f m\n", hms(c).c_str(), b->id, length(p - l.p)); }
                    int st = b->currentStop().empty() ? -1 : b->nextIndex();
                    if (!first && l.stop >= 0 && st < 0)
                        fprintf(wf, "%s vertrek bus %d van %s (%d reizigers, plan %s)\n", hms(c).c_str(), b->id, b->dir().stops[b->trip().first].name.c_str(), b->passengers(), hms(b->trip().plan[b->trip().first]).c_str());
                    if (!first && l.stop < 0 && st >= 0 && !b->currentStop().empty())
                        fprintf(wf, "%s aankomst bus %d %s (rit plan %s - %s)\n", hms(c).c_str(), b->id, b->currentStop().c_str(), hms(b->trip().plan[b->trip().first]).c_str(), hms(b->trip().plan[b->trip().last]).c_str());
                    if (b->currentStop().empty() && b->speed() < 0.2f && length(p - at) > 200) {
                        l.still += DT;
                        if (l.still > 30 && l.still - DT <= 30) {  // onderweg vast: waarachter?
                            fprintf(wf, "%s VAST bus %d dir %d route %.0f bij %.0f,%.0f h %.2f:", hms(c).c_str(), b->id, b->trip().dir, b->routePos(), p.x, p.z, b->carPose(0).h);
                            for (CityBus* o : buses.buses())
                                if (o != b) for (int k = 0; k < o->carCount(); k++) {
                                    CarPose O = o->carPose(k);
                                    if (std::hypot(O.x - p.x, O.z - p.z) < 40) fprintf(wf, " [%s bus %d bak %d %.0f,%.0f h %.2f v %.1f halte '%s' route %.0f]", o->inService() ? o->dir().ref.c_str() : "-", o->id, k, O.x, O.z, O.h, o->speed(), o->inService() ? o->currentStop().c_str() : "", o->inService() ? o->routePos() : 0);
                                }
                            fputs("\n", wf);
                        }
                    } else l.still = 0;
                    l.p = p; l.stop = st; l.trip = b->trip().id;
                }
                if (i % 50 == 0)
                    for (size_t x = 0; x < q.size(); x++)
                        for (size_t y = x + 1; y < q.size(); y++) {
                            CarPose A = q[x]->carPose(0), B = q[y]->carPose(0);
                            float dx = B.x - A.x, dz = B.z - A.z, al = std::fabs(dx * std::sin(A.h) + dz * std::cos(A.h)), la = std::fabs(dx * std::cos(A.h) - dz * std::sin(A.h));
                            if (al < q[x]->carLen(0) + 0.5f && la < 2.4f && std::cos(A.h - B.h) > 0.5f) { hits++; if (hits < 60) fprintf(wf, "%s BOTSING %d en %d (%.1f m) bij %.0f,%.0f\n", hms(c).c_str(), q[x]->id, q[y]->id, al, A.x, A.z); }
                        }
                if (i % 300 == 0) {
                    fprintf(wf, "%s  %zu bussen | Boxtel:", hms(c).c_str(), q.size());
                    Vec3 J(-11201.24f, 0, -15564.94f);
                    std::vector<std::pair<float, std::string>> row;
                    for (CityBus* b : q) {
                        CarPose P = b->carPose(0);
                        float d = std::hypot(P.x - J.x, P.z - J.z);
                        if (d < 160) { char t[60]; snprintf(t, sizeof t, " [%d %.0fm %s%s %dp]", b->id, d, b->speed() > 0.2f ? "rijdt" : "staat", b->doorPos() > 0.5f ? " open" : "", b->passengers()); row.push_back({d, t}); }
                    }
                    std::sort(row.begin(), row.end());
                    for (auto& r : row) fputs(r.second.c_str(), wf);
                    fputs("\n", wf);
                }
            }
            fprintf(wf, "KLAAR botsingen %d sprongen %d\n", hits, jumps);
            fclose(wf);
            return 0;
        }
        if (const char* wp = getenv("OV_BUSWALK")) {
            // test: elk bustype op OV_SPAWNAT: bij elke deur van de stoep naar binnen lopen, het gangpad in, en weer uitstappen
            FILE* wf = fopen(wp, "w");
            float ax = 0, az = 0, ah = 0;
            if (const char* sa = getenv("OV_SPAWNAT")) sscanf(sa, "%f,%f,%f", &ax, &az, &ah);
            int fout = 0;
            for (int bt = getenv("OV_BUSFROM") ? atoi(getenv("OV_BUSFROM")) : 0; bt < BUS_TYPES; bt++) {
                Input fake;
                fake.captured = true;
                player.vehicle = nullptr;
                buses.removeFree(nullptr);
                CityBus* b = buses.spawnFree(Vec3(ax, world.heightAt(ax, az), az), ah, bt);
                const BusLayout& Ly = *busLayout(bt);
                if (!b) { fprintf(wf, "%s: FOUT niet geplaatst\n", Ly.model); fout++; continue; }
                for (float t = 0; t < 2.5f; t += 0.05f) simulate(0.05f, fake);
                if (b->doorOpen() < 0.9f) {
                    std::vector<Hotspot> hs;
                    b->hotspots(hs);
                    fprintf(wf, "%s: deuren dicht na plaatsen (%.1f)\n", Ly.model, b->doorOpen());
                }
                auto walkTo = [&](int c, float lx, float lz, float secs, bool untilIn, bool untilOut) {
                    for (float t = 0; t < secs; t += 0.05f) {
                        Vec3 to = b->carToWorld(c, lx, 0, lz);
                        if (std::hypot(to.x - player.pos.x, to.z - player.pos.z) < 0.12f) break;
                        player.yaw = std::atan2(to.x - player.pos.x, -(to.z - player.pos.z));
                        player.pitch = 0;
                        fake.down['W'] = true;
                        simulate(0.05f, fake);
                        if ((untilIn && player.vehicle) || (untilOut && !player.vehicle)) break;
                    }
                    fake.down['W'] = false;
                };
                std::string res;
                for (int c = 0; c < b->carCount(); c++)
                    for (int k = 0; k < Ly.sec[c].doors; k++) {
                        float dz = Ly.sec[c].doorZ[k];
                        Vec3 o = b->carToWorld(c, -(BUS_HW + 1.3f), 0, dz);
                        player.vehicle = nullptr;
                        player.fly = false;
                        player.pos = Vec3(o.x, world.heightAt(o.x, o.z), o.z);
                        walkTo(c, 0, dz, 4, true, false);
                        bool in = player.vehicle == b;
                        walkTo(c, 0, dz, 3, false, false);
                        float y = player.pos.y - b->carPose(c).y;
                        walkTo(c, 0, dz + (k == 0 && c == 0 ? -1.6f : 1.6f), 3, false, false);
                        float moved = std::fabs(player.lz - dz), y2 = player.pos.y - b->carPose(c).y;
                        walkTo(c, 0, dz, 3, false, false);
                        walkTo(c, -(BUS_HW + 1.5f), dz, 4, false, true);
                        bool out = !player.vehicle;
                        bool ok = in && out && std::fabs(y - Ly.floor) < 0.05f && std::fabs(y2 - Ly.floor) < 0.05f && moved > 1.0f;
                        if (!ok) fout++;
                        char bf[160];
                        snprintf(bf, sizeof bf, " [%d.%d %s in=%d hoogte=%.2f/%.2f gelopen=%.1f uit=%d]", c, k, ok ? "goed" : "FOUT", in, y, y2, moved, out);
                        res += bf;
                    }
                fprintf(wf, "%s vloer %.2f:%s\n", Ly.model, Ly.floor, res.c_str());
                fflush(wf);
            }
            fprintf(wf, "KLAAR, %d fout\n", fout);
            fclose(wf);
            return 0;
        }
        for (int i = 1; i < argc; i++)  // test spawnmenu: --spawntest soort index bestand (soort 0 trein, 1 bus); naast het dichtstbijzijnde spoor
            if (strcmp(argv[i], "--spawntest") == 0 && i + 3 < argc) {
                FILE* wf = fopen(argv[i + 3], "w");
                int kind = atoi(argv[i + 1]), idx = atoi(argv[i + 2]);
                // dichtstbijzijnd spoorpunt
                Vec3 tp;
                float bd = 1e9f;
                for (const RailLine& r : world.rails)
                    for (const RailPoint& q : r.pts) {
                        float d = std::hypot(q.x - player.pos.x, q.z - player.pos.z);
                        if (d < bd && r.main) { bd = d; tp = Vec3(q.x, q.y, q.z); }
                    }
                Vec3 d = railways.trackDir(tp, Vec3(1, 0, 0)), side(-d.z, 0, d.x);
                if (const char* sa = getenv("OV_SPAWNAT")) {  // test: op een eigen plek (x,z,richting), bv. op een weg
                    float ax = 0, az = 0, ah = 0;
                    sscanf(sa, "%f,%f,%f", &ax, &az, &ah);
                    tp = Vec3(ax, world.heightAt(ax, az), az);
                    d = Vec3(std::sin(ah), 0, std::cos(ah));
                    side = Vec3(-d.z, 0, d.x);
                }
                player.fly = false;
                player.vehicle = nullptr;
                player.pos = tp + side * 9.0f;
                player.pos.y = world.heightAt(player.pos.x, player.pos.z);
                Vec3 to = tp - player.eye();
                player.yaw = std::atan2(to.x, -to.z);
                player.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
                if (kind == 1) player.pitch = std::min(player.pitch, -0.07f);  // bus: op de grond ~25 m voor je
                std::vector<Spawner::Choice> ch;
                auto names = traffic.stockNames();
                for (size_t k = 0; k < names.size(); k++) ch.push_back({names[k], 0, (int)k});
                for (int t = 0; t < BUS_TYPES; t++) ch.push_back({busTitle(t), 1, t});
                spawner.setChoices(ch);
                Input fake;
                fake.captured = true;
                fake.mouseX = 1; fake.mouseY = 1;
                // keuze zonder muis: direct plaatsen
                int sel = kind == 0 ? idx : (int)names.size() + idx;
                spawner.openMenu();
                spawner.closeMenu();
                // (geen klik mogelijk zonder scherm): kies via een nep-menu
                struct Pick : Spawner { };
                (void)sel;
                spawner.setChoices({ch[sel]});
                TextRenderer dummy;
                (void)dummy;
                // direct in plaatsmodus
                spawner.openMenu();
                spawner.closeMenu();
                spawner.startPlacingFirst();
                const Spawner::Choice c = spawner.choice();
                float tl = c.kind == 0 ? traffic.stockLength(c.index) : 0, bl = busLayout(c.index)->sections == 2 ? 18.0f : 12.0f;
                spawner.preview(world, railways, player.eye(), player.forward(), tl, bl);
                if (wf) fprintf(wf, "keuze: %s  geldig: %d  plek %.1f %.1f\n", c.label.c_str(), (int)spawner.valid(), spawner.spot().x, spawner.spot().z);
                Vehicle* v = nullptr;
                std::string err;
                if (spawner.valid()) {
                    if (c.kind == 0) v = traffic.spawnFree(c.index, spawner.spot(), spawner.dir(), railways, collision, err);
                    else v = buses.spawnFree(spawner.spot(), std::atan2(spawner.dir().x, spawner.dir().z), c.index);
                }
                if (wf) fprintf(wf, "neergezet: %d %s\n", (int)(v != nullptr), err.c_str());
                if (v && getenv("OV_SPAWNLOOK")) {
                    // test: van buiten bekijken (OV_SPAWNLOOK="rijtuig,afstand,langs,hoogte"), niet instappen
                    int car = 0; float dist = 14, along = 0, hgt = 1.7f;
                    sscanf(getenv("OV_SPAWNLOOK"), "%d,%f,%f,%f", &car, &dist, &along, &hgt);
                    car = std::max(0, std::min(v->carCount() - 1, car));
                    spawner.cancel();
                    if (c.kind == 0 && !((Train*)v)->stock().tsModel.empty()) tsModel(((Train*)v)->stock().tsModel)->loadNow();
                    if (c.kind == 1) tsModel(busLayout(c.index)->model)->loadNow();  // BS21-bus
                    for (float t = 0; t < 2; t += 0.05f) simulate(0.05f, fake);
                    if (player.vehicle) player.alight(player.pos);
                    CarPose cp = v->carPose(car);
                    Vec3 fw(std::sin(cp.h), 0, std::cos(cp.h)), sd(fw.z, 0, -fw.x);
                    Vec3 ctr(cp.x, cp.y + 1.8f, cp.z);
                    player.pos = ctr + sd * dist + fw * along;
                    player.pos.y = cp.y + hgt - 1.7f;
                    player.fly = true;
                    Vec3 to = ctr - player.eye();
                    player.yaw = std::atan2(to.x, -to.z);
                    player.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
                    if (const char* in = getenv("OV_SPAWNIN")) {  // test: binnen staan (lx,lz,kijkhoek graden t.o.v. voren)
                        float lx = 0, lz = 0, ya = 180;
                        sscanf(in, "%f,%f,%f", &lx, &lz, &ya);
                        player.fly = false;
                        player.board(v, car, lx, lz);
                        player.yaw = PI - cp.h + ya * PI / 180;
                        player.pitch = -0.12f;
                    }
                    if (wf) fprintf(wf, "bekijken: rijtuig %d van %d, lengte %.1f m, rijtuig op %.1f %.1f (h %.2f), oog %.1f %.1f %.1f\n", car, v->carCount(),
                                    traffic.stockLength(c.index), cp.x, cp.z, cp.h, player.eye().x, player.eye().y, player.eye().z);
                } else if (v) {
                    float ex, ey, ez;
                    v->driverEye(ex, ey, ez);
                    int dc = v->driverCar();
                    player.board(v, dc, ex, ez);
                    player.driving = true;
                    v->setDriver(true);
                    player.yaw = PI - v->carPose(dc).h;
                    player.pitch = -0.1f;
                    spawner.cancel();
                    // 30 s staan (zonder gas): blijft hij staan?
                    for (float t = 0; t < 10; t += 0.05f) simulate(0.05f, fake);
                    CarPose p0 = v->carPose(0);
                    if (wf) fprintf(wf, "na 10 s: %.1f %.1f\n", p0.x, p0.z);
                    // gas geven
                    for (float t = 0; t < 25; t += 0.05f) { fake.down['W'] = true; fake.pressed['W'] = std::fmod(t, 1.0f) < 0.05f && t < 4; simulate(0.05f, fake); }
                    fake.down['W'] = false;
                    CarPose p1 = v->carPose(0);
                    float sp = c.kind == 0 ? ((Train*)v)->speed() : ((CityBus*)v)->speed();
                    if (wf) fprintf(wf, "na gas: verplaatst %.1f m, snelheid %.1f km/h\n", std::hypot(p1.x - p0.x, p1.z - p0.z), sp * 3.6f);
                    // uitstappen (opstaan) en kijken of hij blijft staan
                    for (float t = 0; t < 40; t += 0.05f) { fake.down['S'] = true; fake.pressed['S'] = std::fmod(t, 1.0f) < 0.05f && t < 6; simulate(0.05f, fake); }
                    fake.down['S'] = false;
                    sp = c.kind == 0 ? ((Train*)v)->speed() : ((CityBus*)v)->speed();
                    if (wf) fprintf(wf, "na remmen: %.1f km/h, treinen totaal %zu\n", sp * 3.6f, traffic.trains().size());
                }
                if (wf) fclose(wf);
            }
        for (int i = 1; i < argc; i++)  // test buurt: --buurttest huis bestand: voor de voordeur, naar binnen lopen, trap op
            if (strcmp(argv[i], "--buurttest") == 0 && i + 2 < argc && buurt.loaded()) {
                FILE* wf = fopen(argv[i + 2], "w");
                int k = atoi(argv[i + 1]);
                Vec3 d = buurt.houseDoor(k);
                float f = buurt.houseFacing(k);
                player.fly = false;
                player.vehicle = nullptr;
                player.pos = d;
                player.pos.y = world.heightAt(d.x, d.z);
                player.yaw = std::atan2(std::sin(f), -std::cos(f));
                player.pitch = 0;
                Input fake;
                fake.captured = true;
                if (wf) fprintf(wf, "start %.1f %.1f %.2f\n", player.pos.x, player.pos.z, player.pos.y);
                for (float t = 0; t < 2.2f; t += 0.05f) { fake.down['W'] = true; simulate(0.05f, fake); }
                if (wf) fprintf(wf, "na 2,2 s lopen %.1f %.1f %.2f\n", player.pos.x, player.pos.z, player.pos.y);
                for (float t = 0; t < 1.5f; t += 0.05f) simulate(0.05f, fake);
                fake.down['W'] = false;
                if (wf) fprintf(wf, "binnen %.1f %.1f %.2f\n", player.pos.x, player.pos.z, player.pos.y);
                for (int k2 = 1; k2 < argc; k2++)
                    if (strcmp(argv[k2], "--buurtyaw") == 0 && k2 + 1 < argc) { player.yaw += (float)atof(argv[k2 + 1]) * PI / 180; simulate(0.05f, noInput); }
                if (wf) fclose(wf);
            }
        for (int i = 1; i < argc; i++)  // test McDrive: taxi bij de bestelpaal, bestellen, betalen, ophalen
            if (strcmp(argv[i], "--mcdrivetest") == 0 && i + 1 < argc) {
                FILE* wf = fopen(argv[i + 1], "w");
                Taxi* tx = taxis.taxis().empty() ? nullptr : taxis.taxis()[0];
                if (tx) {
                    Input fake;
                    fake.captured = true;
                    player.fly = false;
                    float hh = mcd.heading();
                    auto place = [&](Vec3 p, float h) {
                        tx->placeAt(p, h);
                        player.board(tx, 0, 0.37f, -0.3f);
                        player.driving = true;
                        tx->setDriver(true);
                        player.yaw = PI - h;
                        simulate(0.05f, fake);
                    };
                    // bestelpaal 1: rijrichting -b (lokaal), bestuurder links = +a: taxi iets aan de -a kant
                    Vec3 bdir(std::cos(hh), 0, -std::sin(hh));
                    float hdg = std::atan2(-bdir.x, -bdir.z);
                    Vec3 sp = mcd.speakerWorld(0);
                    Vec3 adir(std::sin(hh), 0, std::cos(hh));
                    place(sp - adir * 1.6f + bdir * 0.3f, hdg);
                    std::string pr = mcd.driveThru(tx, fake, 0.05f);
                    if (wf) fprintf(wf, "bij de paal: '%s'\n", pr.c_str());
                    fake.pressed['B'] = true;
                    mcd.driveThru(tx, fake, 0.05f);
                    fake.pressed['B'] = false;
                    if (wf) fprintf(wf, "scherm open: %d\n", (int)mcd.uiOpen());
                    mcd.closeUI();
                    mcd.testOrder({"Big Mac Menu", "6 Chicken McNuggets"}, 2);
                    if (wf) fprintf(wf, "besteld: %s '%s'\n", mcd.stageName().c_str(), mcd.driveThru(tx, fake, 0.05f).c_str());
                    // betaalloket: rijrichting +a, loket links (+b)
                    float hdg2 = std::atan2(adir.x, adir.z);
                    place(mcd.payWorld() - adir * 0.3f, hdg2);
                    if (wf) fprintf(wf, "betaalloket: '%s' %s\n", mcd.driveThru(tx, fake, 0.05f).c_str(), mcd.stageName().c_str());
                    place(mcd.pickWorld() - adir * 0.3f, hdg2);
                    if (wf) fprintf(wf, "afhaalloket: '%s'\n", mcd.driveThru(tx, fake, 0.05f).c_str());
                    for (float t = 0; t < 90; t += 0.05f) { simulate(0.05f, fake); mcd.driveThru(tx, fake, 0.05f); }
                    if (wf) fprintf(wf, "na wachten: '%s'\n", mcd.driveThru(tx, fake, 0.05f).c_str());
                    fake.pressed['B'] = true;
                    if (wf) fprintf(wf, "aannemen: '%s' %s\n", mcd.driveThru(tx, fake, 0.05f).c_str(), mcd.stageName().c_str());
                    fake.pressed['B'] = false;
                }
                if (wf) fclose(wf);
            }
        for (int i = 1; i < argc; i++)  // test: dichtstbijzijnde taxi instappen (portier aankijken + E), S s rijden, stoppen, uitstappen
            if (strcmp(argv[i], "--taxitest") == 0 && i + 2 < argc) {
                FILE* wf = fopen(argv[i + 2], "w");
                float S = (float)atof(argv[i + 1]);
                Taxi* tx = nullptr;
                float bd = 1e9f;
                for (Taxi* t : taxis.taxis()) {
                    CarPose c = t->carPose(0);
                    float d = std::hypot(c.x - player.pos.x, c.z - player.pos.z);
                    if (d < bd) { bd = d; tx = t; }
                }
                Vec3 door, out;
                if (tx && tx->entryPoint(door)) {
                    tx->exitPoint(out);
                    player.fly = false;
                    player.pos = out + (out - door) * 0.6f;
                    player.pos.y = world.heightAt(player.pos.x, player.pos.z);
                    Vec3 to = door - player.eye();
                    player.yaw = std::atan2(to.x, -to.z);
                    player.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
                    Input fake;
                    fake.captured = true;
                    simulate(0.05f, fake);
                    if (wf) fprintf(wf, "richtkruis: '%s'\n", player.targetLabel.c_str());
                    fake.pressed['E'] = true;
                    simulate(0.05f, fake);
                    fake.pressed['E'] = false;
                    if (wf) fprintf(wf, "ingestapt: %d rijdt: %d\n", (int)(player.vehicle == tx), (int)player.driving);
                    for (float t = 0; t < S + 8; t += 0.05f) {
                        fake.down['W'] = t > 0.5f && t < S;
                        fake.down['A'] = t > S * 0.5f && t < S * 0.7f;
                        fake.down['S'] = t >= S;
                        simulate(0.05f, fake);
                        CarPose p = tx->carPose(0);
                        if (wf && std::fmod(t, 1.0f) < 0.05f) fprintf(wf, "t=%.1f x=%.1f y=%.2f z=%.1f h=%.1f v=%.1f km/h\n", t, p.x, p.y, p.z, p.h * 180 / PI, tx->speed() * 3.6f);
                    }
                    bool leave = false;
                    for (int k = 1; k < argc; k++) if (strcmp(argv[k], "--leave") == 0) leave = true;
                    if (leave) {
                        fake.down['S'] = false;
                        fake.pressed['E'] = true;
                        simulate(0.05f, fake);
                        fake.pressed['E'] = false;
                        if (wf) fprintf(wf, "uitgestapt: %d positie %.1f %.1f\n", (int)(player.vehicle == nullptr), player.pos.x, player.pos.z);
                    }
                    if (yawSet && player.vehicle) { player.yaw = PI - tx->carPose(0).h + startYaw * PI / 180; player.pitch = startPitch * PI / 180; simulate(0.05f, noInput); }
                }
                if (wf) fclose(wf);
            }
        for (int i = 1; i < argc; i++)  // test: zelf rijden, S seconden gas, daarna sturen (A) en remmen; pose loggen
            if (strcmp(argv[i], "--drivetest") == 0 && i + 2 < argc && player.vehicle) {
                float ex, ey, ez;
                if (!player.vehicle->driverEye(ex, ey, ez)) break;
                player.driving = true;
                player.car = 0;
                player.vehicle->setDriver(true);
                if (!yawSet) player.yaw = PI - player.vehicle->carPose(0).h;
                player.pitch = startPitch * PI / 180;
                Input fake;
                fake.captured = true;
                FILE* wf = fopen(argv[i + 2], "w");
                float S = (float)atof(argv[i + 1]);
                for (float t = 0; t < S + 12; t += 0.05f) {
                    fake.pressed['Q'] = t == 0 && player.vehicle->doorOpen() > 0.5f;
                    fake.down['W'] = t > 2.0f && t < S;
                    fake.down['A'] = t > S * 0.5f && t < S;
                    fake.down['S'] = t >= S;
                    simulate(0.05f, fake);
                    CarPose p = player.vehicle->carPose(0);
                    if (wf && std::fmod(t, 1.0f) < 0.05f)
                        fprintf(wf, "t=%.1f x=%.1f z=%.1f h=%.1f v=%.1f deur=%.2f rijdt=%d\n", t, p.x, p.z, p.h * 180 / PI, ((CityBus*)player.vehicle)->speed() * 3.6f,
                                player.vehicle->doorOpen(), (int)player.driving);
                }
                bool leave = false;
                for (int k = 1; k < argc; k++) if (strcmp(argv[k], "--leave") == 0) leave = true;
                if (leave) {  // opstaan, uitstappen (wegteleporteren) en kijken of de computer het overneemt
                    CityBus* bus = (CityBus*)player.vehicle;
                    Input none;
                    none.pressed['E'] = true;
                    simulate(0.05f, none);
                    none.pressed['E'] = false;
                    for (float t = 0; t < 3; t += 0.05f) simulate(0.05f, none);
                    if (wf) fprintf(wf, "opgestaan: rijdt=%d deur=%.2f handmatig=%d\n", (int)player.driving, bus->doorOpen(), (int)bus->manual());
                    player.alight(player.pos + Vec3(0, 0, 30));
                    for (float t = 0; t < 30; t += 0.05f) {
                        simulate(0.05f, none);
                        CarPose p = bus->carPose(0);
                        if (wf && std::fmod(t, 3.0f) < 0.05f) fprintf(wf, "na uitstappen t=%.0f x=%.1f z=%.1f v=%.1f handmatig=%d\n", t, p.x, p.z, bus->speed() * 3.6f, (int)bus->manual());
                    }
                }
                if (wf) fclose(wf);
            }
        for (int i = 1; i + 2 < argc; i++)  // test: lopen (W) langs wereldpunten "x,z x,z ...", positie en hoogte wegschrijven
            if (strcmp(argv[i], "--worldwalk") == 0) {
                FILE* wf = fopen(argv[i + 1], "w");
                std::vector<std::pair<float, float>> pts;
                for (const char* q = argv[i + 2]; *q;) {
                    float a, b;
                    int n = 0;
                    if (sscanf(q, "%f,%f%n", &a, &b, &n) != 2) break;
                    pts.push_back({a, b});
                    q += n;
                    while (*q == ' ') q++;
                }
                Input fake;
                fake.captured = true;
                if (wf) fprintf(wf, "start x=%.2f z=%.2f y=%.2f\n", player.pos.x, player.pos.z, player.pos.y);
                for (size_t w = 0; w < pts.size(); w++) {
                    float best = 1e9f, stuck = 0;
                    bool ok = false;
                    for (float t = 0; t < 30; t += 0.05f) {
                        float dx = pts[w].first - player.pos.x, dz = pts[w].second - player.pos.z, d = std::hypot(dx, dz);
                        if (d < 0.25f) { ok = true; break; }
                        if (d < best - 0.02f) { best = d; stuck = 0; } else if ((stuck += 0.05f) > 1.5f) break;
                        player.yaw = std::atan2(dx, -dz);
                        fake.down['W'] = true;
                        simulate(0.05f, fake);
                        if (wf) fprintf(wf, "  x=%.2f z=%.2f y=%.2f\n", player.pos.x, player.pos.z, player.pos.y);
                    }
                    if (wf) fprintf(wf, "punt %zu (%.2f, %.2f): %s, y %.2f\n", w, pts[w].first, pts[w].second, ok ? "bereikt" : "VAST", player.pos.y);
                }
                if (wf) fclose(wf);
            }
        for (int i = 1; i < argc; i++)  // test: S seconden vooruit lopen (W), hoogte in de bak wegschrijven
            if (strcmp(argv[i], "--walk") == 0 && i + 2 < argc) {
                Input fake;
                fake.captured = true;
                fake.down['W'] = true;
                FILE* wf = fopen(argv[i + 2], "w");
                bool useFirst = false;
                for (int k = 1; k < argc; k++) if (strcmp(argv[k], "--usefirst") == 0) useFirst = true;
                for (float t = 0; t < (float)atof(argv[i + 1]); t += 0.05f) {
                    fake.pressed['E'] = useFirst && t == 0;
                    fake.down['W'] = !(useFirst && t < 0.6f);  // eerst even kijken/kiezen, dan lopen
                    simulate(0.05f, fake);
                    if (wf && t == 0) fprintf(wf, "doel: %s\n", player.hasTarget ? player.targetLabel.c_str() : "(geen)");
                    if (wf && player.vehicle) fprintf(wf, "t=%.2f rijtuig %d lx=%.2f lz=%.2f hoogte=%.2f\n", t, player.car, player.lx, player.lz, player.pos.y - player.vehicle->carPose(player.car).y);
                }
                if (wf) fclose(wf);
            }
        if (!tvType.empty()) {
            // eerst een stilstaande trein van dit type (bij een perron), anders de eerste die rijdt
            int pick = -1;
            for (int pass = 0; pass < 2 && pick < 0; pass++)
                for (size_t k = 0; k < traffic.trains().size(); k++) {
                    const Train* t = traffic.trains()[k];
                    if ((t->stock().typeName != tvType && t->stock().tsModel != tvType) || (pass == 0 && !t->stopped())) continue;  // type of TS-model (bijv. flirt_arriva)
                    pick = (int)k;
                    break;
                }
            if (pick >= 0) tv[0] = (float)pick;
            if (tv[0] < 0) printf("Geen trein van type %s gevonden\n", tvType.c_str());
        }
        if (const char* dtf = getenv("OV_DOORTIMER"); dtf && !tvIn && tv[0] >= 0 && (int)tv[0] < (int)traffic.trains().size()) {
            // test: binnen op de deurknop drukken -> 30 s open -> vanzelf dicht; dan vanuit de stoel de lessenaarknop (alle deuren)
            Train* t = traffic.trains()[(int)tv[0]];
            FILE* wf = fopen(dtf, "w");
            if (!t->stock().tsModel.empty()) tsModel(t->stock().tsModel)->loadNow();
            Input fake;
            fake.captured = true;
            for (float s = 0; s < 40 && t->speed() > 0.01f; s += 0.05f) simulate(0.05f, fake);
            t->setManual(true, 1, false);
            int side = t->doorSide(), car = std::min(1, t->carCount() - 1);
            t->testRelease(side);
            for (int k = 0; k < 4; k++) simulate(0.05f, fake);  // TS-model klaar -> knoppen gemeten
            Vec3 bn, b = t->insideButton(car, 0, side, &bn);
            if (wf) fprintf(wf, "knop binnen lokaal %.2f %.2f %.2f richting %.0f %.0f (halfW %.2f, deur z %.2f, breedte %.2f)\n", b.x, b.y, b.z, bn.x, bn.z, t->halfWidth(), t->stock().doorZ[car][0], t->stock().doorW);
            player.board(t, car, b.x * 0.3f, b.z + bn.z * 0.8f - (bn.z == 0 ? 0.3f : 0.0f));
            player.fly = false;
            auto aim = [&](Vec3 w) {
                Vec3 e = player.driving ? t->carToWorld(t->driverCar(), 0, 0, 0) : player.eye();
                if (player.driving) { float ex, ey, ez; t->driverEye(ex, ey, ez); e = t->carToWorld(t->driverCar(), ex, ey, ez); }
                player.yaw = std::atan2(w.x - e.x, -(w.z - e.z));
                player.pitch = std::atan2(w.y - e.y, std::hypot(w.x - e.x, w.z - e.z));
            };
            Vec3 bw = t->carToWorld(car, b.x, b.y, b.z);
            for (int k = 0; k < 4; k++) { aim(bw); simulate(0.05f, fake); }
            if (wf) fprintf(wf, "binnen, rijtuig %d zijde %d: doel '%s' (afstand %.2f m)\n", car, side, player.targetLabel.c_str(), length(bw - player.eye()));
            fake.pressed['E'] = true;
            aim(bw);
            simulate(0.05f, fake);
            fake.pressed['E'] = false;
            for (int sec = 1; sec <= 36; sec++) {
                for (int k = 0; k < 20; k++) { aim(bw); simulate(0.05f, fake); }
                if (wf && (sec % 3 == 0 || sec > 29)) fprintf(wf, "t=%2d s deur0=%.2f deur1=%.2f\n", sec, t->doorValue(car, 0), t->doorValue(car, 1));
            }
            if (const char* sh = getenv("OV_DOORTIMERSHOT")) { aim(bw); (void)sh; }
            // cabine: achter de lessenaar, kijken naar de knop aan de perronkant, klikken
            player.board(t, t->driverCar(), 0.0f, 0.0f);
            player.driving = true;
            player.car = t->driverCar();
            t->setDriver(true);
            std::vector<Hotspot> hs;
            t->hotspots(hs);
            Vec3 cb;
            bool found = false;
            for (const Hotspot& h : hs)
                if (h.id == (side > 0 ? 301 : 300) && h.car == t->driverCar()) { cb = t->carToWorld(h.car, h.lx, h.ly, h.lz); found = true; }
            if (wf) fprintf(wf, "lessenaarknop gevonden=%d\n", (int)found);
            for (int k = 0; k < 4; k++) { aim(cb); simulate(0.05f, fake); }
            {
                float ex, ey, ez;
                t->driverEye(ex, ey, ez);
                Vec3 e = t->carToWorld(t->driverCar(), ex, ey, ez), f = player.forward();
                float tt = dot(cb - e, f);
                if (wf) fprintf(wf, "stoel: rijdend=%d afstand %.2f t=%.2f mis=%.3f\n", (int)player.driving, length(cb - e), tt, length(cb - (e + f * tt)));
            }
            if (wf) fprintf(wf, "stoel: doel '%s'\n", player.targetLabel.c_str());
            fake.lClick = true;
            simulate(0.05f, fake);
            fake.lClick = false;
            for (int k = 0; k < 60; k++) { aim(cb); simulate(0.05f, fake); }
            int open = 0;
            for (int c = 0; c < t->carCount(); c++) for (int k = 0; k < 2; k++) open += t->doorValue(c, k) > 0.95f;
            if (wf) fprintf(wf, "na klik: %d van %d deuren open, nog bestuurder=%d, doel '%s'\n", open, t->carCount() * 2, (int)player.driving, player.targetLabel.c_str());
            for (int k = 0; k < 600; k++) { aim(cb); simulate(0.05f, fake); }
            open = 0;
            for (int c = 0; c < t->carCount(); c++) for (int k = 0; k < 2; k++) open += t->doorValue(c, k) > 0.95f;
            if (wf) fprintf(wf, "30 s later: %d deuren open (moet open blijven)\n", open);
            fake.pressed['U'] = true;
            simulate(0.05f, fake);
            fake.pressed['U'] = false;
            for (int k = 0; k < 80; k++) { aim(cb); simulate(0.05f, fake); }
            open = 0;
            for (int c = 0; c < t->carCount(); c++) for (int k = 0; k < 2; k++) open += t->doorValue(c, k) > 0.02f;
            if (wf) fprintf(wf, "na U: %d deuren nog (deels) open, vrijgave=%d\n", open, (int)t->crewReleased());
            for (int k = 0; k < 40; k++) { fake.down['W'] = true; fake.pressed['W'] = k == 0; aim(cb); simulate(0.05f, fake); }
            fake.down['W'] = false;
            if (wf) fprintf(wf, "gas met open deuren: snelheid %.2f, melding '%s'\n", t->speed(), t->cabState().msg.c_str());
            fake.pressed['U'] = true;
            simulate(0.05f, fake);
            fake.pressed['U'] = false;
            for (int k = 0; k < 80; k++) { aim(cb); simulate(0.05f, fake); }
            open = 0;
            for (int c = 0; c < t->carCount(); c++) for (int k = 0; k < 2; k++) open += t->doorValue(c, k) > 0.95f;
            if (wf) fprintf(wf, "nog eens U: %d deuren open\n", open);
            if (wf) fclose(wf);
            if (getenv("OV_DOORTIMERIN")) {  // opname: binnen naar de knop kijken
                player.driving = false;
                t->setDriver(false);
                t->setManual(true, 1, false);
                t->testRelease(side);
                Vec3 nl;
                t->insideButton(car, 0, side, &nl);
                player.board(t, car, b.x + nl.x * 1.0f - (nl.x == 0 ? side * 0.25f : 0.0f), b.z + nl.z * 1.0f);
                for (int k = 0; k < 4; k++) { aim(bw); simulate(0.05f, fake); }
            }
            tv[0] = -1;
        }
        if (const char* dtf = getenv("OV_DOORTEST"); dtf && !tvIn && tv[0] >= 0 && (int)tv[0] < (int)traffic.trains().size()) {
            // test: op het perron naar de deurknop van (rijtuig tv[1], deur 0) kijken, E drukken, kijken welke deuren opengaan;
            // OV_DOORWALK=1: daarna de trein in lopen
            Train* t = traffic.trains()[(int)tv[0]];
            int car = std::min((int)tv[1], t->carCount() - 1), k = 0;
            if (const char* dc = getenv("OV_DOORCAR")) car = atoi(dc) < 0 ? t->carCount() - 1 : std::min(atoi(dc), t->carCount() - 1);
            FILE* wf = fopen(dtf, "w");
            player.fly = false;
            if (!t->stock().tsModel.empty()) tsModel(t->stock().tsModel)->loadNow();
            Input fake;
            fake.captured = true;
            float waitMax = getenv("OV_DOORWAIT") ? (float)atof(getenv("OV_DOORWAIT")) : 30.0f;
            auto alive = [&]() { for (Train* q : traffic.trains()) if (q == t) return true; return false; };
            for (float s = 0; s < waitMax && !(t->doorsReleased() && t->speed() < 0.01f); s += 0.05f) {
                simulate(0.05f, fake);
                if (!alive()) {  // trein klaar en weggehaald: een andere van hetzelfde type die stilstaat
                    t = nullptr;
                    for (Train* q : traffic.trains()) if ((q->stock().typeName == tvType || q->stock().tsModel == tvType) && q->stopped()) { t = q; break; }
                    if (!t) for (Train* q : traffic.trains()) if (q->stock().typeName == tvType || q->stock().tsModel == tvType) { t = q; break; }
                    if (!t) break;
                    car = std::min(car, t->carCount() - 1);
                    if (!t->stock().tsModel.empty()) tsModel(t->stock().tsModel)->loadNow();
                }
            }
            if (!t) { if (wf) { fprintf(wf, "geen trein meer\n"); fclose(wf); } tv[0] = -1; }
            else {
            auto place = [&]() {
                float hw = t->halfWidth();
                int side = t->doorSide();
                float dz = t->stock().doorZ[car][k];
                Vec3 p = t->carToWorld(car, side * (hw + 1.3f), 0, dz + 0.4f);
                float fl = collision.floorAt(p.x, p.z, t->carPose(car).y + 3.0f);
                p.y = fl > -1e8f ? fl : t->carPose(car).y + t->floorHeight();
                player.pos = p;
                Vec3 b = t->doorButton(car, k), e = player.eye();
                if (getenv("OV_DOORWIDE")) {  // test: van verder weg recht op de deur (deurknop zoeken)
                    p = t->carToWorld(car, side * (hw + 3.2f), 0, dz);
                    p.y = player.pos.y;
                    player.pos = p;
                    e = player.eye();
                    b = t->carToWorld(car, side * hw, t->floorHeight() + 1.0f, dz);
                }
                player.yaw = std::atan2(b.x - e.x, -(b.z - e.z));
                player.pitch = std::atan2(b.y - e.y, std::hypot(b.x - e.x, b.z - e.z));
            };
            place();
            simulate(0.05f, fake);
            place();
            simulate(0.05f, fake);
            if (wf) fprintf(wf, "vrijgegeven=%d snelheid=%.2f doel: %s (rijtuig %d, zijde %d)\n", (int)t->doorsReleased(), t->speed(), player.hasTarget ? player.targetLabel.c_str() : "(geen)", car, t->doorSide());
            if (wf) for (int c = 0; c < t->carCount(); c++) fprintf(wf, "voor: rijtuig %d: deur0=%.2f deur1=%.2f\n", c, t->doorValue(c, 0), t->doorValue(c, 1));
            fake.pressed['E'] = !getenv("OV_DOORNOPRESS");
            simulate(0.05f, fake);
            fake.pressed['E'] = false;
            for (float s = 0; s < 3.5f; s += 0.05f) { place(); simulate(0.05f, fake); }
            if (wf) {
                for (int c = 0; c < t->carCount(); c++) fprintf(wf, "rijtuig %d: deur0=%.2f deur1=%.2f\n", c, t->doorValue(c, 0), t->doorValue(c, 1));
                fprintf(wf, "doel na drukken: %s\n", player.hasTarget ? player.targetLabel.c_str() : "(geen)");
            }
            if (getenv("OV_DOORWALK")) {
                // eerst tegen een dichte deur (deur 1) in lopen: mag niet lukken; dan door de open deur 0 naar binnen
                auto walkTo = [&](int kk, float secs) {
                    float hw = t->halfWidth();
                    int side = t->doorSide();
                    Vec3 o = t->carToWorld(car, side * (hw + 1.0f), 0, t->stock().doorZ[car][kk]);
                    float fl = collision.floorAt(o.x, o.z, t->carPose(car).y + 3.0f);
                    player.pos = Vec3(o.x, fl > -1e8f ? fl : player.pos.y, o.z);
                    Vec3 in = t->carToWorld(car, 0, t->floorHeight(), t->stock().doorZ[car][kk]);
                    for (float s = 0; s < secs && !player.vehicle; s += 0.05f) {
                        player.yaw = std::atan2(in.x - player.pos.x, -(in.z - player.pos.z));
                        player.pitch = 0;
                        fake.down['W'] = true;
                        simulate(0.05f, fake);
                    }
                    fake.down['W'] = false;
                };
                if (std::fabs(t->stock().doorZ[car][1] - t->stock().doorZ[car][0]) > 0.5f) {
                    walkTo(1, 3);
                    if (wf) fprintf(wf, "dichte deur 1: ingestapt=%s\n", player.vehicle ? "JA (fout)" : "nee (goed)");
                }
                if (!player.vehicle) walkTo(0, 4);
                if (wf) fprintf(wf, "open deur 0: ingestapt=%s\n", player.vehicle ? "ja" : "NEE");
            }
            if (wf) fclose(wf);
            if (!player.vehicle) place();
            tv[0] = -1;  // opname vanuit de speler (niet de testcamera)
            }
        }
        if (tvIn && tv[0] >= 0 && (int)tv[0] < (int)traffic.trains().size()) {
            // in de trein: instappen bij (rijtuig, lz) en kijken in richting 'hoek' (graden t.o.v. de rijrichting)
            Train* t = traffic.trains()[(int)tv[0]];
            tvTrain = t;
            int car = std::min((int)tv[1], t->carCount() - 1);
            player.board(t, car, 0.0f, tv[2]);
            CarPose cp = t->carPose(car);
            float a = cp.h + tv[4] * PI / 180;
            player.yaw = std::atan2(std::sin(a), -std::cos(a));
            player.pitch = (tv[5] - 2.0f) * 0.1f;
            passYaw0 = player.yaw;
            for (int k = 1; k + 2 < argc; k++)
                if (!strcmp(argv[k], "--walkpath")) {
                    // test: lopen (W) langs punten "lx,lz lx,lz ..." in dit rijtuig, hoogte in de bak wegschrijven
                    if (!t->stock().tsModel.empty()) tsModel(t->stock().tsModel)->loadNow();
                    FILE* wf = fopen(argv[k + 1], "w");
                    std::vector<std::pair<float, float>> pts;
                    for (const char* q = argv[k + 2]; *q;) {
                        float a, b;
                        int n = 0;
                        if (sscanf(q, "%f,%f%n", &a, &b, &n) != 2) break;
                        pts.push_back({a, b});
                        q += n;
                        while (*q == ' ') q++;
                    }
                    Input fake;
                    fake.captured = true;
                    for (size_t w = 0; w < pts.size(); w++) {
                        float best = 1e9f, stuck = 0;
                        bool ok = false;
                        for (float s = 0; s < 20 && player.vehicle; s += 0.05f) {
                            float dx = pts[w].first - player.lx, dz = pts[w].second - player.lz;
                            float d = std::hypot(dx, dz);
                            if (d < 0.12f) { ok = true; break; }
                            if (d < best - 0.02f) { best = d; stuck = 0; } else if ((stuck += 0.05f) > 1.5f) break;
                            Vec3 a = t->carToWorld(player.car, player.lx, 0, player.lz), b = t->carToWorld(player.car, pts[w].first, 0, pts[w].second);
                            player.yaw = std::atan2(b.x - a.x, -(b.z - a.z));
                            fake.down['W'] = true;
                            simulate(0.05f, fake);
                            if (wf) fprintf(wf, "  rijtuig %d lx=%.2f lz=%.2f hoogte=%.2f\n", player.car, player.lx, player.lz, player.pos.y - t->carPose(player.car).y);
                        }
                        if (wf) fprintf(wf, "punt %zu (%.2f, %.2f): %s, hoogte %.2f\n", w, pts[w].first, pts[w].second, ok ? "bereikt" : "VAST",
                                        player.vehicle ? player.pos.y - t->carPose(player.car).y : -1.0f);
                    }
                    if (wf) fclose(wf);
                }
            for (int k = 1; k < argc; k++)
                if (!strcmp(argv[k], "--tvdrive")) {  // test: achter de lessenaar (cabinezicht)
                    int lc = t->leadCar();
                    float ex, ey, ez;
                    t->driverEye(ex, ey, ez);
                    player.board(t, lc, ex, ez);
                    player.driving = true;
                    t->setDriver(true);
                    player.pos = t->carToWorld(lc, ex, ey - player.eyeH, ez);
                    player.yaw = PI - (t->carPose(lc).h + (t->stock().cabSign(lc) < 0 ? PI : 0.0f));
                    player.pitch = -0.10f;
                }
            tv[0] = -1;
        }
        if (tv[0] >= 0 && (int)tv[0] < (int)traffic.trains().size()) {
            // testcamera: kijk op punt (rijtuig, lz) van trein tv[0], vanaf afstand/hoek/hoogte
            Train* t = traffic.trains()[(int)tv[0]];
            tvTrain = t;
            int car = std::min((int)tv[1], t->carCount() - 1);
            Vec3 target = t->carToWorld(car, 0, 2.0f, tv[2]);
            CarPose cp = t->carPose(car);
            float a = tv[4] * PI / 180;
            Vec3 fw(std::sin(cp.h), 0, std::cos(cp.h)), rt(std::cos(cp.h), 0, -std::sin(cp.h));
            Vec3 eye = target + fw * (std::cos(a) * tv[3]) + rt * (std::sin(a) * tv[3]);
            eye.y = target.y - 2.0f + tv[5];
            player.vehicle = nullptr;
            player.fly = true;
            player.pos = Vec3(eye.x, eye.y - 1.7f, eye.z);
            Vec3 d = target - eye;
            player.yaw = std::atan2(d.x, -d.z);
            player.pitch = std::atan2(d.y, std::hypot(d.x, d.z));
        }
        for (int i = 1; i < argc; i++)
            if (strcmp(argv[i], "--dumptrains") == 0 && i + 1 < argc) {
                FILE* df = fopen(argv[i + 1], "w");
                if (df) { fprintf(df, "klok %s\n", hhmm(traffic.clock()).c_str()); fputs(traffic.trainsInfo().c_str(), df); fclose(df); }
            } else if (strcmp(argv[i], "--dumpbus") == 0 && i + 1 < argc) {
                FILE* df = fopen(argv[i + 1], "w");
                if (df) { fputs(buses.debugInfo(trainOk ? traffic.clock() : fallbackClock).c_str(), df); fclose(df); }
            }
        loadingScreen("Omgeving wordt geladen...");
        world.preload(player.eye());
        if (shotMap) {
            map.aerial = shotAerial;
            if (mapScale > 0) map.setScale(mapScale);
            MapContext c;
            c.player = player.pos;
            map.open(c);
        }
    } else {
        // menu-achtergrond: rondvlucht boven Eindhoven Centraal
        float x, z;
        stationToGame(40, 0, x, z);
        if (shotPath) {  // normaal niet wachten: de tegels komen tijdens de rondvlucht vanzelf binnen
            loadingScreen("Omgeving wordt geladen...");
            world.preload(Vec3(x, 80, z));
        }
    }

    double last = Platform::time();
    // ---------- multiplayer ----------
    NetPlay net;
    bool chatOpen = false, chatJustOpened = false;
    std::string chatText;
    Mat4 lastVP = Mat4::identity();
    menu.mpUrl = !serverArg.empty() ? Net::normalizeBase(serverArg) : setServer;
    menu.mpPassword = passwordArg;
    // multiplayer: eigen neergezette voertuigen hebben bij iedereen het nummer 1000000 + speler * 1000 + nr
    auto ownTrainUid = [](const Train* t) { return (t->service().id - 900000) % 500; };
    auto ownBusUid = [](const CityBus* b) { return 500 + b->id % 500; };
    auto findVehicle = [&](int kind, int id) -> Vehicle* {
        if (id >= 1000000 && (id - 1000000) / 1000 == net.myId) {
            int uid = (id - 1000000) % 1000;
            if (kind == 1 && trainOk)
                for (Train* t : traffic.trains())
                    if (Traffic::isFree(t) && !t->remote() && ownTrainUid(t) == uid) return t;
            if (kind == 2)
                for (CityBus* b : buses.buses())
                    if (b->free_ && !b->remote_ && ownBusUid(b) == uid) return b;
            return nullptr;
        }
        if (kind == 1) return trainOk ? traffic.trainOf(id) : nullptr;
        if (kind == 2) {
            if (id >= 1000000) return buses.findNet(id);
            for (CityBus* b : buses.buses())
                if (b->block() == id) return b;
        }
        return nullptr;
    };
    // eigen voertuigen die de anderen al kennen (soort * 10000 + nr)
    std::set<int> netAnnounced;
    double netVehSent = 0;
    auto syncNetVehicles = [&](double now) {
        // ---- kopieën van de voertuigen van anderen ----
        auto& nv = net.vehicles();
        // weg wat niet meer bestaat (of niet meer verbonden)
        if (trainOk) {
            std::vector<int> gone;
            for (Train* t : traffic.trains())
                if (t->remote() && (!net.connected() || !nv.count(t->service().id))) gone.push_back(t->service().id);
            for (int id : gone) {
                if (Train* t = traffic.trainOf(id)) if (player.vehicle == t) { player.alight(player.pos); player.seat = -1; player.driving = false; }
                traffic.removeNet(id);
            }
        }
        {
            std::vector<int> gone;
            for (CityBus* b : buses.buses())
                if (b->remote_ && (!net.connected() || !nv.count(b->netId))) gone.push_back(b->netId);
            for (int id : gone) {
                if (CityBus* b = buses.findNet(id)) if (player.vehicle == b) { player.alight(player.pos); player.seat = -1; player.driving = false; }
                buses.removeNet(id);
            }
        }
        if (!net.connected()) { netAnnounced.clear(); return; }
        for (auto& kv : nv) {
            NetVehicle& v = kv.second;
            Vehicle* local = nullptr;
            if (v.kind == 1 && trainOk) {
                Train* t = traffic.trainOf(v.gid());
                if (!t && now >= v.retryAt) {
                    std::string err;
                    t = traffic.spawnRemote(v.gid(), v.type, v.p, v.dir, railways, collision, err);
                    if (!t) { v.retryAt = now + 5; printf("Multiplayer: trein van speler %d niet neergezet: %s\n", v.owner, err.c_str()); }
                    else { v.stNew = !v.st.empty(); printf("Multiplayer: trein van speler %d neergezet (%d)\n", v.owner, v.gid()); fflush(stdout); }
                }
                if (t && v.stNew && v.st.size() >= 5) t->netTarget(v.st[0], v.st[1], v.st[2], (int)v.st[3], v.st[4]);
                local = t;
            } else if (v.kind == 2) {
                CityBus* b = buses.findNet(v.gid());
                if (!b) { b = buses.spawnRemote(v.gid(), v.p, std::atan2(v.dir.x, v.dir.z), v.type); v.stNew = !v.st.empty(); }
                if (b && v.stNew && v.st.size() >= 8)
                    b->netTarget(Vec3(v.st[0], 0, v.st[1]), Vec3(v.st[2], 0, v.st[3]), v.st[4], v.st[5], v.st[6], v.st[7]);
                local = b;
            }
            if (local) v.stNew = false;
        }
        // ---- eigen voertuigen naar de anderen (~8x per seconde) ----
        if (now - netVehSent < 0.12) return;
        netVehSent = now;
        static const bool vlog = getenv("OV_NETVEHLOG") != nullptr;  // test: posities van eigen voertuigen en kopieën
        static double vlogAt = 0;
        if (vlog && now - vlogAt > 1.0 && trainOk) {
            vlogAt = now;
            for (Train* t : traffic.trains())
                if (Traffic::isFree(t)) { CarPose p = t->carPose(0); printf("NETVEH %s trein %d %.1f %.1f %.1f km/h\n", t->remote() ? "kopie" : "eigen", t->service().id, p.x, p.z, t->speed() * 3.6f); }
            fflush(stdout);
        }
        std::set<int> present;
        if (trainOk)
            for (Train* t : traffic.trains()) {
                if (!Traffic::isFree(t) || t->remote()) continue;
                int uid = ownTrainUid(t), key = 10000 + uid;
                present.insert(key);
                if (!netAnnounced.count(key)) { net.sendVehAdd(uid, 1, t->spawnStock, t->spawnP, t->spawnDir); netAnnounced.insert(key); }
                float d, v, door, effort;
                int side;
                t->netState(d, v, door, side, effort);
                net.sendVehState(uid, {d, v, door, (float)side, effort});
            }
        for (CityBus* b : buses.buses()) {
            if (!b->free_ || b->remote_) continue;
            int uid = ownBusUid(b), key = 20000 + uid;
            present.insert(key);
            if (!netAnnounced.count(key)) {
                net.sendVehAdd(uid, 2, b->spawnType, b->spawnP, Vec3(std::sin(b->spawnH), 0, std::cos(b->spawnH)));
                netAnnounced.insert(key);
            }
            Vec3 r, r2;
            float h, v, door, steer;
            b->netState(r, r2, h, v, door, steer);
            net.sendVehState(uid, {r.x, r.z, r2.x, r2.z, h, v, door, steer});
        }
        for (auto it = netAnnounced.begin(); it != netAnnounced.end();) {
            if (!present.count(*it)) { net.sendVehDel(*it % 10000); it = netAnnounced.erase(it); }
            else ++it;
        }
    };
    std::string reconnectUrl;   // niet leeg: de server viel weg, de game verbindt vanzelf opnieuw (zie de hoofdlus)
    double reconnectAt = 0;
    auto doConnect = [&]() {
        reconnectUrl.clear();
        std::string url = Net::normalizeBase(menu.mpUrl);
        loadingScreen("Verbinden met " + url + "...");
        std::string e;
        if (!net.connect(url, menu.mpPassword, chars[activeChar], e)) {
            menu.mpStatus = e;
            return false;
        }
        menu.mpStatus.clear();
        menu.mpConnected = true;
        menu.mpServerName = net.serverName;
        menu.mpUrl = url;
        if (setServer != url) { setServer = url; saveSettings(); }
        net.update(Platform::time(), 0, findVehicle);
        startGame(menu.startChoice + 1, 0, net.serverClock(Platform::time()));
        notice = net.motd.empty() ? "Verbonden met " + net.serverName : net.motd;
        noticeT = 6;
        last = Platform::time();
        return true;
    };
    if (autoConnect && !menu.mpUrl.empty() && doConnect() && customPos) {  // test: --connect met --pos/--yaw
        player.pos = Vec3(startX, std::max(world.heightAt(startX, startZ), collision.floorAt(startX, startZ, 1e9f)), startZ);
        player.yaw = startYaw * PI / 180;
        player.pitch = startPitch * PI / 180;
        world.preload(player.eye());
    }
    // test: na verbinden instappen in de snelste rijdende trein (bij iedereen dezelfde) en evt. gaan zitten:
    //   --mpride BESTEMMING [--mpseat N | --mpnear N] [--yaw GRADEN t.o.v. de kijkrichting van de stoel]
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--mpride") == 0 && i + 1 < argc && net.connected() && trainOk) {
            Train* best = nullptr;  // de rijdende trein met deze bestemming (bij iedereen dezelfde)
            for (Train* t : traffic.trains())
                if (t->destination().find(argv[i + 1]) != std::string::npos && (!best || t->speed() > best->speed())) best = t;
            if (!best) break;
            player.board(best, 1, 0.0f, 0.0f);
            player.pos = best->carToWorld(1, 0, best->floorAt(1, 0), 0);
            for (int k = 1; k + 1 < argc; k++)
                if (strcmp(argv[k], "--mpseat") == 0) {
                    int s = atoi(argv[k + 1]);
                    if (s >= 0 && s < best->seatCount()) {
                        SeatInfo si = best->seat(s);
                        player.seat = s;
                        player.car = si.car;
                        player.yaw = PI - best->carPose(si.car).h - si.facing + (yawSet ? startYaw * PI / 180 : 0.0f);
                        player.pitch = startPitch * PI / 180;
                    }
                }
            for (int k = 1; k + 1 < argc; k++)
                if (strcmp(argv[k], "--mpnear") == 0) {  // test: in het gangpad naast stoel N staan en ernaar kijken
                    int s = atoi(argv[k + 1]);
                    if (s >= 0 && s < best->seatCount()) {
                        SeatInfo si = best->seat(s);
                        player.car = si.car;
                        player.lx = 0;
                        player.lz = si.lz + 1.6f;
                        player.pos = best->carToWorld(si.car, 0, best->floorAt(si.car, player.lz), player.lz);
                        Vec3 to = best->carToWorld(si.car, si.lx, best->floorAt(si.car, si.lz) + 1.0f, si.lz) - player.eye();
                        player.yaw = std::atan2(to.x, -to.z);
                        player.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
                    }
                }
            world.preload(player.eye());
            notice = "Test: in " + best->label() + fmt(" (%.0f km/u)", best->speed() * 3.6f);
            noticeT = 5;
            break;
        }

    double fpsTimer = 0;
    int fpsFrames = 0, fps = 0, frame = 0;
    double menuT = 0;
    Vec3 lastPlayerPos = player.pos;
    float lastPLx = 0, lastPLz = 0, playerSpeed = 0, playerPhase = 0, lastMouseX = 0;
    int lastPCar = 0;

    double prevNow = Platform::time();
    tlog("hoofdlus (menu)");
    loadStep = -1;  // opstarten klaar: geen balken meer (loadingScreen weer met alleen een regel tekst)
    Loading::hook = nullptr;
    Prof::st().gpuOk = glQueryCounter && glGenQueries && glGetQueryObjectui64v;
    if (const char* pf = getenv("OV_PROF")) { Prof::st().log = fopen(pf, "w"); Prof::st().on = getenv("OV_PROFSHOW") != nullptr; }
    while (Platform::pump()) {
        ttFinish(false);
        double now = Platform::time();
        float dt = (float)std::min(0.05, now - last);
        last = now;
        fpsTimer += dt; fpsFrames++;
        if (fpsTimer >= 0.5) { fps = (int)(fpsFrames / fpsTimer + 0.5); fpsTimer = 0; fpsFrames = 0; }
        // Automatische kwaliteit (standaard; uit met het vinkje "vastzetten" in Opties): probeer de doel-fps te halen
        // (60, of de fps-limiet als die lager is). Te weinig: eerst de zichtafstand terug, dan een stap omlaag op de
        // ladder kwaliteit x resolutie. Een tijd ruim op doel: zichtafstand weer op, dan een stap omhoog proberen; lukt
        // dat niet, dan die stap steeds langer niet meer proberen. Vastgezet: alleen de zichtafstand (drukke steden).
        // Niet bij testopnames.
        {
            static const int LADDER[7][2] = {{0, 0}, {0, 1}, {0, 2}, {1, 2}, {1, 3}, {2, 3}, {3, 3}};  // {kwaliteit, resolutie}
            static int level = -1;
            static double winT = 0, goodT = 0, coolT = 0;
            static int winF = 0;
            static double blockUntil[7] = {}, blockLen[7] = {};
            if (level < 0) {
                level = 0;
                for (int k = 0; k < 7; k++)
                    if (LADDER[k][0] < setQuality || (LADDER[k][0] == setQuality && LADDER[k][1] <= setScale)) level = k;
            }
            static const bool autoTest = getenv("OV_AUTOQ") != nullptr;  // test: ook bij --shot, zonder focus
            if ((!shotPath || autoTest) && state == PLAYING && (Platform::focused() || autoTest)) { winT += dt; winF++; coolT -= dt; }
            else { winT = 0; winF = 0; goodT = 0; coolT = std::max(coolT, 2.0); }
            if (winT >= 2.0) {
                const double fpsW = winF / winT;
                winT = 0; winF = 0;
                const int lim = FPS_LIMIT[setFps];
                double target = lim > 0 ? std::min(60, lim) : 60;
                if (autoTest && atoi(getenv("OV_AUTOQ")) > 0) target = atoi(getenv("OV_AUTOQ"));  // test: ander doel
                const float maxDD = world.maxDrawDistance;
                auto setLevel = [&](int k) {
                    level = k;
                    setQuality = LADDER[k][0];
                    setScale = LADDER[k][1];
                    menu.quality = setQuality;
                    menu.scaleIdx = setScale;
                    applyQuality();
                    coolT = 3.0;  // het eerste venster na een wissel (nieuwe buffers) niet meetellen
                    goodT = 0;
                    if (getenv("OV_AUTOQ")) printf("[kwaliteit] stap %d (kwaliteit %d, resolutie %d%%) bij %.1f fps\n", k, setQuality, SCALE_PCT[setScale], fpsW);
                };
                if (setQualityLock) {
                    const float minDD = std::min(500.0f, maxDD * 0.6f);
                    if (fpsW < 30 && world.drawDistance > minDD) world.drawDistance = std::max(minDD, world.drawDistance * 0.85f);
                    else if (fpsW > 50 && world.drawDistance < maxDD) world.drawDistance = std::min(maxDD, world.drawDistance * 1.08f);
                } else if (coolT <= 0) {
                    const double t = Platform::time();
                    if (fpsW < target * 0.92) {
                        goodT = 0;
                        const float minDD = level > 0 ? maxDD * 0.7f : std::min(500.0f, maxDD * 0.6f);
                        if (world.drawDistance > minDD + 1 && !(fpsW < target * 0.6 && level > 0)) world.drawDistance = std::max(minDD, world.drawDistance * (fpsW < target * 0.7 ? 0.75f : 0.88f));
                        else if (level > 0) {
                            // net omhoog gegaan en meteen te traag: die stap een tijd niet meer proberen (steeds langer)
                            if (t - blockUntil[level] < 30 || blockLen[level] == 0) {
                                blockLen[level] = blockLen[level] > 0 ? std::min(600.0, blockLen[level] * 2) : 60;
                                blockUntil[level] = t + blockLen[level];
                            }
                            setLevel(level - 1);
                        }
                    } else if (fpsW >= target * 0.97) {
                        goodT += 2.0;
                        if (world.drawDistance < maxDD) world.drawDistance = std::min(maxDD, world.drawDistance * 1.08f);
                        else if (goodT >= 8.0 && level < 6 && t >= blockUntil[level + 1]) {
                            blockUntil[level + 1] = t;  // proef: valt hij binnen 30 s terug, dan wordt de stap geblokkeerd
                            setLevel(level + 1);
                        }
                    } else goodT = 0;
                }
                if (world.drawDistance > world.maxDrawDistance) world.drawDistance = world.maxDrawDistance;
                world.fogDistance = 1300.0f * clampf(world.drawDistance / 1500.0f, 0.35f, 1.0f);
            }
            if (setQualityLock) level = -1;  // na ontgrendelen opnieuw bepalen vanaf de gekozen instellingen
        }
        int w = Platform::width(), h = Platform::height();
        Input& in = Platform::input();
        float ui = h / 900.0f;
        struct MouseKeep { float& dst; const Input& src; ~MouseKeep() { dst = src.mouseX; } } mouseKeep{lastMouseX, in};

        // ---------- chat (multiplayer) ----------
        if (chatOpen) {
            if (state != PLAYING) chatOpen = false;
            for (char ch : in.chars) {
                    // het teken van de toets waarmee je de chat opende (t/y) niet meetellen
                    if (chatJustOpened) {
                        chatJustOpened = false;
                        if (ch == 't' || ch == 'T' || ch == 'y' || ch == 'Y') continue;
                    }
                    if (ch == '\b') { if (!chatText.empty()) chatText.pop_back(); }
                    else if ((unsigned char)ch >= 32 && chatText.size() < 180) chatText += ch;
                }
            if (in.pressed[VK_RETURN]) { net.sendChat(chatText); chatText.clear(); chatOpen = false; }
            if (in.pressed[VK_ESCAPE]) { chatOpen = false; chatText.clear(); }
            // de rest van het spel ziet geen toetsen zolang je typt
            memset(in.pressed, 0, sizeof in.pressed);
            memset(in.down, 0, sizeof in.down);
        } else if (state == PLAYING && net.connected() && !map.isOpen()) {
            // T = chatten (bij treinrijden is T de deurknop: dan Y)
            bool trainDriving = player.driving && player.vehicle && player.vehicle->railVehicle();
            if (in.pressed[(unsigned char)(trainDriving ? 'Y' : 'T')]) { chatOpen = true; chatJustOpened = true; chatText.clear(); in.pressed['T'] = in.pressed['Y'] = false; }
        }
        bool showPlayers = net.connected() && (in.down[VK_TAB] || (in.down[VK_F7] && !player.fly)) && state == PLAYING;  // F7 = controller Y

        // ---------- toetsen ----------
        if (const char* mt = getenv("OV_MENUTAB")) {  // test: voertuigmenu op tabblad N; met OV_MENUEND doorgebladerd tot het eind
            if (!spawner.menuOpen()) { in.pressed['J'] = true; spawner.setTab(atoi(mt)); }
            else if (getenv("OV_MENUEND")) in.wheel = -1;
        }
        bool mapToggle = in.pressed['M'] || in.pressed[VK_HOME];
        if (state == PLAYING) {
            if (map.isOpen()) {
                if (mapToggle || in.pressed[VK_ESCAPE]) { map.close(); }
            } else if (mcd.uiOpen() || food.uiOpen() || spawner.menuOpen()) {
                if (in.pressed[VK_ESCAPE]) { mcd.closeUI(); food.closeUI(); spawner.closeMenu(); }
            } else if (spawner.placing() && in.pressed[VK_ESCAPE]) {
                spawner.cancel();
            } else if (in.pressed['J'] && !player.driving && !chatOpen) {
                if (spawner.menuOpen()) spawner.closeMenu();
                else {
                    std::vector<Spawner::Choice> ch;
                    if (trainOk) {
                        auto names = traffic.stockNames();
                        for (size_t k = 0; k < names.size(); k++) ch.push_back({names[k], 0, (int)k});
                    }
                    for (int t = 0; t < BUS_TYPES; t++) ch.push_back({busTitle(t), 1, t});
                    spawner.setChoices(ch);
                    spawner.openMenu();
                }
            } else if (in.pressed[VK_ESCAPE]) {
                state = MENU;
                menu.screen = Menu::PAUSE;
                in.pressed[VK_ESCAPE] = false;  // anders sluit het menu in dezelfde frame meteen weer
            } else if (mapToggle) {
                MapContext c;
                c.player = player.pos;
                map.open(c);
                Platform::setCapture(false);
            } else {
                // zoals Minecraft: eerste persoon, achter je, voor je; in een trein met een Train Simulator-interieur ook de
                // reizigerscamera en de raamcamera (zoals in Train Simulator)
                if (in.pressed[VK_F5]) { camMode = (camMode + 1) % (passCamOk ? 5 : 3); passYaw0 = player.yaw; }
                if (in.pressed['N']) navLine = !navLine;
                if (in.pressed[VK_RETURN] && (buses.duty.finished || trainDuty.finished)) { buses.duty.active = false; trainDuty.active = false; buses.duty.finished = trainDuty.finished = false; }
                if (!player.driving)
                    for (int k = 1; k <= std::min(9, NSPAWN); k++)  // alleen de cijfertoetsen 1-9 (niet doorlopen naar letters)
                        if (in.pressed['0' + k]) { doSpawn(k); world.preload(player.eye()); last = Platform::time(); }
            }
        }
        bool uiMode = state == MENU || map.isOpen() || mcd.uiOpen() || food.uiOpen() || spawner.menuOpen();
        in.padMap = state == PLAYING && map.isOpen();
        in.autoCapture = !uiMode && !shotPath;
        if (uiMode && in.captured) Platform::setCapture(false);
        // in het spel altijd meteen spelen: muis vangen zodra het venster actief is (geen "klik om te spelen")
        else if (!uiMode && !in.captured && !shotPath && Platform::focused()) Platform::setCapture(true);

        // ---------- multiplayer: berichten, klok gelijk houden met de server ----------
        worldDt = -1;
        double rawDt = std::min(2.0, std::max(0.0, now - prevNow));
        prevNow = now;
        if (net.connected()) {
            net.update(now, dt, findVehicle);
            if (!net.connected()) {
                menu.mpConnected = false;
                if (net.serverDown) {
                    // server weg (of de verbinding hapert, bijv. op 4G/5G): niet afsluiten, alleen verder spelen en op de
                    // achtergrond opnieuw verbinden zodra de server er weer is
                    reconnectUrl = menu.mpUrl;
                    reconnectAt = now + 3;
                    notice = "Verbinding met de server kwijt - je speelt alleen verder. Opnieuw verbinden gaat vanzelf.";
                    noticeT = 10;
                    printf("Multiplayer: %s - alleen verder spelen, opnieuw verbinden op de achtergrond\n", net.lostReason.c_str());
                    fflush(stdout);
                } else {
                    notice = "Multiplayer: " + net.lostReason;
                    noticeT = 8;
                }
            } else if (net.hasClock() && menu.gameRunning) {
                double sc = net.serverClock(now);
                double cur = trainOk ? traffic.clock() : fallbackClock;
                double drift = std::remainder(sc - cur, 86400.0);
                if (std::fabs(drift) > 120) {
                    // te ver uit de pas (bijv. na een lange hapering): opnieuw neerzetten op de tijd van de server
                    loadingScreen("Dienstregeling wordt gelijkgezet...");
                    if (player.vehicle) { player.alight(player.pos); player.seat = -1; player.driving = false; }
                    if (trainOk) traffic.reset(sc, collision);
                    fallbackClock = sc;
                    buses.reset();
                    tpeople.reset();
                    last = Platform::time();
                } else {
                    // de echte frametijd (ook als de game hapert) plus bijsturen: achter = inhalen (max 1 s per frame), voor = langzamer
                    double corr = std::max(-0.9 * rawDt, std::min(1.0, drift * std::min(1.0, rawDt * 2.0 + 0.02)));
                    worldDt = (float)(rawDt + corr);
                }
            }
        }

        // server was weg: elke 5 s (op de achtergrond) kijken of hij er weer is, dan opnieuw verbinden op dezelfde plek
        if (!net.connected() && !reconnectUrl.empty() && menu.gameRunning) {
            int pr = net.probeResult();
            if (pr == 1) {
                std::string e;
                if (net.connect(reconnectUrl, menu.mpPassword, chars[activeChar], e)) {
                    menu.mpConnected = true;
                    menu.mpServerName = net.serverName;
                    reconnectUrl.clear();
                    notice = "Weer verbonden met " + net.serverName;
                    noticeT = 5;
                    printf("Multiplayer: weer verbonden met %s\n", net.serverName.c_str());
                    fflush(stdout);
                    last = Platform::time();  // het verbinden telt niet als speeltijd
                } else {
                    reconnectAt = now + 5;
                }
            } else if (pr != -1 && now >= reconnectAt) {
                net.startProbe(reconnectUrl);
                reconnectAt = now + 5;
            }
        }

        if (menu.gameRunning) syncNetVehicles(now);  // multiplayer: neergezette voertuigen (eigen en van anderen)

        // ---------- simulatie ----------
        // spawnmenu: plaatsen (voor de simulatie, zodat E/klik niet ook iets anders doet)
        if (spawner.placing() && !uiMode && state == PLAYING) {
            const Spawner::Choice ch = spawner.choice();
            float tl = ch.kind == 0 ? traffic.stockLength(ch.index) : 0, bl = busLayout(ch.index)->sections == 2 ? 18.0f : 12.0f;
            if (in.pressed['R']) { spawner.flip(); in.pressed['R'] = false; }
            spawner.preview(world, railways, player.eye(), player.forward(), tl, bl);
            if ((in.pressed['E'] || in.lClick) && spawner.valid()) {
                Vehicle* v = nullptr;
                std::string err;
                if (ch.kind == 0) v = traffic.spawnFree(ch.index, spawner.spot(), spawner.dir(), railways, collision, err);
                else v = buses.spawnFree(spawner.spot(), std::atan2(spawner.dir().x, spawner.dir().z), ch.index);
                if (v) {
                    float ex, ey, ez;
                    v->driverEye(ex, ey, ez);
                    int dc = v->driverCar();
                    player.board(v, dc, ex, ez);
                    player.driving = true;
                    v->setDriver(true);
                    player.yaw = PI - v->carPose(dc).h;
                    player.pitch = -0.1f;
                    spawner.cancel();
                    spawner.msg = "Neergezet: " + ch.label + " - jij rijdt";
                } else {
                    spawner.msg = err;
                }
                spawner.msgT = 5;
            }
            in.pressed['E'] = false;
            in.lClick = false;
        }
        if (spawner.msgT > 0) spawner.msgT -= dt;
        {
            // test (OV_MPTHROTTLE=s): na 5 s zo lang gas geven, daarna remmen (multiplayer-test met --spawntest)
            static const char* thr = getenv("OV_MPTHROTTLE");
            static double t0 = now;
            static bool spawned = false;
            if (thr && !spawned && net.connected() && trainOk && now - t0 > 2) {
                // eerst neerzetten (na het verbinden): eerste materieel op het dichtstbijzijnde hoofdspoor
                spawned = true;
                Vec3 tp;
                float bd = 1e9f;
                for (const RailLine& r : world.rails)
                    for (const RailPoint& q : r.pts) {
                        float d = std::hypot(q.x - player.pos.x, q.z - player.pos.z);
                        if (d < bd && r.main) { bd = d; tp = Vec3(q.x, q.y, q.z); }
                    }
                std::string err;
                Vehicle* v = traffic.spawnFree(0, tp, railways.trackDir(tp, Vec3(1, 0, 0)), railways, collision, err);
                printf("MPTEST neergezet: %d %s\n", v != nullptr, err.c_str());
                if (v) {
                    float ex, ey, ez;
                    v->driverEye(ex, ey, ez);
                    player.board(v, v->driverCar(), ex, ez);
                    player.driving = true;
                    v->setDriver(true);
                }
                t0 = now;
            }
            if (thr && player.driving) {
                double e = now - t0, T = atof(thr);
                in.down['W'] = e > 5 && e < 5 + T;
                in.pressed['W'] = in.down['W'] && std::fmod(e, 1.0) < 0.1 && e < 9;
                in.down['S'] = e >= 5 + T;
                in.pressed['S'] = in.down['S'] && std::fmod(e, 1.0) < 0.1;
            }
        }
        simulate(dt, uiMode ? noInput : in);
        net.place(now, dt, findVehicle);  // andere spelers op de plek van deze frame (mee in treinen en bussen)
        if (!uiMode && in.pressed['O'] && !tpeople.prompt.empty()) {
            tpeople.showTicket();
            notice = tpeople.notice;
            noticeT = 4;
        }
        {
            // loopsnelheid van de speler (animatie in derde persoon)
            float d = 0;
            if (player.vehicle && player.seat < 0 && !player.driving && player.car == lastPCar) d = std::hypot(player.lx - lastPLx, player.lz - lastPLz);
            else if (!player.vehicle && !player.fly) d = std::hypot(player.pos.x - lastPlayerPos.x, player.pos.z - lastPlayerPos.z);
            float sp = dt > 0 && d < 3 ? d / dt : 0;
            playerSpeed += (sp - playerSpeed) * std::min(1.0f, dt * 10);
            playerPhase = std::fmod(playerPhase + playerSpeed * dt / 1.35f, 1.0f);
            lastPlayerPos = player.pos;
            lastPLx = player.lx;
            lastPLz = player.lz;
            lastPCar = player.car;
        }

        // ---------- geluid: dichtstbijzijnde treinen ----------
        Prof::Scope* psFrame = new Prof::Scope("geluid+interactie");
        if (audioOn && trainOk) {
            SoundSet::updateAll();  // opgenomen treingeluid: binnengekomen WAV's laden
            std::vector<std::pair<float, const Train*>> nearT;
            for (const Train* t : traffic.trains()) {
                float best = 1e9f;
                for (int c = 0; c < t->carCount(); c++) {
                    CarPose p = t->carPose(c);
                    best = std::min(best, length(Vec3(p.x, p.y + 2, p.z) - player.eye()));
                }
                if (player.vehicle == t) best = -1;
                nearT.push_back({best, t});
            }
            std::sort(nearT.begin(), nearT.end(), [](auto& a, auto& b) { return a.first < b.first; });
            for (int k = 0; k < SOUND_SLOTS; k++) {
                if (k >= (int)nearT.size() || nearT[k].first > 900 || state == MENU) {
                    TrainSoundState silent;
                    silent.id = -1;
                    trainSound[k].set(silent, 0, 0, false);
                    continue;
                }
                const Train& tr = *nearT[k].second;
                float gain = 1.0f, pan = 0.0f;
                bool inside = player.vehicle == &tr;
                if (!inside) {
                    float best = 1e9f;
                    Vec3 bp;
                    for (int c = 0; c < tr.carCount(); c++) {
                        CarPose p = tr.carPose(c);
                        Vec3 cp(p.x, p.y + 2.0f, p.z);
                        float d = length(cp - player.eye());
                        if (d < best) { best = d; bp = cp; }
                    }
                    best = std::max(0.0f, best - 6.0f);
                    gain = 1.0f / (1.0f + std::pow(best / 12.0f, 1.6f));
                    Vec3 to = normalize(bp - player.eye());
                    Vec3 rightV(std::cos(player.yaw), 0, std::sin(player.yaw));
                    pan = clampf(dot(to, rightV), -1, 1) * 0.7f;
                }
                const SoundSet* rec = tr.sound().soundSet ? SoundSet::get(tr.sound().soundSet) : nullptr;
                trainSound[k].set(tr.sound(), gain * 0.9f, pan, inside, rec);
            }
        }
        if (audioOn) {
            // bussen: dichtstbijzijnde drie, alleen als hun geluidsset er al is (anders zou TrainSound een trein synthetiseren)
            if (!trainOk) SoundSet::updateAll();
            std::vector<std::pair<float, const CityBus*>> nearB;
            for (const CityBus* b : buses.buses()) {
                float best = 1e9f;
                Vec3 bp;
                for (int c = 0; c < b->carCount(); c++) {
                    CarPose p = b->carPose(c);
                    Vec3 cp(p.x, p.y + 1.5f, p.z);
                    float d = length(cp - player.eye());
                    if (d < best) { best = d; bp = cp; }
                }
                if (player.vehicle == b) best = -1;
                if (best < 250) nearB.push_back({best, b});
            }
            std::sort(nearB.begin(), nearB.end(), [](auto& a, auto& b) { return a.first < b.first; });
            for (int k = 0; k < BUS_SOUND_SLOTS; k++) {
                const SoundSet* rec = nullptr;
                const CityBus* b = k < (int)nearB.size() && state != MENU ? nearB[k].second : nullptr;
                if (b) rec = SoundSet::get(b->model()->soundSet);
                if (!b || !rec || !rec->parsed()) {
                    TrainSoundState silent;
                    silent.id = -1;
                    busSound[k].set(silent, 0, 0, false);
                    continue;
                }
                auto& sp = busSpeed[b->id];
                float v = std::fabs(b->speed()), dtS = std::max(1e-3f, dt);
                sp.second += ((v - sp.first) / dtS - sp.second) * std::min(1.0f, dtS * 3.0f);
                sp.first = v;
                TrainSoundState s;
                s.id = 1000000 + b->id;
                s.speed = v;
                s.effort = clampf(sp.second / 1.2f, -1, 1);
                if (v > 0.3f && s.effort < 0.03f && s.effort > -0.03f) s.effort = 0.03f;  // rijdend: handrem los
                s.doors = b->doorPos();
                s.beeping = b->stopRequested();
                s.soundSet = b->model()->soundSet;
                bool inside = player.vehicle == b;
                float gain = 1.0f, pan = 0.0f;
                if (!inside) {
                    CarPose p = b->carPose(0);
                    Vec3 cp(p.x, p.y + 1.5f, p.z);
                    float d = std::max(0.0f, nearB[k].first - 3.0f);
                    gain = 1.0f / (1.0f + std::pow(d / 10.0f, 1.6f));
                    Vec3 to = normalize(cp - player.eye());
                    Vec3 rightV(std::cos(player.yaw), 0, std::sin(player.yaw));
                    pan = clampf(dot(to, rightV), -1, 1) * 0.7f;
                }
                busSound[k].set(s, gain * 0.8f, pan, inside, rec);
                if (audioDump && k == 0) {  // test: toestand van het dichtstbijzijnde busgeluid
                    static double lastLog = -1;
                    double now = trainOk ? traffic.clock() : fallbackClock;
                    if (std::fabs(now - lastLog) >= 1.0) {
                        lastLog = now;
                        printf("[busgeluid] %s bus %d set %s afstand %.0f m gain %.2f v %.1f effort %.2f deuren %.2f\n", hhmm(now).c_str(), b->id,
                               b->model()->soundSet, nearB[k].first, gain * 0.8f, v, s.effort, s.doors);
                    }
                }
            }
        }
        if (audioDump) {
            static double owed = 0;
            owed += dt * 44100.0;
            int nf = (int)owed;
            owed -= nf;
            std::vector<float> buf((size_t)nf * 2, 0.0f);
            if (nf) mixAll(buf.data(), nf);
            std::vector<int16_t> pcm(buf.size());
            for (size_t i = 0; i < buf.size(); i++) pcm[i] = (int16_t)clampf(buf[i] * 32767.0f, -32768.0f, 32767.0f);
            fwrite(pcm.data(), 2, pcm.size(), audioDump);
            fflush(audioDump);
        }

        // ---------- interactie ----------
        std::string prompt;
        Train* inTrain = nullptr;
        CityBus* inBus = nullptr;
        for (Train* t : traffic.trains()) if (player.vehicle == t) inTrain = t;
        for (CityBus* b : buses.buses()) if (player.vehicle == b) inBus = b;
        if (state == PLAYING && !map.isOpen()) {
            if (player.vehicle == &mcd) {
                if (player.seat < 0 && player.hasTarget) prompt = player.targetLabel;
                else prompt = mcd.prompt(player.seat >= 0);
            } else if (player.vehicle) {
                if (player.driving && inTrain) prompt = player.hasTarget ? player.targetLabel : "";
                else if (player.driving && taxis.find(player.vehicle)) {
                    Taxi* tx = taxis.find(player.vehicle);
                    char buf[96];
                    snprintf(buf, sizeof buf, "Taxi  %d km/h", (int)std::lround(std::fabs(tx->speed()) * 3.6f));
                    prompt = buf;
                    std::string dtp = mcd.driveThru(tx, in, dt);
                    if (!dtp.empty()) prompt = dtp;
                }
                else if (player.driving) prompt = player.doorBlocked ? "Eerst de deuren sluiten (Q) - met open deuren kun je niet wegrijden" : "";
                else if (!tpeople.prompt.empty() && inTrain) prompt = tpeople.prompt;
                else if (player.seat >= 0) prompt = "E / klik: opstaan";
                else if (player.hasTarget) prompt = player.targetLabel;
                else if (player.vehicle->doorOpen() > 0.9f) prompt = "Deuren open: loop door de deur naar buiten om uit te stappen";
            }
            if (!player.vehicle && player.hasTarget) prompt = player.targetLabel;
            if (spawner.placing())
                prompt = spawner.valid() ? "E / klik: hier neerzetten   R: andere rijrichting   Esc: annuleren"
                                         : (spawner.choice().kind == 0 ? "Kijk naar een spoor (lang genoeg voor de trein)   Esc: annuleren" : "Kijk naar de weg   Esc: annuleren");
            else if (spawner.msgT > 0) prompt = spawner.msg;
            {
                std::string fp = food.update(dt, player.pos, player.forward(), in, !player.vehicle && !player.fly);
                if (!player.vehicle && prompt.empty() && !fp.empty()) prompt = fp;
            }
            if (!player.vehicle) {
                for (Train* t : traffic.trains()) {
                    if (!t->doorsOpen()) continue;
                    float dmin = 1e9f, dy = 0;
                    for (int c = 0; c < t->carCount(); c++) {
                        float lx, lz;
                        t->worldToCar(c, player.pos, lx, lz);
                        float d = std::hypot(std::max(0.0f, std::fabs(lx) - t->halfWidth()), std::max(0.0f, std::fabs(lz) - t->carLen(c) / 2));
                        if (d < dmin) { dmin = d; dy = player.pos.y - t->carPose(c).y; }
                    }
                    if (dmin < 6.0f && std::fabs(dy - 0.8f) < 1.0f && !player.hasTarget)
                        prompt = "Deuren vrijgegeven: kijk naar de groene knop op een deur en druk E / klik (" + t->stock().product + " naar " + t->destination() + ")";
                }
                for (CityBus* b : buses.buses()) {
                    if (b->doorOpen() < 0.9f) continue;
                    CarPose c = b->carPose(0);
                    if (std::hypot(player.pos.x - c.x, player.pos.z - c.z) < 12)
                        prompt = "Deuren open: loop de bus in (" + std::string(b->display()) + ")";
                }
                for (const Elevator& e : stations.elevators) {
                    bool atBottom = std::hypot(player.pos.x - e.bottom.x, player.pos.z - e.bottom.z) < 1.6f && std::fabs(player.pos.y - e.bottom.y) < 1.0f;
                    bool atTop = std::hypot(player.pos.x - e.top.x, player.pos.z - e.top.z) < 1.6f && std::fabs(player.pos.y - e.top.y) < 1.0f;
                    if (atBottom || atTop) {
                        prompt = atBottom ? "E: lift naar " + e.label : "E: lift naar " + e.topLabel;
                        if (in.pressed['E']) player.pos = atBottom ? e.top : e.bottom;
                        break;
                    }
                }
            }
        }

        if (w <= 0 || h <= 0) { delete psFrame; continue; }
        renderer.resize(w, h);

        delete psFrame;
        psFrame = new Prof::Scope("camera+kaartgegevens");
        // ---------- daglicht ----------
        double clock = trainOk ? traffic.clock() : defaultMinutes * 60.0;
        // altijd licht (Opties): de klok loopt door, de zon blijft op 13:00
        SkyState sky = computeSky(dayOfYear, setAlwaysLight ? 13 * 3600.0 : std::fmod(clock, 86400.0));
        world.skyColor = sky.sky;
        world.sunDir = sky.sunDir;
        world.sunColor = sky.sunColor;
        world.ambient = sky.ambient;

        // ---------- camera ----------
        Vec3 eye = player.eye(), fwd = player.forward();
        {
            // trein: reizigerscamera beschikbaar? en het meedeinen (optrekken, remmen, bochten, lasnaden)
            const Train* rt = nullptr;
            for (Train* t : traffic.trains()) if (player.vehicle == t) rt = t;
            const TsLayout* lay = rt ? tsLayout(rt->stock().tsModel.c_str()) : nullptr;
            passCamOk = rt && lay && !player.driving && lay->cars == rt->carCount();
            if (!passCamOk && camMode >= 3) camMode = 0;
            if (rt && dt > 0) {
                CarPose cp = rt->carPose(player.car);
                float v = rt->speed();
                if (rt != swayTrain) { swayTrain = rt; swayLastV = v; swayLastH = cp.h; swayP = swayV = Vec3(); }
                float acc = (v - swayLastV) / dt, hr = wrapAngle(cp.h - swayLastH) / dt;
                swayLastV = v;
                swayLastH = cp.h;
                if (std::fabs(acc) > 4) acc = 0;
                if (std::fabs(hr) > 0.5f) hr = 0;
                Vec3 target(-v * hr * 0.012f, 0, -acc * 0.035f);   // het lichaam blijft achter bij de bak
                for (int k = 0; k < 4; k++) {  // veer met demping (stabiel bij lage fps)
                    float h = dt / 4;
                    Vec3 f = (target - swayP) * 45.0f - swayV * 8.0f;
                    swayV += f * h;
                    swayP += swayV * h;
                }
                swayDist += v * dt;
                if (swayDist > swayNextJ) {  // lasnaad/wissel: kort stootje
                    swayV.y -= 0.035f * std::min(1.0f, v / 20.0f);
                    swayV.x += 0.012f * std::min(1.0f, v / 20.0f) * ((rand() & 1) ? 1.0f : -1.0f);
                    swayNextJ = (float)swayDist + 12.0f + (rand() % 400) / 10.0f;
                }
                float vib = 0.0012f * std::min(1.0f, v / 25.0f);
                Vec3 local = swayP + Vec3(std::sin((float)swayDist * 2.1f) * vib, std::sin((float)swayDist * 3.7f) * vib, 0);
                float k = camMode >= 3 ? 1.0f : (player.seat >= 0 ? 0.6f : 0.3f);
                Vec3 ax(std::cos(cp.h), 0, -std::sin(cp.h)), az(std::sin(cp.h), 0, std::cos(cp.h));
                if (camMode == 0 || camMode >= 3) eye = eye + (ax * local.x + az * local.z + Vec3(0, local.y, 0)) * k;
            } else {
                swayTrain = nullptr;
            }
            if (camMode >= 3 && rt && lay) {
                // camera zoals Train Simulator (PassCam): vaste plek in het passagiersinterieur van dit rijtuig of van een
                // gelijk rijtuig; de muis kijkt rond binnen grenzen
                int car = player.car;
                const TsCam* cam = nullptr;
                if (lay->car[car].pass.ok) cam = &lay->car[car].pass;
                for (int k = 0; k < lay->cars && !cam; k++)
                    if (lay->car[k].pass.ok && std::fabs(lay->car[k].pitch - lay->car[car].pitch) < 1.1f && lay->car[k].doors == lay->car[car].doors)
                        cam = &lay->car[k].pass;
                if (cam) {
                    int cs = rt->stock().cabSign(car);
                    float s = cs < 0 ? -1.0f : 1.0f;
                    bool win = camMode == 4;
                    float x = (win ? cam->wx : cam->x) * s, y = win ? cam->wy : cam->y, z = (win ? cam->wz : cam->z) * s;
                    float dx = (win ? cam->wdx : cam->dx) * s, dz = (win ? cam->wdz : cam->dz) * s;
                    CarPose cp = rt->carPose(car);
                    Vec3 sway = eye - player.eye();
                    eye = rt->carToWorld(car, x, y, z) + sway;
                    Vec3 ax(std::cos(cp.h), 0, -std::sin(cp.h)), az(std::sin(cp.h), 0, std::cos(cp.h));
                    Vec3 base = normalize(ax * dx + az * dz);
                    float off = clampf(wrapAngle(player.yaw - passYaw0), -1.5f, 1.5f);
                    float ca = std::cos(off), sa = std::sin(off);
                    Vec3 d(base.x * ca - base.z * sa, 0, base.x * sa + base.z * ca);
                    float p = clampf(player.pitch, -0.8f, 0.6f);
                    fwd = normalize(Vec3(d.x * std::cos(p), std::sin(p), d.z * std::cos(p)));
                }
            }
        }
        if ((camMode == 1 || camMode == 2) && menu.gameRunning) {
            if (player.driving && player.vehicle) {
                // zelf rijden: volgcamera buiten het voertuig (achter of voor), gericht op de bestuurdersplek
                Vehicle* v = player.vehicle;
                int dc = v->driverCar();
                CarPose cp = v->carPose(dc);
                float fs = 1.0f;
                for (Train* t : traffic.trains())
                    if (t == v && t->stock().cabSign(dc) < 0) fs = -1.0f;
                Vec3 vf(std::sin(cp.h) * fs, 0, std::cos(cp.h) * fs);
                Vec3 target = eye + Vec3(0, -0.4f, 0);
                float back = v->railVehicle() ? 16.0f : 11.0f, up = v->railVehicle() ? 5.5f : 4.0f;
                if (v->carLen(dc) < 6.0f) { back = 7.0f; up = 2.6f; }  // auto
                if (camMode == 1) eye = target - vf * back + Vec3(0, up, 0);
                else eye = target + vf * (back * 0.8f) + Vec3(0, 1.0f, 0);
                fwd = normalize(target - eye);
            } else {
                // derde persoon: achter of voor je personage
                float dist = player.vehicle ? 1.7f : 3.4f;
                Vec3 f2 = player.vehicle ? normalize(Vec3(fwd.x, 0, fwd.z)) : fwd;
                if (camMode == 1) eye = eye - f2 * dist + Vec3(0, player.vehicle ? 0.05f : 0.30f, 0);
                else {
                    eye = eye + f2 * dist + Vec3(0, 0.05f, 0);
                    fwd = fwd * -1.0f;
                }
                if (!player.vehicle) {
                    // niet onder het maaiveld, maar in een tunnel (Best, Zwolle) ligt het maaiveld boven je: dan niet erbovenop
                    float g = world.heightAt(eye.x, eye.z);
                    if (g < player.pos.y + 2.5f) eye.y = std::max(eye.y, g + 0.3f);
                }
                else {
                    // onder het plafond blijven
                    CarPose cp = player.vehicle->carPose(player.car);
                    float ceilY = cp.y + player.vehicle->floorAt3(player.car, player.lx, player.lz, player.pos.y - cp.y) + 1.95f;
                    eye.y = std::min(eye.y, ceilY);
                }
            }
        }
        if (state == MENU && !menu.gameRunning) {
            menuT += dt;
            float cx, cz;
            stationToGame(40, 0, cx, cz);
            float a = (float)(menuT * 0.03) + 2.2f;
            eye = Vec3(cx + std::sin(a) * 260, 95, cz + std::cos(a) * 260);
            Vec3 target(cx, 25, cz);
            fwd = normalize(target - eye);
        }
        world.update(eye);
        Mat4 proj = Mat4::perspective(70 * PI / 180, (float)w / h, 0.1f, 3200.0f);
        Mat4 view = Mat4::lookAt(eye, eye + fwd, Vec3(0, 1, 0));
        Mat4 vp = proj * view;
        lastVP = vp;
        // camera-relatief tekenen: dezelfde kijkrichting, maar met de camera in de oorsprong (precisie ver van Eindhoven)
        world.setRelativeView(proj * Mat4::lookAt(Vec3(0, 0, 0), fwd, Vec3(0, 1, 0)));

        MapContext mctx;
        mctx.player = player.pos;
        mctx.yaw = player.yaw;
        mctx.inVehicle = player.vehicle != nullptr;
        mctx.speed = inTrain ? inTrain->speed() : inBus ? inBus->speed() : 0;
        mctx.clock = hhmm(clock);
        for (const Train* t : traffic.trains()) {
            MapMarker m;
            m.kind = t->stock().product == "Intercity" ? MapMarker::TRAIN_IC : MapMarker::TRAIN_SPR;
            for (int c = 0; c < t->carCount(); c++) {
                CarPose p = t->carPose(c);
                m.cars.push_back(Vec3(p.x, p.h, p.z));
                m.lens.push_back(t->carLen(c));
            }
            m.label = t->stock().product + " " + t->destination();
            {
                // hover-info op de kaart
                const RollingStock& rs = t->stock();
                char buf[96];
                m.info.push_back(rs.product + " " + t->service().number + " naar " + t->destination());
                const StopTime* ns = t->nextStopTime();
                if (ns && t->stopped()) {
                    m.info.push_back("Staat op: " + ns->station + (ns->track ? ", spoor " + std::to_string(ns->track) : ""));
                    m.info.push_back("Vertrek: " + hhmm(ns->dep));
                } else if (ns) {
                    m.info.push_back("Volgende halte: " + ns->station + (ns->track ? ", spoor " + std::to_string(ns->track) : ""));
                    m.info.push_back("Aankomst (gepland): " + hhmm(ns->arr));
                } else {
                    m.info.push_back("Volgende halte: geen (rijdt naar het eindpunt)");
                }
                m.info.push_back("Eindbestemming: " + t->destination());
                snprintf(buf, sizeof buf, "%.0f km/u%s", t->speed() * 3.6f, t->waitingForSignal() ? " (wacht voor sein)" : "");
                m.info.push_back(std::string("Snelheid: ") + buf);
                float len = rs.totalLength();
                snprintf(buf, sizeof buf, "NS %s, %d bakken, %.0f m", rs.typeName.c_str(), rs.cars, len);
                m.info.push_back(std::string("Materieel: ") + buf);
                m.info.push_back("Vervoerder: NS");
                if (player.vehicle == t) m.info.push_back("Jij: zit in deze trein");
            }
            mctx.markers.push_back(m);
        }
        for (CityBus* b : buses.buses()) {
            MapMarker m;
            m.kind = MapMarker::BUS;
            for (int c = 0; c < b->carCount(); c++) {
                CarPose p = b->carPose(c);
                m.cars.push_back(Vec3(p.x, p.h, p.z));
                m.lens.push_back(b->carLen(c));
            }
            m.info = b->infoLines(trainOk ? traffic.clock() : fallbackClock);
            if (player.vehicle == b) m.info.push_back("Jij: zit in deze bus");
            mctx.markers.push_back(m);
        }

        bool fullMap = state == PLAYING && map.isOpen();
        if (!fullMap) {
            // trein in beeld? (omhullende van alle bakken)
            auto trainVisible = [&](const Train* t) {
                Vec3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
                for (int c = 0; c < t->carCount(); c++) {
                    CarPose p = t->carPose(c);
                    float r = t->carLen(c) * 0.5f + 2.0f;
                    mn = Vec3(std::min(mn.x, p.x - r), std::min(mn.y, p.y - 1.5f), std::min(mn.z, p.z - r));
                    mx = Vec3(std::max(mx.x, p.x + r), std::max(mx.y, p.y + 6.0f), std::max(mx.z, p.z + r));
                }
                return world.visible(mn, mx);
            };
            // borden: vóór de scene in hun textuur tekenen (eigen framebuffer)
            Train* screenTrain = inTrain ? inTrain : tvTrain;
            delete psFrame;
            psFrame = nullptr;
            {
                Prof::Scope ps("borden+omroep", true);
                if (trainOk) omroep.update(dt, traffic, world, inTrain, player.pos, traffic.clock());
                boards.update(stations.boards, traffic, eye, trainOk ? traffic.clock() : fallbackClock, text, screenTrain, dt);
            }
            Prof::Scope* psDraw = new Prof::Scope("teken terrein+gebouwen", true);
            renderer.beginScene(world.skyColor);
            world.beginDraw(vp, eye);
            world.drawStatic();
            delete psDraw;
            psDraw = new Prof::Scope("teken spoor+wegen", true);
            railways.draw(world);
            roads.draw(world, eye, trainOk ? traffic.clock() : fallbackClock);
            delete psDraw;
            psDraw = new Prof::Scope("teken stations", true);
            if (!noStations) stations.drawOpaque(world);
            if (!noStations) boards.draw(world);
            delete psDraw;
            psDraw = new Prof::Scope("teken bussen/overig", true);
            for (Train* t : traffic.trains()) { t->richScreens = t == screenTrain; t->playerInside = t == inTrain; }
            if (screenTrain) boards.drawRide(world, *screenTrain);
            busStation.draw(world);
            buses.drawOpaque(world, eye, trainOk ? traffic.clock() : fallbackClock);
            taxis.drawOpaque(world, eye);
            mcd.drawOpaque(world, eye);
            buurt.update(world, eye);
            buurt.drawOpaque(world, eye);
            spawner.draw(world);
            cafetarias.drawOpaque(world, eye);
            delete psDraw;
            psDraw = new Prof::Scope("teken treinen", true);
            for (Train* t : traffic.trains()) {
                CarPose c = t->carPose(t->carCount() / 2);
                if (std::hypot(c.x - eye.x, c.z - eye.z) < std::min(2600.0f, world.drawDistance + 600.0f) && trainVisible(t)) t->drawOpaque(world);
                if (std::hypot(c.x - eye.x, c.z - eye.z) < 200.0f) t->drawButtons(world, eye);  // deurknoppen binnen, lessenaar
            }
            // navigatielijn op de weg (bus in dienst)
            if (inBus && inBus->duty() && navLine && player.driving) {
                MeshBuilder nb;
                float s0 = inBus->pathPos();
                const Vec3 C(0.15f, 0.85f, 1.0f);
                for (float d = 4; d < 170; d += 3) {
                    float sa = s0 + d, sb = sa + 2.2f;
                    if (sb > inBus->pathEnd()) break;
                    Vec3 a = inBus->posAt(sa), b = inBus->posAt(sb);
                    Vec3 dir = normalize(Vec3(b.x - a.x, 0, b.z - a.z)), r(dir.z, 0, -dir.x);
                    float wdt = 0.28f * (1.0f - d / 200.0f);
                    float ya = world.heightAt(a.x, a.z) + 0.07f, yb = world.heightAt(b.x, b.z) + 0.07f;
                    nb.quad(Vec3(a.x, ya, a.z) - r * wdt, Vec3(a.x, ya, a.z) + r * wdt, Vec3(b.x, yb, b.z) + r * wdt * 0.2f, Vec3(b.x, yb, b.z) - r * wdt * 0.2f,
                            Vec3(0, 1, 0), C, (float)MAT_LIGHT);
                }
                Mesh nm = nb.upload();
                world.setMode(MODE_VEHICLE);
                world.setModel(Mat4::identity());
                drawMesh(nm);
                destroyMesh(nm);
            }
            delete psDraw;
            psDraw = new Prof::Scope("teken personen", true);
            // personages: reizigers, conducteurs, machinisten en (derde persoon) jijzelf
            {
                std::vector<PersonDraw> persons;
                double pc = trainOk ? traffic.clock() : fallbackClock;
                buses.collectPeople(persons, eye, pc);
                mcd.collectPeople(persons, eye, people.poolSize());
                cafetarias.collectPeople(persons, eye, people.poolSize());
                if (trainOk) tpeople.collect(persons, traffic.trains(), eye);
                if (menu.gameRunning) {
                    PersonDraw pd;
                    pd.look = LOOK_PLAYER;
                    pd.interior = player.vehicle != nullptr;
                    pd.anim.t = (float)now;
                    pd.anim.headPitch = clampf(-player.pitch * 0.6f, -0.5f, 0.6f);
                    if (player.driving && player.vehicle) {
                        float ex, ey, ez;
                        player.vehicle->driverEye(ex, ey, ez);
                        int dc = player.vehicle->driverCar();
                        CarPose cp = player.vehicle->carPose(dc);
                        float fs = (inTrain && inTrain->stock().cabSign(dc) < 0) ? -1.0f : 1.0f;
                        Vec3 e = player.vehicle->carToWorld(dc, ex, ey, ez - 0.10f * fs);
                        pd.pos = e - Vec3(0, player.sitEye - 0.09f, 0);
                        pd.h = cp.h + (fs < 0 ? PI : 0.0f);
                        pd.sitting = true;
                        pd.anim.kind = ANIM_DRIVE;
                        if (inBus) pd.anim.wheel = clampf(inBus->wheelAngle() * 2.0f, -1, 1);
                        if (Taxi* tx = taxis.find(player.vehicle)) pd.anim.wheel = clampf(tx->wheelAngle() * 2.5f, -1, 1);
                    } else if (player.vehicle && player.seat >= 0) {
                        SeatInfo si = player.vehicle->seat(player.seat);
                        CarPose cp = player.vehicle->carPose(si.car);
                        float fy = si.y >= 0 ? si.y : player.vehicle->floorHeight();
                        pd.pos = player.vehicle->carToWorld(si.car, si.lx - std::sin(si.facing) * 0.10f, (si.top >= 0 ? si.top : fy + player.vehicle->seatHeight()) + 0.09f,
                                                            si.lz - std::cos(si.facing) * 0.10f);
                        pd.h = cp.h + si.facing;
                        pd.sitting = true;
                        pd.anim.kind = ANIM_SIT;
                    } else {
                        pd.pos = player.pos;
                        pd.h = PI - player.yaw;
                        if (playerSpeed > 0.25f) {
                            pd.anim.kind = ANIM_WALK;
                            pd.anim.speed = playerSpeed;
                            pd.anim.phase = playerPhase;
                        }
                    }
                    if (camMode == 1 || camMode == 2) persons.push_back(pd);
                    // multiplayer: dit van jezelf naar de anderen sturen
                    if (net.connected() && state == PLAYING) {
                        NetPose np;
                        np.pos = pd.pos;
                        np.h = pd.h;
                        np.sitting = pd.sitting;
                        np.anim = (int)pd.anim.kind;
                        np.speed = pd.anim.speed;
                        np.headPitch = pd.anim.headPitch;
                        np.wheel = pd.anim.wheel;
                        np.fly = player.fly;
                        if (player.vehicle && (inTrain || inBus)) {
                            np.vkind = inTrain ? 1 : 2;
                            np.vid = inTrain ? inTrain->service().id : inBus->block();
                            // eigen neergezette trein/bus: het nummer dat de anderen ervan kennen
                            if (inTrain && Traffic::isFree(inTrain) && !inTrain->remote()) np.vid = 1000000 + net.myId * 1000 + ownTrainUid(inTrain);
                            if (inBus && inBus->free_) np.vid = inBus->remote_ ? inBus->netId : 1000000 + net.myId * 1000 + ownBusUid(inBus);
                            np.car = player.driving ? player.vehicle->driverCar() : player.seat >= 0 ? player.vehicle->seat(player.seat).car : player.car;
                            CarPose cp = player.vehicle->carPose(np.car);
                            player.vehicle->worldToCar(np.car, pd.pos, np.lx, np.lz);
                            np.ly = pd.pos.y - cp.y;
                            np.lh = pd.h - cp.h;
                            if (inBus && inBus->block() < 0 && !inBus->free_) np.vkind = 0;  // zelf rijden buiten dienst: alleen wereldpositie
                        }
                        net.sendPose(now, np);
                    }
                }
                // andere spelers
                for (auto& kv : net.players()) {
                    RemotePlayer& r = kv.second;
                    if (!r.hasPose || length(r.pos - eye) > 400) continue;
                    if (r.modelDirty) {
                        destroyCharacter(r.model);
                        r.model = buildCharacter(r.look);
                        r.modelDirty = false;
                    }
                    PersonDraw pd;
                    pd.model = &r.model;
                    pd.pos = r.pos;
                    pd.h = r.h;
                    pd.sitting = r.target.sitting;
                    pd.interior = r.target.vkind != 0;
                    pd.anim.kind = (AnimKind)std::max(0, std::min((int)ANIM_SIT_PHONE, r.target.anim));
                    pd.anim.speed = r.target.speed;
                    pd.anim.phase = r.phase;
                    pd.anim.headPitch = r.target.headPitch;
                    pd.anim.wheel = r.target.wheel;
                    pd.anim.t = (float)(r.id * 3.7);
                    persons.push_back(pd);
                }
                charR.begin(vp, world);
                for (const PersonDraw& p : persons) {
                    Vec3 to = p.pos - eye;
                    if (dot(to, fwd) < -2.0f && length(to) > 4.0f) continue;  // achter de camera
                    if (length(to) > world.nearDistance && p.look != LOOK_PLAYER) continue;  // verder weg: niet tekenen (framerate)
                    // reizigers-/raamcamera: wie op de plek van de camera zit, niet tekenen (jij zit daar)
                    if (camMode >= 3 && std::hypot(to.x, to.z) < 0.55f && std::fabs(to.y) < 1.6f) continue;
                    const CharModel& m = p.model ? *p.model : people.model(p.look);
                    CharPose pose;
                    AnimState an = p.anim;
                    an.t += (float)now;
                    computePose(m, an, pose);
                    Mat4 W = Mat4::pose(p.pos.x, p.sitting ? p.pos.y - m.hipY : p.pos.y, p.pos.z, p.h);
                    charR.draw(m, W, pose, p.interior);
                    if (p.prop >= 0) charR.drawProp(p.prop, W, pose, B_RHAND, p.interior);
                }
                charR.end();
                world.beginDraw(vp, eye);
            }
            delete psDraw;
            psDraw = new Prof::Scope("teken glas", true);
            world.beginTransparent();
            stations.drawGlass(world);
            buses.drawGlass(world, eye);
            taxis.drawGlass(world, eye);
            mcd.drawGlass(world, eye);
            buurt.drawGlass(world, eye);
            cafetarias.drawGlass(world, eye);
            for (Train* t : traffic.trains()) {
                CarPose c = t->carPose(t->carCount() / 2);
                if (std::hypot(c.x - eye.x, c.z - eye.z) < 1500 && trainVisible(t)) t->drawGlass(world);
            }
            world.endTransparent();
            glBindVertexArray(0);
            delete psDraw;
            psDraw = new Prof::Scope("afwerking (scene)", true);
            renderer.endScene();
            delete psDraw;
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, w, h);
        }

        if (state == MENU) {
            if (menu.screen == Menu::DUTY && menu.dutyDirty) fillDuty();
            Menu::Action act = menu.draw(text, in, w, h);
            if (act == Menu::START) startGame(menu.startChoice + 1, menu.minutes);
            else if (act == Menu::CONNECT) doConnect();
            else if (act == Menu::DISCONNECT) {
                reconnectUrl.clear();
                net.disconnect();
                menu.mpConnected = false;
                menu.screen = Menu::PAUSE;
                notice = "Multiplayer: verbinding verbroken";
                noticeT = 4;
            }
            else if (act == Menu::RESUME) state = PLAYING;
            else if (act == Menu::QUIT) break;
            else if (act == Menu::SETTINGS) {
                setWindowMode = menu.windowMode;
                setVsync = menu.vsync;
                if (menu.quality != setQuality || menu.scaleIdx != setScale) setQualityAuto = 0;  // zelf gekozen: niet meer automatisch
                setQualityLock = menu.qualityLock;
                setQuality = menu.quality;
                setScale = menu.scaleIdx;
                setFps = menu.fpsIdx;
                applyQuality();
                setRealism = menu.realism;
                setAlwaysLight = menu.alwaysLight;
                Train::defaultRealism = setRealism;
                Platform::setWindowMode(setWindowMode);
                Platform::setVSync(setVsync);
                saveSettings();
            } else if (act == Menu::SAVE_CHARS) {
                chars = menu.chars;
                activeChar = menu.activeChar;
                saveChars();
                people.setPlayer(chars[activeChar]);
                applyLook();
                net.sendLook(chars[activeChar]);
                notice = "Personage opgeslagen: " + chars[activeChar].name;
                noticeT = 3;
            } else if (act == Menu::START_DUTY && menu.dutySel >= 0 && menu.dutySel < (int)menu.dutyItems.size()) {
                const DutyItem it = menu.dutyItems[menu.dutySel];
                if (!startDuty(menu.dutyKind, it.id, it.stop, it.time)) {
                    notice = "Deze dienst kon niet worden klaargezet - kies een andere";
                    noticeT = 4;
                }
            }
            else if (act == Menu::TO_MAIN) {
                reconnectUrl.clear();
                menu.gameRunning = false;
                menu.screen = Menu::MAIN;
                if (net.connected()) { net.disconnect(); menu.mpConnected = false; }
            }
            // personage-editor: 3D-voorbeeld rechts (draaien met de muis)
            if (menu.showPreview && state == MENU && menu.screen == Menu::CHARACTER && menu.previewW > 10 && menu.previewH > 10) {
                if (menu.previewDirty || !preview.valid()) {
                    destroyCharacter(preview);
                    preview = buildCharacter(menu.edit);
                    menu.previewDirty = false;
                }
                bool inRect = in.mouseX > menu.previewX && in.mouseX < menu.previewX + menu.previewW && in.mouseY > menu.previewY &&
                              in.mouseY < menu.previewY + menu.previewH;
                if (in.lDown && inRect) menu.previewYaw += (in.mouseX - lastMouseX) * 0.01f;
                else menu.previewYaw += dt * 0.25f;
                int vx = (int)menu.previewX, vy = h - (int)(menu.previewY + menu.previewH), vw = (int)menu.previewW, vh = (int)menu.previewH;
                glViewport(vx, vy, vw, vh);
                glEnable(GL_SCISSOR_TEST);
                glScissor(vx, vy, vw, vh);
                glEnable(GL_DEPTH_TEST);
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
                glClear(GL_DEPTH_BUFFER_BIT);
                float S = preview.stature;
                Vec3 target(0, S * 0.53f, 0), camP(0, S * 0.60f, S * 1.25f + 0.65f);
                Mat4 pv = Mat4::perspective(32 * PI / 180, (float)vw / vh, 0.1f, 50.0f) * Mat4::lookAt(camP, target, Vec3(0, 1, 0));
                charR.beginStudio(pv, camP);
                AnimState an;
                an.t = (float)now;
                an.variant = 0;
                CharPose pose;
                computePose(preview, an, pose);
                charR.draw(preview, Mat4::rotY(menu.previewYaw), pose, false);
                charR.end();
                glDisable(GL_SCISSOR_TEST);
                glViewport(0, 0, w, h);
            }
            last = std::max(last, Platform::time() - 0.05);
        } else if (fullMap) {
            float tx, tz;
            int sp, vi;
            if (shotHover) {
                float sx, sy;
                if (map.nearestMarkerScreen(mctx, w, h, sx, sy)) { in.mouseX = sx; in.mouseY = sy; }
            }
            if (map.drawFull(text, in, mctx, w, h, tx, tz, sp, vi)) {
                // markers: eerst alle treinen, dan alle bussen (zelfde volgorde als hierboven)
                Vehicle* target = nullptr;
                std::string what;
                if (vi >= 0 && vi < (int)traffic.trains().size()) {
                    Train* t = traffic.trains()[vi];
                    target = t;
                    what = t->label();
                } else if (vi >= (int)traffic.trains().size()) {
                    int bi = vi - (int)traffic.trains().size();
                    if (bi < (int)buses.buses().size()) { target = buses.buses()[bi]; what = "de bus"; }
                }
                if (target) {
                    // in het voertuig, bij de dichtstbijzijnde deur van het aangeklikte rijtuig
                    int bestCar = 0;
                    float bd = 1e9f;
                    for (int c = 0; c < target->carCount(); c++) {
                        CarPose p = target->carPose(c);
                        float d = std::hypot(p.x - tx, p.z - tz);
                        if (d < bd) { bd = d; bestCar = c; }
                    }
                    float lz = 0;
                    for (Train* t : traffic.trains())
                        if (t == target) lz = t->stock().doorZ[bestCar][0];
                    if (target != player.vehicle) player.board(target, bestCar, 0.0f, lz);
                    player.pos = target->carToWorld(bestCar, 0, target->floorAt(bestCar, lz), lz);
                    notice = "Je bent ingestapt: " + what;
                } else {
                    if (sp > 0) doSpawn(sp);
                    else teleport(tx, tz);
                    notice = sp > 0 ? std::string("Geteleporteerd naar ") + SPAWNS[sp - 1].name : "Geteleporteerd";
                }
                loadingScreen("Omgeving wordt geladen...");
                world.preload(player.eye());
                last = Platform::time();
                map.close();
                noticeT = 3.0f;
            }
        } else if (!noHud) {
            // ---------- minimap ----------
            { Prof::Scope pm("minimap", true); map.drawMini(text, mctx, w, h); }
            Prof::Scope* psHud = new Prof::Scope("HUD", true);

            // ---------- HUD ----------
            text.begin(w, h);
            double rdx = rdX(player.pos.x), rdy = rdY(player.pos.z);
            float x = 16 * ui, y = 14 * ui, fs = 20 * ui, lh = 26 * ui;
            std::vector<std::pair<std::string, Color4>> lines;
            const Color4 WHITE{1, 1, 1, 1}, INFO{0.75f, 0.85f, 1, 1}, YEL{1, 0.85f, 0.2f, 1};
            auto departures = [&](const std::string& station) {
                if (!trainOk) return;
                for (const Departure& d : traffic.departures(station, 5, 2400)) {
                    std::string when;
                    float in_ = (float)(d.time - clock);
                    if (d.train && d.train->stopped() && d.train->currentStation() == station)
                        when = in_ > 0 ? "staat klaar, vertrekt over " + mmss(in_) : "vertrekt nu";
                    else
                        when = in_ > 60 ? fmt("over %d min", (int)(in_ / 60)) : "zo";
                    lines.push_back({fmt("%s  %-9s %s, spoor %d  (%s)", hhmm(d.time).c_str(), d.product.c_str(), d.dest.c_str(), d.track, when.c_str()), INFO});
                }
            };
            if (inTrain) {
                lines.push_back({inTrain->label(), YEL});
                if (inTrain->stopped()) {
                    float dep = (float)(inTrain->departureTime() - clock);
                    lines.push_back({fmt("Station: %s, spoor %d   vertrek %s (%s)", inTrain->currentStation().c_str(), inTrain->currentTrack(),
                                         hhmm(inTrain->departureTime()).c_str(), dep > 0 ? ("over " + mmss(dep)).c_str() : "wacht op vertrek"),
                                     WHITE});
                } else {
                    std::string nx = inTrain->nextStop();
                    if (nx.empty()) lines.push_back({fmt("Rijdt verder naar %s (buiten de spelwereld)   %.0f km/u", inTrain->destination().c_str(), inTrain->speed() * 3.6f), WHITE});
                    else lines.push_back({fmt("Volgende station: %s   %.0f km/u", nx.c_str(), inTrain->speed() * 3.6f), WHITE});
                    if (inTrain->waitingForSignal()) lines.push_back({"Wacht voor een rood sein", INFO});
                }
                if (inTrain->service().next && inTrain->stopped() && inTrain->lastStopIndex() == (int)inTrain->service().stops.size() - 1)
                    lines.push_back({"Deze trein keert hier en vertrekt als " + inTrain->service().next->product() + " naar " + inTrain->service().next->dest + " - je kunt blijven zitten", INFO});
                if (!inTrain->service().next && (inTrain->nextStop().empty() || (inTrain->stopped() && inTrain->currentStation() == inTrain->service().stops.back().station)))
                    lines.push_back({"Laatste station in de spelwereld - hierna stap je automatisch uit", INFO});
                lines.push_back({fmt("Rijtuig %d van %d  (%s)", player.car + 1, inTrain->carCount(), inTrain->stock().typeName.c_str()), INFO});
            } else if (inBus && inBus->manual()) {
                lines.push_back({player.driving ? "Je rijdt zelf de bus" : "Bus geparkeerd (stap uit, dan rijdt de chauffeur weer verder)", YEL});
                lines.push_back({fmt("%.0f km/u%s   deuren %s", std::fabs(inBus->speed()) * 3.6f, inBus->speed() < -0.05f ? " (achteruit)" : "",
                                     inBus->doorOpen() > 0.01f ? "open" : "dicht"), WHITE});
                if (!player.driving) lines.push_back({player.seat >= 0 ? "Je zit" : "Je staat", INFO});
            } else if (inBus && player.driving) {
                lines.push_back({fmt("%.0f km/u", inBus->speed() * 3.6f), WHITE});  // zelf rijden: de rest staat in het dienstpaneel
            } else if (inBus) {
                lines.push_back({inBus->lineText(), YEL});
                std::string nx = inBus->nextStop();
                if (inBus->stopped() && inBus->departureIn() >= 0)
                    lines.push_back({fmt("Halte: %s   vertrek over %s", inBus->currentStop().c_str(), mmss(inBus->departureIn()).c_str()), WHITE});
                else if (inBus->stopped())
                    lines.push_back({"Eindhalte " + inBus->currentStop() + " - iedereen uitstappen", WHITE});
                else lines.push_back({fmt("%s: %s   %.0f km/u", inBus->nextStopLabel().c_str(), nx.empty() ? "-" : nx.c_str(), inBus->speed() * 3.6f), WHITE});
                if (inBus->stopRequested()) lines.push_back({"STOP aangevraagd - de bus stopt bij " + nx, {1, 0.4f, 0.3f, 1}});
                lines.push_back({std::string(player.seat >= 0 ? "Je zit" : "Je staat") + "   |   B: stopknop", INFO});
            } else {
                {
                    // plaatsnaam: dichtstbijzijnde station of halte van een buslijn
                    std::string place = "Eindhoven";
                    float bd = 1e9f;
                    for (const MapPoint& mp : world.points)
                        if (mp.kind == POINT_STATION) {
                            float d = std::hypot(player.pos.x - mp.x, player.pos.z - mp.z);
                            if (d < bd) { bd = d; place = mp.name.rfind("Eindhoven", 0) == 0 ? "Eindhoven" : mp.name; }
                        }
                    for (const LineDir& D : buses.dirs())
                        for (const LineStop& st : D.stops) {
                            float d = std::hypot(player.pos.x - st.x, player.pos.z - st.z);
                            if (d < bd && !st.place.empty()) { bd = d; place = st.place; }
                        }
                    lines.push_back({place, YEL});
                }
                lines.push_back({fmt("RD %.0f, %.0f   NAP %+.1f m", rdx, rdy, player.pos.y), WHITE});
                if (stations.nearCentraal(player.pos)) {
                    lines.push_back({"Station Eindhoven Centraal - vertrek", WHITE});
                    departures("Eindhoven Centraal");
                } else {
                    // dichtstbijzijnde station langs de lijn
                    std::string st;
                    float bd = 300;
                    for (const MapPoint& mp : world.points)
                        if (mp.kind == POINT_STATION && mp.name != "Eindhoven Centraal") {
                            float d = std::hypot(player.pos.x - mp.x, player.pos.z - mp.z);
                            if (d < bd) { bd = d; st = mp.name; }
                        }
                    if (!st.empty()) {
                        lines.push_back({"Station " + st + " - vertrek", WHITE});
                        departures(st);
                    }
                }
                {
                    std::vector<std::string> deps;
                    bool tramHalte = false;
                    std::string halte = buses.stopInfo(player.pos, clock, deps, &tramHalte);
                    if (!halte.empty()) {
                        lines.push_back({(tramHalte ? "Tramhalte " : "Bushalte ") + halte + (deps.empty() ? (tramHalte ? "  - vandaag geen trams meer" : "  - vandaag geen bussen meer") : ""), WHITE});
                        for (auto& d : deps) lines.push_back({"   " + d, INFO});
                    }
                }
                lines.push_back({fmt("%s   |   %d fps   |   zicht %d m   |   %d tegels   |   %d treinen", player.fly ? "Vliegen" : "Lopen", fps,
                                     (int)world.drawDistance, world.loadedTiles(), (int)traffic.trains().size()),
                                 INFO});
                if (net.connected()) {
                    double drift = std::remainder(net.serverClock(now) - (trainOk ? traffic.clock() : fallbackClock), 86400.0);
                    lines.push_back({fmt("Multiplayer: %s, %d speler(s), ping %d ms, klok %+.1f s", net.serverName.c_str(), (int)net.players().size() + 1,
                                         net.pingMs, drift),
                                     INFO});
                }
                DataStore::Stats ds = DataStore::stats();
                if (DataStore::remote() && (ds.active > 0 || ds.failed > 0))
                    lines.push_back({fmt("Wereld downloaden: %d bezig, %.0f MB binnen%s", ds.active, ds.bytes / 1048576.0, ds.failed ? fmt(", %d mislukt", ds.failed).c_str() : ""),
                                     ds.failed ? YEL : INFO});
            }
            float bw = 0;
            for (auto& l : lines) bw = std::max(bw, text.measure(l.first, fs));
            text.rect(8 * ui, 8 * ui, bw + 20 * ui, lines.size() * lh + 12 * ui, {0, 0, 0, 0.45f});
            for (auto& l : lines) { text.text(x, y, l.first, fs, l.second); y += lh; }

            if (!prompt.empty()) {
                float pw = text.measure(prompt, 24 * ui);
                text.rect((w - pw) / 2 - 14 * ui, h * 0.62f, pw + 28 * ui, 40 * ui, {0, 0, 0, 0.55f});
                text.text((w - pw) / 2, h * 0.62f + 6 * ui, prompt, 24 * ui, YEL);
            }
            const Color4 GREY{0.70f, 0.74f, 0.80f, 1};
            auto delayStr = [&](double dl, Color4& col) {
                int m = (int)std::lround(dl / 60.0);
                if (m > 0) { col = {1.0f, 0.35f, 0.30f, 1}; return "+" + std::to_string(m) + " min te laat"; }
                if (m < 0) { col = {0.45f, 0.75f, 1.0f, 1}; return std::to_string(-m) + " min te vroeg"; }
                col = {0.45f, 0.95f, 0.45f, 1};
                return std::string("op tijd");
            };
            // ---- dienst rijden: bus (navigatie en punctualiteit) ----
            if (inBus && inBus->duty() && inBus->inService()) {
                const LineTrip& T = inBus->trip();
                const LineDir& D = inBus->dir();
                int k = inBus->dutyStop() >= 0 ? inBus->dutyStop() : std::min(inBus->nextIndex(), T.last);
                float s = inBus->pathPos();
                std::vector<std::pair<std::string, Color4>> nl;
                nl.push_back({"Lijn " + D.ref + " naar " + inBus->destination(), YEL});
                // afslag
                auto headingAt = [&](float q) { Vec3 a = inBus->posAt(q - 3), b = inBus->posAt(q + 3); return std::atan2(b.x - a.x, b.z - a.z); };
                const bool tramDuty = inBus->isTram();  // tram: geen sturen, wel bochten aankondigen (afremmen)
                std::string turn = tramDuty ? "Volg het spoor" : "Volg de weg";
                for (float d = 8; d < 320 && s + d + 70 < inBus->pathEnd(); d += 4) {
                    float dh = wrapAngle(headingAt(s + d + 12) - headingAt(s + d - 12));
                    if (std::fabs(dh) > 0.55f) {
                        float tot = 0, prev = headingAt(s + d - 12);
                        for (float q = d - 8; q < d + 60; q += 4) { float hq = headingAt(s + q); tot += std::fabs(wrapAngle(hq - prev)); prev = hq; }
                        std::string what = tramDuty ? (tot > 2.6f ? "keerlus" : dh > 0 ? "bocht naar links" : "bocht naar rechts")
                                                    : (tot > 2.6f ? "rotonde" : dh > 0 ? "linksaf" : "rechtsaf");
                        turn = d < 25 ? "Nu " + what : "Over " + std::to_string((int)(std::round(d / 10) * 10)) + " m " + what;
                        break;
                    }
                }
                if (inBus->offRoute() > 20) nl.push_back({fmt("Van de route af (%.0f m) - keer terug naar de route", inBus->offRoute()), {1.0f, 0.35f, 0.3f, 1}});
                else nl.push_back({turn, WHITE});
                if (k <= T.last) {
                    float ds = inBus->stopS(k) - s;
                    if (inBus->dutyStop() >= 0)
                        nl.push_back({"Halte " + D.stops[k].name + (k == T.last ? " (eindhalte)" : "") + "   vertrek " + hhmm(T.plan[k]), WHITE});
                    else
                        nl.push_back({fmt("%s: %s  (%.0f m)   gepland %s", inBus->nextStopLabel().c_str(), D.stops[k].name.c_str(), std::max(0.0f, ds), hhmm(T.plan[k]).c_str()), WHITE});
                }
                Color4 dc;
                double bdl = inBus->dutyDelay(clock);
                std::string dtxt = delayStr(bdl, dc);
                bool waitHere = (inBus->dutyStop() >= 0 || (inBus->nextIndex() == T.first && std::fabs(inBus->stopS(T.first) - s) < 30)) && bdl < 0;
                if (waitHere) {
                    dtxt = "vertrek over " + mmss((float)-bdl) + (inBus->dutyStop() < 0 ? " - eerst de deuren openen (Q) voor instappers" : "");
                    dc = WHITE;
                }
                nl.push_back({"Dienstregeling: " + dtxt, dc});
                int waiting = inBus->waitingAtNext(clock);
                if (inBus->stopRequestedFor(inBus->nextIndex()) && inBus->dutyStop() < 0) nl.push_back({"STOP aangevraagd - stoppen bij " + D.stops[std::min(inBus->nextIndex(), T.last)].name, {1, 0.4f, 0.3f, 1}});
                else if (waiting > 0 && inBus->dutyStop() < 0) nl.push_back({std::to_string(waiting) + (waiting == 1 ? " reiziger wacht" : " reizigers wachten") + " - stoppen en deuren open (Q)", {1, 0.85f, 0.3f, 1}});
                else if (inBus->dutyStop() < 0 && k < T.last) nl.push_back({"Geen instappers of stopknop - je mag doorrijden", INFO});
                nl.push_back({(inBus->isTram() ? "Reizigers in de tram: " : "Reizigers in de bus: ") + std::to_string(inBus->passengers()), INFO});
                float nw = 0;
                for (auto& l : nl) nw = std::max(nw, text.measure(l.first, 21 * ui));
                float nx = (w - nw) / 2 - 16 * ui, ny = 10 * ui;
                text.rect(nx, ny, nw + 32 * ui, nl.size() * 28 * ui + 14 * ui, {0.02f, 0.06f, 0.14f, 0.78f});
                text.rect(nx, ny, 5 * ui, nl.size() * 28 * ui + 14 * ui, {0.15f, 0.85f, 1.0f, 1});
                float yy = ny + 8 * ui;
                for (size_t q = 0; q < nl.size(); q++) {
                    text.text(nx + 16 * ui, yy, nl[q].first, (q == 1 ? 24.0f : 20.0f) * ui, nl[q].second);
                    yy += 28 * ui;
                }
            }
            // ---- treinrijden: cabinescherm (DMI) ----
            if (inTrain && player.driving) {
                Train::CabState cs = inTrain->cabState();
                float v = inTrain->speed() * 3.6f;
                float px = 18 * ui, pwd = 470 * ui, phh = 300 * ui, py = h - phh - 46 * ui;
                text.rect(px, py, pwd, phh, {0.02f, 0.03f, 0.06f, 0.85f});
                text.rect(px, py, pwd, 4 * ui, {0.15f, 0.45f, 0.95f, 1});
                text.text(px + 18 * ui, py + 10 * ui, fmt("%.0f", v), 64 * ui, WHITE);
                text.text(px + 18 * ui + text.measure(fmt("%.0f", v), 64 * ui) + 8 * ui, py + 42 * ui, "km/u", 20 * ui, GREY);
                float lim = cs.realism == 0 ? cs.vLine * 3.6f : cs.realism == 1 ? cs.vPerm * 3.6f : (float)cs.code;
                std::string limTxt = cs.realism == 0 ? fmt("Max %.0f km/u", lim) : cs.realism == 1 ? fmt("Toegestaan %.0f km/u", lim) : fmt("ATB-code %d", cs.code);
                text.text(px + 230 * ui, py + 18 * ui, limTxt, 21 * ui, {1, 0.85f, 0.2f, 1});
                std::string notch = cs.notch == -7 ? "SNELREM" : cs.notch < 0 ? fmt("Rem B%d", -cs.notch) : cs.notch == 0 ? "Rijremschakelaar 0" : fmt("Tractie P%d", cs.notch);
                text.text(px + 230 * ui, py + 48 * ui, cs.realism == 0 ? (cs.notch > 0 ? "Gas" : cs.notch < 0 ? "Remmen" : "Uitrollen") : notch, 19 * ui, WHITE);
                // snelheidsbalk
                float bx = px + 18 * ui, by2 = py + 96 * ui, bwid = pwd - 36 * ui;
                text.rect(bx, by2, bwid, 12 * ui, {0.2f, 0.2f, 0.25f, 1});
                text.rect(bx, by2, bwid * clampf(v / 160.0f, 0, 1), 12 * ui, v > lim + 3 ? Color4{1, 0.3f, 0.25f, 1} : Color4{0.9f, 0.9f, 0.95f, 1});
                text.rect(bx + bwid * clampf(lim / 160.0f, 0, 1) - 2 * ui, by2 - 5 * ui, 4 * ui, 22 * ui, {1, 0.85f, 0.2f, 1});
                float ty = by2 + 24 * ui;
                const StopTime* ns = inTrain->nextStopTime();
                if (ns) {
                    double dl;
                    if (inTrain->dwelling()) {
                        dl = clock - ns->dep;
                        text.text(bx, ty, fmt("Station %s, spoor %d   vertrek %s", ns->station.c_str(), ns->track, hhmm(ns->dep).c_str()), 19 * ui, WHITE);
                    } else {
                        double eta = clock + std::max(0.0f, cs.distStop) / std::max(8.0f, inTrain->speed());
                        dl = eta - ns->arr;
                        text.text(bx, ty, fmt("Volgende halte: %s (sp. %d)  %.1f km   aankomst %s", ns->station.c_str(), ns->track, std::max(0.0f, cs.distStop) / 1000.0f,
                                              hhmm(ns->arr).c_str()), 19 * ui, WHITE);
                    }
                    ty += 26 * ui;
                    Color4 dc;
                    std::string dtxt = delayStr(dl, dc);
                    if (inTrain->dwelling() && dl < 0) {
                        dtxt = "vertrek over " + mmss((float)-dl);
                        dc = WHITE;
                    }
                    text.text(bx, ty, "Dienstregeling: " + dtxt, 19 * ui, dc);
                    ty += 26 * ui;
                }
                if (cs.distAuth < 3000)
                    text.text(bx, ty, fmt("Sein: stop over %.0f m", std::max(0.0f, cs.distAuth)), 19 * ui, cs.distAuth < 600 ? Color4{1, 0.35f, 0.3f, 1} : Color4{1, 0.85f, 0.3f, 1});
                else
                    text.text(bx, ty, "Rijweg vrij", 19 * ui, {0.45f, 0.95f, 0.45f, 1});
                ty += 28 * ui;
                bool blink = std::fmod(now, 0.8) < 0.45;
                if (cs.emergency) text.text(bx, ty, "SNELREMMING - wacht tot stilstand" + std::string(cs.realism > 0 ? ", dan rijremschakelaar in de remstand" : ""), 19 * ui, {1, 0.3f, 0.25f, 1});
                else if (cs.bell && blink) text.text(bx, ty, cs.realism == 2 ? "ATB-BEL: remmen en bevestigen (spatie)" : "ATB-BEL: te hard - remmen!", 20 * ui, {1, 0.3f, 0.25f, 1});
                else if (cs.vigilance && blink) text.text(bx, ty, "Waakzaamheid: druk op spatie", 20 * ui, {1, 0.75f, 0.2f, 1});
                else if (!cs.ready) text.text(bx, ty, std::string(!cs.cabActive ? "Cabine activeren (K)  " : "") + (!cs.panto ? "Stroomafnemer omhoog (P)" : "Systemen starten..."), 19 * ui, {1, 0.75f, 0.2f, 1});
                else if (cs.departReady) text.text(bx, ty, "Vertrekgereed - je mag vertrekken", 19 * ui, {0.45f, 0.95f, 0.45f, 1});
                else if (inTrain->doorOpen() > 0.02f) text.text(bx, ty, "Deuren open", 19 * ui, GREY);
                ty += 26 * ui;
                if (!cs.msg.empty()) text.text(bx, ty, cs.msg, 17 * ui, {1, 0.9f, 0.6f, 1});
            }
            // ---- dienstverslag ----
            {
                DutyStats* ds = buses.duty.active ? &buses.duty : trainDuty.active ? &trainDuty : nullptr;
                if (ds) {
                    ds->msgT = std::max(0.0f, ds->msgT - dt);
                    if (ds->finished) {
                        std::vector<std::string> sl;
                        sl.push_back(ds->title);
                        size_t from = ds->log.size() > 12 ? ds->log.size() - 12 : 0;
                        for (size_t q = from; q < ds->log.size(); q++) sl.push_back(ds->log[q]);
                        sl.push_back("Enter: verslag sluiten (je kunt gewoon verder spelen)");
                        float sw = 0;
                        for (auto& l : sl) sw = std::max(sw, text.measure(l, 18 * ui));
                        float sx = (w - sw) / 2 - 20 * ui, sy = h * 0.18f;
                        text.rect(sx, sy, sw + 40 * ui, sl.size() * 26 * ui + 20 * ui, {0.02f, 0.06f, 0.14f, 0.92f});
                        float yy = sy + 10 * ui;
                        for (size_t q = 0; q < sl.size(); q++) {
                            text.text(sx + 20 * ui, yy, sl[q], 18 * ui, q == 0 ? YEL : q + 1 == sl.size() ? INFO : WHITE);
                            yy += 26 * ui;
                        }
                    } else if (ds->msgT > 0 && !(inTrain && player.driving)) {
                        float mw = text.measure(ds->msg, 20 * ui);
                        text.rect((w - mw) / 2 - 14 * ui, h * 0.70f, mw + 28 * ui, 36 * ui, {0.02f, 0.06f, 0.14f, 0.85f});
                        text.text((w - mw) / 2, h * 0.70f + 6 * ui, ds->msg, 20 * ui, WHITE);
                    }
                }
            }
            std::string help = "WASD lopen   Muis kijken   Shift snel   Spatie springen   E kiezen (richtkruis)   2x Spatie/F vliegen   F5 camera   M kaart   J voertuig   1-9 startpunten   Esc menu";
            if (net.connected()) help = "WASD lopen   Muis kijken   Spatie springen   E kiezen   2x Spatie/F vliegen   F5 camera   M kaart   T chat   Tab spelers   Esc menu";
            if (player.driving && inTrain) {
                int rl = inTrain->cabState().realism;
                help = rl == 0 ? "W gas   S rem   U alle deuren   E opstaan   F5 camera   M kaart   Esc menu"
                       : rl == 1 ? "W/S rijremschakelaar   T deuren vrijgeven   U alle deuren   Spatie ATB bevestigen   Backspace snelrem   E opstaan   F5 camera"
                                 : "W/S rijremschakelaar   Q/R deuren links/rechts   U alle deuren   Spatie bevestigen   K cabine   P stroomafnemer   Backspace snelrem   E opstaan";
            } else if (player.driving && taxis.find(player.vehicle)) {
                help = "W gas   S rem / achteruit (vasthouden)   A D sturen   E uitstappen (stilstaand)   F5 camera   M kaart";
            } else if (player.driving && [&] { for (CityBus* b : buses.buses()) if (player.vehicle == b) return b->isTram(); return false; }()) {
                help = "W gas   S rem / achteruit (vasthouden)   Q deuren   E opstaan   F5 camera   M kaart";
            } else if (player.driving) {
                help = "W gas   S rem / achteruit (vasthouden)   A D sturen   Q deuren   N navigatielijn   E opstaan   F5 camera   M kaart";
            } else if (player.vehicle) {
                help = [&] { for (CityBus* b : buses.buses()) if (player.vehicle == b && b->isTram()) return true; return false; }()
                           ? "WASD lopen   E kiezen (richtkruis)   B stopknop (tram)   O kaartje laten zien   F5 camera   M kaart   Esc menu"
                           : "WASD lopen   E kiezen (richtkruis)   B stopknop (bus)   O kaartje laten zien   F5 camera   M kaart   Esc menu";
            }
            if (in.pad) {  // controller in gebruik: knoppen in plaats van toetsen
                help = player.fly ? "Vliegen:  A/RT omhoog   LT omlaag   Y vasthouden = snel   2x A landen   R-stick kijken"
                                  : "L-stick lopen   R-stick kijken   A springen (2x vliegen)   X kiezen   LT sneller   Y spelers   View kaart   Menu menu";
                if (player.driving && inTrain)
                    help = "L-stick op/neer rijremschakelaar   B deuren   A bevestigen   LB snelrem   kruis omhoog cabine   kruis omlaag stroomafnemer   X opstaan";
                else if (player.driving)
                    help = "L-stick omhoog gas   omlaag rem   links/rechts sturen   B deuren   kruis rechts navigatielijn   X opstaan";
                else if (player.vehicle)
                    help = "L-stick lopen   X kiezen   LB stopknop (bus)   kruis links kaartje laten zien   R-klik camera   View kaart";
            }
            float hw = text.measure(help, 16 * ui);
            text.rect((w - hw) / 2 - 10 * ui, h - 34 * ui, hw + 20 * ui, 26 * ui, {0, 0, 0, 0.45f});
            text.text((w - hw) / 2, h - 32 * ui, help, 16 * ui, {1, 1, 1, 0.9f});

            if (!in.captured && !shotPath && !Platform::focused()) {  // alleen als een ander venster voor staat
                std::string s = "Klik in het venster om verder te spelen";
                float sw = text.measure(s, 30 * ui);
                text.rect((w - sw) / 2 - 20 * ui, h / 2.0f - 30 * ui, sw + 40 * ui, 60 * ui, {0, 0, 0, 0.55f});
                text.text((w - sw) / 2, h / 2.0f - 20 * ui, s, 30 * ui, WHITE);
            } else {
                if (player.hasTarget) {
                    // richtkruis op een doel: gele ring
                    const Color4 Y{1, 0.85f, 0.2f, 1};
                    float r = 9 * ui, t = 2.5f * ui;
                    text.rect(w / 2.0f - r, h / 2.0f - r, 2 * r, t, Y);
                    text.rect(w / 2.0f - r, h / 2.0f + r - t, 2 * r, t, Y);
                    text.rect(w / 2.0f - r, h / 2.0f - r, t, 2 * r, Y);
                    text.rect(w / 2.0f + r - t, h / 2.0f - r, t, 2 * r, Y);
                    text.rect(w / 2.0f - 2, h / 2.0f - 2, 4, 4, Y);
                } else {
                    text.rect(w / 2.0f - 2, h / 2.0f - 2, 4, 4, {1, 1, 1, 0.8f});
                }
            }
            mcd.drawUI(text, w, h, ui, in);
            food.drawUI(text, w, h, ui, in);
            if (spawner.drawMenu(text, w, h, ui, in)) {
                if (trainOk) traffic.removeFree(player.vehicle);
                buses.removeFree(player.vehicle);
                spawner.msg = "Je neergezette voertuigen zijn weggehaald";
                spawner.msgT = 4;
            }
            text.end();
            delete psHud;
        }
        delete psFrame;
        // ---------- prestatiemeter (F3) ----------
        if (Prof::st().on) {
            const Prof::State& P = Prof::st();
            text.begin(w, h);
            float fs3 = 16 * ui, lh3 = 20 * ui, bx = w - 470 * ui, by = 320 * ui;  // onder de klok
            float cC = bx + 340 * ui, cG = bx + 440 * ui;                          // rechterkant van de kolommen
            int nT = trainOk ? (int)traffic.trains().size() : 0;
            text.rect(bx - 10 * ui, by - 8 * ui, 460 * ui, lh3 * (P.s.size() + 4.5f), {0, 0, 0, 0.72f});
            text.text(bx, by, fmt("%.0f fps  (%.1f ms per beeld)   F3: uit", P.fps, P.frameMs), fs3, {1, 0.85f, 0.2f, 1});
            text.text(bx, by + lh3, fmt("%lld tekenopdrachten, %d treinen, %d tegels", P.lastDraws, nT, world.loadedTiles()), fs3, {1, 1, 1, 1});
            auto right = [&](float xr, float y, const std::string& t, Color4 c) { text.text(xr - text.measure(t, fs3), y, t, fs3, c); };
            text.text(bx, by + lh3 * 2, "onderdeel", fs3, {0.7f, 0.8f, 1, 1});
            right(cC, by + lh3 * 2, "CPU ms", {0.7f, 0.8f, 1, 1});
            right(cG, by + lh3 * 2, "GPU ms", {0.7f, 0.8f, 1, 1});
            for (size_t i = 0; i < P.s.size(); i++) {
                const Prof::Section& x = P.s[i];
                float y = by + lh3 * (3 + i);
                text.text(bx, y, x.name, fs3, {1, 1, 1, 1});
                right(cC, y, fmt("%.2f", x.cpu), {1, 1, 1, 1});
                right(cG, y, x.hasGpu && P.gpuOk ? fmt("%.2f", x.gpu) : std::string("-"), {1, 1, 1, 1});
            }
            text.end();
        }
        if (!uiMode && in.pressed[VK_F3]) Prof::st().on = !Prof::st().on;
        // ---------- multiplayer: namen boven de hoofden, chat, spelerslijst ----------
        if (net.connected() && state == PLAYING) {
            text.begin(w, h);
            if (!map.isOpen()) {
                for (auto& kv : net.players()) {
                    const RemotePlayer& r = kv.second;
                    if (!r.hasPose) continue;
                    float top = r.target.sitting ? 1.0f : (r.model.valid() ? r.model.stature : 1.75f) + 0.30f;
                    Vec3 p = r.pos + Vec3(0, top, 0);
                    float dist = length(p - eye);
                    if (dist > 120 || dot(p - eye, fwd) < 0.5f) continue;
                    const float* m = lastVP.m;
                    float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
                    float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
                    if (cw <= 0.1f) continue;
                    float sx = (cx / cw * 0.5f + 0.5f) * w, sy = (0.5f - cy / cw * 0.5f) * h;
                    float fs2 = clampf(26.0f - dist * 0.12f, 14.0f, 24.0f) * ui;
                    float nw = text.measure(r.name, fs2);
                    float a = clampf((120 - dist) / 30, 0, 1);
                    text.rect(sx - nw / 2 - 6 * ui, sy - fs2 * 1.3f, nw + 12 * ui, fs2 * 1.3f, {0, 0, 0, 0.45f * a});
                    text.text(sx - nw / 2, sy - fs2 * 1.25f, r.name, fs2, {1, 1, 1, a});
                }
            }
            // chat linksonder (boven de hulpregel)
            const auto& cl = net.chat();
            float cy = h - 70 * ui, cfs = 18 * ui;
            if (chatOpen) {
                std::string line = "Zeg: " + chatText + (((GetTickCount() / 500) & 1) ? "_" : "");
                float lw = std::max(420 * ui, text.measure(line, cfs) + 20 * ui);
                text.rect(14 * ui, cy - 4 * ui, lw, 30 * ui, {0, 0.13f, 0.43f, 0.9f});
                text.text(24 * ui, cy, line, cfs, {1, 1, 1, 1});
                cy -= 34 * ui;
            }
            int shown = 0;
            for (int i = (int)cl.size() - 1; i >= 0 && shown < (chatOpen ? 12 : 6); i--) {
                double age = now - cl[i].t;
                if (!chatOpen && age > 15) break;
                float a = chatOpen ? 1.0f : clampf((float)(15 - age), 0, 1);
                std::string line = cl[i].system ? cl[i].text : cl[i].name + ": " + cl[i].text;
                float lw = text.measure(line, cfs);
                text.rect(14 * ui, cy - 2 * ui, lw + 20 * ui, 26 * ui, {0, 0, 0, 0.45f * a});
                text.text(24 * ui, cy, line, cfs, cl[i].system ? Color4{1, 0.85f, 0.2f, a} : Color4{1, 1, 1, a});
                cy -= 28 * ui;
                shown++;
            }
            // spelerslijst (Tab)
            if (showPlayers) {
                std::vector<std::string> names;
                names.push_back(chars[activeChar].name + "  (jij)");
                for (auto& kv : net.players()) names.push_back(kv.second.name);
                float bw2 = 420 * ui, rh = 30 * ui, bx = (w - bw2) / 2, by = h * 0.18f;
                text.rect(bx, by, bw2, rh * (names.size() + 1.6f), {0.03f, 0.05f, 0.09f, 0.88f});
                text.text(bx + 16 * ui, by + 8 * ui, net.serverName + fmt("  -  %d online", (int)names.size()) + (net.pingMs >= 0 ? fmt(", %d ms", net.pingMs) : ""),
                          19 * ui, {1, 0.8f, 0.1f, 1});
                for (size_t i = 0; i < names.size(); i++) text.text(bx + 16 * ui, by + rh * (i + 1.3f), names[i], 19 * ui, {1, 1, 1, 1});
            }
            text.end();
        }
        // melding
        if (noticeT > 0) {
            noticeT -= dt;
            text.begin(w, h);
            float nw = text.measure(notice, 22 * ui);
            float a = clampf(noticeT, 0, 1);
            text.rect((w - nw) / 2 - 16 * ui, h * 0.30f, nw + 32 * ui, 44 * ui, {0.0f, 0.13f, 0.43f, 0.9f * a});
            text.text((w - nw) / 2, h * 0.30f + 8 * ui, notice, 22 * ui, {1, 1, 1, a});
            text.end();
        }

        if (!shotPath || world.streamingIdle()) frame++;
        if (const char* bd = getenv("OV_BUSSHOTS"); bd && shotPath && frame >= shotFrames) {
            // test: alle bustypen na elkaar op OV_SPAWNAT fotograferen: <map>\\<model>_<aanzicht>.png
            // (0 deurzijde, 1 schuin voor, 2 binnen naar voren, 3 chauffeur, 4 linkerkant achter); OV_BUSFROM: eerste type
            static int bt = getenv("OV_BUSFROM") ? atoi(getenv("OV_BUSFROM")) : 0, view = -1, wait = 0;
            static Vehicle* bv = nullptr;
            if (wait > 0) wait--;
            else {
                if (view >= 0) renderer.saveScreenshot((std::string(bd) + "\\" + busLayout(bt)->model + "_" + std::to_string(view) + ".png").c_str());
                if (++view > 4) { view = 0; bt++; bv = nullptr; }
                if (bt >= BUS_TYPES) break;
                float ax = 0, az = 0, ah = 0;
                if (const char* sa = getenv("OV_SPAWNAT")) sscanf(sa, "%f,%f,%f", &ax, &az, &ah);
                if (!bv) {
                    player.vehicle = nullptr;
                    buses.removeFree(nullptr);
                    tsModel(busLayout(bt)->model)->loadNow();
                    bv = buses.spawnFree(Vec3(ax, world.heightAt(ax, az), az), ah, bt);
                }
                if (bv) {
                    CarPose cp = bv->carPose(0);
                    Vec3 fw(std::sin(cp.h), 0, std::cos(cp.h)), sd(-fw.z, 0, fw.x);  // sd: deurzijde
                    const float L = busLayout(bt)->sec[0].length, tot = L + (bv->carCount() > 1 ? busLayout(bt)->sec[1].length : 0);
                    Vec3 mid = Vec3(cp.x, cp.y + 1.6f, cp.z) - fw * ((tot - L) / 2);
                    Vec3 eye = view == 0 ? mid + sd * (tot * 0.72f + 2) : view == 1 ? mid + fw * (tot * 0.5f + 6) + sd * 5.0f : mid - fw * (tot * 0.5f + 5) - sd * 6.0f;
                    if (view == 3) {
                        float ex, ey, ez;
                        bv->driverEye(ex, ey, ez);
                        if (player.vehicle) player.alight(player.pos);
                        player.fly = true;
                        player.pos = bv->carToWorld(0, ex, ey - player.eyeH, ez);
                        player.yaw = PI - cp.h;
                        player.pitch = -0.12f;
                    } else if (view == 2) {
                        float ex = 0, ez = -L * 0.5f + 1.5f;
                        player.fly = false;
                        player.board(bv, 0, ex, ez);
                        player.yaw = PI - cp.h;
                        player.pitch = -0.12f;
                    } else {
                        if (player.vehicle) player.alight(player.pos);
                        player.fly = true;
                        player.pos = Vec3(eye.x, eye.y - player.eyeH, eye.z);
                        Vec3 to = mid - player.eye();
                        player.yaw = std::atan2(to.x, -to.z);
                        player.pitch = std::atan2(to.y, std::hypot(to.x, to.z));
                    }
                }
                wait = 3;
            }
        } else if (shotPath && frame >= shotFrames) {
            for (int i = 1; i + 1 < argc; i++)
                if (!strcmp(argv[i], "--dumpboards")) boards.dump(argv[i + 1]);
            renderer.saveScreenshot(shotPath);
            break;
        }
        {
            Prof::Scope ps("wachten op scherm (swap)", true);
            Platform::swap();
        }
        Prof::endFrame(dt * 1000.0);
        // fps-limiet: de rest van de frametijd slapen (grof met Sleep, het laatste stukje wachten)
        if (FPS_LIMIT[setFps] > 0 && !shotPath) {
            static double nextFrame = 0;
            const double period = 1.0 / FPS_LIMIT[setFps];
            double t = Platform::time();
            if (nextFrame < t - period) nextFrame = t;  // achterstand niet inhalen
            nextFrame += period;
            while ((t = Platform::time()) < nextFrame) {
                if (nextFrame - t > 0.002) Sleep(1);
            }
        }
    }
    if (audioOn && !audioDump) Audio::shutdown();
    if (audioDump) fclose(audioDump);
    return 0;
}
