# ai-noter-device

Pracovní název, přejmenuje se později.

## Vize

Vlastní ESP32-S3 zařízení pro rychlé zápisky a AI přepis schůzek. Nezávislý
produkt postavený od nuly, s vlastním self-hosted AI backendem (InkScriptio)
místo přímého volání komerčních cloudových API.

## Proč vlastní řešení

- Data i AI zpracování zůstávají pod vlastní kontrolou (self-hosted
  InkScriptio), žádná závislost na cizím cloud API.
- Firmware i backend jsou nezávislá implementace — viz
  [docs/INSPIRATION.md](./docs/INSPIRATION.md) pro seznam funkčních vlastností,
  které návrh inspirovaly (bez převzatého kódu nebo assetů).

## Architektura

```
[ESP32-S3-Touch-LCD-1.54]  <-- WiFi -->  [InkScriptio - self-hosted]
   display / buttons / mic                  transcription + AI summary
   battery / power mgmt                     device API (token auth)
```

Firmware má dva režimy sdílející společnou HAL vrstvu (displej, tlačítka,
napájení, WiFi):

- **Meeting mode** — nahrávání zvuku → upload do InkScriptio → zobrazení
  stavu přepisu. (MVP, viz roadmap Phase 1)
- **Notes/task mode** — lokální zápisník poznámek a úkolů. (Phase 3)

## Hardware

Waveshare ESP32-S3-Touch-LCD-1.54 — pilotní verze BEZ touch (nedostupný),
touch varianta později.

## Stav projektu

Aktuální fáze: viz [docs/roadmap.md](./docs/roadmap.md).

## Dokumentace

> Podrobná dokumentace je v `docs/` (lokální, mimo git).

- [docs/roadmap.md](./docs/roadmap.md) — fázovaný plán, průběžně doplňovaný
- [docs/documentation.md](./docs/documentation.md) — podrobný popis funkcí
  (pro budoucí mkdocs)
- [docs/INSPIRATION.md](./docs/INSPIRATION.md) — referenční seznam funkčních
  vlastností, které inspirovaly návrh (neutrální, bez konkrétního produktu)
