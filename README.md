# Tape Deck

**Record off the radio with Tape Deck.**

Tape Deck is firmware for the Espressif **ESP32-S31-Korvo-1**. It appears on your phone as a Bluetooth speaker
called *Tape Deck*, records whatever you play to microSD as tagged files with album art, and plays them back
to any Bluetooth speaker. The UI looks like a cassette deck.

- `TYPE I · DIRECT`: AAC from the phone is remuxed into `.m4a` bit-for-bit (no extra loss)
- `TYPE II · OPUS`: the best codec the phone offers is decoded and re-encoded to Opus

See [docs/FEATURES.md](docs/FEATURES.md) for the full specification.

## Hardware you need

| Part | Notes |
|------|-------|
| **Espressif ESP32-S31-Korvo-1** dev board | ESP32-S31-WROOM-3 module (dual-core RISC-V, 16 MB flash, 16 MB PSRAM, Bluetooth Classic + LE). Comes with the 4.3" 800 × 480 touch LCD subboard (ESP32-S3-LCD-EV-Board-SUB3) that the UI is drawn for. |
| microSD card | Holds the library. SDHC/SDXC, FAT32 or exFAT. |
| USB-C cable | Into the board's **UART** port, for flashing and logs. |
| Bluetooth speaker | For PLAY. Any A2DP speaker; AAC-capable ones get the recording untouched. |

> ### ⚠️ Not yet tested on hardware
> I don't have an ESP32-S31-Korvo-1 yet, so **none of this firmware has run on a real board.**
> It compiles cleanly against ESP-IDF v6.1.1, and the portable parts (file writers and readers,
> resampler, library, cover-art parsing) pass host tests on a Mac against Apple's own encoders.
> Everything that touches the radio, display, touch, buttons or SD card is untested. That
> includes the patched Bluetooth stack that sends track info and cover art to speakers.
> Expect bring-up bugs; reports and fixes are welcome.

## Build

Requires PlatformIO Core 6.1+. The project pins the pioarduino platform (ESP-IDF v6.1.1) because the official
platform has no ESP32-S31 board yet.

```bash
pio run -e korvo1
```

```bash
pio run -e korvo1 -t upload -t monitor
```

Use the **UART** USB-C port. If upload fails, hold **BOOT**, tap **RESET**, then release BOOT.

> **Keep the project out of iCloud Drive.** When `~/Documents` syncs to iCloud, the file provider makes
> thousands of `name 2.c` copies inside `managed_components/` and breaks the build. Move the folder
> somewhere that doesn't sync (e.g. `~/Projects/TapeDeck`), or delete `managed_components/` before building.

## Try recording

