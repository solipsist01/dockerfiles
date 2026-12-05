#pragma once
// Gedeelde afspraken tussen de converter en de game over de wereld en het bestandsformaat.
//
// Coordinaten: de game gebruikt meters met de y-as omhoog.
//   game x =  RD-x - ORIGIN_X           (oost is +x)
//   game z = -(RD-y - ORIGIN_Y)         (noord is -z)
//   game y =  hoogte t.o.v. NAP
// De oorsprong ligt bij Eindhoven Centraal.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace WorldFormat {
constexpr uint32_t MAGIC = 0x3157564F;  // "OVW1"
constexpr int32_t VERSION = 5;  // 5: buslijnen
constexpr uint32_t TILE_MAGIC = 0x3154564F;  // "OVT1"
constexpr int32_t TILE_VERSION = 1;

constexpr double ORIGIN_X = 161420.0;
constexpr double ORIGIN_Y = 383770.0;

// ---------- Tegels ----------
// De wereld bestaat uit tegels van 500 x 500 m (RD), elk in een eigen bestand data/world/tiles/X_Y.bin
// (X_Y = RD-coordinaat van de zuidwesthoek). De game laadt alleen tegels rond de camera (streaming).
//   - detailtegels: gebouwen (3D BAG), BGT, bomen, luchtfoto 2048 px, hoogte 2 m
//   - grove tegels: alleen hoogte (AHN DSM, 10 m) en luchtfoto 256 px, als achtergrond in de mist
// Het onderstaande gebied is alleen een omhullende voor de converter; de game gebruikt de tegelindex.
constexpr int TILE = 500;
constexpr int AREA_X0 = 76000, AREA_Y0 = 366500;   // zuidgrens: Bergeijk (buslijn 18); westgrens: Den Haag
constexpr int AREA_X1 = 211000, AREA_Y1 = 523000;  // oostgrens: voorbij Zwolle (lijn naar Meppel); noordgrens: voorbij Alkmaar

constexpr int PHOTO_CELL = TILE;
constexpr int BUILDING_CHUNK = 250;  // gebouwen gegroepeerd per 250 m (4 chunks per tegel)
constexpr float TERRAIN_SPACING = 2.0f;
constexpr int TILE_HN = TILE / 2 + 1;   // hoogtepunten per tegelzijde (detail, 2 m)
constexpr int COARSE_N = 51;            // hoogtepunten per tegelzijde (grof, 10 m)
constexpr int GROUND_PX = 2000;         // materiaalkaart 0,25 m per pixel
constexpr int COARSE_PHOTO_PX = 256;

// Traject Eindhoven Strijp-S -> Best -> Boxtel -> Vught -> 's-Hertogenbosch (RD, uit OSM) en de stationscentra
constexpr double ROUTE_PTS[][2] = {{159794, 384658}, {159087, 385502}, {158346, 386416}, {157596, 387304}, {157114, 387907},
                                   {156851, 388212}, {156652, 388522}, {156154, 389415}, {155130, 391205}, {154440, 392402},
                                   {153906, 393321}, {153124, 394710}, {152443, 395919}, {151717, 397186}, {151023, 398352},
                                   {150275, 399505}, {149432, 400603}, {149261, 401614}, {149014, 403102}, {148767, 404302},
                                   {148592, 405631}, {148461, 406792}, {148351, 407900}, {148314, 409069}, {148351, 410134},
                                   {148535, 411308}, {148600, 412300}};
// Aftakking Boxtel -> Tilburg (een stuk, zodat treinen naar Tilburg de mist in kunnen rijden)
constexpr double BRANCH_PTS[][2] = {{150275, 399505}, {149300, 399420}, {148100, 399350}};
// Traject 's-Hertogenbosch -> Utrecht Centraal (48 km, OSM-spoor, ongeveer elke km een punt):
// Zaltbommel, Geldermalsen, Culemborg, Houten Castellum, Houten, Utrecht Lunetten, Utrecht Vaartsche Rijn, Utrecht Centraal
constexpr double UTRECHT_PTS[][2] = {
    {148547, 411315}, {148833, 412306}, {148762, 413328}, {148306, 414235}, {147705, 415424}, {147267, 416344}, {147163, 417354},
    {147093, 418365}, {146962, 419878}, {146848, 420903}, {146716, 422085}, {146605, 423081}, {146493, 424091}, {146378, 425119},
    {146252, 426272}, {146138, 427275}, {146032, 428316}, {146120, 429307}, {146547, 430270}, {147002, 431270}, {147128, 432282},
    {146867, 433287}, {146619, 434262}, {146185, 435284}, {145705, 436321}, {145179, 437460}, {144690, 438517}, {144177, 439480},
    {143657, 440354}, {143143, 441221}, {142604, 442130}, {142059, 443049}, {141697, 444232}, {141466, 445285}, {141164, 446304},
    {140845, 447273}, {140486, 448254}, {140105, 449188}, {139673, 450237}, {139114, 451585}, {138634, 452532}, {138107, 453421},
    {137422, 454170}, {136587, 454726}, {136056, 455572}, {135969, 455709}};
// Voorbij Utrecht Centraal (een stuk, daarna mist): richting Amsterdam (via Zuilen) en Woerden/Gouda (via Leidsche Rijn)
constexpr double UT_NORTH_PTS[][2] = {{135962, 455722}, {135742, 456174}, {135346, 456486}, {134979, 456870}, {134611, 457231},
                                      {134217, 457602}, {133831, 457961}, {133523, 458253}};
constexpr double UT_WEST_PTS[][2] = {{136001, 455738}, {135750, 456193}, {135360, 456500}, {134823, 456564}, {134303, 456624},
                                     {133663, 456698}, {133405, 456732}};
// Aftakking Geldermalsen -> Tiel (Sprinters Tiel - Utrecht)
constexpr double TIEL_PTS[][2] = {{147049, 432692}, {147155, 432198}, {147462, 431786}, {147920, 431577}, {148462, 431526},
                                  {149006, 431477}, {149440, 431439}};
