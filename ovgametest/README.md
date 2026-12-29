# ovgametest

Proef met een webversie van OV Game: Nederland in de browser, opgebouwd uit open data, met de trams, bussen en treinen
van OV Game op hun dienstregeling.

- **Browser** haalt zelf op: gebouwen (3DBAG LoD2.2), luchtfoto (PDOK) en kaartvlakken (BGT vectortegels).
- **Server** (Flask) maakt en bewaart per vak van 430 m: hoogtes (AHN), brugdekken en bomen (AHN min BGT), plus de
  dienstregeling en de voertuigmodellen uit de map van OV Game. Die map wordt alleen-lezen gekoppeld; er zitten geen
  spelmodellen in deze image.
- **Straat** (`street.py`): per vak van 215 m zoekt de server op de luchtfoto naar geparkeerde auto's (parkeervakken uit de
  BGT, parkeerterreinen uit OpenStreetMap, randen van klinkerstraten), witte strepen en de kleur van het wegdek. De browser
  tekent de straat daarmee zelf, zonder foto eronder, en zet er eigen automodellen neer.
- Gevels, ramen en boomsoorten zijn verzonnen; plek, vorm en hoogte zijn gemeten. Voertuigen volgen de dienstregeling,
  geen live-posities.

| Pad | Waarvoor |
|---|---|
| `/data` | cache; mag weg, wordt opnieuw gemaakt |
| `/ovgame/data/trains`, `/ovgame/data/bus` | modellen en buslijnen van OV Game (ro) |
| `/ovgame/data/world/timetable.bin`, `world.bin` | treinen en spoor (ro) |
| `/ovgame/src/game/traffic.cpp` | welke series maar een keer per uur rijden (ro) |

`OVTEST_PROCS` (4): processen voor bomen, bruggen en straten. `tools/make_brabant.py` maakt `routes_brabant.txt` opnieuw.

Bronnen: 3DBAG door tudelft3d en 3DGI (CC BY 4.0), Beeldmateriaal.nl/PDOK (CC BY 4.0), BGT van het Kadaster, AHN,
OpenStreetMap-bijdragers (ODbL), OVapi. Werkwijze geinspireerd door OVNL (ovnl.app), met eigen code.
Meegeleverd: three.js en meshoptimizer (MIT), earcut (ISC).
