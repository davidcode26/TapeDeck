# Tape Deck

**Record off the radio with Tape Deck.**

Tape Deck is firmware for two ESP32-S31 touch-screen boards: the Espressif **ESP32-S31-Korvo-1** and the
Waveshare **ESP32-S31-Touch-LCD-4.3C**. It appears on your phone as a Bluetooth speaker
called *Tape Deck*, records whatever you play to microSD as tagged files with album art, and plays them back
to any Bluetooth speaker. The UI looks like a cassette deck.

- `TYPE I · DIRECT`: AAC from the phone is remuxed into `.m4a` bit-for-bit (no extra loss)
- `TYPE II · OPUS`: the best codec the phone offers is decoded and re-encoded to Opus
- `MIC`: the two on-board microphones, in stereo, encoded to Opus as you record

See [docs/FEATURES.md](docs/FEATURES.md) for the full specification.

## Hardware you need

| Part | Notes |
|------|-------|
| One of these boards | Both have the same module and an 800 × 480 touch LCD. |
| · **Espressif ESP32-S31-Korvo-1** | ESP32-S31-WROOM-3 module (dual-core RISC-V, 16 MB flash, 16 MB PSRAM, Bluetooth Classic + LE). Comes with the 4.3" 800 × 480 touch LCD subboard (ESP32-S3-LCD-EV-Board-SUB3) that the UI is drawn for. |
| · **Waveshare ESP32-S31-Touch-LCD-4.3C** | Same module, 4.3" 800 × 480 touch LCD with a switchable backlight, and a Li-ion charger with a fuel gauge, so the top bar shows the battery level. No volume keys: **VOL−/VOL+** appear on screen while playing. |
| microSD card | Holds the library. SDHC (FAT32) or SDXC (exFAT), as sold. |
| USB-C cable | For flashing and logs: the **UART** port on the Korvo-1, the Type-C port on the Waveshare. |
| Bluetooth speaker | For PLAY. Any A2DP speaker; AAC-capable ones get the recording untouched. |

> ### ⚠️ Not yet tested on hardware
> I don't have either board yet, so **none of this firmware has run on a real board.**
> It compiles cleanly against ESP-IDF v6.1.1, and the portable parts (file writers and readers,
> resampler, library, cover-art parsing) pass host tests on a Mac against Apple's own encoders.
> Everything that touches the radio, display, touch, buttons or SD card is untested. That
> includes the patched Bluetooth stack that sends track info and cover art to speakers.
> Expect bring-up bugs; reports and fixes are welcome.

## Build

Pick the target for your board: `korvo1` (Espressif, the default) or `ws43c` (Waveshare). Requires PlatformIO Core 6.1+. The project pins the pioarduino platform (ESP-IDF v6.1.1) because the official
platform has no ESP32-S31 board yet.

```bash
pio run -e korvo1
```

```bash
pio run -e korvo1 -t upload -t monitor
```

For the Waveshare board:

```bash
pio run -e ws43c
```

```bash
pio run -e ws43c -t upload -t monitor
```

On the Korvo-1, use the **UART** USB-C port. If upload fails, hold **BOOT**, tap **RESET**, then release BOOT.

> **Keep the project out of iCloud Drive.** When `~/Documents` syncs to iCloud, the file provider makes
> thousands of `name 2.c` copies inside `managed_components/` and breaks the build. Move the folder
> somewhere that doesn't sync (e.g. `~/Projects/TapeDeck`), or delete `managed_components/` before building.

### Buttons and battery on the Waveshare board

- The only usable button is **BOOT**: short press is PLAY / pause, long press is STOP. Where the steps below
  say **SET**, use **REC** and **SPLIT** on the screen.
- The REC lamp is mirrored on the red USER LED.
- The battery icon appears only when a battery is connected, because the fuel gauge (BQ27220) runs from it.
  The gauge estimates charge from a stored battery capacity that Tape Deck doesn't set, so the percentage
  can be off if your battery's capacity is different.
- **On battery the screen also times out while recording or playing** (after **Settings › Blank screen after**; tap
  to wake it). Plugged in, it stays on. The board has no signal for external power, so Tape Deck checks
  whether the battery is discharging, which can take about 10 seconds to notice.
- The speaker amplifier carries only the left channel. That affects deck sounds, not music, which goes to
  your Bluetooth speaker.

## Try recording