// Traject Utrecht Centraal -> Amersfoort Centraal -> Zwolle (89 km, OSM-spoor, elke km een punt): Utrecht Overvecht,
// Bilthoven, Den Dolder, Amersfoort Centraal, Amersfoort Schothorst, Amersfoort Vathorst, Nijkerk, Putten, Ermelo,
// Harderwijk, Nunspeet, 't Harde, Wezep, Zwolle
constexpr double ZWOLLE_PTS[][2] = {
    {135985, 455729}, {135584, 456632}, {136048, 457479}, {136908, 457972}, {137849, 458311}, {138785, 458661}, {139716, 459021},
    {140629, 459428}, {141548, 459823}, {142462, 460227}, {143384, 460616}, {144302, 461013}, {145215, 461420}, {146137, 461805},
    {147103, 462006}, {148100, 461937}, {149098, 461868}, {150096, 461799}, {151087, 461915}, {152060, 462127}, {152924, 462631},
    {153881, 462785}, {154573, 463157}, {155180, 463952}, {155770, 464758}, {156457, 465483}, {157175, 466179}, {157894, 466875},
    {158254, 467244}, {158980, 467932}, {159735, 468585}, {160599, 469086}, {161470, 469575}, {162147, 470309}, {162802, 471064},
    {163553, 471713}, {164413, 472224}, {165272, 472735}, {166112, 473276}, {166791, 474008}, {167436, 474772}, {167953, 475375},
    {168599, 476138}, {169216, 476925}, {169723, 477786}, {170196, 478667}, {170609, 479574}, {170603, 480565}, {170426, 481549},
    {170248, 482533}, {170732, 483279}, {171258, 483434}, {172221, 483703}, {173209, 483852}, {174208, 483892}, {175207, 483933},
    {176205, 483984}, {177160, 484266}, {178052, 484719}, {178942, 485174}, {179809, 485672}, {180632, 486240}, {181443, 486822},
    {182373, 487187}, {183319, 487511}, {184264, 487836}, {185196, 488197}, {186044, 488724}, {186830, 489342}, {187616, 489961},
    {188401, 490580}, {189187, 491199}, {189972, 491817}, {190664, 492366}, {191432, 493006}, {192268, 493553}, {193118, 494080},
    {193968, 494607}, {194819, 495133}, {195673, 495653}, {196526, 496174}, {197182, 496916}, {197662, 497793}, {198274, 498575},
    {198990, 499274}, {199714, 499962}, {200623, 500371}, {201483, 500857}, {201849, 501780}, {202485, 502335}, {202738, 502201}};
// Zwolle -> Kampen (Kamperlijn, baanvak 015, OSM-spoor elke ~500 m): Zwolle Stadshagen, Kampen (SPR 8500, blauwnet)
constexpr double KAMPEN_PTS[][2] = {{202684, 502250}, {202264, 502448}, {201891, 502822}, {201533, 503212}, {201167, 503581}, {200764, 503986},
    {200322, 504415}, {199909, 504811}, {199525, 505158}, {199108, 505487}, {198667, 505790}, {198231, 506050}, {197756, 506292}, {197259, 506502},
    {196753, 506679}, {196234, 506822}, {195682, 506966}, {194979, 507149}, {194446, 507289}, {193902, 507431}, {193392, 507563}, {192908, 507689},
    {192301, 507848}, {191818, 507978}, {191329, 508097}, {191225, 508156}};
// Zwolle -> Lelystad Centrum (Hanzelijn, OSM-spoor elke ~500 m): Kampen Zuid, Dronten (SPR 9000, IC 700/800)
constexpr double HANZE_PTS[][2] = {{202807, 502162}, {202359, 502380}, {201957, 502134}, {201796, 501620}, {201641, 501129}, {201347, 500728}, {200730, 500419}, {200258, 500243}, {199758, 500144}, {199188, 500158}, {198698, 500273}, {198207, 500487}, {197779, 500770}, {197408, 501110}, {197014, 501444}, {196573, 501705}, {196090, 501888}, {195368, 502072}, {194582, 502271}, {193952, 502430}, {193291, 502597}, {192800, 502764}, {192356, 503023}, {191978, 503360}, {191665, 503778}, {191420, 504229}, {191171, 504673}, {190840, 505053}, {190429, 505338}, {189938, 505518}, {189440, 505567}, {188946, 505478}, {188492, 505259}, {187980, 504978}, {187538, 504739}, {187026, 504498}, {186527, 504324}, {186013, 504206}, {185499, 504142}, {184988, 504130}, {184407, 504141}, {183709, 504154}, {183203, 504178}, {182656, 504242}, {182147, 504336}, {181602, 504454}, {181095, 504563}, {180588, 504672}, {180083, 504772}, {179499, 504886}, {178879, 505008}, {178363, 505110}, {177865, 505207}, {177309, 505315}, {176812, 505418}, {176319, 505575}, {175833, 505805}, {175389, 506043}, {174886, 506270}, {174394, 506453}, {173907, 506598}, {173413, 506711}, {172911, 506791}, {172410, 506841}, {171890, 506873}, {171330, 506888}, {170812, 506884}, {169671, 506843}, {168998, 506825}, {168123, 506795}, {167592, 506773}, {167091, 506734}, {166561, 506706}, {165784, 506670}, {165280, 506647}, {164767, 506645}, {164246, 506694}, {163384, 506796}, {162880, 506807}, {162367, 506686}, {161918, 506448}, {161542, 506106}, {161266, 505687}, {161079, 505220}, {160901, 504748}, {160752, 504247}, {160708, 503734}, {160733, 503207}, {160780, 502602}, {160804, 502244}};
// voorbij Lelystad richting Almere (Flevolijn; de IC's naar Schiphol rijden hier de mist in)
constexpr double LLW_PTS[][2] = {{160804, 502244}, {160833, 501722}, {160864, 501219}, {160819, 500703}, {160674, 500222}, {160428, 499768}, {160090, 499371}, {159691, 498980}, {159282, 498583}, {158884, 498192}, {158511, 497828}, {157844, 497176}};
// Voorbij Zwolle richting Meppel (IC's naar Groningen en Leeuwarden) en voorbij Amersfoort richting Apeldoorn (IC 1700)
constexpr double ZW_NORTH_PTS[][2] = {{202738, 502201}, {203168, 501946}, {203595, 501686}, {204031, 501444}, {204526, 501408}, {205013, 501502}, {205416, 501796}, {205820, 502091}, {206199, 502413}, {206579, 502737}, {206971, 503048}, {207362, 503359}, {207753, 503671}};
constexpr double AMF_EAST_PTS[][2] = {{154083, 462810}, {154496, 463051}, {154800, 463448}, {155103, 463846}, {155411, 464239}, {155726, 464627}, {156151, 464881}, {156646, 464905}, {157131, 464783}, {157615, 464657}, {158099, 464531}};
// Traject Eindhoven Centraal -> Helmond Brandevoort -> Helmond 't Hout -> Helmond -> Helmond Brouwhuis (OSM-spoor, elke km)
// en daarachter een stuk richting Deurne (Sprinter 6500 naar Deurne, IC 3500 naar Venlo)
constexpr double HELMOND_PTS[][2] = {{161443, 383730}, {161948, 383874}, {162934, 384008}, {163919, 384151}, {164898, 384354}, {165877, 384558},
                                     {166856, 384762}, {167835, 384965}, {168775, 385302}, {169703, 385674}, {170632, 386045}, {171560, 386417},
                                     {172489, 386788}, {173417, 387159}, {174312, 387474}, {175291, 387314}, {176255, 387045}, {176777, 386902}};
