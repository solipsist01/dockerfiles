#pragma once
#include <cstdint>
// Treinverkeer volgens de dienstregeling (NS, dienstregeling 2026, OV in Nederland Wiki en GTFS) op Eindhoven Centraal -
// Strijp-S - Best - Boxtel - Vught - 's-Hertogenbosch - Zaltbommel - Geldermalsen - Culemborg - Houten Castellum -
// Houten - Utrecht Lunetten - Utrecht Vaartsche Rijn - Utrecht Centraal, met de aftakkingen Boxtel - Tilburg en
// Geldermalsen - Tiel. De tabel staat in Traffic::setup. Sprinters stoppen overal; Intercity's alleen in Eindhoven,
// 's-Hertogenbosch en Utrecht.
// Sprinters 6500 maken kop in 's-Hertogenbosch. Op het viersporige deel rijden Sprinters op de buitenste en
// Intercity's op de middensporen (rechts rijden). Per baanvak kiest de trein zijn kruissnelheid zo, dat hij precies
// op tijd rijdt (max. 140 km/u baanvaksnelheid, 80 km/u op de emplacementen).
//
// Beveiliging: elke trein reserveert het spoor voor zich uit (minstens zijn remweg). Een trein mag alleen
// rijden over spoor dat hij zelf gereserveerd heeft; een stuk dat al door een andere trein is gereserveerd
// (of waar een trein staat) wordt pas vrijgegeven als die trein er voorbij is. Daardoor kunnen treinen
// nooit botsen, ook niet bij wissels en kruisingen.
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "railways.h"
#include "rollingstock.h"
#include "station.h"
#include "train.h"

struct Departure {
    double time;          // geplande vertrektijd
    std::string product;  // Sprinter / Intercity
    std::string number;
    std::string dest;
    int track;
    const Train* train;   // de trein als hij al rijdt (anders nullptr)
    // voor borden en omroep
    double arr = 0;                 // geplande aankomst hier
    float delay = 0;                // verwachte vertraging (s), uit wat de trein tot nu toe aan vertraging heeft
    std::vector<std::string> via;   // volgende haltes waar hij stopt (zonder de eindbestemming), hooguit 4
    std::string stock;              // materieel (VIRMm, FLIRT, ICNG, ...)
    int cars = 0;                   // aantal bakken
    int serviceId = 0;
    bool startsHere = false;        // begint hier (kopmaken / opstelspoor)
};

