<h1 align="center">
  <img src=".github/assets/logo.png" alt="InkScriptio Go" width="431">
</h1>

<p align="center"><a href="README.md">English</a> · <strong>Čeština</strong></p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/licence-MIT-093c5b" alt="Licence: MIT"></a>
  <a href="#hardware"><img src="https://img.shields.io/badge/platforma-ESP32--S3-2a6489" alt="Platforma: ESP32-S3"></a>
  <a href="#sestavení-ze-zdroje"><img src="https://img.shields.io/badge/ESP--IDF-5.5.5-2a6489" alt="ESP-IDF 5.5.5"></a>
  <a href="#stav-projektu"><img src="https://img.shields.io/badge/stav-ran%C3%BD%20v%C3%BDvoj-b45309" alt="Stav: raný vývoj"></a>
</p>

<p align="center"><strong>Open-source kapesní AI zapisovatel schůzek</strong></p>

<p align="center">
Nahrávejte kdekoli. Přepisujte po svém.<br>
Bez povinného cloudu. Bez povinného předplatného. Bez závislosti na jednom dodavateli.
</p>

<p align="center"><strong>Vaše zařízení. Váš hlas. Vaše data.</strong></p>

<p align="center">
  <a href="#začínáme">Začínáme</a> ·
  <a href="#ovládání">Ovládání</a> ·
  <a href="#hardware">Hardware</a> ·
  <a href="#soukromí-a-tok-dat">Soukromí</a> ·
  <a href="#sestavení-ze-zdroje">Sestavení</a> ·
  <a href="#dokumentace">Dokumentace</a> ·
  <a href="https://github.com/michaelkalus/InkScriptio/blob/main/README.cs.md">Server InkScriptio</a>
</p>

---

