# CandleView

Eigen grafiek-app in de stijl van TradingView: watchlist met crypto-paren en aandelen, candles op 1s t/m 1M,
zoomen/scrollen, Fibonacci retracements, trendlijnen, horizontale lijnen/stralen, rechthoeken en een meet-tool.

- **Crypto**: publieke OKX API (spot + perpetual swaps). De server haalt 1000 candles in parallelle blokken op; de browser krijgt live candles via de OKX-websocket (candle + trades + tickers) en cachet intervallen, zodat wisselen direct is.
- **Aandelen**: Alpaca (gratis API key, in te vullen via het tandwiel in de webinterface; of env `ALPACA_KEY_ID`/`ALPACA_SECRET_KEY`), anders Yahoo Finance. Live = elke 5 s pollen.
- **Opslag**: SQLite in `/data/candleview.db`: watchlist, tekeningen per symbool, instellingen en een cache van afgesloten candles
  (vult geschiedenis aan waar de bron niets meer levert, en dient als terugval als de bron plat ligt).

Grafiek: [TradingView Lightweight Charts](https://github.com/tradingview/lightweight-charts) v5.4 (Apache 2.0), in `static/vendor`.

## Licht en donker
Knop rechtsboven (op de telefoon ook boven de lijst). De keuze wordt per apparaat onthouden; standaard is donker.

## Sneltoetsen
Typ een ticker om te zoeken · Alt+F fib · Alt+T trendlijn · Alt+H horizontale lijn · Alt+J straal · Alt+R rechthoek ·
Alt+L long-positie · Alt+S short-positie · Alt+M of Shift+klik meten · Del verwijderen · Ctrl+Z ongedaan maken · +/- zoomen · End naar nu · Esc annuleren

## Koppelingen (⚙ Instellingen)
Elke dienst heeft een eigen vlak; keys worden eerst getest en pas dan opgeslagen (SQLite), secrets gaan nooit terug naar de browser.
- **Trading 212**: API key + secret (Basic auth), live of demo. Leest `/api/v0/equity/positions`. De API werkt alleen voor Invest/ISA, niet voor CFD.
- **OKX**: key, secret, passphrase (alleen *Read*). Regio automatisch (EEA → Global → US). Leest saldo (spot, zonder stablecoins/stof) en posities (perps/margin, long/short).
- **Alpaca**: alleen koersdata van Amerikaanse aandelen. Europese tickers (VUSA.L, ASML.AS) gaan via Sparcero (gratis key in het tandwiel, 15 min vertraagd), zonder key via Yahoo.

**Portfolio** staat boven de watchlist zodra er een broker gekoppeld is: alle open posities met long/short en ongerealiseerde winst/verlies, elke 30 s bijgewerkt. Klik = grafiek.

## Historie en zoomen
- Crypto: OKX levert het recente deel; waar OKX ophoudt vult de server aan met Binance (vanaf 2017) en daarvoor Bitstamp (BTC/USD vanaf 2011). Volumes van verschillende beurzen zijn niet vergelijkbaar.
- **Auto** (naast de intervallen): bij uitzoomen gaat de grafiek naar een groter interval (1m → 5m → 15m → 30m → 1h → 2h → 4h → 12h → 1D → 3D → 1W → 1M), bij inzoomen terug; de muis dicteert: het moment onder de cursor blijft onder de cursor staan. Scrollwiel zoomt rond de cursor, Shift+scroll (of horizontaal scrollen) schuift in de tijd. Slepen met links ingedrukt schuift ook omhoog/omlaag (zet de automatische prijsschaal uit; A-knop of dubbelklik op de prijsas zet hem terug).
- Telefoon: één vinger schuift vrij (ook omhoog/omlaag), twee vingers naast elkaar zoomen de tijd (interval wisselt bij loslaten), twee vingers boven elkaar zoomen alleen de prijs, slepen op de prijsas rekt alleen verticaal.
- Na standby, terugkomen op de pagina of een gat in de live data haalt de grafiek zelf de nieuwste candles op en verbindt live opnieuw.
- Long/short-positie: tekentool met doel/stop, R:R, positiegrootte uit account × risico%, en of doel of stop het eerst geraakt is. Plaatst (nog) geen orders.