constexpr double HELMOND_STUB_PTS[][2] = {{176777, 386902}, {177263, 386783}, {177747, 386661}, {178231, 386532}, {178714, 386404},
                                          {179197, 386275}, {179680, 386147}, {180163, 386018}, {180647, 385890}};
constexpr int HELMOND_STUB_N = 9;
// Traject Utrecht Centraal - Amsterdam Amstel - Amsterdam Centraal - Zaandam - Uitgeest - Alkmaar (101 km langs het OSM-spoor,
// elke km een punt) met alle tussenstations, en uitlopers (de mist in): Utrecht Vaartsche Rijn -> Bunnik, Breukelen -> Woerden,
// Amsterdam Sloterdijk -> Haarlem, Zaandam -> Purmerend, Uitgeest -> Beverwijk, Alkmaar -> Heerhugowaard, Duivendrecht -> Amsterdam Zuid
constexpr double ALKMAAR_PTS[][2] = {
    {135985, 455729}, {135842, 456008}, {135153, 456699}, {134448, 457407}, {133720, 458093}, {132992, 458779}, {132273, 459473},
    {131547, 460161}, {130827, 460855}, {130104, 461546}, {129376, 462232}, {128616, 462881}, {128056, 463699}, {127888, 464519},
    {127889, 464382}, {127928, 465378}, {128109, 466362}, {128279, 467347}, {128450, 468332}, {128625, 469317}, {128796, 470302},
    {128966, 471288}, {129103, 472277}, {128925, 473254}, {128458, 474138}, {127976, 475014}, {127523, 475905}, {127051, 476786},
    {126589, 477673}, {126109, 478551}, {125629, 479428}, {125146, 480303}, {124670, 481183}, {124695, 482065}, {125121, 482314},
    {124303, 481831}, {125165, 482335}, {124656, 482036}, {124441, 481580}, {123919, 482433}, {123436, 483308}, {123070, 484233},
    {122833, 485174}, {123680, 485675}, {123961, 486579}, {123770, 487422}, {122832, 487753}, {121897, 487990}, {121039, 488501},
    {120199, 489025}, {119406, 489574}, {118510, 489864}, {117661, 489507}, {117698, 488517}, {117572, 488045}, {117537, 488999},
    {116595, 489200}, {115676, 489552}, {115236, 490422}, {115259, 491179}, {115489, 492148}, {115890, 493064}, {116132, 494022},
    {115890, 494988}, {115564, 495933}, {115475, 496726}, {115488, 496337}, {115464, 497336}, {115440, 498335}, {115412, 499335},
    {114928, 500176}, {114498, 500391}, {113556, 500727}, {112575, 500917}, {111643, 501224}, {110896, 501888}, {110149, 502553},
    {109402, 503218}, {108654, 503882}, {108293, 504189}, {107551, 504859}, {106804, 505524}, {106057, 506188}, {105821, 506398},
    {106568, 505733}, {107315, 505069}, {108056, 504409}, {107312, 505077}, {106565, 505741}, {105818, 506407}, {105507, 507313},
    {105946, 508206}, {106441, 509075}, {106936, 509944}, {107431, 510813}, {107925, 511682}, {108426, 512548}, {108915, 513420},
    {109410, 514289}, {109904, 515158}, {110399, 516027}, {110956, 516844}, {111236, 516925}};
constexpr double UTO_PTS[][2] = {{136810, 454526}, {137243, 454276}, {137669, 454016}, {138014, 453655}, {138445, 453404}, {138896, 453189},
                                 {139347, 452974}, {139813, 452796}, {140306, 452714}, {140805, 452725}, {141305, 452752}, {141804, 452779}};
constexpr double BKW_PTS[][2] = {{127862, 464810}, {127894, 464311}, {127865, 463816}, {127713, 463339}, {127554, 462865}, {127394, 462391},
                                 {127235, 461917}, {127076, 461443}, {126917, 460970}, {126757, 460496}, {126598, 460022}};
constexpr double HLM_PTS[][2] = {{117374, 489144}, {116874, 489146}, {116374, 489149}, {115875, 489123}, {115407, 488953}, {114944, 488768},
                                 {114450, 488701}, {113950, 488699}, {113450, 488698}, {112950, 488695}, {112450, 488692}, {111950, 488698}};
constexpr double HRN_PTS[][2] = {{116011, 494652}, {115840, 495122}, {115670, 495592}, {115584, 496076}, {115876, 496466}, {116304, 496706},
                                 {116804, 496700}, {117296, 496785}, {117785, 496889}, {118274, 496994}, {118763, 497099}};
constexpr double BVW_PTS[][2] = {{108536, 503959}, {108892, 503610}, {108963, 503125}, {108728, 502691}, {108418, 502299}, {108108, 501907},
                                 {107798, 501515}, {107487, 501123}, {107177, 500731}};
constexpr double DVZ_PTS[][2] = {{124691, 481096}, {124314, 481421}, {123852, 481607}, {123374, 481753}, {122934, 481987}, {122518, 482265},
                                 {122105, 482548}, {121713, 482857}, {121324, 483172}};  // Duivendrecht -> Amsterdam Zuid (IC 3500)
constexpr double AKN_PTS[][2] = {{111236, 516925}, {111695, 516996}, {112180, 517108}, {112596, 517384}, {113002, 517676}, {113408, 517967},
                                 {113814, 518259}, {114220, 518551}, {114626, 518842}, {115032, 519134}, {115438, 519426}};