1. Insert a microSD card formatted **FAT32** (exFAT isn't supported; SDXC cards need reformatting).
2. Press **SET** (or **REC** on the screen). The deck shows *READY TO RECORD* and appears on your phone as
   **Tape Deck**.
3. Pair, then play music. Recording starts by itself when audio arrives.
4. **PLAY** pauses and resumes. Long-press **SET** (or **SPLIT** on screen) to cut a track by hand.
   Long-press **PLAY** (or **STOP**) to finish.

Tap the **TYPE** box in the top bar (while stopped or in standby) to switch:

- **TYPE I · DIRECT** → `NN Title.m4a`: the phone's AAC kept bit-for-bit. A phone that only sends SBC is
  recorded as Opus instead (the deck tells you).
- **TYPE II · OPUS** → `NN Title.opus`: any phone, decoded and re-encoded to Opus 160 kbps.

Files land in `/TapeDeck/Library/<Artist>/<Album>/` with `cover.jpg` (the biggest cover the phone offered,
up to 1000 px), and each session adds a playlist at `/TapeDeck/Tapes/Tape NN.m3u8`. On Android, Developer
options → Bluetooth audio codec picks AAC or SBC.

## Try playing

1. Record a few songs first (above), or copy `.m4a` / `.opus` files into
   `TapeDeck/Library/<Artist>/<Album>/` on the card.
2. Press **PLAY** (or tap the cassette). The browse screen opens: songs on the left,
   speakers on the right. Put your speaker in pairing mode and tap it; next time it reconnects
   on its own.
3. Tap a song. The deck shows it on the cassette with the route, e.g. `AAC passthrough ✓` or
   `Opus → SBC 44 kHz`. PLAY pauses, VOL± changes the speaker's volume, holding VOL± skips.
4. To play by genre, open the **GENRES** tab, tick as many genres as you like, then tap
   **▶ PLAY** or **SHUFFLE**.
5. The speaker (or car) should show title, artist, album, time and the cover. That needs the
   patched Bluetooth stack, which the build generates into `components/bt` (see
   docs/FEATURES.md §6.6); if `components/bt` is missing, run a build once.

## Settings

Tap the gear on the deck's top bar: recording type and bitrate, splitting rules, shuffle /
repeat, resume where you left off, reconnect the last speaker, counter style, screen blanking,
deck sounds, the RGB REC lamp, and **Rebuild library** after copying files onto the card.

## Host tests

The `.m4a` and `.opus` writers (with crash recovery), the readers the player uses (tags, cover,
frames, seek), the library index, the 44.1 ⇄ 48 kHz resampler, the cover-art XML and JPEG
parsers and file naming are plain C. They're tested on the Mac against Apple's own encoders and decoders
(`afconvert`, `afinfo`):

```bash
test/host/run.sh
```

## Layout

| Path | Purpose |
|------|---------|
| `boards/esp32-s31-korvo-1.json` | PlatformIO board definition |
| `sdkconfig.defaults` | Bluetooth Classic (A2DP/AVRCP + cover art), PSRAM, FatFs LFN, LVGL |
| `partitions.csv` | 2 × 5 MB OTA slots + 6 MB LittleFS for UI assets / web app |
| `src/app` | Event bus and deck state machine |
| `src/bt` | A2DP sink (record), A2DP source (play), AVRCP: metadata & cover art in from phones (`bt_sink`), out to speakers (`bt_avrc_play`) |
| `src/rec` | Recorder: ring buffer + task, `m4a_writer` (MP4 + iTunes tags + journal), `ogg_opus_writer`, `resample` (44.1⇄48 kHz), `rec_files` (naming, playlists) |
| `test/host` | Host tests for the portable recorder code (`run.sh`) |
| `src/play` | `media_read` (.m4a/.opus demux + tags + cover), `player` (queue, AAC passthrough or decode → resample → SBC/AAC, pacing, gapless) |
| `src/lib` | Library index (`index.bin` cache), browse order, shuffle queues |
| `src/ui` | LVGL screens: deck (VU meters, counter), browse (songs / genres + FM tuning dial), settings, the cassette widget |
| `src/audio` | `vu` (level meters, side-decoding AAC), `deck_sounds` (synthesized key clunks, whirr, auto-stop) |
| `tools/bt_patch` | Generates `components/bt` (git-ignored): Bluedroid + AVRCP Target track info and cover-art server |
| `design/project` | Source of the UI mockup canvas (800×480 screens) |
| `docs/FEATURES.md` | Full feature specification |

## License

Tape Deck is licensed under the [Apache License 2.0](LICENSE). See [NOTICE](NOTICE).

## Credits

Tape Deck builds on:

| Project | Used for | License |
|---------|----------|---------|
| [ESP-IDF](https://github.com/espressif/esp-idf) | SDK, Bluedroid Bluetooth stack (patched by `tools/bt_patch`) | Apache-2.0 |
| [esp_audio_codec](https://components.espressif.com/components/espressif/esp_audio_codec) | AAC, SBC and Opus encoders/decoders | Espressif Modified MIT: prebuilt libraries, use only with Espressif chips |
| [esp_muxer](https://components.espressif.com/components/espressif/esp_muxer) | Component dependency | Espressif Modified MIT |
| [LVGL](https://lvgl.io) | User interface | MIT |
| [ESP32-S31-Korvo-1 BSP](https://components.espressif.com/components/espressif/esp32_s31_korvo_1), [esp_codec_dev](https://components.espressif.com/components/espressif/esp_codec_dev) | Display, touch, SD, buttons, LED, audio codec | Apache-2.0 |

None of these are stored in this repository. The ESP-IDF component manager downloads them at
build time (versions are pinned in `dependencies.lock`), and each keeps its own license.
