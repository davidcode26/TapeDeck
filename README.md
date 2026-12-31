# Tape Deck

**A pocket cassette deck for the digital age.** It records, plays, and keeps everything in one library.

**[How to use the app](https://davidcode26.github.io/TapeDeck/)** · [Manual](docs/MANUAL.md) · [Build it for a Mac](#the-deck-on-a-mac) · [for an iPhone](#the-deck-on-an-iphone) · [for a board](#build-and-flash)

![Tape Deck playing a song, its level meter moving in green and the cassette's spindles turning, and then recording from a phone, with the meter in yellow and red](docs/screens/tape-deck.png)

| | |
|:---:|:---:|
| ![The deck: a cassette with the song's title and cover on its label, turning, over an amber display that says PLAYING, a level meter and a row of keys](docs/screens/deck.png)<br>The deck, playing | ![The tape's case held up: the cover large, with the title, artist and album below it in marker](docs/screens/cover.png)<br>The cover, a tap away: swipe for songs and volume |
| ![The library: the songs that fit Sad, and the parts of the one that plays as boxes A, B and A'](docs/screens/search.png)<br>The library, where it starts: songs by name, or by what songs sound like | ![The history: a wall calendar with highlighter strokes for the time listened each day, over a diary of the day's songs, some marked ADDED or REC](docs/screens/calendar.png)<br>Everything played, recorded and added, by day |
| ![Lyrics in place of the cassette, with the line that is being sung large and bright](docs/screens/lyrics.png)<br>Lyrics, in time with the song | ![A radio song on the cassette's label, with the lights on REC and PLAY both on](docs/screens/radio.png)<br>Internet radio, recorded while you listen |

*The deck's own screens, drawn by its code on a Mac. The songs are made up.*

![Table comparing Tape Deck with an MP3 player, a field recorder, an internet radio and a phone with apps. Like those, it plays your music files and internet radio, streams from a home music server, records with microphones, shows covers and lyrics in time, and plays to Bluetooth and USB speakers. Only Tape Deck records what your phone is playing and is open source. It records internet radio, which only some radios and phones can, knows the song playing in the room without the internet, which only some phones can, and keeps all of it in one library with one set of playlists and one calendar. It isn't a finished gadget: it is firmware you put on a touch-screen board, and can be tried as a Mac or iPhone app first. It isn't a hi-fi speaker: it has a small one built in. It hasn't been tried on a real board yet.](docs/comparison.png)

## What it does

Tape Deck is firmware for two small touch-screen boards, the Espressif [**ESP32-S31-Korvo-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-korvo-1/user_guide.html) and the
Waveshare [**ESP32-S31-Touch-LCD-4.3C**](https://www.waveshare.com/product/iot-communication/esp32-s31-touch-lcd-4.3c.htm). It looks and works like a cassette deck.
Bringing it up on hardware has started: a smaller deck runs on the Espressif **ESP32-S31-Function-CoreBoard-1**, which has no display, so its screen is a web page ([what it does, and how to try it](#on-a-real-esp32-s31-the-function-coreboard-1)).
Two more ESP32-S31 boards are [planned](#hardware-you-need): one from Guition and the ESP32-S31-NRV16, a knob with a display.

**Tape Deck is a Mac app, too**, no board needed: the same screens and the same code in a window, with the Mac's
microphones, speakers and network, and a file as the SD card. It plays, records from microphones and the radio, sings along and keeps the library and its history.
Only the deck's own Bluetooth and USB are missing, so it can't record a phone. [How to build it](#the-deck-on-a-mac). There is an [iPhone version](#the-deck-on-an-iphone), too.

**Record** what you hear onto a microSD card. Songs from a phone or the radio become a file each, with title and artist.

| Record from | Saved as |
|---|---|
| A phone, over Bluetooth: it sees the deck as a speaker | M4A, exactly the AAC the phone sent. Opus if it sends none |
| Internet radio | MP3 or M4A, exactly as the station sends it |
| The deck's own microphones | Opus, WAV or FLAC |
| USB microphones and audio interfaces | Opus; or FLAC (up to 8 inputs) and WAV (up to 32), up to 192 kHz |
| A Bluetooth headset's microphone | Opus, WAV or FLAC, in call quality |

**Play** it through a Bluetooth speaker, a USB speaker or the deck's own.

| Play from | Formats |
|---|---|
| The card: your recordings, and any music you copy to it | MP3, M4A (AAC, or Apple Lossless up to 24 bits and 192 kHz), Opus, Ogg Vorbis, FLAC, WAV, AIFF |
| Internet radio, from all over the world | MP3, AAC |
| A music server at home (Subsonic, Navidrome, DLNA) | The same as from the card, as the files are; a Subsonic server turns anything else into MP3 |

**Karaoke:** timed lyrics light up line by line, or word by word where the song has the times. The **VOCALS** fader turns the singer down, or off,
while the song plays. The iPhone and Mac apps do that live with any song that has lyrics. A board needs a karaoke copy of the song, which the apps make:
one Opus file with music and voice apart. The original stays as it is, and a music server can hold the copies, too. [More in the manual](docs/MANUAL.md#lyrics-and-karaoke). The **SING** button mixes your voice into the music through a live
microphone, with reverb if you like.

**The library** has all of it in one place: recordings, your own files and the server's songs, by artist, album, genre, decade or by what it sounds like. Filters narrow it down, and stay for the next time.
The library also remembers: its **history** is a calendar and a diary of every song you played, recorded or added, also from
the radio. Tap a song to hear it again, or play a whole day; a radio song only if you recorded it.

It **identifies music offline:** when a song of your library plays in the room, on a record player or a neighbor's radio, the deck knows it by its sound and adds it to the history. No internet, no account, and no sound
leaves the deck.

A **workbench** converts recordings, adds an equalizer, compression or reverb, filters noise out of speech and finds duplicates.

How to use each part is in the [manual](docs/MANUAL.md), and [docs/FEATURES.md](docs/FEATURES.md) is the full specification.

## Hardware you need

None to try it: see [The deck on a Mac](#the-deck-on-a-mac). For the real thing:

| Part | Notes |
|------|-------|
| One of these boards | Both have the same module and an 800 × 480 touch LCD. |
| · [**Espressif ESP32-S31-Korvo-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-korvo-1/user_guide.html) | ESP32-S31-WROOM-3 module (dual-core RISC-V, 16 MB flash, 16 MB PSRAM, Bluetooth Classic + LE). Comes with the 4.3" 800 × 480 touch LCD subboard (ESP32-S3-LCD-EV-Board-SUB3) that the UI is drawn for. |
| · [**Waveshare ESP32-S31-Touch-LCD-4.3C**](https://www.waveshare.com/product/iot-communication/esp32-s31-touch-lcd-4.3c.htm) | Same module, 4.3" 800 × 480 touch LCD with a switchable backlight, and a Li-ion charger with a fuel gauge, so the top bar shows the battery level. Sold in three versions: **-BOX** has a case and a battery, **-BOX-EN** a case but no battery, the plain one neither. No volume keys: **VOL−/VOL+** appear on screen while playing. |
| · **Espressif ESP32-S31-Function-CoreBoard-1** | Same module, but no display and no card slot: its screen is a web page, a USB memory stick is its card. **The board the firmware runs on today**, as a smaller deck: [what it does and how to try it](#on-a-real-esp32-s31-the-function-coreboard-1). |
| · Planned: [**Guition ESP32-S31 4.3" IPS touch display board**](https://www.guition.com/esp32s31-display-module-/esp32-s31-4-3-inch-display-module) and the [**ESP32-S31-NRV16 knob board**](https://www.aliexpress.us/item/3256813478020992.html), named after [its chip](https://www.espressif.com/en/products/socs/esp32-s31), with a round 1.8" touch display in a knob | Both are ordered. The firmware doesn't support them yet. |
| microSD card | Holds the library. SDHC (FAT32) or SDXC (exFAT) up to 2 TB, as sold. |
| USB-C cable | For flashing and logs: the **UART** port on the Korvo-1, the Type-C port on the Waveshare. |
| USB microphone or speaker (optional) | Up to 32 channels, USB Audio Class 1.0 or 2.0. The Korvo-1 has a USB-A socket. The Waveshare's host port **J3** is a 4-pin MX1.25 connector, so it needs an MX1.25-to-USB-A-socket cable; check the pin order first, 5 V is always on. |
| Bluetooth speaker | For PLAY. Any A2DP speaker; AAC-capable ones get the recording untouched. |

> ### Hardware bring-up has started
> Tape Deck is in daily use as a [Mac](#the-deck-on-a-mac) and an iPhone app. Both run the deck's own code, so nearly all of it is tried
> there every day: the screens, playing, recording, the library, sharing between Tape Decks and recognizing music.
>
> Since the end of December 2026 the firmware also runs on a real ESP32-S31, the Function-CoreBoard-1. It plays from its library, records
> what a phone plays and plays to a Bluetooth speaker. It is a smaller deck than the one in the pictures above:
> [what fits on the chip so far](#on-a-real-esp32-s31-the-function-coreboard-1), and how to try it.
>
> The two boards with a display build but are still on their way, so display and touch on the real thing come next. Reports and fixes are welcome.

## On a real ESP32-S31: the Function-CoreBoard-1

This is where the firmware is being brought up. Everything found on the way, with figures, is in [docs/BRINGUP.md](docs/BRINGUP.md).

### The board

The **Espressif ESP32-S31-Function-CoreBoard-1** is a bare development board for the ESP32-S31-WROOM-3 module:

| | |
|---|---|
| Chip | ESP32-S31: two RISC-V cores, 512 KB of internal RAM, 16 MB of PSRAM, 16 MB of flash, Wi-Fi, Bluetooth Classic and LE |
| Sound | ES8311 codec, an NS4150B amplifier for a small speaker, one microphone (far too quiet as the board comes, probably not powered) |
| USB | A Type-A host socket, limited to 0.5 A: the memory stick goes here. A Type-C socket for flashing and the console |
| Others | An RGB LED, the BOOT button, Ethernet (not used) |
| Missing | Display, touch, card slot, clock chip, battery |

So the deck does without them. Its screen, 480 × 800 and upright, is served as a web page over Wi-Fi that takes taps, scrolling and typing. A USB memory
stick stands in for the card. The time comes from the network, once a time zone is picked.

### What this deck does, and what it leaves out

The chip's 512 KB of internal memory is the tight spot: Bluetooth and Wi-Fi together take most of it. So the board builds are a subset, each part
left out behind a switch in [src/CMakeLists.txt](src/CMakeLists.txt). The Mac and iPhone apps keep everything.

| It does | |
|---|---|
| The library | Your songs from the stick, with covers. Filters by artist, album, year, sound and the rest; best matches first; newest first |
| Playing | MP3, AAC, Apple Lossless, Opus, Vorbis, FLAC, WAV and AIFF, through the board's speaker or a Bluetooth speaker. Lyrics that are in the files or beside them, in time with the song |
| Recording from a phone | The deck is a Bluetooth speaker to the phone, calls the phone by itself, and writes each song as it arrives, untouched, with its title, artist and cover. You hear it on the board's speaker meanwhile, and the phone's volume keys set the level |
| A Tape Deck group | Joining your other Tape Decks over Wi-Fi to share the library and play their songs. Built, not tried on the board yet |

| Left out on the boards | Switch |
|---|---|
| Internet radio and recording it; HTTPS altogether | `TD_NO_RADIO`, `TD_NO_HTTPS` |
| Looking up lyrics and covers on the internet | `TD_NO_LYRICS_FIND`, `TD_NO_COVER_FIND` |
| The ear (what is playing in the room?) and making audio prints | `TD_NO_EAR`, `TD_NO_PRINTS` |
| The workbench | `TD_NO_WORKBENCH` |
| The deck screen with the cassette, the case, the history screen, the greeting at the start | `TD_NO_DECK`, `TD_NO_BOOT_SCREEN` |
| Most settings, music servers in the house, DLNA | `TD_FEW_SETTINGS`, `TD_NO_DLNA` |
| USB microphones and USB speakers | `TD_NO_USB_SOUND` |
| New firmware over the network | `TD_NO_UPDATE` |

It starts on the library. The gear at the top opens what is left of the settings: the Tape Deck group, Wi-Fi, the clock and the time zone.

### Flash it and try it

You need the board, a USB-C cable that carries data, a USB memory stick (FAT32 or exFAT), a small speaker on the board's speaker connector, and a
Wi-Fi network. [Set up once](#set-up-once) first; the commands below are for the **PlatformIO Core CLI** terminal, in the project's folder.

1. **Put songs on the stick**, on a computer: into a folder `TapeDeck/Library/`, in any folders you like. [Which files, and how they are sorted](docs/MANUAL.md#your-own-music).
2. **Flash.** Connect the board's USB-C socket to the computer. The first build takes a long while, and the flashing itself three to four minutes.
   ```bash
   pio run -e coreboard1 -t upload
   ```
3. **Get to its screen.** A deck that can join no Wi-Fi network makes one itself: open, called **Tape Deck**. Give it a minute after flashing, join that
   network with a computer or a phone, and open `http://192.168.4.1/`. That page is the deck's screen: it takes taps, scrolling and typing.
4. **Tell it your Wi-Fi.** Tap the gear, then **Wi-Fi**, then **Another network**, and type your network's name and password. The deck leaves its own
   network and joins yours, so join yours again as well. It keeps the network in its own flash; nothing is written into the source. If it can't
   join, its own network comes back after a short while.

   Or over the USB cable, with [tools/headless/deck.py](tools/headless/deck.py) and PlatformIO's Python (on Windows `%USERPROFILE%\.platformio\penv\Scripts\python.exe`, and add `--port` and the port's name):
   ```bash
   ~/.platformio/penv/bin/python tools/headless/deck.py wifi "My Network" "its password"
   ```
5. **Open its screen on your network:** `http://tapedeck.local/` in a browser. If that name isn't found, this says the address:
   ```bash
   ~/.platformio/penv/bin/python tools/headless/deck.py ip
   ```
6. **Plug in the stick.** The deck reads it in the background; songs appear in the library as it finds them. The round key in front of a song or an album plays it.
7. **Record from your phone.** Tap the line with the song's name at the bottom, then **Record from Bluetooth**. The LED blinks blue. Pick **Tape Deck** in the
   phone's Bluetooth settings and play something: the LED blinks red until sound arrives, then stays red, and each song lands in the library. The next
   time the deck calls the phone itself. The small Bluetooth key on that screen is for another phone.
8. **A Bluetooth speaker:** the same list, **Bluetooth speaker**, with the speaker in pairing mode. Later that row carries the speaker's name and calls it; the **+** beside it is for another one.

The deck's own network has no password, so anyone near it can open its screen while it is up. It goes away once the deck is on yours.

`deck.py` can also take a picture of the screen, tap and swipe, and show the console (`deck.py log`): its first lines say how.

**Known so far:** the memory stick sometimes doesn't answer after a restart (pull it out and put it back); sound can skip now and then; with a
Bluetooth speaker left on while recording from a phone, the Bluetooth controller has hung once. The list, with what was measured: [docs/BRINGUP.md](docs/BRINGUP.md).

## Build and flash

You need [VS Code](https://code.visualstudio.com/) with one extension, [Git](https://git-scm.com/downloads), about 10 GB of free disk space and a USB-C cable that carries data.

### Set up once

1. In VS Code, open **Extensions** and install **pioarduino IDE**, a version of PlatformIO for newer ESP32 chips. The regular **PlatformIO IDE** extension
   (Core 6.1+) should work too, but install only one of them: they can clash.
2. Wait until it has finished installing, then restart VS Code.
3. Get the code. On Windows, use a short path such as `C:\TapeDeck`.
   ```bash
   mkdir -p ~/Projects && cd ~/Projects
   git clone --recurse-submodules https://github.com/davidcode26/TapeDeck.git
   ```
4. Choose **File › Open Folder** and pick `TapeDeck`, the folder with `platformio.ini` in it.

> **Keep the project out of iCloud Drive.** When `~/Documents` syncs to iCloud, the file provider makes
> thousands of `name 2.c` copies inside `managed_components/` and breaks the build. Move the folder
> somewhere that doesn't sync (e.g. `~/Projects/TapeDeck`), or delete `managed_components/` before building.

### Without building it yourself

GitHub builds the newest version for both boards. The files are under [Releases](https://github.com/davidcode26/TapeDeck/releases/tag/latest-build), with a note on which one goes where.

A deck that runs already can fetch it itself: **Settings › ABOUT › CHECK FOR UPDATE**. It looks at GitHub only then, asks before it installs, and restarts at the end; songs,
settings, networks and paired devices stay. Until the new firmware is complete and checked the old one isn't touched, and if the new one doesn't get going, the next start brings the
old one back. Let it run for ten seconds after the restart: switched off sooner, it goes back as well.

The Function-CoreBoard-1 is not among these yet, and its build has no update over the network: build it and flash it over USB.

### Build

Click the environment name in the bar at the bottom of VS Code and pick your board, then click **✓ (Build)**.

| Board | Environment | With debug output |
|-------|-------------|-------------------|
| Espressif ESP32-S31-Korvo-1 | `korvo1` (the default) | `korvo1-debug` |
| Waveshare ESP32-S31-Touch-LCD-4.3C | `ws43c` | `ws43c-debug` |
| Espressif ESP32-S31-Function-CoreBoard-1 | `coreboard1` | |

The first build downloads several GB of tools; later ones are much faster. The project pins the pioarduino platform (ESP-IDF v6.1.1), because the official
platform has no ESP32-S31 board yet.

### Flash

1. Connect the board. **Korvo-1:** use the USB-C port marked **UART** (the other one is power only) and slide the power switch to **ON**. **Waveshare:** use its USB-C port.
2. Click **→ (Upload)**. It normally finds the port by itself.
3. Click the **plug (Serial Monitor)** for the board's log. Press **RESET** to see it from the start.

Or in a terminal (**PlatformIO Core CLI** in the extension's sidebar), all in one go; Ctrl+C closes the log:

```bash
pio run -e korvo1 -t upload -t monitor
```

```bash
pio run -e ws43c -t upload -t monitor
```

```bash
pio run -e coreboard1 -t upload -t monitor
```

Then insert a microSD card, and [try it](#try-it). The Function-CoreBoard-1 has [steps of its own](#flash-it-and-try-it). On the Waveshare board only **BOOT** is a usable button: see [its buttons and battery](docs/MANUAL.md#buttons-and-battery-on-the-waveshare-board).

### If flashing doesn't work

- **It can't connect:** hold **BOOT**, tap **RESET**, release **BOOT**, and upload again.
- **There is no port:** try another cable first, many only charge. On Linux you may need permission for the port: `sudo usermod -aG dialout $USER`, then log out and back in.
- **The port is busy:** close the Serial Monitor.
- **It stops partway:** change `upload_speed` in `platformio.ini` from `921600` to `460800`.
- **The screen stays dark, or the board keeps restarting:** flash the debug environment and open an issue with the log.

## Try it

1. Insert a microSD card, exFAT or FAT32, as it comes from the shop.
2. Press **SET**, or **REC** on the screen. The deck shows *READY* and appears on your phone as **Tape Deck**: pick it there, and tap **ALLOW** on the deck.
3. Play music on the phone. Recording starts by itself, and each song becomes a file with its title, artist and cover.
4. Press **PLAY** to hear it on the deck's own speaker. For a Bluetooth speaker, tap the list at the top right, then **FIND ANOTHER**.

All the rest is in the **[manual](docs/MANUAL.md)**:

| | |
|---|---|
| **Recording** | [Try recording](docs/MANUAL.md#try-recording) · [Record with the microphones](docs/MANUAL.md#record-with-the-microphones) |
| **Playing** | [Try playing](docs/MANUAL.md#try-playing) · [Lyrics and karaoke](docs/MANUAL.md#lyrics-and-karaoke) · [Your own music](docs/MANUAL.md#your-own-music) · [Soundscapes](docs/MANUAL.md#soundscapes) |
| **The library** | [What a song is](docs/MANUAL.md#what-a-song-is) · [Name a recording](docs/MANUAL.md#name-a-recording) · [History](docs/MANUAL.md#history) · [The workbench](docs/MANUAL.md#the-workbench) |
| **Listening and sharing** | [What is playing here?](docs/MANUAL.md#what-is-playing-here) · [Sharing between your Tape Decks](docs/MANUAL.md#sharing-between-your-tape-decks) |
| **From the network** | [Internet radio](docs/MANUAL.md#internet-radio) · [Music from your own server](docs/MANUAL.md#music-from-your-own-server) · [Wi-Fi](docs/MANUAL.md#wi-fi) |
| **The deck itself** | [Settings](docs/MANUAL.md#settings) · [When the card is full](docs/MANUAL.md#when-the-card-is-full) · [Buttons and battery on the Waveshare board](docs/MANUAL.md#buttons-and-battery-on-the-waveshare-board) |
| **The apps** | [The deck on a Mac](docs/MANUAL.md#the-deck-on-a-mac) · [The deck on an iPhone](docs/MANUAL.md#the-deck-on-an-iphone) |

## The deck on a Mac

The same screens and the same code in a window, with the Mac's microphones, speakers and network, and a folder of the Mac as the SD card. It needs the command line tools and some of the firmware's libraries:

```bash
python3 tools/libs/fetch.py
```

```bash
sh mac/build.sh
```

What it can do, and what is different from a board: [The deck on a Mac](docs/MANUAL.md#the-deck-on-a-mac) in the manual.

## The deck on an iPhone

The same code as an iPhone app, held upright. It needs iOS 17, a Mac with Xcode and an Apple account, which can be a free one:

```bash
sh ios/build.sh
```

The steps before that, and how music gets onto the phone: [The deck on an iPhone](docs/MANUAL.md#the-deck-on-an-iphone) in the manual.

## For developers

The tests, which GitHub runs after each push, and what is in which folder: [docs/DEVELOPING.md](docs/DEVELOPING.md). How Tape Decks share and recognize music: [docs/SYNC.md](docs/SYNC.md).
What could become a library of its own: [docs/LIBRARIES.md](docs/LIBRARIES.md). What Tape Deck sends anywhere at all: [PRIVACY.md](PRIVACY.md).

## License

Tape Deck is licensed under the [Apache License 2.0](LICENSE). See [NOTICE](NOTICE).

### Music and copyright

Tape Deck can record and copy music. What you may do with music that isn't yours depends on where you live and what you do with it. To read more, all of it about the law in the United States:

- Electronic Frontier Foundation: [Fair Use](https://www.eff.org/issues/intellectual-property), [File Sharing](https://www.eff.org/issues/file-sharing) and
  [Teaching Copyright](https://www.eff.org/teachingcopyright), whose [handouts](https://www.eff.org/teachingcopyright/handouts) include questions and answers on fair use
- U.S. Copyright Office: [Fair Use Index](https://www.copyright.gov/fair-use/), court decisions that can be searched, on music and on changing formats among others

None of this is legal advice.

## Credits

Tape Deck builds on:

| Project | Used for | License |
|---------|----------|---------|
| [ESP-IDF](https://github.com/espressif/esp-idf) | SDK, Bluedroid Bluetooth stack (patched by `tools/bt_patch`) | Apache-2.0 |
| [esp_audio_codec](https://components.espressif.com/components/espressif/esp_audio_codec) | AAC, SBC and Opus encoders/decoders, and those for MP3, Apple Lossless and Vorbis | Espressif Modified MIT: prebuilt libraries, use only with Espressif chips |
| [esp_muxer](https://components.espressif.com/components/espressif/esp_muxer) | Component dependency | Espressif Modified MIT |
| [Opus](https://opus-codec.org) | Its encoder and decoder in the Mac and iPhone apps | BSD-3-Clause |
| [LVGL](https://lvgl.io) | User interface | MIT |
| [ESP32-S31-Korvo-1 BSP](https://components.espressif.com/components/espressif/esp32_s31_korvo_1), [esp_codec_dev](https://components.espressif.com/components/espressif/esp_codec_dev) | Display, touch, SD, buttons, LED, audio codec | Apache-2.0 |
| [esp_lcd_touch_gt911](https://components.espressif.com/components/espressif/esp_lcd_touch_gt911) | Touch on the Waveshare board | Apache-2.0 |
| [waveshare_boards](https://github.com/waveshareteam/waveshare_boards) | Pin map and LCD timings for the Waveshare board (not a dependency) | Apache-2.0 |

None of these are stored in this repository. The ESP-IDF component manager downloads them at
build time (versions are pinned in `dependencies.lock`), and each keeps its own license.
