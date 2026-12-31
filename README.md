<h1 align="center">
  <img src=".github/assets/logo.png" alt="InkScriptio Go" width="431">
</h1>

<p align="center"><strong>English</strong> · <a href="README.cs.md">Čeština</a></p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-093c5b" alt="License: MIT"></a>
  <a href="#hardware"><img src="https://img.shields.io/badge/platform-ESP32--S3-2a6489" alt="Platform: ESP32-S3"></a>
  <a href="#build-from-source"><img src="https://img.shields.io/badge/ESP--IDF-5.5.5-2a6489" alt="ESP-IDF 5.5.5"></a>
  <a href="#project-status"><img src="https://img.shields.io/badge/status-early%20development-b45309" alt="Status: early development"></a>
</p>

<p align="center"><strong>Open-source pocket AI note taker</strong></p>

<p align="center">
Capture anywhere. Transcribe your way.<br>
No mandatory cloud. No mandatory subscription. No vendor lock-in.
</p>

<p align="center"><strong>Your device. Your voice. Your data.</strong></p>

<p align="center">
  <a href="#getting-started">Getting started</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#hardware">Hardware</a> ·
  <a href="#privacy-and-data-flow">Privacy</a> ·
  <a href="#build-from-source">Build</a> ·
  <a href="#documentation">Documentation</a> ·
  <a href="https://github.com/michaelkalus/InkScriptio">InkScriptio server</a>
</p>

---