// Eindhoven - Den Haag (IC 1100 over de HSL), Rotterdam, Den Haag - Leiden - Schiphol (tools/rs/rail_line.py, OSM region11)
constexpr double RS_TB_PTS[][2] = {{150280, 399510}, {150613, 399137}, {150985, 398510}, {151246, 398060}, {151529, 397647}, {151753, 397170}, {152055, 396628}, {151750, 397165}, {151528, 397613}, {151227, 398026}, {150974, 398487}, {150728, 398941}, {150405, 399364}, {150041, 399746}, {149618, 400029}, {148754, 400027}, {148043, 399977}, {147457, 399937}, {145384, 399794}, {144276, 399718}, {143640, 399675}, {142993, 399630}, {142455, 399567}, {141982, 399406}, {141427, 399202}, {140929, 399019}, {140039, 398693}, {138835, 398252}, {137968, 397935}, {137243, 397669}, {136755, 397486}, {136078, 397215}, {135586, 397027}, {135007, 396854}, {134482, 396821}, {133947, 396897}, {133427, 396981}, {132823, 397127}, {131781, 397382}, {131363, 397481}, {130410, 397714}, {129384, 397964}, {128741, 398122}, {128182, 398259}, {127684, 398380}, {127006, 398546}, {126177, 398749}, {125604, 398889}, {124895, 399063}, {123870, 399315}, {123340, 399444}, {122850, 399561}, {122135, 399739}, {121524, 399890}, {120898, 400044}, {119918, 400287}, {119182, 400468}, {118542, 400625}, {117268, 400938}, {116774, 401059}, {116245, 401116}, {115005, 401024}, {114437, 400975}, {113902, 400936}, {113309, 400905}, {112927, 400875}};  // Boxtel - Tilburg - Breda
constexpr double RS_HSL_PTS[][2] = {{112927, 400875}, {112421, 400790}, {111899, 400606}, {111377, 400552}, {110877, 400613}, {110378, 400717}, {109869, 400766}, {109364, 400639}, {109081, 400240}, {109183, 399454}, {109189, 399461}, {109123, 400011}, {109094, 400524}, {109052, 401027}, {108963, 401557}, {108833, 402058}, {108637, 402603}, {107608, 405049}, {107364, 405628}, {107086, 406288}, {106856, 406806}, {106589, 407432}, {106061, 408686}, {105867, 409147}, {105639, 409689}, {105414, 410250}, {104923, 411487}, {104735, 411959}, {104488, 412511}, {104274, 413036}, {104084, 413581}, {103895, 414065}, {103514, 415023}, {103323, 415502}, {103115, 415963}, {102867, 416416}, {102579, 416858}, {102210, 417387}, {101917, 417810}, {101595, 418270}, {101254, 418765}, {100952, 419221}, {100675, 419652}, {100394, 420094}, {100127, 420597}, {99942, 421078}, {99815, 421578}, {99743, 422126}, {99738, 422649}, {99782, 423319}, {99821, 423854}, {99856, 424368}, {99858, 424913}, {99785, 425522}, {99707, 426040}, {99573, 426921}, {99491, 427417}, {99334, 427899}, {99077, 428334}, {98709, 428722}, {98283, 429040}, {97902, 429388}, {97566, 429797}, {97279, 430283}, {97023, 430750}, {96785, 431193}, {96530, 431632}, {96389, 432128}, {96162, 432608}, {95907, 433076}, {95633, 433606}, {95401, 434101}, {95166, 434553}, {94883, 435044}, {94648, 435501}, {94349, 435947}, {94011, 436382}, {93678, 436762}, {93294, 437154}, {92937, 437569}, {92554, 437897}, {92034, 437854}, {91838, 437792}};  // Breda - HSL - Barendrecht - Rotterdam Blaak - Rotterdam Centraal
constexpr double RS_DR_PTS[][2] = {{105385, 424551}, {104983, 424617}, {104518, 424787}, {104071, 425094}, {103652, 425377}, {103227, 425664}, {102801, 425956}, {102370, 426248}, {101929, 426525}, {101504, 426829}, {101077, 427147}, {100609, 427471}, {100130, 427801}, {99675, 428114}, {99243, 428411}, {98813, 428706}, {98380, 429006}, {97988, 429339}, {97643, 429745}, {97502, 429951}};  // Dordrecht - Zwijndrecht - Barendrecht
constexpr double RS_RD_PTS[][2] = {{91838, 437792}, {91339, 437689}, {90840, 437633}, {90328, 437588}, {89825, 437523}, {89303, 437461}, {88786, 437398}, {88273, 437351}, {87779, 437487}, {87339, 437775}, {87019, 438156}, {86857, 438650}, {86694, 439161}, {86538, 439653}, {86379, 440154}, {86191, 440748}, {86036, 441236}, {85844, 441844}, {85682, 442358}, {85511, 442901}, {85340, 443443}, {85185, 443933}, {85026, 444435}, {84872, 444922}, {84698, 445466}, {84513, 446035}, {84364, 446534}, {84249, 447046}, {84044, 447528}, {83773, 447957}, {83494, 448375}, {83147, 448843}, {82743, 449371}, {82422, 449790}, {82111, 450197}, {81782, 450628}, {81456, 451053}, {81196, 451481}, {81044, 451972}, {81027, 452478}, {81125, 452973}, {81365, 453436}, {81695, 453811}, {82086, 454123}, {82507, 454402}, {82561, 454752}, {82383, 454976}, {82160, 455269}};  // Rotterdam Centraal - Schiedam - Delft - Den Haag HS - Den Haag Centraal
constexpr double RS_LS_PTS[][2] = {{82160, 455269}, {82466, 454868}, {82668, 454720}, {83142, 454837}, {83563, 455125}, {83894, 455500}, {84345, 455658}, {84782, 455857}, {85159, 456238}, {85581, 456543}, {86144, 456941}, {86652, 457295}, {87099, 457607}, {87526, 457911}, {87909, 458255}, {88363, 458735}, {88720, 459113}, {89129, 459546}, {89488, 459927}, {89807, 460325}, {90099, 460753}, {90528, 461378}, {90819, 461804}, {91111, 462250}, {91415, 462676}, {91745, 463072}, {92090, 463477}, {92414, 463861}, {92762, 464263}, {93105, 464629}, {93409, 465028}, {93760, 465470}, {93903, 465669}, {94123, 466119}, {94190, 466634}, {94104, 467162}, {93964, 467700}, {93879, 468209}, {93961, 468701}, {94199, 469141}, {94582, 469491}, {95055, 469784}, {95501, 470017}, {95978, 470195}, {96458, 470343}, {97078, 470533}, {97558, 470692}, {98010, 470923}, {98463, 471151}, {98952, 471272}, {99471, 471319}, {100026, 471367}, {100544, 471412}, {101055, 471512}, {101511, 471730}, {101904, 472062}, {102244, 472440}, {102658, 472902}, {103026, 473314}, {103468, 473807}, {103808, 474187}, {104258, 474688}, {104607, 475078}, {104951, 475461}, {105447, 476016}, {105784, 476392}, {106140, 476789}, {106478, 477166}, {106758, 477484}, {107103, 477851}, {107494, 478176}, {107919, 478489}, {108371, 478707}, {108268, 478661}, {108301, 478674}, {108789, 478818}, {109282, 478903}, {109827, 478956}, {110328, 479052}, {110805, 479231}, {111260, 479490}, {111735, 479782}, {112136, 480101}, {112461, 480485}, {112787, 480949}, {113093, 481408}, {113392, 481824}, {113796, 482129}, {114282, 482303}, {114726, 482534}, {115122, 482892}, {115486, 483249}, {115920, 483510}, {116446, 483552}, {116962, 483550}, {117484, 483523}, {117981, 483430}, {118504, 483467}, {119086, 483510}, {119596, 483535}, {119834, 483548}};  // Den Haag Centraal - Leiden - Hoofddorp - Schiphol - Amsterdam Zuid
constexpr double RS_BDW_PTS[][2] = {{112927, 400875}, {112421, 400790}, {111899, 400606}, {111377, 400552}, {110877, 400613}, {110378, 400717}, {109871, 400776}, {109354, 400653}};  // stub Breda -> Roosendaal
constexpr double RS_DDZ_PTS[][2] = {{105385, 424551}, {105880, 424443}, {106138, 424048}, {105987, 423431}, {105812, 422960}, {105567, 422523}, {105301, 422056}, {104995, 421518}};  // stub Dordrecht -> Lage Zwaluwe
constexpr double RS_LDN_PTS[][2] = {{93097, 464619}, {93409, 465028}, {93710, 465437}, {94001, 465849}, {94162, 466327}, {94156, 466846}, {94055, 467347}};  // stub Leiden -> Haarlem

