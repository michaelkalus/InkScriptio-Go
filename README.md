# InkScriptio Go

Kapesní ESP32-S3 zařízení pro nahrávání schůzek a rychlé zápisky. Nahrávky
posílá k přepisu a shrnutí do InkScriptio, které běží na vlastním serveru, a ne
do komerčního cloudového API.

## Proč vlastní řešení

- Data i AI zpracování zůstávají pod vlastní kontrolou (self-hosted
  InkScriptio).
- Zařízení komunikuje jen s backendem InkScriptio. Případný fallback na cizí
  přepisovou službu řeší výhradně server a žádný API klíč není uložený
  v zařízení.
- Firmware je nezávislá implementace bez převzatého kódu nebo assetů.

## Architektura

```
[InkScriptio Go - ESP32-S3]  <-- WiFi -->  [InkScriptio - self-hosted]
   displej / tlačítka / mikrofon              přepis + AI shrnutí
   baterie / napájení / SD karta              device API (token auth)
```

Firmware má dva režimy nad společnou HAL vrstvou (displej, tlačítka, napájení,
WiFi, úložiště):

- **Meeting mode**: nahrávání zvuku na SD, upload do InkScriptio a zobrazení
  stavu přepisu.
- **Notes/task mode**: lokální poznámky a úkoly.

Kód je rozdělený do komponent ESP-IDF. Každá má jednu zodpovědnost: `hal_*`
obsluhuje hardware, `svc_*` služby (WiFi, nahrávání, InkScriptio, fronta úloh)
a `ui` displej přes LVGL. Režimy a `main` nesahají na hardware přímo, jen přes
`hal_*` a `svc_*`.

## Hardware

Waveshare ESP32-S3-LCD-1.54 (varianta bez dotyku): displej ST7789 240×240,
kodeky ES8311/ES7210, IMU QMI8658, slot na SD kartu a baterie. Ovládá se dvěma
tlačítky, PWR a +/KEY.

**Výdrž baterie (orientační, negarantovaná):** při testování zařízení na jedno
nabití nepřetržitě nahrávalo 8 h 15 min se zhasnutým displejem. Jde o jedno
měření na jednom kusu; skutečná výdrž závisí na stavu baterie, teplotě,
používání displeje, WiFi a odesílání nahrávek. Jedna nahrávka má výchozí limit
2 hodiny, v nastavení ho lze změnit na 10 minut až 4 hodiny.

## Build

Požadavky: ESP-IDF **v5.5.5**.

```sh
. ~/esp/esp-idf/export.sh
idf.py set-target esp32s3       # jednorázově, sdkconfig z sdkconfig.defaults
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

Závislosti z ESP Component Registry (LVGL, esp_lvgl_port, button,
esp_codec_dev) se stáhnou při buildu do `managed_components/`.

Host testy čisté logiky (bez desky):

```sh
make -C test/host
```

## První připojení k WiFi

Přihlašovací údaje k WiFi se hledají v tomto pořadí:

1. soubor `/sdcard/wifi.txt`;
2. údaje uložené v NVS;
3. setup režim se SoftAP portálem, jehož název a heslo se zobrazí na displeji.

## Vzhled

Displej i webový portál zařízení se řídí design systémem InkScriptio, sekcí
„InkScriptio Go“. Zdrojem pravdy je `.interface-design/system.md` v repozitáři
InkScriptio.

## Stav projektu

Ve vývoji. Pilotní kus bez dotykového displeje.