InkScriptio Go je firmware, který z malé desky ESP32-S3 s displejem udělá
kapesní nahrávač schůzek a hlasových poznámek. Nahrává na SD kartu, nahrávku
pošle přes WiFi na server, který si zvolíte, a hotový přepis uloží zpátky do
zařízení. Doplňuje
[InkScriptio](https://github.com/michaelkalus/InkScriptio/blob/main/README.cs.md),
přepisovací server, který provozujete sami.

<p align="center">
  <img src=".github/assets/device-recording-cs.webp" alt="InkScriptio Go v bílém krytu při nahrávání, na displeji běží čas a ukazatel mikrofonu" width="360">
</p>

## Proč InkScriptio Go?

| Postavíte si ho sami | Soukromí na prvním místě | Svobodná volba přepisu |
|---|---|---|
| Běží na běžně prodávané desce s displejem, mikrofony a slotem na SD kartu. Žádná vlastní elektronika. | Nahrávky zůstávají na vaší SD kartě a odcházejí jen na server, který nastavíte. | Použijte vlastní server InkScriptio, nebo jiný server s přepisovacím rozhraním kompatibilním s OpenAI. |

## Funkce

| Oblast | Co je součástí |
|---|---|
| Nahrávání | WAV 16 kHz mono na SD kartu, výchozí délka nahrávky nejvýš 2 hodiny (lze nastavit 10 minut až 4 hodiny), živý ukazatel mikrofonu s upozorněním na chybějící nebo slabý zvuk |
| Ochrana před ztrátou | Nahrává se i bez WiFi a odeslání počká ve frontě; přerušená nahrávka se po restartu zachrání; při slabé baterii se nahrávka řádně ukončí |
| Přepis | InkScriptio, nebo vlastní server s rozhraním kompatibilním s OpenAI; přepis se uloží vedle nahrávky |
| Na zařízení | Seznam nahrávek se stavem, čtení přepisu, přepínání typu nahrávky tlačítkem |
| Typy nahrávek | Až 8 vlastních (na začátku Meeting a Todo); každý se posílá jako tag a určuje, jestli si server po přepisu nechá zvuk. Kopie na SD kartě zůstává vždy |
| Webový portál | Přehrávání nahrávek v prohlížeči, stažení nahrávek a přepisů, nastavení serveru, WiFi a zařízení; chrání ho heslo, které má každé zařízení jiné |
| Jazyky | Angličtina a čeština na displeji i v portálu; [další jazyk](CONTRIBUTING.md#add-a-language) je jeden přeložený soubor |
| Baterie | Displej při nahrávání i nečinnosti zhasne a zařízení se samo uspí |

Úkoly se nahrávají a přepisují. Odesílání do úkolovníku zatím součástí není.

## Hardware

**Waveshare ESP32-S3-LCD-1.54**, varianta **bez dotyku**. Dotyková varianta
zatím podporovaná není.

| Část | Detail |
|---|---|
| Čip | ESP32-S3R8, 8 MB PSRAM, 16 MB flash |
| Displej | 1,54" 240×240, ST7789 |
| Zvuk | ES7210 (mikrofony), ES8311 (výstup) |
| Pohybový senzor | QMI8658 |
| Úložiště | karta microSD, FAT32 (asi 110 MB na hodinu zvuku) |
| Připojení | WiFi 2,4 GHz |

**Kolik to stojí:** [deska s baterií 1000 mAh a bez dotyku](https://www.waveshare.com/esp32-s3-lcd-1.54.htm?sku=33867)
stojí u výrobce 15,99 USD. V Česku ji prodává
[RPishop](https://rpishop.cz/681670/waveshare-vyvojova-deska-esp32-s3-lcd-1-54-bez-dotyku)
za 415 Kč, obvykle na objednávku do 25 dnů. Karta microSD 32 GB stojí zhruba
10 USD a vejde se na ni přes 250 hodin záznamu. Orientační ceny z prosince 2026
bez dopravy. Deska s `-EN` na konci názvu je bez baterie.

RPishop má i [dotykovou variantu](https://rpishop.cz/681667/waveshare-vyvojova-deska-esp32-s3-kapacitni-lcd-1-54-displej/)
za 489 Kč, také s baterií. Její podporu teprve připravujeme, firmware pro ni
zatím není.

**Výdrž baterie:** při našem testu zařízení na jedno nabití nepřetržitě
nahrávalo 8 h 15 min se zhasnutým displejem. Jde o jedno měření na jednom kusu,
ne o záruku. Výsledek ovlivňuje stav baterie, teplota, používání displeje, WiFi
i odesílání nahrávek.

## Začínáme

Potřebujete desku, kartu microSD naformátovanou na FAT32, datový kabel USB-C
a server pro přepis. Hotový firmware zatím nevyšel, takže je potřeba ho
[sestavit ze zdroje](#sestavení-ze-zdroje).

1. **Připojte WiFi.** Bez uložené sítě zařízení spustí vlastní síť
   `InkScriptio-Go-Setup` a na displeji ukáže heslo a adresu. Připojte se k ní,
   otevřete adresu a vyberte svou WiFi. Nové zařízení začíná anglicky, na češtinu
   ho přepne tlačítko nahoře na stránce, později nastavení portálu nebo řádek
   `ui_language=cs` v souboru `device.txt`. Nebo dejte na
   SD kartu soubor `wifi.txt`:

   ```ini
   ssid=NazevSite
   pass=HesloSite
   ```

2. **Otevřete portál zařízení.** **MENU → Portál** na zařízení ukáže adresu,
   jméno a heslo.
3. **Nastavte server.** Na stránce serveru v portálu zadejte adresu svého
   InkScriptia (`https://`) a API klíč, který v něm vytvoříte.
4. **Nahrávejte.** Podržením **PWR** nahrávání spustíte a dalším podržením
   ukončíte. Odeslání a přepis proběhnou samy.

Jiný server s rozhraním kompatibilním s OpenAI zvolíte na stejné stránce.
Vyzkoušený je [whisper.cpp](https://github.com/ggml-org/whisper.cpp).
Pro samotné OpenAI zadejte `https://api.openai.com` a
[API klíč OpenAI](https://platform.openai.com/api-keys). OpenAI přijme soubory do
25 MB, tedy asi 13 minut zvuku.

InkScriptio ve výchozím nastavení přijme nejvýš 200 MB, tedy asi 1 h 49 min
zvuku. Pro delší nahrávky zvyšte na serveru `API_MAX_UPLOAD_MB`.

## Ovládání

**PWR** je vždy uprostřed. Krajní tlačítka fungují podle polohy: horní posouvá
nahoru, dolní dolů. Když displej otočíte (portál → nastavení → orientace
displeje), směry se otočí s ním.

| Tlačítka vlevo (výchozí) | Tlačítka vpravo |
|---|---|
| <img src=".github/assets/buttons-left.webp" alt="Tlačítka vlevo, shora: +/KEY nahoru, PWR, BOOT dolů" width="400"> | <img src=".github/assets/buttons-right.webp" alt="Tlačítka vpravo, shora: BOOT nahoru, PWR, +/KEY dolů" width="400"> |

| Tlačítko | Krátký stisk | Dvojklik | Podržení |
|---|---|---|---|
| **Horní** | Nahoru: předchozí položka nebo stránka | Další typ nahrávky | Uspání |
| **PWR** (prostřední) | Domovská obrazovka: otevře menu. Menu a seznam: vybere. Přepis, Portál a Info: zpět | Odkudkoli na domovskou obrazovku | Spustí nebo ukončí nahrávání |
| **Dolní** | Dolů: další položka nebo stránka | Další typ nahrávky | Uspání |

Dvojklik přepíná typ i v menu a v seznamu; seznam pak ukáže nahrávky nového typu
od začátku. Když se chcete posunout o víc položek, dělejte mezi stisky krátkou
pauzu. **PWR** také probouzí zařízení z uspání.

Když je displej zhasnutý, první krátký stisk ho jen rozsvítí. Podržení **PWR**
spustí nebo ukončí nahrávání i potmě. **BOOT** nedržte při připojování kabelu ani
při restartu, zařízení by čekalo na nahrání firmwaru.

## Soukromí a tok dat

```
InkScriptio Go ──WiFi, HTTPS──▶ InkScriptio (váš server)
 mikrofon, SD karta               přepis, mluvčí, shrnutí
        ▲                                    │
        └────────────── přepis ──────────────┘
```

- **Zvuk dostane jen váš server.** Jestli použije lokální modely, nebo
  cloudovou službu, určuje nastavení toho serveru.
- **Spojení s InkScriptiem jde vždy přes HTTPS.** U jiného serveru můžete
  výslovně povolit nešifrované HTTP; používejte ho jen ve vlastní síti nebo VPN.
- **SD karta není šifrovaná.** Nahrávky, přepisy i token serveru přečte každý,
  kdo má kartu v ruce.
- **Portál zařízení běží přes HTTP.** Používejte ho v síti, které věříte, nebo
  ho v nastavení vypněte.

Nahrávání lidí může vyžadovat jejich souhlas. Ověřte si pravidla, která se na
vás vztahují.

## Sestavení ze zdroje

Potřebujete [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/get-started/index.html)
**v5.5.5**.

```sh
git clone https://github.com/michaelkalus/InkScriptio-Go.git
cd InkScriptio-Go
. ~/esp/esp-idf/export.sh       # cesta k vašemu ESP-IDF
idf.py set-target esp32s3       # jednorázově, vytvoří sdkconfig ze sdkconfig.defaults
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

Na Windows pište příkazy do okna ESP-IDF Command Prompt a port zadejte například
jako `COM3`. Použít můžete i VS Code s rozšířením ESP-IDF. V Arduino IDE projekt
nefunguje. Pokud je v desce ještě tovární firmware, spusťte před prvním nahráním
`idf.py -p PORT erase-flash`; smaže paměť zařízení, ne SD kartu.

Postup krok za krokem včetně instalace ESP-IDF, VS Code a častých potíží:
[Sestavení ze zdroje](https://docs.inkscriptio.cz/go/build/).

Knihovny (LVGL, esp_lvgl_port, button, esp_codec_dev) se stáhnou při sestavení.
Testy logiky nezávislé na hardwaru běží na počítači:

```sh
make -C test/host
```

### Struktura kódu

| Část | Zodpovědnost |
|---|---|
| `main` | Start a propojení komponent |
| `components/hal_*` | Hardware: displej, tlačítka, zvuk, napájení, úložiště |
| `components/svc_*` | Služby: nahrávání, WiFi a portál, fronta odesílání, komunikace se serverem |
| `components/mode_*`, `components/ui` | Režimy a rozhraní na displeji (LVGL) |

`main` a režimy nesahají na hardware přímo, jen přes `hal_*` a `svc_*`. Vzhled
displeje i portálu se řídí design systémem InkScriptio.

## Dokumentace

| Příručka | Obsah |
|---|---|
| [Začínáme](https://docs.inkscriptio.cz/go/start/) | Instalace, WiFi, server a první nahrávka |
| [Ovládání](https://docs.inkscriptio.cz/go/controls/) | Tlačítka, menu a význam hlášek na displeji |
| [Nahrávky a přepisy](https://docs.inkscriptio.cz/go/recordings/) | Limity, odesílání, stavy a mazání |
| [Webový portál](https://docs.inkscriptio.cz/go/portal/) | Stahování, hledání a nastavení z prohlížeče |
| [Soubory na SD kartě](https://docs.inkscriptio.cz/go/configuration/) | Všechna nastavení, jiný přepisovač |
| [Řešení potíží](https://docs.inkscriptio.cz/go/troubleshooting/) | Nejčastější potíže |
| [Sestavení ze zdroje](https://docs.inkscriptio.cz/go/build/) | ESP-IDF, VS Code, nahrání vlastní verze |

## Stav projektu

Raný vývoj, vyzkoušeno na jednom modelu desky. Počítejte s nedodělky a změnami
mezi verzemi. Potíže hlaste v
[Issues projektu InkScriptio](https://github.com/michaelkalus/InkScriptio/issues)
a do názvu dejte „InkScriptio Go“. Hesla ani tokeny do hlášení nevkládejte.

## Jak přispět

Hlášení chyb, nápady i pull requesty jsou vítány. Přečtěte si prosím nejdřív
[CONTRIBUTING.md](CONTRIBUTING.md) (anglicky).

## Licence

Zdrojový kód InkScriptio Go je vydaný pod [licencí MIT](LICENSE). Stejná
licence platí i pro binární soubory firmwaru, které projekt vydává, viz
[FIRMWARE-LICENSE.txt](FIRMWARE-LICENSE.txt). Komponenty třetích stran mají
vlastní licence.

### Název a logo

Licence MIT platí pro kód, ne pro názvy a loga InkScriptio a InkScriptio Go.
Můžete uvést, že váš projekt z InkScriptio Go vychází nebo s ním funguje. Když
šíříte upravenou verzi nebo s ní prodáváte zařízení, použijte vlastní název
a logo, aby nepůsobila jako oficiální produkt InkScriptio.