constexpr double BEST_CX = 155125, BEST_CY = 391198;
// Buslijnen (18, 8, 9, 24, 156, 401, 402): detail binnen 400 m van de routes (tools\bus_route.ps1)
#include "busroutes.inc"
constexpr double BUS_CORRIDOR = 400;
// Stations op het traject (centrum, straal van het gedetailleerde gebied)
struct StationArea { const char* name; double x, y, r; };
constexpr StationArea STATION_AREAS[] = {
    {"Best", 155125, 391198, 900}, {"Boxtel", 150275, 399505, 750}, {"Vught", 148461, 406792, 750}, {"'s-Hertogenbosch", 148535, 411308, 1000},
    {"Zaltbommel", 146460, 424360, 750}, {"Geldermalsen", 147032, 432676, 800}, {"Culemborg", 143970, 439856, 750},
    {"Houten Castellum", 140740, 447632, 700}, {"Houten", 139967, 449542, 750}, {"Utrecht Lunetten", 138273, 453152, 700},
    {"Utrecht Vaartsche Rijn", 136811, 454531, 700}, {"Utrecht Centraal", 135989, 455717, 1500},
    {"Utrecht Overvecht", 137050, 458040, 700}, {"Bilthoven", 142547, 460261, 750}, {"Den Dolder", 145065, 461346, 700},
    {"Amersfoort Centraal", 154095, 462805, 1000}, {"Amersfoort Schothorst", 156150, 465174, 700}, {"Amersfoort Vathorst", 158160, 467120, 700},
    {"Nijkerk", 162259, 470453, 750}, {"Putten", 167871, 475262, 700}, {"Ermelo", 170502, 479268, 700}, {"Harderwijk", 170891, 483349, 800},
    {"Nunspeet", 182070, 487090, 750}, {"'t Harde", 189409, 491383, 700}, {"Wezep", 196814, 496373, 700}, {"Zwolle", 202756, 502218, 1100}, {"Zwolle Stadshagen", 200050, 504680, 700}, {"Kampen", 191238, 508150, 900}, {"Kampen Zuid", 190696, 505167, 750}, {"Dronten", 177687, 505239, 750}, {"Lelystad Centrum", 160806, 502253, 1000},
    {"Helmond Brandevoort", 170293, 385925, 700}, {"Helmond 't Hout", 171919, 386562, 700}, {"Helmond", 174073, 387433, 900},
    {"Helmond Brouwhuis", 176770, 386960, 700},
    {"Utrecht Zuilen", 134593, 457263, 700}, {"Maarssen", 130752, 460920, 700}, {"Breukelen", 127870, 464816, 750},
    {"Abcoude", 127032, 476807, 700}, {"Amsterdam Holendrecht", 125870, 478976, 700}, {"Amsterdam Bijlmer ArenA", 124987, 480567, 750},
    {"Duivendrecht", 124275, 481832, 800}, {"Amsterdam Amstel", 122998, 484387, 800}, {"Amsterdam Muiderpoort", 123931, 485949, 700},
    {"Amsterdam Centraal", 121865, 488004, 1300}, {"Amsterdam Sloterdijk", 117620, 489161, 900}, {"Zaandam", 116005, 494650, 850},
    {"Koog aan de Zaan", 115474, 496833, 700}, {"Zaandijk Zaanse Schans", 115449, 498107, 700}, {"Wormerveer", 114684, 500339, 700},
    {"Krommenie-Assendelft", 112082, 501003, 700}, {"Uitgeest", 108534, 503971, 800}, {"Castricum", 105610, 506660, 750},
    {"Heiloo", 108518, 512716, 700}, {"Alkmaar", 111237, 516932, 900},
    {"Oisterwijk", 141602, 399265, 700}, {"Tilburg", 133961, 396899, 900}, {"Tilburg Universiteit", 131736, 397419, 700}, {"Tilburg Reeshof", 127706, 398377, 700}, {"Gilze-Rijen", 122912, 399558, 700}, {"Breda", 112928, 400869, 1000}, {"Breda-Prinsenbeek", 108878, 402081, 700}, {"Lage Zwaluwe", 104974, 411512, 700}, {"Barendrecht", 97506, 429965, 700}, {"Rotterdam Lombardijen", 96050, 432772, 700}, {"Rotterdam Stadion", 95285, 434284, 700}, {"Rotterdam Zuid", 94624, 435519, 700}, {"Rotterdam Blaak", 93215, 437225, 800}, {"Rotterdam Centraal", 91857, 437796, 1300}, {"Dordrecht", 105382, 424567, 900}, {"Zwijndrecht", 103559, 425447, 700}, {"Schiedam Centrum", 87692, 437514, 700}, {"Delft Campus", 84769, 445240, 700}, {"Delft", 84238, 447078, 900}, {"Rijswijk", 81916, 450449, 700}, {"Den Haag Moerwijk", 81018, 452351, 700}, {"Den Haag HS", 81985, 454074, 900}, {"Den Haag Centraal", 82159, 455263, 1200}, {"Den Haag Laan van NOI", 83438, 455036, 700}, {"Den Haag Mariahoeve", 85295, 456348, 700}, {"Voorschoten", 89705, 460209, 700}, {"De Vink", 91284, 462519, 700}, {"Leiden Centraal", 93089, 464626, 1000}, {"Sassenheim", 95477, 470009, 700}, {"Nieuw Vennep", 104351, 474795, 700}, {"Hoofddorp", 108040, 478543, 700}, {"Schiphol Airport", 112368, 480365, 1000}, {"Amsterdam Zuid", 119843, 483547, 1000}};