InkScriptio Go is firmware that turns a small ESP32-S3 board with a display into
a pocket recorder for meetings and voice notes. It records to an SD card, sends
the recording over Wi-Fi to a server you choose, and brings the transcript back
to the device. It is the companion of
[InkScriptio](https://github.com/michaelkalus/InkScriptio), a self-hosted
transcription server.

<p align="center">
  <img src=".github/assets/device-recording-en.webp" alt="InkScriptio Go in a white case while recording, the display shows the time and the microphone level" width="360">
</p>

## Why InkScriptio Go?

| Build it yourself | Privacy first | Provider freedom |
|---|---|---|
| Runs on an off-the-shelf board with a display, microphones and an SD card slot. No custom electronics. | Recordings stay on your SD card and go only to the server you set up. | Use your own InkScriptio server, or another server with an OpenAI-compatible transcription API. |

## Features

| Area | What is included |
|---|---|
| Recording | 16 kHz mono WAV on the SD card, 2 hours per recording by default (10 minutes to 4 hours), live microphone level with a warning when the sound is missing or too quiet |
| Protection against loss | Recording works without Wi-Fi and uploads wait in a queue; an interrupted recording is recovered after restart; a low battery ends the recording properly |
| Transcription | InkScriptio, or your own server with an OpenAI-compatible API; the transcript is saved next to the recording |
| On the device | List of recordings with their status, transcript reader, a button to switch the recording type |
| Recording types | Up to 8 of your own (Meeting and Todo to start with); each one is sent as a tag and decides whether the server keeps the audio after transcription. The copy on the SD card always stays |
| Web portal | Recordings to play in the browser, recordings and transcripts to download, server, Wi-Fi and device settings, protected by a password unique to each device |
| Languages | English and Czech on the display and in the portal; [another one](CONTRIBUTING.md#add-a-language) is a single translated file |
| Battery | The display turns off while recording and when idle; the device goes to sleep by itself |

Tasks are recorded and transcribed. Sending them to a task tracker is not
included yet.

## Hardware

**Waveshare ESP32-S3-LCD-1.54**, the variant **without touch**. The touch
variant is not supported yet.

| Part | Detail |
|---|---|
| Chip | ESP32-S3R8, 8 MB PSRAM, 16 MB flash |
| Display | 1.54" 240×240, ST7789 |
| Audio | ES7210 (microphones), ES8311 (output) |
| Motion sensor | QMI8658 |
| Storage | microSD card, FAT32 (about 110 MB per hour of audio) |
| Connectivity | 2.4 GHz Wi-Fi |

**What it costs:** the [board with a 1000 mAh battery and without touch](https://www.waveshare.com/esp32-s3-lcd-1.54.htm?sku=33867)
is $15.99 and a 32 GB microSD card about $10. The card holds over 250 hours of
recordings. Approximate prices from December 2026, without shipping. The board
with `-EN` at the end of its name comes without a battery.

**Battery life:** in our test the device recorded continuously for 8 h 15 min on
one charge with the display off. This is a single measurement on one unit, not a
guarantee. Battery condition, temperature, display use, Wi-Fi and uploads all
affect the result.

## Getting started

You need the board, a microSD card formatted as FAT32, a USB-C data cable and a
transcription server. No firmware has been released yet, so for now
[build it from source](#build-from-source).

1. **Connect to Wi-Fi.** Without a saved network the device starts its own
   network, `InkScriptio-Go-Setup`, and shows the password and address on the
   display. Join it, open the address and pick your Wi-Fi. A button at the top of
   the page switches the language; later it is in the portal settings or in
   `device.txt` (`ui_language=en`). A new device starts in English. Or put a
   `wifi.txt` file on the SD card:

   ```ini
   ssid=YourNetwork
   pass=YourPassword
   ```

2. **Open the device portal.** **MENU → Portal** on the device shows the
   address, user name and password.
3. **Set up the server.** On the portal's server page enter the address of your
   InkScriptio server (`https://`) and an API key created there.
4. **Record.** Hold **PWR** to start and hold it again to stop. The upload and
   transcription run on their own.

To use another server with an OpenAI-compatible API, choose it on the same page.
It has been tested with [whisper.cpp](https://github.com/ggml-org/whisper.cpp).
For OpenAI itself enter `https://api.openai.com` and an
[OpenAI API key](https://platform.openai.com/api-keys). OpenAI accepts files up to
25 MB, which is about 13 minutes of audio.

InkScriptio accepts uploads up to 200 MB by default, which is about 1 h 49 min
of audio. For longer recordings raise `API_MAX_UPLOAD_MB` on the server.

## Controls

**PWR** is always in the middle. The two side buttons go up and down by their
position: the top one up, the bottom one down. When you turn the display over
(portal → settings → display orientation), the directions turn with it.

| Buttons on the left (default) | Buttons on the right |
|---|---|
| <img src=".github/assets/buttons-left.webp" alt="Buttons on the left, from the top: +/KEY up, PWR, BOOT down" width="400"> | <img src=".github/assets/buttons-right.webp" alt="Buttons on the right, from the top: BOOT up, PWR, +/KEY down" width="400"> |

| Button | Press | Double-press | Hold |
|---|---|---|---|
| **Top** | Up: previous item or page | Next recording type | Sleep |
| **PWR** (middle) | Home screen: open the menu. Menu and list: select. Transcript, Portal and Info: go back | Home screen from anywhere | Start or stop recording |
| **Bottom** | Down: next item or page | Next recording type | Sleep |

A double-press switches the type in the menu and in the list too; the list then
shows the recordings of the new type from the start. To move by several items,
leave a short pause between the presses. **PWR** also wakes the device from sleep.

When the display is off, the first short press only turns it on. Holding **PWR**
starts or stops recording even in the dark. Do not hold **BOOT** while plugging
in the cable or restarting: the device would wait for firmware to be loaded.

## Privacy and data flow

```
InkScriptio Go ──Wi-Fi, HTTPS──▶ InkScriptio (your server)
 microphone, SD card               transcription, speakers, summary
        ▲                                     │
        └──────────── transcript ─────────────┘
```

- **Only your server gets the audio.** Whether it uses local models or a cloud
  provider is decided in the settings of that server.
- **Connections to InkScriptio always use HTTPS.** For another server you can
  explicitly allow plain HTTP; use it only inside your own network or VPN.
- **The SD card is not encrypted.** Recordings, transcripts and the server token
  are readable by anyone who has the card.
- **The device portal runs over HTTP.** Use it on a network you trust, or turn
  it off in the settings.

Recording people may require their consent. Check the rules that apply to you.

## Build from source

Requires [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/get-started/index.html)
**v5.5.5**.

```sh
git clone https://github.com/michaelkalus/InkScriptio-Go.git
cd InkScriptio-Go
. ~/esp/esp-idf/export.sh       # path to your ESP-IDF
idf.py set-target esp32s3       # once, creates sdkconfig from sdkconfig.defaults
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

On Windows, run the commands in the ESP-IDF Command Prompt and use a port such as
`COM3`. You can also use VS Code with the ESP-IDF extension. The project does not
work in the Arduino IDE. If the board still has its factory firmware, run
`idf.py -p PORT erase-flash` once before flashing; it erases the device's memory,
not the SD card.

Step-by-step instructions, including the ESP-IDF installation, VS Code and common
problems: [Building from source](https://docs.inkscriptio.cz/en/go/build/).

Libraries (LVGL, esp_lvgl_port, button, esp_codec_dev) are downloaded during the
build. Tests of the hardware-independent logic run on your computer:

```sh
make -C test/host
```

### Code structure

| Part | Responsibility |
|---|---|
| `main` | Startup and wiring of the components |
| `components/hal_*` | Hardware: display, buttons, audio, power, storage |
| `components/svc_*` | Services: recording, Wi-Fi and portal, upload queue, server client |
| `components/mode_*`, `components/ui` | Modes and the display interface (LVGL) |

`main` and the modes never access the hardware directly, only through `hal_*`
and `svc_*`. The look of the display and the portal follows the InkScriptio
design system.

## Documentation

| Guide | Contents |
|---|---|
| [Getting started](https://docs.inkscriptio.cz/en/go/start/) | Installation, Wi-Fi, server and the first recording |
| [Controls](https://docs.inkscriptio.cz/en/go/controls/) | Buttons, menu and what the display messages mean |
| [Recordings and transcripts](https://docs.inkscriptio.cz/en/go/recordings/) | Limits, uploading, states and deleting |
| [Web portal](https://docs.inkscriptio.cz/en/go/portal/) | Downloads, search and settings in a browser |
| [Files on the SD card](https://docs.inkscriptio.cz/en/go/configuration/) | All settings, other transcription servers |
| [Troubleshooting](https://docs.inkscriptio.cz/en/go/troubleshooting/) | The most common problems |
| [Building from source](https://docs.inkscriptio.cz/en/go/build/) | ESP-IDF, VS Code, flashing your own build |

## Project status

Early development, tested on one board model. Expect rough edges and changes
between versions. Report problems in the
[InkScriptio issues](https://github.com/michaelkalus/InkScriptio/issues) and put
"InkScriptio Go" in the title. Never include passwords or tokens.

## Contributing

Bug reports, ideas and pull requests are welcome. Please read
[CONTRIBUTING.md](CONTRIBUTING.md) first.

## License

The InkScriptio Go source code is released under the [MIT License](LICENSE).
Firmware binaries published by the project use the same license, see
[FIRMWARE-LICENSE.txt](FIRMWARE-LICENSE.txt). Third-party components keep their
own licenses.

### Name and logo

The MIT License covers the code, not the InkScriptio and InkScriptio Go names
and logos. You may say that your project is based on InkScriptio Go or works
with it. If you distribute a modified version or sell a device with it, use your
own name and logo so that it does not look like an official InkScriptio product.