1. Insert a microSD card, **exFAT** or **FAT32**. If you format it on a Mac, choose the *Master Boot Record*
   scheme; the deck can't read GUID-partitioned cards.
2. Press **SET** (or **REC** on the screen). The deck shows *READY* and appears on your phone as
   **Tape Deck**.
3. Pair, then play music. Recording starts by itself when audio arrives.
4. **PLAY** pauses and resumes. Long-press **SET** (or **SPLIT** on screen) to cut a track by hand.
   Long-press **PLAY** (or **STOP**) to finish.

Tap the **TYPE** box in the top bar (while stopped or in standby) to switch:

- **TYPE I · DIRECT** → `NN Title.m4a`: the phone's AAC kept bit-for-bit. A phone that only sends SBC is
  recorded as Opus instead (the deck tells you).
- **TYPE II · OPUS** → `NN Title.opus`: any phone, decoded and re-encoded to Opus 160 kbps.
- **MIC**: records the room instead of a phone (next section).

Files land in `/TapeDeck/Library/<Artist>/<Album>/` with `cover.jpg` (the biggest cover the phone offered,
up to 1000 px), and each session adds a playlist at `/TapeDeck/Tapes/Tape NN.m3u8`. On Android, Developer
options → Bluetooth audio codec picks AAC or SBC.

## Record with the microphones

1. Tap the **TYPE** box until it says **MIC** (or **Settings › Record from**), then press **REC**. The meters
   move but nothing is recorded yet.
2. Leave the level on **AUTO**, where the codec chip adjusts the gain, or tap it for **MANUAL** and set the
   fader so that loud moments stay just below the red. *TOO LOUD* means the sound is being clipped. On the
   Korvo-1, VOL± moves the fader too.
3. Press **PLAY** (or **REC** again) to start the tape, **PAUSE** to leave something out, **SPLIT** to begin a new
   file, **STOP** to finish.

Files are 48 kHz stereo Opus at the bitrate in Settings, named after the time they started and filed under
`Library/Microphones/Tape NN/`. Without the clock set they are called *Track NN*. Clips under a second are dropped.
Deck sounds are silent and the speaker amplifier is off meanwhile, so neither ends up on the tape.

## Try playing

1. Record a few songs first (above), or copy your own music onto the card (next section).
2. Press **PLAY** (or tap the cassette). The tape carousel opens, with the speaker dial in
   a drawer on the right. Put your speaker in pairing mode and tap it; next time it reconnects
   on its own.
3. Drag or flick the carousel to turn it, or tap a letter on its base. Tap a tape to open the case,
   then a song. The deck shows it on the cassette with the route, e.g. `AAC passthrough ✓` or
   `Opus → SBC 44 kHz`. PLAY pauses, VOL± changes the speaker's volume, holding VOL± skips.
4. Sort the tapes by **ARTISTS**, **ALBUMS**, **GENRES** or **SONGS**. The **+** on a tape pulls it out
   into your mix (a whole artist or genre, an album, or one song); then **PLAY**, **SHUFFLE** or
   **SAVE TAPE** at the bottom. Saved mixes and recording sessions are under **TAPES**.
5. The speaker (or car) should show title, artist, album, time and the cover. That needs the
   patched Bluetooth stack, which the build generates into `components/bt` (see
   docs/FEATURES.md §6.6); if `components/bt` is missing, run a build once.

## Your own music

Copy MP3, `.m4a` (AAC) or `.opus` files into `TapeDeck/Library/` on the card, in any folders you like (up to
8 deep). The deck checks the card at every start, in the background, and reads only what's new, so the
first start after copying thousands of songs takes a while but you can already play what it has found.

- **Sorting** uses the files' tags; untagged files go by their folder names (`Artist/Album/`).
- **Covers** come from the file, or `cover.jpg` / `folder.jpg` beside it. Small copies are made once and kept on
  the card (`thumbs.bin`). PNG and progressive JPEG covers can't be shown on the deck: those tapes get
  a coloured label instead.
- **MP3** is decoded and re-encoded for the speaker, since Bluetooth speakers rarely take MP3 itself.
- **Size:** tested on a Mac with 20,000 songs, about 260 bytes of memory each.
- **Names** in other alphabets: the screen's font has only basic Latin letters, so *Björk* shows as *Bjork* and
  Japanese as `???`. Speakers still get the real names.