inline double distToSquare(double px, double py, int x0, int y0) {
    double dx = std::max({(double)x0 - px, 0.0, px - (x0 + TILE)});
    double dy = std::max({(double)y0 - py, 0.0, py - (y0 + TILE)});
    return std::sqrt(dx * dx + dy * dy);
}
inline bool isDetailTile(int x0, int y0) {
    if (x0 >= 159500 && x0 < 162000 && y0 >= 383000 && y0 < 385000) return true;  // Eindhoven (oorspronkelijk gebied)
    for (const StationArea& s : STATION_AREAS)
        if (distToSquare(s.x, s.y, x0, y0) < s.r) return true;                      // stationscentra
    auto nearLine = [&](const double (*p)[2], int n, double r) {
        for (int k = 0; k + 1 < n; k++) {
            double ax = p[k][0], ay = p[k][1], bx = p[k + 1][0], by = p[k + 1][1];
            if ((ax == 0 && ay == 0) || (bx == 0 && by == 0)) continue;  // scheiding tussen routes
            int steps = (int)(std::hypot(bx - ax, by - ay) / 25) + 1;
            for (int s = 0; s <= steps; s++)
                if (distToSquare(ax + (bx - ax) * s / steps, ay + (by - ay) * s / steps, x0, y0) < r) return true;
        }
        return false;
    };
#define OV_N(a) (int)(sizeof(a) / sizeof(a[0]))
    if (nearLine(UTRECHT_PTS, OV_N(UTRECHT_PTS), 600) || nearLine(UT_NORTH_PTS, OV_N(UT_NORTH_PTS), 600) ||
        nearLine(UT_WEST_PTS, OV_N(UT_WEST_PTS), 600) || nearLine(TIEL_PTS, OV_N(TIEL_PTS), 600) ||
        nearLine(ZWOLLE_PTS, OV_N(ZWOLLE_PTS), 600) || nearLine(ZW_NORTH_PTS, OV_N(ZW_NORTH_PTS), 600) ||
        nearLine(AMF_EAST_PTS, OV_N(AMF_EAST_PTS), 600) || nearLine(HELMOND_PTS, OV_N(HELMOND_PTS), 600) ||
        nearLine(HELMOND_STUB_PTS, OV_N(HELMOND_STUB_PTS), 600) || nearLine(ALKMAAR_PTS, OV_N(ALKMAAR_PTS), 600) ||
        nearLine(UTO_PTS, OV_N(UTO_PTS), 600) || nearLine(BKW_PTS, OV_N(BKW_PTS), 600) || nearLine(HLM_PTS, OV_N(HLM_PTS), 600) ||
        nearLine(HRN_PTS, OV_N(HRN_PTS), 600) || nearLine(BVW_PTS, OV_N(BVW_PTS), 600) || nearLine(AKN_PTS, OV_N(AKN_PTS), 600) || nearLine(DVZ_PTS, OV_N(DVZ_PTS), 600) ||
        nearLine(KAMPEN_PTS, OV_N(KAMPEN_PTS), 600) || nearLine(HANZE_PTS, OV_N(HANZE_PTS), 600) || nearLine(LLW_PTS, OV_N(LLW_PTS), 600) ||
        nearLine(RS_TB_PTS, OV_N(RS_TB_PTS), 600) || nearLine(RS_HSL_PTS, OV_N(RS_HSL_PTS), 600) || nearLine(RS_DR_PTS, OV_N(RS_DR_PTS), 600) || nearLine(RS_RD_PTS, OV_N(RS_RD_PTS), 600) || nearLine(RS_LS_PTS, OV_N(RS_LS_PTS), 600) || nearLine(RS_BDW_PTS, OV_N(RS_BDW_PTS), 600) || nearLine(RS_DDZ_PTS, OV_N(RS_DDZ_PTS), 600) || nearLine(RS_LDN_PTS, OV_N(RS_LDN_PTS), 600))
        return true;
#undef OV_N
    return nearLine(ROUTE_PTS, sizeof(ROUTE_PTS) / sizeof(ROUTE_PTS[0]), 600) || nearLine(BRANCH_PTS, sizeof(BRANCH_PTS) / sizeof(BRANCH_PTS[0]), 600) ||
           nearLine(BUS_PTS, sizeof(BUS_PTS) / sizeof(BUS_PTS[0]), BUS_CORRIDOR);
}
struct TileId { int x, y; bool detail; };
// Alle tegels: detail + grove ring tot 2 km eromheen
inline std::vector<TileId> planTiles() {
    std::vector<TileId> out;
    std::vector<std::pair<int, int>> det;
    for (int y = AREA_Y0; y < AREA_Y1; y += TILE)
        for (int x = AREA_X0; x < AREA_X1; x += TILE)
            if (isDetailTile(x, y)) det.push_back({x, y});
    for (int y = AREA_Y0; y < AREA_Y1; y += TILE)
        for (int x = AREA_X0; x < AREA_X1; x += TILE) {
            bool d = false, ring = false;
            for (auto& t : det) {
                if (t.first == x && t.second == y) d = true;
                if (std::abs(t.first - x) <= 2000 && std::abs(t.second - y) <= 2000) ring = true;
            }
            if (d || ring) out.push_back({x, y, d});
        }
    return out;
}