class Traffic {
public:
    ~Traffic();
    bool setup(const World& world, const Railways& rail, const Stations& stations, SignAtlas& atlas, std::string& err);
    // In twee stappen (zodat de dienstregeling in de achtergrond kan worden opgebouwd):
    //  prepare: materieel, bestemmingsborden en de serietabel (hoofdthread: tekstatlas/OpenGL)
    //  build:   routes en tijden per serie (of uit de cache: cacheIn, gecontroleerd met inputKey) en alle ritten; alleen
    //           rekenwerk, mag in een andere thread. cacheOut: opgebouwde patronen daarheen schrijven ("" = niet).
    void prepare(SignAtlas& atlas);
    bool build(const World& world, const Railways& rail, const Stations& stations, std::string& err, const std::string& cacheIn,
               const std::string& cacheOut);
    // Controlegetal van alles waar de dienstregeling van afhangt (spoor, perrons, sporen in de stations, serietabel, versie)
    uint64_t inputKey(const World& world, const Stations& stations) const;
    // Alle treinen weg, klok zetten en de wereld tot nu laten doorlopen (treinen die al onderweg zijn).
    void reset(double clock, const Collision& col);
    void update(float dt, const Collision& col);
    double clock() const { return clock_; }
    const std::vector<Train*>& trains() const { return active_; }
    // Volgende vertrekken vanaf een station (alleen ritten die er stoppen)
    std::vector<Departure> departures(const std::string& station, int n, double horizon = 3600) const;
    // Wordt aangeroepen vlak voordat een trein de spelwereld verlaat (en verdwijnt)
    std::function<void(Train*)> onLeave;
    std::string debugInfo() const;
    std::string trainsInfo() const;  // toestand van alle rijdende treinen (test)
    std::string pathsInfo() const;   // paden per serie, elke 100 m "x z" (test)
    // dienst rijden: ritten die tussen from en to vertrekken vanaf hun eerste halte in de spelwereld
    struct DutyOption { int serviceId; int stop; double arr, dep; std::string label, info; };
    std::vector<DutyOption> dutyOptions(double from, double to) const;
    Train* trainOf(int serviceId) const;
    // Zelf neergezette treinen (spawnmenu): zonder machinist, stilstaand met open deuren, alleen de speler rijdt.
    // stock: index in stockNames(); p: punt op het spoor (midden van de trein), dir: rijrichting. nullptr + err bij mislukken.
    Train* spawnFree(int stock, Vec3 p, Vec3 dir, const Railways& rail, const Collision& col, std::string& err, int netId = 0);
    // multiplayer: eigen trein van een andere speler (kopie, service-id = netId >= 1000000)
    Train* spawnRemote(int netId, int stock, Vec3 p, Vec3 dir, const Railways& rail, const Collision& col, std::string& err);
    void removeNet(int netId);
    void removeFree(const Vehicle* keep);  // alle eigen treinen weg (behalve waar de speler in zit)
    std::vector<std::string> stockNames() const;
    float stockLength(int stock) const;
    static bool isFree(const Train* t);

private:
public:
    // Dienstregeling: per treinserie de haltes met tijden (minuten na het begin van het halfuur; -1 = uitrekenen)
    // waar het pad begint/eindigt: Eindhoven Centraal (oost), Tilburg-aftakking, kopmaken in 's-Hertogenbosch,
    // voorbij Utrecht Centraal richting Amsterdam (UTN) of Woerden/Gouda (UTW), Tiel-aftakking bij Geldermalsen.
    // (NORTH = vroeger: de mist in ten noorden van 's-Hertogenbosch; niet meer gebruikt)
    // Lijn Utrecht - Zwolle: keren in Utrecht Centraal (UTC) of Zwolle (ZWOLLE), voorbij Zwolle richting Meppel (ZWN),
    // voorbij Amersfoort richting Apeldoorn (AMFE).
    // HELMOND: via Helmond voorbij Helmond Brouwhuis de mist in (richting Deurne/Venlo)
    // Lijn Utrecht - Amsterdam - Alkmaar: keren in Alkmaar (AKM), Breukelen (BKL), Uitgeest (UITG) of Amsterdam Centraal (ASD);
    // de mist in voorbij Alkmaar (AKN), richting Bunnik (UTO), Woerden (BKW), Haarlem (HLM), Purmerend (HRN), Beverwijk (BVW)
    // en Amsterdam Zuid (DVZ).
    enum End { EAST, NORTH, TILBURG, DENBOSCH, UTN, UTW, TIEL, UTC, ZWOLLE, ZWN, AMFE, HELMOND,
               AKM, AKN, UTO, BKW, BKL, HLM, HRN, BVW, UITG, ASD, DVZ, KPN, LLS, LLW,
               DHC, DDR, TBU, RTC, ASZ, LDN, DDZS,
               VENLO, DEURNE, WEERT, NIJMEGEN, VENRAY, ROERMOND, SITTARD, HEERLEN, SMS, HVK, LKR, AAC,
               ROOSENDAAL, VLISSINGEN, ENSCHEDE, ARNHEM, WIJCHEN, ZUTPHEN, ALMELO, ARNW, WRD, RSN,
               GRONINGEN, LEEUWARDEN, EMMEN,
               GDH, GDR, ALPHEN };  // Gouda/Alphen: uitlopers voorbij Gouda richting Den Haag (Zoetermeer) en Rotterdam (Nieuwerkerk); keren in Alphen a/d Rijn  // Noord: keren in Groningen, Leeuwarden en Emmen  // Oost/Zeeland: keren in Roosendaal .. Almelo; uitlopers Arnhem-west (Ede), Wierden-zuid (Deventer), Roosendaal-noord (Dordrecht)  // Limburg: keren in Venlo .. Heerlen; uitlopers richting Maastricht (Sittard-zuid), Valkenburg, Kerkrade en Aken  // Randstad: Den Haag CS, Dordrecht, Tilburg Universiteit, Rotterdam CS (keren); uitlopers voorbij Amsterdam Zuid, Leiden-noord, Dordrecht-zuid
    static bool isTerm(End e) { return e == DENBOSCH || e == UTC || e == ZWOLLE || e == AKM || e == BKL || e == UITG || e == ASD || e == KPN || e == LLS ||
                                       e == DHC || e == DDR || e == TBU || e == RTC ||
                                       (e >= VENLO && e <= HEERLEN) || (e >= ROOSENDAAL && e <= ALMELO) || (e >= GRONINGEN && e <= EMMEN) || e == ALPHEN; }  // keren op een perron (kopmaken)
    static bool akEnd(End e) { return e >= AKM; }
    static inline bool verbose = false;  // extra diagnose (rijstroken per 500 m) voor --dumprail/--trafficlog  // hoort bij de lijn naar Alkmaar
    static bool kpEnd(End e) { return e == KPN; }
    static bool hzEnd(End e) { return e == LLS || e == LLW; }  // Hanzelijn (Zwolle - Lelystad)  // Kamperlijn (Zwolle - Kampen): routebouw zoals de lijn naar Alkmaar
    static bool ozEnd(End e) { return e >= ROOSENDAAL; }  // Oost/Zeeland en Noord (Zwolle - Roosendaal - Vlissingen, Zwolle - Enschede, Arnhem - Nijmegen)
    static bool zwEnd(End e) { return e == UTC || e == ZWOLLE || e == ZWN || e == AMFE; }  // hoort bij de lijn naar Zwolle
    struct StopDef { const char* station; bool stop; double arr, dep; const char* track = nullptr; };  // track: echt spoor (bijv. "4b"), anders rechts rijden
    struct Def {
        const char* number; const char* dest; int stock;  // 0 = FLIRT, 1 = VIRM
        int csTrack; End origin, exit;
        std::vector<StopDef> stops;
        int linkFrom = -1;     // origin keert (isTerm): index van de serie waarvan de trein hier kopmaakt (mag ook later in de lijst)
        int linkBase = 0;      // halfuur-verschil (minuten) met die rit
        int hourly = 0;        // 0 = elk halfuur; 1 = alleen de halfuren vanaf :30, 2 = alleen die vanaf :00 (IC 500/600 om en om)
    };

private:
    struct Pattern {
        Def def;
        std::string number, dest;
        bool north = true;
        RollingStock* rs;
        TrackPath path;
        std::vector<Vec3> samples;      // elke 2 m langs het pad (beveiliging)
        std::vector<std::pair<int, int>> contested;  // monsters [a, b] die een tegenrichting ook gebruikt: alles-of-niets reserveren
        std::vector<StopTime> stops;    // tijden in seconden t.o.v. het begin van het halfuur
        std::vector<SpeedZone> zones;
        double entryRel = 0;
        float entrySpeed = 20;
        Vec3 terminal;                  // spoorpunt van de laatste halte (kopmaken)
        float lineMax = 38.9f;          // hoogste baanvaksnelheid (HSL: 200 km/u; elders begrensd met snelheidszones)
        Vec3 linkTerminal;              // kopmaken: eindpunt van de aansluitende rit (hier begint deze rit)
        Vec3 terminalDir;               // rijrichting bij aankomst op het eindpunt (alleen tijdens het opbouwen)
        Vec3 linkDir;                   // kopmaken: vertrekrichting = tegengesteld aan de aankomst van de aansluitende rit
        int linkDef = -1;               // def-index van linkFrom (wordt na het opbouwen van alle series omgezet)
        int defIdx = -1;                // index in de serietabel (cache)
        std::string info;
    };
    struct Run {
        Train* train;
        const Pattern* pat;
        int i0 = 0, i1 = 0;   // gereserveerde monsters [i0, i1]
        Vec3 bmin, bmax;
        double waitSince = -1;            // wacht voor een gedeeld stuk (eerlijke volgorde)
        int waitA = 0, waitB = -1;        // dat stuk (monsters)
    };
    std::vector<std::unique_ptr<RollingStock>> stock_;
    std::vector<std::unique_ptr<Pattern>> patterns_;
    std::vector<std::unique_ptr<Pattern>> freePatterns_;   // eigen treinen: pad en beveiligingsmonsters
    std::vector<std::unique_ptr<Service>> freeServices_;
    int freeCount_ = 0;
    std::vector<Service> services_;  // alle ritten van 2 dagen, gesorteerd op binnenkomst
    std::vector<int> serviceOf_;     // per rit: index van het patroon
    std::vector<Train*> active_;
    std::vector<Run> runs_;
    size_t nextSpawn_ = 0;
    std::vector<size_t> waitSpawn_;  // ritten waarvan het begin nog bezet is (wachten zonder de rest op te houden)
    double clock_ = 0;
    std::vector<std::string> names_;
    std::string warnings_;  // overgeslagen series (debugInfo)

    std::vector<Def> defs_;  // serietabel (prepare)
    bool loadCache(const std::string& file, uint64_t key);
    bool saveCache(const std::string& file, uint64_t key) const;
    bool buildPattern(Pattern& p, const World& world, const Railways& rail, const Stations& st, std::string& err);
    void timetable(Pattern& p, std::string& log);
    int patternOf(const Service* s) const { return serviceOf_[s - services_.data()]; }
    void step(float dt, const Collision& col);
    bool conflict(const Vec3& p, const Run* self) const;
    void reserve(Run& r);
    bool spawn(const Service& s, const Collision& col);
    int nameIndex(const std::string& n);
};
