# Tape Deck

**Your own music and the radio stations of the world, in one library.** As firmware for a small ESP32-S31 board, and as an app for iPhone, Mac and Android.

**[How to use the app](https://davidcode26.github.io/TapeDeck/)** · [The app](#the-app) · [Get it for Android](#get-it-for-android) · [The board](#the-board-esp32-s31-function-coreboard-1) · [Boards to come](#boards-to-come) · [Build and flash](#build-and-flash)

| | |
|:---:|:---:|
| ![The library: albums with their covers, one of them open with its songs, and the song that plays marked](docs/screens/app-library.png)<br>The library: albums, artists, songs | ![A song's page: its large cover, its section A, and words for how it sounds](docs/screens/app-song.png)<br>A song: its cover, its sections, how it sounds |
| ![The filters by mood](docs/screens/app-moods.png)<br>Find music by mood, instrument, style or voice | ![The most popular radio stations, one of them playing, two marked as favorites](docs/screens/app-radio.png)<br>Internet radio |

*The app, in its App Store version. The songs and their covers were made with AI for these pictures; the radio stations are real ones.*

![Checklist comparing Tape Deck on the S31 board and the Tape Deck app for iPhone, Mac and Android with an internet radio, a media player and a phone with apps. Both Tape Decks play your music files, internet radio and to a Bluetooth speaker, and show covers and lyrics in time; both have no ads, account or tracking and are open source. Only the board records what a phone is playing, and it takes songs from any browser. Both find songs by mood, style and instrument; for that the app listens to the songs first, and the board has it from the app. Only the app knows the sections of a song, and the song playing in the room without the internet. Your devices share what they know of your songs (tags, plays and lists) over your own Wi-Fi; the songs themselves aren't copied, but can be streamed from one to the other. Tape Deck isn't a finished gadget, isn't a microphone recorder yet, and isn't a music service.](docs/comparison.png)

## Two versions

| | The app | The board |
|---|---|---|
| Runs on | iPhone (iOS 17), Mac, and Android phones (Android 11, 64-bit ARM) | Espressif [ESP32-S31-Function-CoreBoard-1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-function-coreboard-1/user_guide.html) |
| Its screen | The phone's, or a window on the Mac | A web page, in any browser on your Wi-Fi |
| Your songs are | In the app | On a USB memory stick |
| Good at | Finding music by how it sounds, recognizing what is on in the room | Recording what a phone plays |

Both are made from the same code, and look alike. **Next are boards with a touch screen built in and with microphones to record from:** [boards to come](#boards-to-come).

## The app

**We are working on getting the iPhone app into the App Store and the Android app into Google Play.** Until then, the Android app can be [downloaded from GitHub](#get-it-for-android), and the iPhone and Mac apps can be [built from the code](#build-the-app).

This is what the App Store version does. Internet radio, and lyrics for the songs that the app itself plays, come with the version after 1.0.

| | |
|---|---|
| **Your own files** | MP3, AAC, Apple Lossless, FLAC, Opus, Ogg Vorbis, WMA (not copy protected), WAV and AIFF, brought in from the Files app, a cloud drive or the Mac's Finder. Songs, albums and artists, with a large cover under a song's or an album's **ⓘ** |
| **Finds music by its sound** | An AI on your device listens to each song once. Then you can filter by mood, instrument, voice, style and tempo, besides artist, album, genre, year and the rest. The best matches come first, and filters can be saved |
| **Sections of a song** | It hears where a song changes and which sections are alike: A, B, A'. Play from any of them, or look for others that sound **similar** |
| **Internet radio** | Under **FILTER**, **Radio**: stations by location, genre and name, the most popular ones, and your favorites always at the top |
| **What is playing here?** | Tap the ear, and it recognizes the songs of your library in the room, by their sound and without the internet |
| **Lyrics in time** | Those in your files or in an `.lrc` file beside them, for what the app plays and for what the ear hears |
| **Soundscapes** | Surf, rain and more, made as they play, from a small text file |
| **Siri** | On the iPhone: ask for a song, an album, an artist or a station |
| **A Tape Deck group** | Your devices share what is known about your songs over your own Wi-Fi, and play each other's songs. Nothing goes through the internet, and no song is copied |

It has no account, no ads and no tracking, and it doesn't record. How to use it: [the guide](https://davidcode26.github.io/TapeDeck/). What it sends anywhere: [its privacy policy](https://davidcode26.github.io/TapeDeck/privacy.html).

### Get it for Android

**[Download the latest build](https://github.com/davidcode26/TapeDeck/releases/download/latest-build/TapeDeck.apk)**, made by GitHub after each change to the code. It is an early version, for Android 11 or newer, and tried on one phone so far, a Pixel 11.

Tap that link on the phone, and open **TapeDeck.apk** when it is there. Android asks whether the browser may install apps: allow it. Older builds are kept for 14 days with [the runs that made them](https://github.com/davidcode26/TapeDeck/actions/workflows/android.yml), under **Artifacts**, for those who are signed in to GitHub.

Voice requests aren't in the Android app yet. Two more things are different from the version that is meant for Google Play:

- **It doesn't listen to your songs,** because the AI for that isn't in the project. What the iPhone or Mac app of the same [group](#the-app) has found out about them, it uses.
- **To install a newer build, remove the old one first.** Each is signed with a key of its own. That also deletes the songs in the app, so keep them elsewhere too.

## The board: ESP32-S31-Function-CoreBoard-1

The firmware has run on this board since the end of December 2026. It works, and isn't finished: [what is known so far](#known-so-far).

| | |
|:---:|:---:|
| ![Recording from a phone: the song's cover, title and artist, and how far it is](docs/screens/board-recording.png)<br>Recording what a phone plays | ![The list that comes up from the player: volume, Internal Speaker, Bluetooth speaker, My iPhone](docs/screens/board-outputs.png)<br>Where it plays, and what it records from |
| ![Find a speaker: a tuning dial with a list of Bluetooth speakers and their signal](docs/screens/board-speakers.png)<br>Finding a Bluetooth speaker | ![Wi-Fi: connected to a network, with others in the list](docs/screens/board-wifi.png)<br>Picking the Wi-Fi network |

*The board's screens, drawn by its own code on a Mac. The songs, speakers and networks are made up.*

| It does | |
|---|---|
| **The library** | Your songs from the stick, with covers. Filters by artist, album, genre, year and the rest; by sound, too, for songs that the app of the same [group](#the-app) has listened to. Best matches first |
| **Playing** | MP3, AAC, Apple Lossless, Opus, Ogg Vorbis, WMA (not copy protected), FLAC, WAV and AIFF, through the board's speaker or a Bluetooth speaker. Lyrics that are in the files or beside them, in time with the song |
| **Internet radio** | Under **FILTER**, **Radio**: by location, genre and name, the most popular ones, and your favorites always at the top. MP3 and AAC stations |
| **Recording from a phone** | The deck is a Bluetooth speaker to the phone. It writes each song as it arrives, as a file with title, artist and cover, and plays it on its speaker meanwhile |
| **Songs over the web page** | From the computer to the stick, whole folders too, and back |
| **Wi-Fi** | It makes a network of its own until it knows yours, so it can be set up from a phone |
| **Network cable** | While one is in, the Wi-Fi is off; out again, it comes back by itself |
| **A Tape Deck group** | Sharing the library with your other Tape Decks. Built, not tried on this board yet |

The board:

| | |
|---|---|
| Chip | ESP32-S31 on an ESP32-S31-WROOM-3 module: two RISC-V cores, 512 KB of internal RAM, 16 MB of PSRAM, 16 MB of flash, Wi-Fi, Bluetooth Classic and LE |
| Sound | ES8311 codec and an amplifier for a small speaker. Its one microphone is far too quiet to record with |
| USB | A Type-A host socket for the memory stick, limited to 0.5 A. A Type-C socket for flashing and the console |
| Missing | Display, touch, card slot, clock chip, battery. The time comes from the network, once a time zone is picked |

### A case to print

[enclosure/](enclosure/README.md) has a 3D-printed case for this board, an InnoMaker AMP Pro Mini amplifier (MA12070P) and one Waveshare 8Ω 5W speaker. One USB-C charger powers all of it, through two small boards in the case. It is designed but not printed yet, so start with its small fit test. It doesn't fit the boards with a screen.

### Flash it and try it

You need the board, a USB-C cable that carries data, a USB memory stick (FAT32 or exFAT), a small speaker on the board's speaker connector, and a
Wi-Fi network. [Set up once](#set-up-once) first; the commands below are for the **PlatformIO Core CLI** terminal, in the project's folder.

1. **Put songs on the stick**, on a computer: into a folder `TapeDeck/Library/`, in any folders you like. [Which files, and how they are sorted](docs/MANUAL.md#your-own-music).
2. **Flash.** Connect the board's USB-C socket to the computer. The first build takes a long while, and the flashing itself about a minute.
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
5. **Open its screen on your network:** `http://tapedeck.local/` in a browser. With more than one deck on the network, use the name in its Settings instead, such as `http://tapedeck-3f2a.local/`. If that name isn't found, this says the address:
   ```bash
   ~/.platformio/penv/bin/python tools/headless/deck.py ip
   ```
6. **Plug in the stick.** The deck reads it in the background; songs appear in the library as it finds them. The round key in front of a song or an album plays it.
7. **Record from your phone.** Tap the line with the song's name at the bottom, then **Record from Bluetooth**. The LED blinks blue. Pick **Tape Deck** in the
   phone's Bluetooth settings and play something: the LED blinks red until sound arrives, then stays red, and each song lands in the library. The next
   time the deck calls the phone itself; if it doesn't answer, pick **Tape Deck** on the phone. The **+** beside that row is for another phone.
8. **A Bluetooth speaker:** the same list, **Bluetooth speaker**, with the speaker in pairing mode. Later that row carries the speaker's name and calls it; the **+** beside it is for another one.

The deck's own network has no password, so anyone near it can open its screen while it is up. It goes away once the deck is on yours.

`deck.py` can also take a picture of the screen, tap and swipe, and show the console (`deck.py log`): its first lines say how.

### Known so far

- Recording from a phone works with an iPhone. With the one iPad tried, the Bluetooth link ends soon after the music starts.
- The memory stick sometimes stops answering. The deck tries to bring it back by itself; if that fails, pull it out and put it back. Some sticks also have slow spells. The board's RGB LED is dim green while the stick is read, dim red while it is written to, and blinks slowly green when it is gone.
- With a Bluetooth speaker left on while recording from a phone, the Bluetooth controller has hung once.

The whole list, with what was measured: [docs/BRINGUP.md](docs/BRINGUP.md).

## Boards to come

These have a **touch screen** of their own. With the first two, Tape Deck is also expected to **record from microphones**. Nothing of that has been tried on real hardware yet.

| Board | | Firmware |
|---|---|---|
| [**Espressif ESP32-S31-Korvo-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-korvo-1/user_guide.html) | With the 4.3" 800 × 480 touch LCD. MicroSD card | Builds, not tried |
| [**Waveshare ESP32-S31-Touch-LCD-4.3C**](https://www.waveshare.com/product/iot-communication/esp32-s31-touch-lcd-4.3c.htm) | 4.3" 800 × 480 touch LCD, microSD card, and a charger for a battery | Builds, not tried |
| [**Guition ESP32-S31 4.3"**](https://www.guition.com/esp32s31-display-module-/esp32-s31-4-3-inch-display-module) | 4.3" touch LCD | Planned |
| [**ESP32-S31-NRV16**](https://www.aliexpress.us/item/3256813478020992.html) | A knob with a round 1.8" touch display | Planned |

All of them use the same chip as the Function-CoreBoard-1.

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

### Build

Click the environment name in the bar at the bottom of VS Code and pick your board, then click **✓ (Build)**.

| Board | Environment |
|-------|-------------|
| Espressif ESP32-S31-Function-CoreBoard-1 | `coreboard1` |
| Espressif ESP32-S31-Korvo-1, not tried yet | `korvo1` (the default) |
| Waveshare ESP32-S31-Touch-LCD-4.3C, not tried yet | `ws43c` |

The first build downloads several GB of tools; later ones are much faster. The project pins the pioarduino platform (ESP-IDF v6.1.1), because the official
platform has no ESP32-S31 board yet.

### Flash

1. Connect the board: on the Function-CoreBoard-1 its USB-C socket.
2. Click **→ (Upload)**. It normally finds the port by itself.
3. Click the **plug (Serial Monitor)** for the board's log.

Or in a terminal (**PlatformIO Core CLI** in the extension's sidebar), all in one go; Ctrl+C closes the log:

```bash
pio run -e coreboard1 -t upload -t monitor
```

Then [try it](#flash-it-and-try-it).

### If flashing doesn't work

- **It can't connect:** hold **BOOT**, tap **RESET**, release **BOOT**, and upload again.
- **There is no port:** try another cable first, many only charge. On Linux you may need permission for the port: `sudo usermod -aG dialout $USER`, then log out and back in.
- **The port is busy:** close the Serial Monitor.
- **It stops partway:** change `upload_speed` in `platformio.ini` from `921600` to `460800`.
- **The board keeps restarting:** open an issue with the log.

### Build the app

The Mac and iPhone apps need a Mac with Xcode or its command line tools. All of them need some of the firmware's libraries:

```bash
python3 tools/libs/fetch.py
```

For the Mac, the App Store version. The script opens it when it is done:

```bash
sh mac/build.sh store
```

For an iPhone with iOS 17, with an Apple account in Xcode, which can be a free one:

```bash
sh ios/build.sh store
```

For Android, on a Mac or Linux, with the Android SDK and its NDK: what it needs is at the top of [android/build.sh](android/build.sh), and how the app is made in [docs/ANDROID.md](docs/ANDROID.md).

```bash
sh android/build.sh
```

For the iPhone, the steps before that are in the manual: [the deck on an iPhone](docs/MANUAL.md#the-deck-on-an-iphone). Without `store`, the scripts for the Mac and the iPhone build a larger version, with parts that are being tried out or reworked and that neither the App Store version nor the board has.
The [manual](docs/MANUAL.md) and [docs/FEATURES.md](docs/FEATURES.md) describe that one.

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
| [Opus](https://opus-codec.org) | Its encoder and decoder in the apps | BSD-3-Clause |
| [FFmpeg](https://ffmpeg.org) 8.1.4 | Its WMA decoder, changed: [`components/wma`](components/wma/README.md) | LGPL-2.1-or-later |
| [LVGL](https://lvgl.io) | User interface | MIT |
| [ESP32-S31-Korvo-1 BSP](https://components.espressif.com/components/espressif/esp32_s31_korvo_1), [esp_codec_dev](https://components.espressif.com/components/espressif/esp_codec_dev) | Display, touch, SD, buttons, LED, audio codec | Apache-2.0 |
| [esp_lcd_touch_gt911](https://components.espressif.com/components/espressif/esp_lcd_touch_gt911) | Touch on the Waveshare board | Apache-2.0 |
| [waveshare_boards](https://github.com/waveshareteam/waveshare_boards) | Pin map and LCD timings for the Waveshare board (not a dependency) | Apache-2.0 |

With two exceptions, none of these are stored in this repository. The WMA decoder is in `components/wma`, under its own license, and `tools/bt_patch/files/libbredr_app.a` is Espressif's Bluetooth controller library for the ESP32-S31 in the version they
repaired (Apache-2.0), until an ESP-IDF comes with it. The ESP-IDF component manager downloads the others at
build time (versions are pinned in `dependencies.lock`), and each keeps its own license.