// ---------- Station Eindhoven Centraal ----------
// Lokaal stationsassenstelsel: u langs de sporen (oost), v loodrecht erop (noord). Oorsprong onder perron 3/4.
constexpr double STATION_RD_X = 161425.0, STATION_RD_Y = 383770.0;
constexpr double STATION_BEARING_DEG = 12.3;  // richting van de sporen t.o.v. het oosten (tegen de klok in)
constexpr float STATION_FLOOR = 15.7f;        // vloer passage/hallen (NAP)
constexpr float STATION_NORTH_HALL_H = 5.3f;  // hoogte van de open begane grond Noordhal
constexpr float STATION_SOUTH_HALL_H = 7.0f;  // hoogte van de open begane grond Zuidhal
constexpr const char* STATION_PAND = "NL.IMBAG.Pand.0772100000294834";
// Passage onder de sporen (lokaal): u en v grenzen
constexpr float PASSAGE_U0 = -17.0f, PASSAGE_U1 = 22.0f, PASSAGE_V0 = -62.0f, PASSAGE_V1 = 48.0f;
// Gebied waar het terrein vlak wordt gemaakt (passage + winkels aan beide zijden)
// eilandperrons Eindhoven Centraal (stationsassenstelsel): v-grenzen, u-grenzen (gedeeld door station.cpp en het
// rechtleggen van het spoor in world.cpp)
struct EhvIsland { float v0, v1, u0, u1; int trackS, trackN; };
constexpr EhvIsland EHV_ISLANDS[3] = {
    {-29.03f, -13.38f, -124.0f, 304.0f, 1, 2},
    {-5.58f, 6.34f, -51.0f, 304.0f, 3, 4},
    {14.59f, 28.72f, -115.0f, 305.0f, 5, 6},
};
constexpr float STATION_FLAT_U0 = -25.0f, STATION_FLAT_U1 = 30.5f;

// ---------- Station Eindhoven Strijp-S ----------
// Lokaal assenstelsel: u langs de perrons (naar zuidoost), v loodrecht (naar noordoost). Oorsprong = midden perrons.
// Toegang (zoals in werkelijkheid, OSM): voetgangerstunnel onder de spoordijk aan de zuidoostkant met trappen naar
// de perrons, en een trap vanaf perron 1 naar de straat aan de noordoostkant.
constexpr double STRIJPS_RD_X = 159793.9, STRIJPS_RD_Y = 384658.5;
constexpr double STRIJPS_AXIS_DEG = -49.28;
constexpr float SS_TUN_U0 = 105.0f, SS_TUN_U1 = 112.0f, SS_TUN_V0 = -30.0f, SS_TUN_V1 = 28.0f;
constexpr float SS_STAIR_W = 2.4f;
constexpr float SS_STAIR_V[3] = {-13.6f, -0.3f, 12.7f};  // trappen naar spoor 4, spoor 2|3, spoor 1
constexpr float SS_STAIR_U0 = 92.5f;                       // bovenkant trapgat (lokale u)
constexpr float SS_NE_STAIR_U = 65.0f, SS_NE_STAIR_V0 = 15.3f, SS_NE_STAIR_V1 = 27.0f;  // trap perron 1 -> straat
constexpr float SS_NE_FLOOR = 18.65f;
inline float strijpsTunnelFloor(float v) { return 18.40f + (v - SS_TUN_V0) / (SS_TUN_V1 - SS_TUN_V0) * (17.66f - 18.40f); }
inline float clampTun(float v) { return v < SS_TUN_V0 ? SS_TUN_V0 : (v > SS_TUN_V1 ? SS_TUN_V1 : v); }
inline void strijpsLocal(double rx, double ry, float& u, float& v) {
    const double a = STRIJPS_AXIS_DEG * 3.14159265358979 / 180.0;
    double dx = rx - STRIJPS_RD_X, dy = ry - STRIJPS_RD_Y;
    u = (float)(dx * std::cos(a) + dy * std::sin(a));
    v = (float)(-dx * std::sin(a) + dy * std::cos(a));
}
inline void strijpsToRd(float u, float v, double& rx, double& ry) {
    const double a = STRIJPS_AXIS_DEG * 3.14159265358979 / 180.0;
    rx = STRIJPS_RD_X + u * std::cos(a) - v * std::sin(a);
    ry = STRIJPS_RD_Y + u * std::sin(a) + v * std::cos(a);
}
// Ligt een punt in de tunnel of een trapgat van Strijp-S? Dan: vloerhoogte in h.
inline bool strijpsCut(double rx, double ry, float& h) {
    float u, v;
    strijpsLocal(rx, ry, u, v);
    if (u > SS_TUN_U0 - 2.6f && u < SS_TUN_U1 + 2.6f && v > SS_TUN_V0 - 1.0f && v < SS_TUN_V1 + 1.0f) { h = strijpsTunnelFloor(clampTun(v)); return true; }
    for (float vc : SS_STAIR_V)
        if (u > SS_STAIR_U0 - 2.0f && u < SS_TUN_U0 && std::fabs(v - vc) < SS_STAIR_W / 2 + 1.2f) { h = strijpsTunnelFloor(vc); return true; }
    if (std::fabs(u - SS_NE_STAIR_U) < SS_STAIR_W / 2 + 1.2f && v > SS_NE_STAIR_V0 - 1.0f && v < SS_NE_STAIR_V1) { h = SS_NE_FLOOR; return true; }
    return false;
}

inline float gameX(double rdx) { return float(rdx - ORIGIN_X); }
inline float gameZ(double rdy) { return float(ORIGIN_Y - rdy); }
inline double rdX(float gx) { return gx + ORIGIN_X; }
inline double rdY(float gz) { return ORIGIN_Y - gz; }

// Stationsassenstelsel (u,v) <-> game (x,z)
inline void stationToGame(float u, float v, float& x, float& z) {
    const double b = STATION_BEARING_DEG * 3.14159265358979 / 180.0;
    double rx = STATION_RD_X + u * std::cos(b) - v * std::sin(b);
    double ry = STATION_RD_Y + u * std::sin(b) + v * std::cos(b);
    x = gameX(rx);
    z = gameZ(ry);
}
inline void gameToStation(float x, float z, float& u, float& v) {
    const double b = STATION_BEARING_DEG * 3.14159265358979 / 180.0;
    double dx = rdX(x) - STATION_RD_X, dy = rdY(z) - STATION_RD_Y;
    u = (float)(dx * std::cos(b) + dy * std::sin(b));
    v = (float)(-dx * std::sin(b) + dy * std::cos(b));
}