## History

The calendar button on the deck (or **HISTORY** in the library) opens a paper calendar and a diary of every song
played or recorded. Highlighter strokes show how long you listened each day; tap a day to read it, tap a song
to play on from there, or play the whole day again.

- A song counts once you've heard 30 seconds of it, or half of a shorter one.
- **It needs the clock.** Set it once under **Settings › Clock** or on the calendar. On the Waveshare board a
  CR927 coin cell keeps it through power-offs; the Korvo-1 has no clock chip and asks again after each one. Songs heard
  before you set the clock are kept, and those since the last power-on get their dates after all.
- **Turn it off** with **WRITING: ON/OFF**; **ERASE ALL** deletes every entry.
- It's kept for life in plain text, one file a month (`TapeDeck/History/2026-12.tsv`), which any
  spreadsheet opens. Seven hours a day comes to about 6 MB a year. In a test with 80 years of that (3.5 million
  songs) a month still opened in 2 ms on a Mac.

## Settings

Tap the gear on the deck's top bar: recording type and bitrate, splitting rules, shuffle /
repeat, resume where you left off, reconnect the last speaker, counter style, screen blanking,
deck sounds, the REC lamp on the board LED, and **Rebuild library** to check the card again without restarting.

## Host tests

The `.m4a` and `.opus` writers (with crash recovery), the readers the player uses (tags, cover,
frames, seek), MP3 tags and seeking, the library index (up to 20,000 songs), playlists, the listening history, the resampler, the cover-art XML and JPEG
parsers and file naming are plain C. They're tested on the Mac against Apple's own encoders and decoders
(`afconvert`, `afinfo`). The MP3 and 20,000-song tests need `lame` (`brew install lame`) and are skipped without it:

```bash
test/host/run.sh
```

The exFAT driver has its own test, against a 64 GB disk image formatted and checked by macOS:

```bash
test/host/exfat.sh
```

## Layout

| Path | Purpose |
|------|---------|
| `boards/` | PlatformIO board definitions, one per board |
| `src/board` | Everything that differs between the boards: display, touch, SD, speaker and microphones, buttons, LED, battery |
| `sdkconfig.defaults` | Bluetooth Classic (A2DP/AVRCP + cover art), PSRAM, FatFs LFN, LVGL |
| `partitions.csv` | 2 × 5 MB OTA slots + 6 MB LittleFS for UI assets / web app |
| `src/app` | Event bus and deck state machine |
| `src/bt` | A2DP sink (record), A2DP source (play), AVRCP: metadata & cover art in from phones (`bt_sink`), out to speakers (`bt_avrc_play`) |
| `src/rec` | Recorder: ring buffer + task, `m4a_writer` (MP4 + iTunes tags + journal), `ogg_opus_writer`, `resample` (8–48 kHz → 44.1 / 48), `rec_files` (naming, playlists) |
| `test/host` | Host tests for the portable recorder code (`run.sh`) and the exFAT driver (`exfat.sh`) |
| `src/play` | `media_read` (.m4a/.opus/.mp3 demux + tags + cover), `mp3_file`, `player` (queue, AAC passthrough or decode → resample → SBC/AAC, pacing, gapless) |
| `src/lib` | `library` (index, background scan, shelves by artist / album / genre / song, shuffle), `playlist` (.m3u8), `history` (what was played and recorded), `cover`, `thumbs` (cover thumbnails) |
| `src/ui` | LVGL screens: deck (VU meters, counter), browse (tape carousel, mixes, FM tuning dial), history (calendar and diary), settings, the cassette widget |
| `src/audio` | `vu` (level meters, side-decoding AAC), `deck_sounds` (synthesized key clunks, whirr, auto-stop) |
| `tools/fatfs_patch` | Generates `components/fatfs` (git-ignored): ESP-IDF's FAT driver with exFAT switched on |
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
| [esp_lcd_touch_gt911](https://components.espressif.com/components/espressif/esp_lcd_touch_gt911) | Touch on the Waveshare board | Apache-2.0 |
| [waveshare_boards](https://github.com/waveshareteam/waveshare_boards) | Pin map and LCD timings for the Waveshare board (not a dependency) | Apache-2.0 |

None of these are stored in this repository. The ESP-IDF component manager downloads them at
build time (versions are pinned in `dependencies.lock`), and each keeps its own license.
