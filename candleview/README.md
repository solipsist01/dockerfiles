# CandleView

Eigen grafiek-app in de stijl van TradingView: watchlist met crypto-paren en aandelen, candles op 1s t/m 1M,
zoomen/scrollen, Fibonacci retracements, trendlijnen, horizontale lijnen/stralen, rechthoeken en een meet-tool.

- **Crypto**: publieke OKX API (spot + perpetual swaps). De server haalt 1000 candles in parallelle blokken op; de browser krijgt live candles via de OKX-websocket (candle + trades + tickers) en cachet intervallen, zodat wisselen direct is.
- **Aandelen**: Alpaca (gratis API key, in te vullen via het tandwiel in de webinterface; of env `ALPACA_KEY_ID`/`ALPACA_SECRET_KEY`), anders Yahoo Finance. Live = elke 5 s pollen.
- **Opslag**: SQLite in `/data/candleview.db`: watchlist, tekeningen per symbool, instellingen en een cache van afgesloten candles
  (vult geschiedenis aan waar de bron niets meer levert, en dient als terugval als de bron plat ligt).

Grafiek: [TradingView Lightweight Charts](https://github.com/tradingview/lightweight-charts) v5.4 (Apache 2.0), in `static/vendor`.

## Sneltoetsen
Typ een ticker om te zoeken · Alt+F fib · Alt+T trendlijn · Alt+H horizontale lijn · Alt+J straal · Alt+R rechthoek ·
Alt+M of Shift+klik meten · Del verwijderen · Ctrl+Z ongedaan maken · +/- zoomen · End naar nu · Esc annuleren