// ---------- Station Utrecht Centraal ----------
// Lokaal assenstelsel: u langs de sporen (naar het noordnoordwesten), v dwars erop (naar het oostnoordoosten, de
// Centrumzijde; -v = Jaarbeurszijde). Oorsprong = midden van de stationshal (OSM). Spoorrichting uit OSM: 330,8 graden.
constexpr double UT_RD_X = 135990.0, UT_RD_Y = 455714.0, UT_BEARING_DEG = 330.8;
// Stationshal (OV-terminal, 2016): vloer op ~8 m boven het maaiveld, over alle sporen heen (OSM building=train_station)
constexpr float UT_HALL_U0 = -40.0f, UT_HALL_U1 = 50.5f, UT_HALL_V0 = -123.5f, UT_HALL_V1 = 121.5f;
// uitsparing in de zuidoosthoek (toren erboven)
constexpr float UT_NOTCH_U0 = -40.0f, UT_NOTCH_U1 = -25.6f, UT_NOTCH_V0 = 56.5f, UT_NOTCH_V1 = 97.5f;
inline void utToRd(float u, float v, double& rx, double& ry) {
    const double b = UT_BEARING_DEG * 3.14159265358979 / 180.0;
    rx = UT_RD_X + u * std::sin(b) + v * std::cos(b);
    ry = UT_RD_Y + u * std::cos(b) - v * std::sin(b);
}
inline void rdToUt(double rx, double ry, float& u, float& v) {
    const double b = UT_BEARING_DEG * 3.14159265358979 / 180.0;
    double dx = rx - UT_RD_X, dy = ry - UT_RD_Y;
    u = (float)(dx * std::sin(b) + dy * std::cos(b));
    v = (float)(dx * std::cos(b) - dy * std::sin(b));
}
// ligt (u, v) onder de stationshal? (de converter laat de 3D BAG-hal daar weg: de game bouwt hem zelf)
inline bool utInHall(float u, float v, float margin = 0) {
    if (u < UT_HALL_U0 - margin || u > UT_HALL_U1 + margin || v < UT_HALL_V0 - margin || v > UT_HALL_V1 + margin) return false;
    return !(u > UT_NOTCH_U0 && u < UT_NOTCH_U1 && v > UT_NOTCH_V0 && v < UT_NOTCH_V1);
}

// ---------- Station Best ----------
constexpr const char* BEST_PAND = "NL.IMBAG.Pand.0753100000002146";  // stationsgebouw (2002); de game bouwt het zelf
// Cafetaria's Bergeijk (De Eetage, D'n Bol): de game bouwt ze zelf (cafetaria.cpp)
constexpr const char* CAFETARIA_PANDEN[] = {"NL.IMBAG.Pand.1724100000002262", "NL.IMBAG.Pand.1724100000001917"};
constexpr const char* MCD_PAND = "NL.IMBAG.Pand.0772100000282691";   // McDonald's Noord Brabantlaan; de game bouwt het zelf (mcdonalds.cpp)

enum LineKind : uint8_t { LINE_RAIL = 0, LINE_PLATFORM = 1 };
enum PointKind : uint8_t { POINT_STATION = 0, POINT_BUS_STOP = 1 };
enum FeatureKind : uint8_t {
    FEAT_RETAINING_WALL = 0,  // keerwand (lijn), y = maaiveld
    FEAT_STATION_HALL = 1,    // stationsgebouw Best (omtrek), a = maaiveldhoogte
    FEAT_STEPS = 2,           // trap (lijn), a = level, b = +1 omhoog / -1 omlaag (richting van de punten)
    FEAT_ELEVATOR = 3,        // lift (punt)
    FEAT_TUNNEL_PORTAL = 4,   // tunnelmond: pts[0] = midden op spoorhoogte, pts[1] = 10 m de tunnel in; a,b = dwarsbereik
    FEAT_INDOOR_BRIDGE = 5,   // bordes/loopbrug (omtrek), a = level, b = layer
    FEAT_FOOTWAY = 6,         // voetpad op level < 0
};
}  // namespace WorldFormat

// Bestandsindeling world.bin (little endian):
//   u32 magic, i32 version
//   tegels:    i32 n; per tegel: i32 x, y (RD zuidwesthoek); u8 detail
//   lijnen:    i32 n; per lijn: u8 kind; i32 punten; (f32 x, f32 z)[punten]
//   punten:    i32 n; per punt: u8 kind; f32 x, z; u16 len; char naam[len] (Latin-1)
//   bushavens: i32 n; per haven: f32 x, z, heading, lengte
//   sporen:    i32 n; per spoor: u8 flags (1 = zijspoor, 2 = tunnel); i32 punten; (f32 x, y, z; i64 osm-knoop)[punten]
//   perrons:   i32 n; per perron: u16 len, naam; f32 hoogte; i32 punten; (f32 x, z)[punten]
//   hallen:    i32 n; per hal: f32 snijhoogte; i32 punten; (f32 x, z)[punten]
//   wegen:     i32 knopen; (f32 x, y, z)[]; i32 wegdelen; per wegdeel: i32 a, b; u8 eenrichting; u8 klasse; f32 snelheid (m/s)
//   objecten:  i32 n; per object: u8 soort; f32 a, b; i32 punten; (f32 x, y, z)[punten]
// tiles/X_Y.bin:
//   u32 magic "OVT1", i32 versie, i32 x, y; u8 detail
//   i32 n; f32 hoogte[n*n]  (rij 0 = noord; afstand TILE/(n-1))
//   i32 bytes; u8 gaten[]   (1 bit per terreinvlakje, rij-voor-rij vanaf noord; alleen detail)
//   3x (gebouwen, verhoogde vlakken, details): i32 chunks; per chunk: u32 nv, ni; Vertex[nv]; u32 index[ni]
//   i32 px; u32 bytes; RLE materiaalkaart (paren aantal, materiaal-id; rij 0 = noord, 0,25 m per pixel)
// Luchtfoto's blijven in data/raw/luchtfoto (detail, 2048 px) en data/raw/luchtfoto_lo (grof, 256 px).
