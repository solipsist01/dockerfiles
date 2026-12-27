# Postprocess

Webinterface om binnengekomen films na te kijken, op te schonen, naar de juiste map te zetten en door te geven aan Tdarr.
Opvolger van `postprocess.py`. Gebruikt `mkvmerge` rechtstreeks, zonder pymkv.

- **Verwerken**: haalt VobSub/PGS-ondertitels weg (of wat je zelf uitvinkt), voegt `<film>.nl.srt` toe als "Nederlands", en verplaatst het resultaat. Een mp4 wordt daarbij een echte mkv.
- **Alleen verplaatsen**: de film blijft exact zoals hij is. Dit is de eerste keus als er al een Nederlandse ondertitel in zit.
- Het origineel gaat pas weg nadat het nieuwe bestand is gecontroleerd (aantal sporen, speelduur, grootte). Een bestaande film wordt nooit ongevraagd overschreven.
- **Tdarr**: toont wachttijd, wachtrij, voortgang en resultaat. "Nu transcoden" haalt de wachttijd weg en zet de film vooraan.

| Variabele | Standaard | |
|---|---|---|
| `POSTPROCESS_ROOTS` | `/media` | Alleen hieronder mogen mappen gekozen worden (`:` ertussen) |
| `POSTPROCESS_DATA` | `/data` | Instellingen en geschiedenis |
| `POSTPROCESS_MIN_AGE` | `30` | Seconden dat een bestand niet meer veranderd mag zijn |
| `TDARR_URL` | `http://tdarr:8265` | |

Koppel de films op hetzelfde pad als in Tdarr (`/media`), want Tdarr herkent een film aan zijn pad.
Zet er altijd een login voor: de app kan films verplaatsen en vervangen. Draai precies 1 gunicorn-worker.
