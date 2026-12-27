# Tape Deck — Feature Specification

> **Record off the radio with Tape Deck**

December 2026 · Targets: Espressif ESP32-S31-Korvo-1 V1.1 and Waveshare ESP32-S31-Touch-LCD-4.3C

*As built* means that the code is written and tested on a computer, and most of it is in daily use in the Mac and iPhone apps. **None of it has run on a real board yet.**

---

## 1. Concept

Remember sitting by the stereo with a blank cassette, your finger on **REC + PLAY**, waiting
for the DJ to stop talking so you could catch your favourite song? Tape Deck brings that back.

Tape Deck is a small desk device that **shows up on your phone as a Bluetooth speaker called
"Tape Deck."** Whatever you play into it, whether a streaming app, a podcast, or internet radio, is
recorded to the microSD card as properly tagged music files, with album art. Then you **flip
to PLAY**, pick a Bluetooth speaker, and listen to your recordings like a 90s mixtape on a
modern MP3 player, with shuffle.

The whole UI is a love letter to the home cassette deck: a cassette with a handwritten label that
shows the track info and album art, reels that turn, level meters that bounce, piano-key transport
buttons with lights in them, and an amber display.

### 1.1 Goals

| # | Goal |
|---|------|
| G1 | Record Bluetooth Classic audio to SD with **no extra generation loss** whenever the source sends AAC. |
| G2 | Record any other codec at the **best negotiable quality**, transcoded to Opus. |
| G3 | Capture **track/artist/album metadata and cover art** and embed them in every file. |
| G4 | Split recordings into **one file per song** automatically. |
| G5 | Play recordings to **any Bluetooth speaker/headphones** with browsing, shuffle and repeat. |
| G6 | Make the UI **feel like a tape deck**: nostalgic but quick to use. |

### 1.2 Non-goals (v1)

- Hands-free calling. (HFP is used only to record a headset's microphone, §5.12.)
- Recording multiple phones at once (ESP-IDF A2DP sink is single-connection today).
- DRM circumvention. Tape Deck records the audio a phone chooses to send to a Bluetooth speaker,
  exactly like holding a tape recorder up to the radio. You are responsible for respecting
  the terms of the services you record from; recordings are for personal use.

---

## 2. Hardware

The table describes the Korvo-1; §2.2 lists what differs on the Waveshare board.

| Item | Detail | Used for |
|------|--------|----------|
| SoC/module | ESP32-S31-WROOM-3: dual-core RISC-V @ 320 MHz, 16 MB flash, 16 MB PSRAM | Everything |
| Radio | Wi-Fi 6, **Bluetooth 5.x dual-mode (BR/EDR + LE)**, 802.15.4 | A2DP/AVRCP, LE Audio, Wi-Fi (§9.2) |
| Display | 4.3" **800 × 480** RGB565 parallel RGB LCD subboard (ESP32-S3-LCD-EV-Board-SUB3), GT1151 capacitive touch | Cassette UI |
| Storage | microSD, 4-bit SDMMC (SDIO 3.0 capable) | Library |
| Audio | ES8389 codec + NS4150B 3 W amp, 2 mics | Local monitor speaker (see note), boot chime |
| Buttons | PLAY, SET, VOL−, VOL+ (+ BOOT, RESET) | Physical transport keys |
| LED | WS2812 RGB on GPIO37 | Lights with the REC key |

**Note on the local speaker:** the S31 MCLK pin is not connected on either board, so the codec runs from
BCLK; the Korvo-1 BSP recommends 16 kHz. UI sounds use 16 kHz. Music through *This device* uses 48 kHz, which the
codec driver has a setting for at this BCLK. **To check on hardware:** how that sounds.

### 2.1 Physical button mapping

As built in M1 for the Korvo-1 (`src/board/board_korvo1.c`). The touch keys on the deck screen send the same
key events, so either works.

| Button | Short press | Long press |
|--------|-------------|------------|
| SET | **REC**: become visible as "Tape Deck" and start a new Tape | **SPLIT**: cut the track here |
| PLAY | Recording: end it, then play · waiting for a phone: tell it to play. Stopped: enter PLAY (library + speakers). Playing: pause / resume | **STOP** (playing: stop but keep the speaker; again: leave PLAY) |
| VOL+ / VOL− | Playing: speaker volume (AVRCP absolute volume) | Next / previous track: the phone's while recording, ours while playing |

Tapping the cassette (when not recording), or STOP/EJECT once the deck is stopped, opens the browse screen.

### 2.2 Waveshare ESP32-S31-Touch-LCD-4.3C

Build target `ws43c`. Same module, LCD bus, SD and I2C pins; the rest is in `src/board/board_ws43c.c`.

| Item | Difference from the Korvo-1 |
|------|-----------------------------|
| Touch | GT911 (INT GPIO2, RST GPIO46) |
| Backlight | PWM on GPIO47, so a blanked screen really goes dark |
| Audio | ES8389 on I2S BCLK 37 / WS 38 / DOUT 39 / DIN 42, amp enable GPIO57, left channel only; 2 mics (left and right) |
| SD power | GPIO56, active low |
| Buttons | BOOT (GPIO61) only: short PLAY / pause, long STOP. VOL−/VOL+ replace SPLIT on screen in PLAY; while the radio is recorded SPLIT stays and the volume is in the amber display |
| LED | Red USER LED on GPIO55 (active low) lights with the REC key |
| Battery | Li-ion charger + BQ27220 fuel gauge (I2C 0x55) |

**Battery icon:** upright, at the right of the top bar on every screen after boot: it fills from the bottom, without a number, with a bolt
while charging, red at 15 % or less. Read every 10 s. Hidden when the gauge doesn't answer (no battery
connected) and always on the Korvo-1, which has no gauge. The gauge's design capacity isn't programmed yet,
so the percentage may be off until it matches the battery.

---

### 2.3 Planned boards

Ordered in December 2026, to be supported besides the two above. No code for them yet: their pins, displays and sound chips
have to be looked up first.

- [**Guition ESP32-S31 4.3" IPS touch display board**](https://www.guition.com/esp32s31-display-module-/esp32-s31-4-3-inch-display-module), 800 × 480.
- [**ESP32-S31-NRV16 knob board**](https://www.aliexpress.us/item/3256813478020992.html), named after [its chip](https://www.espressif.com/en/products/socs/esp32-s31), a Wi-Fi 6 and Bluetooth LE development board (DM Electronic Factory Store). By the seller's manual:
  - A knob to turn, 66 × 22 mm, with a round 1.8" IPS display of 360 × 360, driven by an ST77916, and CST816 touch. The deck's pages are drawn for 800 × 480, so it needs pages of its own.
  - 16 MB flash, a microSD slot, a microphone, a vibration motor, USB-C, and what looks like a headphone jack and a power switch on the pictures. Sold with or without a battery.
  - The USB-C plug's side matters: one way round it transfers files, the other way it flashes.
  - To find out: the PSRAM (the manual says 8 MB in one place and 16 MB in another; the deck is built for 16), the sound chip, whether there is a speaker, and all pins.

What differs between boards is in `src/board`, with a definition in `boards/`, an environment in `platformio.ini` and an sdkconfig file each.

## 3. Software platform

| Layer | Choice |
|-------|--------|
| Build | PlatformIO, `framework = espidf`, **pioarduino platform 61.04.00** (bundles ESP-IDF **v6.1.1**, the first tagged IDF with official S31 support) |
| Boards | `boards/esp32-s31-korvo-1.json`, `boards/esp32-s31-touch-lcd-4.3c.json` (local definitions); code in `src/board/` |
| BSP | `espressif/esp32_s31_korvo_1` ^1.1 (LCD, touch, SD, codec, buttons, LVGL port) |
| BT stack | Bluedroid: A2DP sink + source with **external codec** data path, AVRCP CT with **cover art (BIP)** |
| Codecs | `espressif/esp_audio_codec` ^2.7 (SBC, AAC, LC3 decode; Opus, SBC, AAC encode) |
| Containers | `espressif/esp_muxer` ^1.2 (MP4/M4A, Ogg) + Tape Deck tag writers |
| UI | LVGL 9 via `esp_lvgl_port`, double-buffered in PSRAM, tear-free |

### 3.1 Task / core layout

| Task | Core | Prio | Job |
|------|------|------|-----|
| BTC / BTU (Bluedroid) | 0 | high | Bluetooth stack |
| `rec` | 1 | 10 | Drain encoded ring buffer → remux or decode/encode → SD |
| `play` | 1 | 9 | SD → demux → (passthrough or decode/encode) → A2DP or the board's speaker |
| `usb_mic`, `usb_spk`, `speaker`, `mic`, `sing` | 0 | 15–17 | Short, regular hardware transfers: USB microphone, USB speaker, speaker mixer, microphones, karaoke voice |
| `monitor` | 0 | 14 | Plays what is being recorded; the recording never waits for it |
| `usb_lib` | 0 | 10 | USB host library |
| `lvgl` | 1 | 4 | UI rendering at 30 fps |
| `radio` | 0 | 6 | Internet radio: fetches the station into a 512 KB buffer |
| `net` | 0 | 4 | Wi-Fi: joins, leaves, looks around |
| `stations` | 0 | 3 | Asks the station directory |
| `lyrics` | 0 | 3 | Fetches timed lyrics |
| `libscan`, `power` | 0 | 2 | Library scan, when to sleep |
| `ear` | 1 | 2 | Listens to the room and looks up the song, if that is switched on |
| `jobs` | 1 | 1 | Workbench, and the prints of the songs: only with time nobody else wants. (Not 0: that is the idle task's, and the two would take turns) |

The operating system is FreeRTOS as it comes with ESP-IDF, on both cores, with strict priorities.

### 3.2 Concurrency and memory rules (as built)

- **One owner.** Each table, file or codec belongs to one task. Others send it messages through a queue and read copies.
- **Atomics for flags and counters, queues, ring buffers and semaphores for data.** `volatile` is not used between tasks:
  the two RISC-V cores may see writes in a different order.
- **Big buffers are allocated once and kept**, in PSRAM where possible, so days of use don't break memory up. The log shows
  free memory and the largest free block every ten minutes, for both kinds of memory.
- **Checked by machine:** `test/host/soak.sh` runs the recorder, the microphone drivers, the speaker mixer and the workbench
  under ThreadSanitizer, looks for memory growth over 180 jobs and for lost blocks, and kills the converter 40 times.
  It runs the firmware's own source against pretend hardware on a Mac. Timing on the chip itself is not covered.

---

## 4. Modes and state machine

Tape Deck works like a real deck. It is **either recording or playing, never both**.

```
          ┌──────────────── STOP ────────────────┐
          ▼                                       │
      [STOPPED] ──REC──▶ [REC STANDBY] ──audio──▶ [RECORDING] ⇄ [REC PAUSED]
          │                (connectable)                 │
          │                                              └─ track change → new file
          └──PLAY──▶ [SPEAKER PICK] ──connect──▶ [PLAYING] ⇄ [PAUSED]
                       (scanning)
```

| State | What the user sees | Bluetooth |
|-------|--------------------|-----------|
| STOPPED | Cassette at rest, "Press REC or PLAY". The song that was played last stays on the tape, with its cover and the reels where it stopped, also after a restart; REC takes a new tape. What it lacks can be looked for: FIND ART, FIND LYRICS | Idle |
| REC STANDBY | REC blinking, "Waiting for" and the Bluetooth symbol, PAIR A NEW PHONE | Sink connectable; discoverable only while pairing |
| RECORDING | REC lit, reels turning, times running, label fills in as metadata arrives | Sink streaming |
| REC PAUSED | REC and PAUSE lit, reels stopped, "REC PAUSED" | Sink connected; audio discarded |
| SPEAKER PICK | Radio tuning dial scanning for speakers | Inquiry scan |
| PLAYING | Reels turning, VU meter, label shows the recording's own art/info | Source streaming |

---

## 5. RECORD: the "Tape Deck" Bluetooth sink

### 5.1 Pairing and discovery

- Pressing **REC** lets the phones the user has allowed connect. The deck is only discoverable as **"Tape Deck"** (Class of Device
  *Audio/Video → HiFi Audio Device*, so phones show a speaker icon) while pairing is open: two minutes after **PAIR A NEW PHONE**, or by itself
  while no phone is known.
- Secure Simple Pairing, "just works" (no PIN), so being paired proves nothing. A patch (`tools/bt_patch`, `btm_td_pairing.c`) makes Bluedroid refuse
  every pairing outside that window, also of a device that uses a known address without its key. While playing, only the speaker the user has just tapped can pair.
- A new phone is asked about on the screen. Until **ALLOW**, its sound, titles and pictures are dropped. **NO** hangs up and deletes the pairing.
- `bt/bt_known` keeps who was allowed: 8 phones and 8 speakers, in NVS. Others are hung up on, even when paired. Settings › Phones and speakers forgets one.
  That list, the Wi-Fi networks, the radio stations and the speakers found are shown in two columns, about ten at a time. So are lists of songs: an open case, this tape, the workbench and the music server.
- One source at a time. Keys shorter than 16 bytes are refused. The cover-art server for speakers wants an encrypted link.
- The screen shows the connected phone's name on a "dymo label" strip under the cassette.

### 5.2 Recording modes

Nobody has to choose: what the phone sends decides. AAC is always kept as it is; only a phone that doesn't send it is recorded to Opus.

| The phone sends | The cassette says | File | Pipeline |
|--------|------|------|----------|
| **AAC** | TYPE I | `.m4a` (MPEG-4 audio, AAC-LC) | AAC frames copied bit-for-bit; no decode/encode |
| **SBC only** | TYPE II | `.opus` (Ogg Opus) | Decode → PCM → Opus |

> **File extension.** The original brief said `.m2a`. That extension means MPEG-1/2 Audio Layer II,
> which cannot carry AAC. Bluetooth AAC is MPEG-4 AAC-LC, and the standard container for it with
> tags and cover art is MPEG-4 Part 14 audio, **`.m4a`**. Tape Deck writes `.m4a`. If raw frames
> are ever wanted, an ADTS `.aac` export can be added, but ADTS cannot hold cover art.

Microphones instead of a phone: §5.10.

#### 5.2.1 AAC: lossless remux to .m4a

- Tape Deck advertises **only the AAC endpoint**, plus the SBC endpoint the A2DP spec requires.
  AAC is listed first so the source chooses it.
- iPhone/iPad/Mac always send AAC (about 256 kbps VBR). Most Android phones support AAC too.
- A2DP carries AAC as **MPEG-4 LATM (RFC 3016, `AudioMuxElement`)**. ESP-IDF's external-codec
  path already strips the LATM header and hands over one raw access unit per callback, so the
  recorder:
  1. builds the 2-byte `AudioSpecificConfig` from the negotiated codec (the stack drops
     StreamMuxConfig);
  2. appends each access unit to the MP4 `mdat`, journalling its size to `.idx`;
  3. writes `moov` (tables + tags + cover) at the end of the track.
- **Result:** the audio is bit-identical to what the phone sent. No extra generation loss.
- **If the source only sends SBC** (some Androids and PCs), the track is recorded to
  Opus and the deck says "Phone sends SBC: recording as Opus".

#### 5.2.2 Anything else: to Opus

Tape Deck advertises the codecs it can decode, AAC first, and the source picks. Preference
order, which also decides the order the endpoints are registered:

| Rank | Codec | Transport | Typical quality | Status in ESP-IDF 6.1.1 |
|------|-------|-----------|-----------------|-------------------------|
| 1 | **LDAC** 990/660 kbps, 48/96 kHz | A2DP vendor codec (Sony) | Best | Left out (§5.3) |
| 2 | **aptX HD** 576 kbps, 24-bit | A2DP vendor codec (Qualcomm) | Very good | Left out: patents |
| 3 | **aptX** 352 kbps | A2DP vendor codec | Good | Left out: patents |
| 4 | **AAC** ≈256 kbps | A2DP M24 | Good | ✅ Supported |
| 5 | **SBC** up to bitpool 53 (≈328 kbps), "SBC-XQ" bitpool 76 if offered | A2DP mandatory | OK | ✅ Supported |
| — | **LC3** (LE Audio) | **BLE ISO**, not A2DP | Very good at 124+ kbps | 🔶 Separate LE Audio path (see §5.4) |

Pipeline: `decode → int16 PCM → resample 44.1 → 48 kHz (Opus native) → Opus encode → Ogg pages`.

As built (M2, `src/rec/recorder.c`):

- **Decoders:** `esp_aac_dec` (raw access units) and `esp_sbc_dec` from `esp_audio_codec`.
- **Resampler:** `components/soundkit/src/resample.c`, any rate to any other from 8 to 192 kHz: a polyphase windowed-sinc filter (56 taps per
  phase, longer when going down) whose coefficients are computed for the pair of rates when first needed. Host-measured over 156 pairs: at least
  72 dB SNR, ripple within 0.2 dB, what doesn't fit the lower rate down 72 dB. The ratio is exact, so nothing drifts. Equal rates go straight
  through. The decoder and resampler run continuously across track splits, so splits are
  sample-accurate and gapless.
- **Encoder:** `esp_opus_enc`, one fresh encoder per file. At the end it pads the last frame,
  encodes one silent frame to flush the lookahead, and the final granule trims the padding.
- **Ogg writer:** `components/audiofiles/src/ogg_opus_writer.c`. OpusTags are padded at the start so complete tags
  and cover art are rewritten in place when the track closes.
- **Hold:** packets stay in PSRAM for the first 8 s (or 256 KB). The file is created once the
  tags and art have usually arrived, and clips shorter than the minimum length never touch the
  card.

| Opus setting | Default | Range |
|--------------|---------|-------|
| Bitrate (VBR) | **160 kbps** | 96 / 128 / 160 / 192 / 256 |
| Frame size | 20 ms | fixed |
| Complexity | 8 | lowered by 2 for the next track when the input ring buffer is over half full, raised again when it drains |
| Application | `AUDIO` (music) | fixed |

At 160 kbps and above, Opus is transparent for most listeners. Since this is a second lossy
generation, the default is set higher than the usual 128 kbps.

### 5.3 No LDAC, no aptX

**LDAC** was built for playing in December 2026, with Sony's encoder and a patch for the Bluetooth stack, and taken out again before
it met a speaker. It fills the 2.4 GHz band with up to 909 kbps where AAC needs 256, for recordings that were mostly made from AAC,
Opus or MP3 in the first place; every `.m4a` would have been encoded again instead of passing through; and products with it need
[Sony's certification](https://www.sony.net/Products/LDAC/aosp/). Recording from it would need a licence as well: Sony publishes no decoder.

**aptX** is out for its patents, both ways.

### 5.4 LC3 / LE Audio

LC3 is not an A2DP codec. It travels over **Bluetooth LE Audio** (isochronous channels). The
S31's LE controller supports ISO, so Tape Deck can add a second capture path:

- **LE Audio unicast sink** "Tape Deck LE": for phones with LE Audio (recent Pixels, Galaxies).
- **Auracast™ broadcast sink.** This is literally *recording off the radio*: Tape Deck can tune
  to a nearby Auracast broadcast (TVs, venues, another phone) using a **tuning dial** UI and
  record it. Metadata comes from the broadcast's BASE/program info; there is no cover art.

LC3 is decoded with `esp_audio_codec` and recorded as Opus (TYPE II). It is never stored raw,
because no common player plays raw LC3.

**What there is (December 2026):** ESP-IDF 6.1.1 has LE Audio for the S31, both one-to-one and Auracast, sending and receiving, with examples
and on the Bluetooth stack we already use. Espressif calls it a preview whose functions may change; the core is a closed library. Newer
Pixel and Galaxy phones have it, iPhones don't.

**More than two channels:** the standard sends synchronized streams with a speaker position each, so 5.1 fits the format, and
ESP-IDF's settings allow many streams. How many the radio and processor manage isn't documented: Espressif's own table, chip not named,
gives 17.5 % of a processor for decoding a stereo pair and 46.6 % for encoding one, so eight channels at once look doubtful. We found demonstrations and announcements
of surround sound over it, but no speaker set on sale that we could confirm. USB is the way to more channels for now.

Planned for **v1.2**, after the Classic path is stable. Watch for a known IDF issue where the
radio stalls after long A2DP + LE Audio sessions; it needs a soak test.

### 5.5 Metadata (AVRCP)

Tape Deck runs an **AVRCP 1.6 controller** against the phone's target:

| Field | AVRCP attribute | Stored as (m4a / Opus) |
|-------|-----------------|------------------------|
| Title | `TITLE` | `©nam` / `TITLE` |
| Artist | `ARTIST` | `©ART` / `ARTIST` |
| Album | `ALBUM` | `©alb` / `ALBUM` |
| Track # / total | `TRACK_NUM`, `NUM_TRACKS` | `trkn` / `TRACKNUMBER`, `TRACKTOTAL` |
| Genre | `GENRE` | `©gen` / `GENRE` |
| Duration | `PLAYING_TIME` | used for split validation |
| Recorded on | device clock (set by hand in Settings; the Waveshare board has a battery-backed clock chip, the Korvo-1 has none) | `----:com.tapedeck:recorded` / `RECORDED_ON` (`©day`/`DATE` are left for the album year) |
| Source | the phone's name, the USB device's or headset's, or "the deck's microphones" | `TAPEDECK_SOURCE` (Opus, FLAC), `com.tapedeck:source` (M4A), `ISRC` (WAV), and to read in any player `©cmt` / `COMMENT` / `ICMT`: "Recorded by Tape Deck from Pixel 9 · AAC 256 kbps". The workbench keeps the first |
| Place | typed or picked by the user (§5.15), never asked for | `com.tapedeck:place` (M4A), `LOCATION` (Opus, FLAC), `ILOC` (WAV) |
| Encoder | firmware version; it also tells the deck's own files from others | `©too` / `ENCODER` / `ISFT` |

Registered notifications: `TRACK_CHANGE`, `PLAY_POS_CHANGED` (1 s), `PLAY_STATUS_CHANGE`.

### 5.6 Cover art (AVRCP BIP)

1. Each `METADATA` response carries a 7-digit **image handle**.
2. Tape Deck opens the cover-art OBEX channel (`esp_avrc_ct_cover_art_connect`) and requests the
   **linked thumbnail** at once. By spec that is a 200 × 200 JPEG and every BIP target provides
   it. It goes on the cassette label right away.
3. In the background it calls **GetImageProperties** to list the native and alternative encodings
   and requests the **largest JPEG up to 1000 × 1000** (configurable), the "high quality art."
   *(Built in M2: `src/bt/bip_xml.c` picks the size and `bt_sink.c` runs thumbnail → properties →
   image as one transfer at a time. Results are cached per image handle and dropped if the song
   changed meanwhile. The label shows only the thumbnail; the HQ image goes into the files and
   `cover.jpg`. In `.opus` files, art too big for the reserved tag space stays in `cover.jpg`
   only.)*
4. Art is embedded in the file: `covr` atom (m4a) or `METADATA_BLOCK_PICTURE` (Opus, base64 in
   OpusTags), type 3 = front cover. The largest version seen for an album is also saved once as
   `cover.jpg` in the album folder.
5. No art provided? The label shows a **hand-drawn placeholder**: a doodled star/heart/lightning bolt
   chosen from a hash of the album name, like kids drew on their tapes.

**The case** (`ui/ui_case`): a tap on the photo on the cassette's label, or on its empty place, brings up the case, whatever is on: a song, the radio, a
recording, or nothing. The cover is 388 pixels high; without one the paper insert is as wide as the case. It is
drawn once into a picture (620 KB of PSRAM while it is open), so following the finger is only copying. Sideways is the next or previous song,
up and down the volume (a step every 22 pixels), a tap on the reels pauses, and any other tap puts it away. A sign over it shows the key's symbol when a
swipe changed the song, and the volume as a column for as long as the finger is there. Both fade after half a second. Covers up to 320 pixels, as phones
send, are taped on as a photo and not blown up.

**The stripes** (`lib/stripes`): two flat colours from the cover, chosen in OKLab. First the hue with the most weight (area × strength²), then another
at least 35° away with a tenth of that weight, or else a lighter shade of the first. Both are kept darker than the paper and apart from each
other, and the darker one is on top. Covers with hardly any colour give black and grey. Recordings in progress, the radio and songs without a
cover keep red over orange.

### 5.7 Splitting tracks

| Situation | Behaviour |
|-----------|-----------|
| AVRCP `TRACK_CHANGE` | Close the current file and open a new one. The cut lands *Split delay* (default 150 ms) after the frame where the notification arrived, because phones notify slightly before the new song's audio reaches us. Metadata and art that arrive in that window go to the new file. |
| User presses **SPLIT** (the "pause-unpause" trick) | Manual cut. Metadata is re-requested. |
| Joined mid-song (position > 5 s at first notification) | The file is marked *partial*: a little torn-tape icon in the library. Setting: *Keep partial songs* (default on). |
| Track shorter than 10 s | Discarded: ads, previews, skipped songs. |
| Silence > 8 s while streaming | Optional auto-split for sources without AVRCP (DJ mixes, radio apps). |
| Same title/artist recorded again | Kept as "Title (2)". A setting can instead *skip songs already in the library*. |

### 5.8 Recording sessions = "Tapes"

Every press of REC starts a **Tape**: a recording session saved as an `.m3u8` playlist in
`/TapeDeck/Tapes/`. Tapes are numbered ("Tape 07") and can be given a name on top (§5.15). Optional **C60 / C90 / C120 length**: when the tape
"runs out" the deck stops, purely for nostalgia (off by
default).

### 5.9 Storage

```
/sdcard/TapeDeck/
├── Library/
│   └── <Artist>/<Album>/
│       ├── 01 <Title>.m4a | .opus | .mp3   (your own files: any folders, up to 8 deep)
│       ├── 01 <Title>.karaoke.opus    (a copy with voice and music apart, §6.9)
│       └── cover.jpg
├── Tapes/Tape NN.m3u8 | Mix NN.m3u8    (recording sessions, "Tape NN Name" once named | mixes saved on the carousel)
├── device.txt                         (this deck's name for its files, such as deck-3f2a)
├── Sync/<device>/2026-12.tsv          (what was played and recorded, one file a month, §6.7)
├── Sync/<device>/sounds.rec           (what each song sounds like, about 1.2 KB a song, from the device that listened to it)
├── Sync/<device>/songs.tsv            (the IDs of the songs and files, and how each came here, §6.8)
├── Tables/songs.tbl, songs.notes     (the library: every song's tags, path, size and date; and what changed since the table was written)
├── Tables/titles.tbl, order.tbl, tracks.tbl   (the songs once more: by title, in the order of the shelves, and by song; deleted, they are made again)
├── Tables/heard.tbl                  (how often each song was heard and when last; made from the history at each start)
├── Tables/same.notes                 (pairs of songs that turned out to be one)
├── Tables/plays.tbl                  (how often each song was played, made from the lines above; may be deleted at any time)
├── Tables/prints.tbl                 (what each song sounds like, about 11 KB a song; deleted, it is made again, which takes long)
├── Tables/fits.grid, fits-new.grid   (which songs fit "Sad" or "Bells", a byte for each song and tag; and those that came since. Made of the lines below)
├── History/2026-12.tsv                (the same from earlier versions; still shown, no longer written)
├── .rec/                               (in-progress files; recovered on boot after power loss)
├── thumbs.idx, thumbs.bin              (small covers, one per album; made once)
├── stations.m3u                        (saved radio stations, §5.16)
└── labels.txt                          (names and places used lately, §5.15)
```

- **Card:** SDHC (FAT32) or SDXC (exFAT) up to 2 TB as sold, Class 10 / U1 or better, with an MBR partition table
  or none (GPT isn't supported). The deck never formats a card itself. ESP-IDF hard-codes exFAT off
  (`FF_FS_EXFAT 0`, no Kconfig option), so `tools/fatfs_patch/patch_fatfs.py` generates `components/fatfs`
  with it on before every build. `test/host/exfat.sh` checks that driver against images of 64 GB and 2 TB made by macOS.
- **Several tasks on one card:** the recorder, the player, the converter and the library scan each use the card at once. FatFs lets one
  in at a time, and with `CONFIG_FATFS_FS_LOCK` it refuses to delete, rename or overwrite a file that is open elsewhere. Up to 12 files
  can be open. A playlist or library index caught by a power cut while being replaced is put back at the next start.
  On exFAT a folder that outgrows its first cluster (about 340 files at 32 KB) while it is being listed ends the listing with an error;
  the library scan then reads that folder again, and never takes songs off its list after a scan that wasn't complete.
  `test/host/fatfs_tasks.sh` runs six tasks against that driver, on exFAT and FAT32, under ThreadSanitizer and AddressSanitizer.
- **Files over 2 GB:** the toolchain's C library and ESP-IDF's file layer use 32-bit positions, so the .opus writer,
  its crash repair and the player go to FatFs directly through `audiofiles/bigfile`. Repair reads only the last
  megabyte or two, and seeking halves the file instead of walking it. On FAT32 a recording goes on in a new file
  just before 4 GB. An .m4a does after 2^20 frames (6 h 46 min at 44.1 kHz), because its index is held in memory.
  `test/host/bigfile.sh` records, breaks, repairs and plays about 60 hours on both formats.
- **Throughput:** the worst case is 256 kbps Opus or about 320 kbps AAC, tiny. Writes are
  batched in 32 KB aligned chunks and `fsync`'d every 5 s so power loss costs at most 5 s.
- **Power-loss recovery:** in-progress `.m4a` files sit in `.rec/` with two small companions: a
  `.idx` journal of AAC frame sizes (fsync'd with the audio every 5 s) and a `.tag` sidecar holding
  the song's tags. On boot, `m4a_recover` trims the file to the last journalled frame, writes the
  `moov`, tags it *partial*, and files it into the library. Plain (non-fragmented) MP4 keeps the
  files maximally compatible. `.opus` files need no journal: Ogg pages carry CRCs, so
  `oo_recover` keeps every complete page, cuts the torn tail, sets EOS and marks the tags *partial*.
- **Library index** (as built): `Tables/songs.tbl`, a StreamDB table, holds every song's tags, path, size and date. A new
  or changed song is a short note in `songs.notes` beside it, so a power cut costs at most the last note; the table is
  written anew from itself and the notes once some hundreds have come together. `index.bin`, which did this before, is
  taken over once and then removed. At boot it is loaded, then a
  background scan compares it with the card and reads the tags of new or changed files only.
  Playing and browsing work meanwhile; the scan waits while recording. In memory a song takes about
  100 bytes on a board (names shared by many songs are stored once; titles and paths stay on the card, `docs/SYNC.md` §4), and 3 MB of PSRAM is always left free;
  if a library doesn't fit, the deck says how many songs it holds. Tested on a Mac with 20,000
  MP3s and with 50,000 made-up songs; speed on the board is not measured yet.
- **Source:** every song is from the radio, a music server, Bluetooth, imported, or live (on-board, USB or headset microphone). Recordings carry it as a tag (`TAPEDECK_FROM`, `TXXX:FROM`,
  a freeform `from` in M4A, `IFRM` in WAV), copies made on the deck keep it, and it is in the songs table (an `index.bin` from before that had it is taken over as it is; of an older one each file is looked into once). Older recordings are worked out from
  their other tags. Files from elsewhere are never rewritten: one without the tag counts as imported, and copies from a server are listed in `from-server.txt` beside the index.
- **Free-space gauge:** shown as remaining "minutes of tape" at the current bitrate.
- **A full card** (as built): the recorder looks at the free space every 2 s. Under 32 MB it closes the file, ends the tape and says so; that leaves room for the index
  of a long .m4a and for repairs. From how fast the card fills it warns once when less than 10 minutes are left. A write that fails ends the tape too, without
  another attempt; the unfinished file keeps its journal and `.tag` and is repaired at the next start. `test_mic.c` does both to each kind of recording.

### 5.10 Microphones (as built)

48 kHz stereo PCM goes from the ES8389 to the meters, and while the tape runs through the same ring buffer,
Opus encoder and crash recovery as Bluetooth audio. REC arms the microphones, paused, so the level can be set; PAUSE
starts the tape (PLAY and REC do too).

- **Before the start:** while armed, the last 5 s stay in the recorder's ring buffer (4 MB of PSRAM), at most 2 MB of them, the oldest dropped as
  new ones come. PLAY only stops the dropping, so there is no join to get wrong: the test starts tapes while the microphone runs and
  finds every block once, in order. After a gap of 0.5 s, or a change of format or source, it begins again. In memory rather
  than on the card, so waiting in standby doesn't wear the card or use power writing. Settings: 5 s (default) or off.
- **AUTO:** the ES8389's own level control: 18.5 dB of preamp plus up to 24 dB, aiming at -12 dB and staying
  under -4 dB, moving about 12 dB a second. The bits are from Everest's datasheet (rev 5.0, registers 0x29 to
  0x2D). Linux's driver mislabels the fields and leaves the gain limit at -31 dB, so don't copy it.
- **MANUAL:** a 12-step fader over the preamp, 3.5 to 36.5 dB, 3 dB a step. It can be moved while recording.
- **Voice mode** (noise reduction for speech, `soundkit/denoise`; remembered per source, on by default only for a Bluetooth headset): both microphones mixed and brought down to 16 kHz mono, 10 ms
  hops, noise tracked per band by speech probability (Gerkmann & Hendriks 2012), log-MMSE gain (Ephraim & Malah
  1985), at most 20 dB. Opus voice mode, 32 kbps at most. Measured on the Mac with a synthetic voice: with noise
  5 dB below the voice, speech stands out 4 to 6 dB more against hiss, fan and hum; pauses are about 18 dB quieter; against
  other voices there is no gain (3.8 to 3.9 dB). With hiss 15 dB below, the pauses still get quieter but the speech
  itself loses 1.6 dB of accuracy. Espressif's neural `nsnet4` (esp-sr, closed source) may do better on
  changing noise; compare on real recordings.
- **One codec, one user:** speaker and microphones share a chip and a clock, so `board_codec()` is a single
  device: the speaker lets go of it while the microphones are on.
- **To check on hardware:** the AUTO settings by ear, whether its two channels move together (if not, the
  stereo image will wander), and how much screen or radio noise the microphones pick up.

- **WAV or FLAC instead of Opus** (picked in the top bar's source list): 16-bit, crash-safe like the other formats. WAV goes
  over 4 GB as RF64 on exFAT. FLAC (`audiofiles/flac_file`) is our own writer: fixed predictors, 16 or 24 bits, up to 8 channels and 192 kHz, with
  tags and cover. It leaves the optional MD5 checksum empty; every frame still has its CRC. The reader takes any FLAC of up to 24 bits.

### 5.11 USB microphones (as built)

- **Port:** J3 on the Waveshare (MX1.25, 4-pin, 5 V always on), the USB-A socket on the Korvo-1 (500 mA).
- **Driver:** our own (`audio/usb_mic`, `audio/usb_audio`) on Espressif's USB host library, because their
  `usb_host_uac` handles Audio Class 1.0 only. Ours does Class 1.0 and 2.0 at full and high speed, 16, 24 or 32 bits,
  8 to 48 kHz, mono or stereo. It prefers 48 kHz and 24 bits, and sets and checks the clock.
- **To WAV or FLAC:** with either chosen and voice mode off, or whenever more than two inputs are picked,
  the samples keep their rate and width: up to 32 inputs, 16 to 32 bits, and up to 48, 96 or 192 kHz as set. At 0 dB they are untouched. No automatic
  level. FLAC falls back to WAV above 8 channels or 24 bits. The deck plays all channels, mixed to fit the output (§6.10).
  8 channels of 24-bit are 1.2 MB/s at 48 kHz, 2.3 at 96, 4.6 at 192. The SD card's limit is still to be measured.
- **Level:** AUTO aims at −12 dB, looks one 20 ms block ahead so nothing goes over −3 dB, and rises 12 dB a second.
  MANUAL is −6 to +27 dB in 3 dB steps. A gain after the converter can't undo clipping inside the microphone.
- **Inputs screen** (`ui_inputs`, `dsp/in_strip`, `app/inputs`): for each input a meter, a clip lamp, REC and a gain of −20 to +50 dB in steps of 1 dB. The device's own
  volume control is used as far as it goes and the deck adds the rest, gliding so it doesn't click. **LINK** gives all inputs one gain,
  and the split between device and deck is then the same for all, so an ambisonic microphone's channels stay matched; on by default for four channels. The kHz button sets the
  highest rate and shows the one in use. Gains can change while recording. Remembered for the last few devices by vendor and product number.
- **Faults:** lost packets become silence, a stalled stream is restarted, unplugging stops and keeps the tape.
- **Limits:** the USB library books one packet of at most 1024 bytes per 125 µs, so 8 MB/s; the SD card will be
  the tighter limit.

### 5.12 Bluetooth headset microphone (as built)

- `bt/bt_mic` is the hands-free *audio gateway*, the phone's side: it calls the remembered headset and sends silence
  back, which keeps the call open. `audio/hfp_pcm` decodes mSBC (16 kHz) or takes plain 8 kHz samples, fills lost
  frames, and shares the USB microphone's level control.
- **Which one:** each speaker is asked for its services once connected. The last with hands-free (`0x111E`) is remembered apart from the last speaker, so a
  plain speaker connected later doesn't replace it. The source list has it by name; without one it isn't there, and forgetting it goes back to the microphones.
- Call quality only, and no music at the same time: both are limits of Bluetooth Classic.
- **Radio settings:** the controller must run in dual mode with one synchronous (call) channel. Until December 2026 both
  boards' configurations had it on LE only, in which case no Classic audio at all would have worked; `bt_core.c` now
  refuses to compile that way.
- **To check on hardware:** whether headsets accept a call from a device they know as a music source, how fast the
  call opens, and whether music comes back cleanly afterwards.

---

### 5.13 The workbench: background jobs (as built)

Opened from Settings. `work/jobs` keeps up to 64 jobs in `/TapeDeck/jobs.bin`; one task works through them.

- **Convert:** WAV or FLAC recordings to Opus at 96 to 256 kbps, or WAV to FLAC, one or many, keeping or deleting the originals. More than two channels are kept
  as separate Opus streams in one file. The original is deleted only after the new file is complete, in the library
  and in every playlist that had the original, and not while it is playing.
- **Effects** (`soundkit/effects`): a parametric equalizer (five bands: low shelf, three bells, high shelf; each with its own frequency from 20 Hz to 20 kHz, ±12 dB and width; set on its own screen by dragging points on the curve or with faders; the curve drawn is computed from the filters that make the sound), a compressor (threshold, ratio, gain) and a reverb (size, tone, amount) on any song, heard live
  while the sliders move, saved as a **new** song in Opus, WAV or FLAC. The original is never touched.
- **Speech filter:** `soundkit/denoise` (§5.10) on any song, saved as a new 16 kHz mono file in Opus (32 kbps), WAV or FLAC, as long as the
  original and in time with it. It needs 0.1 s to learn the noise, so the very start is quieter. Not heard with LISTEN.
- **Duplicates:** `.m4a` and `.opus` recordings with the same artist and title, at most 3 s apart in length; a partial one counts only if a complete one exists.
  Kept: complete before partial, then `.m4a`, then the larger file. Copies from different albums are shown but not ticked, since they may be different versions.
  Unknown artists, unnamed tracks and microphone recordings are left out. A copy is deleted only after a confirmation, and only if the one that
  stays is sound; it takes over the other's place in playlists, and history entries play it. Partial recordings are not joined.
- **Deleting** (`JOB_DELETE`): a song leaves the library at once and every job waiting for it is dropped; the file and its lines in the playlists go when nobody
  plays it and nothing is recorded, before any other job and also when the list is paused. Taken off the list before that, it comes back. A tape with its songs is one job: its
  playlist moves to `.jobs/tapeN.m3u8` first, so what is recorded on a tape of that name afterwards is safe, and each song leaves that list as it is deleted. A power cut
  resumes it. A file that can't be deleted within five minutes is reported and shown again.
- **Out of the way:** lowest priority, so it goes on while the deck plays and records with whatever they leave. The card has no priorities: `app/disk` counts
  how long it is busy for the background and for the rest, and the background waits when that is more than 70 % together. Labels and deleting still wait for the end of a recording.
- **Prints** (`work/printer`): with nothing on the list the same task makes the print of each song, for finding copies and for *nearby* (`docs/SYNC.md` §2). The workbench shows how far it is: *Audio prints: 320 of 1085 songs*.
- **What songs sound like** (`work/listener`, `work/hearing`): once the prints are made, an app listens to each song once, with a model (CLAP) that it brings along, and writes down the parts of the song and how each sounds, about 1.2 KB. Only while the device is plugged in, not hot and not saving power; a song takes a second on an M4 Mac, which listens to six at a time. When its own songs are done, it goes on with those of the other devices of the group that are there: each file is fetched over the Wi-Fi, two at a time, listened to and deleted at once (`.heard` on the card; `decks_borrow`). No device is woken for that. An iPhone goes on with it at night, on the charger. Of that `lib/fits` fills the tables of which songs fit which of 216 tags. Boards have no model. The workbench shows how far it is: *Listened to 320 of 1085 songs*.
  Copies become one song of the library: plays are counted together and the best file plays. Every file stays, on its album.
- **Power cuts:** work happens in `/TapeDeck/.jobs/` and moves into place when done; an interrupted job starts again.

---

### 5.14 Monitoring (as built)

- **MONITOR** on the deck plays what is being recorded (`audio/monitor`): off, the USB speaker, or the board's own. The − and + beside it set how loud it is, for a phone and a microphone alike. While a microphone is
  monitored the Korvo-1's VOL keys do that instead of moving the microphone level.
- It is fed what the meters are fed and drops sound rather than hold up the recorder. `soundkit/drift` reads its queue up to 0.5 % faster or slower,
  because recording and playing run on different clocks.
- About 200 ms behind a phone, 80 ms behind a microphone (designed, not measured). Microphones are heard before noise reduction, and only over USB: on the deck's own speaker
  they would howl. While a phone recording is paused, so is the monitor.
- Not over Bluetooth: the radio would have to receive and send music at once.

### 5.15 Names for recordings (as built)

What has no name of its own (microphone clips, tapes, tracks a phone sent no title for) can be given one, and recordings a place too. It is
always optional: a pencil in History, NAME IT on a recording's details (`ui/ui_details`), a pencil for the tape in its open case and, for 12 s, one beside SAVED; no question is ever asked.

- **Screen** (`ui/ui_name`): name, place, up to 8 suggestions (`lib/labels`: last used first, then ready-made ones) and LVGL's keyboard. ASCII only. A
  title the deck made up is shown greyed, not to be deleted first.
- **In the file** (`audiofiles/tag_edit`): only the part with the tags is written again. Opus files have 512 bytes of room for it and keep their page
  layout; FLAC has padding; in `.m4a` and `.wav` the tags are at the end. The bytes to be written go into a journal
  (`.jobs/label.bin`) with a checksum first; after a power cut the next start finishes from there, so a file is never left half changed.
- **When:** as a job at the head of the workbench's list, also while that is paused. It waits while the deck records or the song plays. The
  library shows the name at once and keeps the song's id, so queues and History stay right.
- **What stays:** file name, history file and playlists' entries. History shows a recording's present name by looking it up.
- **Tapes** are renamed as files: "Tape 07" → "Tape 07 Choir". The recorder looks for the number, so a session goes on in a tape renamed meanwhile.
- **Only the deck's own files** (encoder tag "Tape Deck"); music copied to the card is never written to.
- `test/host/test_tags.c`: every format, sound and other tags unchanged, power cuts at some 4,200 places, damaged files, and a WAV over 4 GB.

---

### 5.16 Internet radio (as built)

Played like a tape, and recorded from there: the player takes the station's frames from the tuner, decodes them for the speaker and hands the same frames to the recorder.

- **A server can't keep it busy** (`radio/fetch`): 8 s to answer the call, 15 s for TLS and for the header (16 KB), 30 s to the first frame of sound, 12 s of silence; the
  directory gets 60 s and 1 MB. The address actually connected to is checked: private, local and reserved ones only for stations from the user's own list. The directory
  may not lead from https to http. At most one new title in 2 s, and one shorter than 20 s doesn't start a file.
- **Tuner** (`radio/radio`): one task fetches into 512 KB of PSRAM (13 s at 320 kbit/s, 32 s at 128). Sound begins with 2 s in hand, after a dropout with 5 s. Broken connections are
  tried again after 1 s to 15 s, for ten minutes. Holds a network and a stay-awake handle while tuned in; PAUSE lets both go, and PLAY goes on with what is on then.
- **Streams** (MusicWeb's `air`): MP3, AAC and AAC+ over http or https, up to six redirects, `.pls` and `.m3u` on the way, song titles out of the stream (ICY). Each frame's header is
  checked, so a cut in the data costs a frame. No HLS, Ogg, Opus or FLAC.
- **Recording** as sent, nothing encoded: `.mp3` with an ID3v2.4 tag in a fixed 4 KB at the front, or `.m4a`. Tags: `STREAM_URL` (MP3) or `stream_url` (M4A) beside the station's name. A file for each announced
  song if *splitting* is on, no attempt at finding the exact cut.
- **Stations:** the public-domain directory at radio-browser.info, by country, state, and words (name, else kind of music), up to 120, the most popular first. It has no cities and no search by
  distance. Saved ones, up to 100, in `stations.m3u`. A station's place on FM is only known when its name says it.
- **Without Wi-Fi:** if it is off or no network is saved, RADIO (or a tap on a station) opens the Wi-Fi page over the stations; it closes by itself once any network is joined,
  and what couldn't be asked is asked then. With a saved network out of reach the page stays, says so and has a WI-FI button, on MY STATIONS too.
- **Certificates** are checked against ESP-IDF's bundle, their dates aren't: the clock may never have been set.
- **Memory:** ring, lists, task stacks, TCP/IP and encryption buffers are in PSRAM where the IDF lets them.
- **AAC+ version 2** (parametric stereo) has one channel in its header and both sides hidden in it. Recordings say so in their `AudioSpecificConfig` (0x548), for other players; ones made before
  2026-12-23 don't, and are stereo on the deck all the same. A station that is really mono plays the same on both sides.
- **To check on hardware:** Espressif's decoder with AAC+ version 2, Wi-Fi with a Bluetooth speaker (one antenna), free internal memory with Bluetooth, Wi-Fi and https together, and AAC+ stations.

### 5.17 A music server: playing from it and copying (as built)

The songs of a Subsonic-compatible or DLNA server, one at a time, streamed like the radio but found in the library, or copied to the card as files.

- **Connected or not** is the user's choice (`sv_connect`, `sv_disconnect`), from the page under RADIO or in Settings. Connected, a Wi-Fi hold is kept and what fails is tried again every 20 s. Disconnected, the song from there stops, its songs
  leave the library, and the hold goes. The deck starts disconnected.
- **In the library** (`library_serve`): songs without a file, path `sub:/<album>/<song>`, ids from 131072 up, never written to the songs table. The catalogue comes from `search3` with nothing to search for, 200 at a time, or album by album
  from servers that don't answer that. The same song keeps its id over a reconnect until the deck is switched off. One that is on the card too (title, artist, album, length to 3 s) isn't shown twice. `library_show` picks card, server or both.
- **On tapes** a served song is the line `sub:/<album>/<song>#<server>`, the last being 8 hex digits made of a DLNA server's `udn`, or else the address and user. It is found by its path, and stays when the server isn't connected or no longer has it: playing skips it.
- **DOWNLOAD** on an open tape copies its served songs, and puts each file in its line's place on every tape. What fails stays as it was.
- **CLEAN UP** in the workbench: the whole catalogue is asked for again; then the lines of this server that aren't in it are listed, with the number of tapes. They go after a second tap. Same artist and title elsewhere in the library: the line is changed to
  that instead. Without a whole catalogue (no answer, not enough memory) nothing is listed or changed. A Subsonic server whose address was typed another way counts as another server, so its older lines are left alone.
- **Look:** blue paper and a Wi-Fi sign on served songs, albums and playlists; the sign alone where an artist or genre has both.
- **Playing** (`radio/radio`, `play/player`): the tuner's task fetches one song after another into the radio's ring. Files come as they are, with `format=raw`: `radio/far` makes the answers to `Range` questions look like a file, so the same `media_read` takes the frames out of it that reads the card (64 KB of what was read last are kept;
  up to 128 KB are read over rather than asked for anew). The player gets frames only, and never waits for the network. What the reader can't make sense of, and a server that can't begin in the middle where that is needed, is asked for again with `format=mp3`. The next song is asked for as soon as this one is in, or 20 s
  before a song of the card ends, so there is no gap; the encoder's padding is cut by the LAME tag. A broken connection goes on with a `Range`, or by leaving out what has been heard. A jump asks for the place in the file, and
  uses `timeOffset` for converted songs where the server has that extension, else it fetches from the beginning. Paused, the connection is let go. A song the server can't give is skipped with a message; five in a row stop it.
- **Covers** are fetched when they are to be seen, and kept in `.covers/`.
- **Finding one** (the component MiniMDNS): our own one-shot mDNS question for `_subsonic._tcp.local`, from a port of its own, repeated while the page looks for servers. The answers are Bonjour's or Avahi's;
  a TXT entry `path=` is the server's folder. The usual servers (Navidrome, gonic) don't announce themselves, so an address can be typed. `.local` names are asked for the same way, and again
  when nobody answers at the last number. Discovery doesn't cross from one subnet to another.
- **Language** (`server/subsonic`): API 1.16.1 with XML answers, read as they arrive in a fixed amount of memory. Login by `t = md5(password + salt)` with a new salt for every question. `getAlbumList2`, `search3`, `getAlbum`, `getPlaylists`, `getPlaylist`, `getCoverArt`, `getOpenSubsonicExtensions`.
- **DLNA** (`server/dlna`): SSDP `M-SEARCH` finds servers, and finds a saved one again (by its `udn`) when it has another address. ContentDirectory `Search` for all music, 200 at a time, or the folders one by one (3,000 at most) where it can't search. An album's
  id is made of its name and artist. Only addresses on the server itself are followed. Played: every file the deck knows, as it is, or else an MP3 it offers as another `res`. If a server builds its database anew its songs may get other ids: CLEAN UP finds them by name.
- **The page:** albums in seven orders of the server's (`getAlbumList2`), its playlists (a copied one becomes a tape), and its search.
- **Copying** (`server/server`): `download` gives the original file. Refused, `stream` with `format=raw` gives the same, and the deck stops asking for downloads until the next login or restart.
  What the deck doesn't play comes as MP3 from `stream` with `format=mp3`. An error in place of a file is recognised by its first bytes, and every file is opened and looked through before it goes into the library.
- **Interrupted**, it goes on with an HTTP `Range`, or from the beginning if the server doesn't know those; five tries without getting further end it. A file whose length was announced must have that length.
- **In the background:** one task at low priority, which stops while recording and while the player's lead is short, and leaves 32 MB on the card. Files grow in `.get/` and are renamed into `Library/<Artist>/<Album>/`.
  A song is there already if that name is, with any of the deck's file types. The list, up to 100 albums or songs, is in memory only.
- **The way into the house** stays shut (`radio/fetch`): a server out there can't redirect the deck to an address at home.
- **To check on hardware:** speed to the card, streaming and copying while playing to a Bluetooth speaker (one antenna), and free internal memory with https.
- **Keep the server songs I play** (Settings, off at first): `sv_keep` puts a song on the copy list once 30 s of it have played, so one skipped over isn't copied. `test/host/test_controller.c` checks that rule, and what each key does in each state, on the real controller. It goes where its album would, and tapes that list it have the file from then on.

### 5.18 Winding with sound (as built)

- **How** (`play/wind`): a piece of 240 ms is decoded, played at twice its speed (an octave up) and 12 dB down, and the next one is taken further along. The speed is 4× all the time, as on a tape deck. Only about twice as much is decoded
  as when playing, plus what the decoder needs before each piece. Backwards, each piece is turned round. The ends of a piece are faded over 8 ms.
- **Too slow a processor** makes the steps longer, not the tape slower; the sound then has gaps.
- **Letting go:** the song goes on from the piece that was heard then, not from the one decoded last: a Bluetooth speaker is some 0.3 s behind.
- **AAC that goes to the speaker as it is** is decoded and encoded while it winds, and goes as it is again afterwards.
- **Ends:** at the start of the song it plays on from there; at the end the next song plays. Neither waits for the key. Paused, it is heard while the key is held, then paused again.
- **History** doesn't count wound time as heard.
- **Not wound:** a music server's songs, the radio, a phone being recorded (`player_can_wind`).
- **Checked by machine:** `test/host/test_player.c` runs the player with real files whose sound tells its place in the song, in WAV, Opus, MP3 and AAC, both ways.
- **To check on hardware:** whether the processor keeps up (FLAC at high rates, Opus with many channels, a slow card), and how it sounds.

## 6. PLAY: Bluetooth speaker playback

> **As built in M3 + M4 (first pass).** The library
> is a turning tape carousel (§6.3), with the FM tuning dial for speakers in a drawer beside it (§6.1). REW/FF tap skip tracks; the speaker's own
> FF/REW wind as long as they are held (§5.18). The song and position survive a reboot. See §6.6 for how
> track info and cover art reach the speaker.

### 6.1 Finding a speaker

- **PLAY** never asks: it plays on the output that is set. Until a Bluetooth speaker has been picked, or once the last one is forgotten, that is
  the deck's own; a Bluetooth speaker is called, and the song waits for it.
- **FIND ANOTHER**, at the foot of the speaker list, opens the **tuning dial**: a horizontal FM-style dial whose
  needle sweeps, over the band Bluetooth is in (2400 to 2480 MHz). It scans for as long as the dial is open, 10 s at a time, except while a speaker connects and
  while the tape plays over Bluetooth. Each audio sink found appears as a station marker on the dial and as a row in the list below (name, signal bars), and goes
  again when two scans have missed it. Their places on the dial are made up: Bluetooth hops over the whole band.
- Tap a station to connect. The last speaker is remembered and reconnects automatically the next
  time PLAY is pressed. Once one is connected the dial goes away, back to the deck if it was opened from there, else to the tapes.
- **Changing it later:** the list at the top right of the deck, stopped or playing: this
  device, a USB speaker, the Bluetooth speakers used before (up to 8), and FIND ANOTHER for the dial. The song goes on at the one picked. The library has the same list at the same place, and goes back to itself. A red dot marks the list of what is recorded, a speaker the one of where it plays.
- Only devices whose Class of Device includes *Rendering/Audio* are listed.

- **This device**, first in the list, is the board's own speaker (`audio/spk_out`): 48 kHz, no Bluetooth. It is remembered
  like any other. It is also used when no Bluetooth speaker ever connected, or the last one is forgotten.
  `BOARD_SPK_CHANNELS` says what the output has, and `audiofiles/chan_mix` makes that of the music, as for a USB device: 2 on the Korvo-1 and the Mac,
  1 on the Waveshare, whose amplifier carries only the left channel.

- **USB speakers** are listed by name while plugged in (§6.10).
- **Volume** (`app/volume`) is remembered for the last 16 speakers. A new USB device starts at half, in case it's headphones. Bluetooth uses
  AVRCP absolute volume in both directions: it is sent once the speaker says it takes it, and its own buttons are followed. What it reports within a second of a command is taken as
  an echo. If a speaker doesn't offer it, VOL says to use the speaker's buttons.

### 6.2 Codec to the speaker

| Recording | Speaker supports AAC | Output |
|-----------|----------------------|--------|
| `.m4a` | Yes | **Passthrough**: AAC access units go out as-is (the stack adds LATM). Needs the same rate/channels as the link, AAC-LC, and every AU ≤ MTU − 20 bytes; otherwise it is decoded and re-encoded. |
| `.m4a` | No | Decode AAC → SBC (bitpool 53, or the highest the speaker accepts) |
| `.opus` | Yes | Decode Opus → AAC 256k |
| `.opus` | No | Decode Opus → SBC |
| `.flac`, `.wav` | Either | Decode → AAC 256k or SBC, mixed to stereo and resampled as needed |
| `.mp3` | Either | Decode MP3 → AAC 256k or SBC. Rates from 8 to 48 kHz; encoder delay and padding are trimmed when the file has a LAME header, so albums stay gapless. Free-format MP3 isn't supported. |

Tape Deck asks the speaker for 44.1 kHz stereo (what recordings and almost all music are), so
`.m4a` passes through and Opus is resampled 48 → 44.1 kHz once. With the cue keys, or from the list of this tape, the next song comes in over the last 0.1 s of the old one, with one decoder: that piece is decoded before the new file is opened, then mixed under it (`leave_song`, `mix_tail`). AAC that passes through is only cut. Tracks join gaplessly: the PCM
FIFO carries over between files, Opus pre-skip and end padding are trimmed, and AAC priming is
cut using the file's duration. Sending is paced to real time with ~120 ms queued in the stack.

### 6.3 Library browsing: the tape carousel (as built)

A six-sided cassette rack on a turntable, seen from the front, seven tapes to a side.

- **Turning:** drag it, flick it (it coasts and clicks to a side), tap a neighbouring side, or tap / slide
  along the **# A–Z** letters on its base.
- **FILTER** (`lib/search`, `ui/ui_search`): a page of blanks, *Any* (title, artist or album), *Artist*, *Album*, *Title*, *Genre*, and *Origin* from a list. Every word has to begin a word of the name; accents, dots and apostrophes don't count. The lists then show only what has all of it, on every one of them, until a blank's button at the top is tapped. Each blank is a pick (`lib/pick.h`), and the shelves are read from the card's tables with them (`pick_rows`).
- **SEARCH** (`lib/finder`, `ui/ui_find`): filters by name, genre, format, plays and by what songs sound like, headings within headings, the parts of songs, and what sounds like a song, a part, an artist or an album. `lib/finder` answers from the library, `lib/fits` and `lib/sounds`; a task of its own asks it one question at a time, so the screen never waits. Only the rows in view exist, however long the list is.
  - **Upright, 480 × 800** (on an iPhone as high as it is): `board_display_turn`. On the boards LVGL draws into a buffer of its own (768 KB, taken the first time), which is turned into the framebuffer that isn't shown (`board/turn.h`). The Mac's window and the iPhone turn as well. All other screens lie. Not tried on a board.
- **DECK** at the top left goes to the deck from anywhere in the library, **BACK** one step.
- **A tapped song** plays with its list in the list's own order, from its place on to the end; the ones before it stay before it (`queue_set`). Only shuffled is it first.
- **History** goes back to the library when it was opened there, else to the deck.
- **Sorting:** ARTISTS, ALBUMS, GENRES, SONGS, MOST PLAYED, ORIGINS, or TAPES (recording sessions and saved mixes), chosen from one list. Upper
  and lower case and a leading "The" don't matter. Songs with no artist, album or genre tag take the
  folder's name or come last.
- **MOST PLAYED** has every song that was ever played, the most often first, with its plays; of equals the one heard last. **ORIGINS** says how a song first came to the deck, whatever became of its file.
- **A song is shown once,** however many files it has (§6.8).
- **An album** is its name plus its folder, so two "Greatest Hits" stay apart. Radio recordings lie in their artists' folders and have the station for their album:
  for them the name is enough. An open case with several artists says each song's.
- **Each tape** shows the cover, the name in ink and a line below (artist, or how many songs). No cover:
  the initial on a coloured label, always the same colour for the same name.
- **Tapping a tape** opens an artist or genre as a rack of its albums, and an album or tape as an
  open case: large cover, J-card song list, SHUFFLE, ADD TO MIX. Tapping a song plays on
  through that case; on the SONGS shelf, through the whole shelf.
- **The mix** is a short list of picks, not of songs: an album or a song by what it is, an artist or a genre by its name, everything, or everything the filter shows. A pick can also leave out: with everything on the mix, a tab takes its tape out of it.
  - **+** puts a tape on, a tick says it is on, **−** that a tap takes it out of something wider. An open artist or genre has ADD ALL, an open case ADD TO MIX.
  - **ALL / none** puts everything on it, or with a filter on what the filter shows; again turns it inside out: only what was taken out is on it. **CLEAR** empties it, **SAVE TAPE** writes `Tapes/Mix NN.m3u8`.
  - The line below says what is on it: *MIX: everything, without Bjork*.
- **The mix is the deck's tape** as soon as something is on it (`TD_EVT_UI_MIX`): it starts with its first song, and a song that plays is heard to its end first. Every change follows at once. With nothing left on it, what plays goes on as a tape by itself. The library has no transport keys: PLAY, shuffle and repeat are the deck's.
- **It plays in the order of the shelf that was looked at last** (`picks_in_order`): a group of picks is given the shelf, and is then read through that shelf's table as one, no longer pick after pick. By album: album after album in track order; by artist: an artist's albums one after another; by genre: one genre to its end before the next; by song: by title; by origin. A song that is on two albums comes with each. The tapes' shelf has no order of songs and leaves it as it was. Changing the shelf sends the mix again in the new order.
- **Details:** an i in a circle beside each song (SONGS shelf, open cases) and in the deck's display. `ui/ui_details` shows at once what the library knows; `TD_EVT_UI_DETAILS`
  has the controller read the file (`media_probe`) for the rest: date, bit rate, bits, source, cover, lyrics. The cover is shown too, and FIND ART and FIND LYRICS are here. The bit rate is the average of the sound alone, without tags.
- **Deleting:** the bin beside the turntable turns the **+** tabs into bins, on songs (SONGS shelf, open cases) and on tapes; artists, genres and albums are
  opened to get at their songs. `ui/ui_delete` asks: KEEP IT or DELETE, for a tape also ONLY THE TAPE or TAPE AND SONGS, with the number of its songs that are on other tapes.
- **Covers** are made in the background as tapes come into view, once per album (§5.9), and wait while
  recording. The decoder reads baseline JPEG only.
- Only four sides exist as objects and are refilled as they come round, so 20,000 songs scroll like 20.
- The font has basic Latin only: accents are dropped on screen and other alphabets show as `?`.

### 6.4 Transport and play order

| Control | Behaviour |
|---------|-----------|
| ▶ PLAY | Starts, and resumes when paused. While a song plays it does nothing. While recording it stops the recording and plays |
| ❚❚ PAUSE | Pauses; a board's one button (`TD_KEY_TOGGLE`) plays and pauses |
| ■ ⏏ STOP/EJECT | Stop. Pressed on the deck when nothing plays or records: open the library, like tapping the cassette |
| ⏮ REW / ⏭ F.FWD | Tap, on letting go: previous/next track. Hold (0.4 s): cue/review with sound, until it is let go, at 4×, with the light on and the reels turning fast, backwards for REW. Only songs on the card: on a music server, the radio or a phone holding does nothing (§5.18). Previous restarts the track if more than 3 s in. |
| 🔀 SHUFFLE | Off / On: no repeats until the list is exhausted, least recently heard first, avoids the same artist twice in a row |
| 🔁 REPEAT | Off / All / One |
| Volume | AVRCP absolute volume to the speaker, shown as a rotary knob |

Play position and queue survive reboot ("the tape stays where you left it").

**Shuffle (as built).** Songs never heard come first, in random order, then the others from the longest ago to the
latest. Then the order is loosened: each song can come up to a quarter of the list early, and an eighth more to keep an artist
from playing twice running. In a long list, what you heard last stays out of the first half. The library keeps the time each song was last heard in
memory, read in the background after start-up from a table that is kept beside History (`lib/plays`) and updated as songs are logged (30 s heard, or half of a short song).
Songs played with History off, erased from it, or renamed since, count as never heard.

**Up next (as built).** While playing, the display window shows the next song, following shuffle and repeat, or *End of the
tape*. Tapping it lays a card with the whole tape over the cassette, in the order it plays: the songs before this one in grey, this one
marked, then those to come. It opens at the one that plays. Tapping another goes there, and plays if paused. The songs before are
those before it on the tape, heard or not: what was really heard is in the history. The order lives in `src/play/play_queue.c`: only the player task changes it, others read it under a short lock. A tap
names the place and the song, so one that arrives after the order changed does nothing.

### 6.5 Now playing

The cassette label shows the recording's embedded art and tags, the amber display shows the time played and the
song's length, and the tape visibly moves from the left reel to
the right as the song plays.

### 6.6 Track info and cover art on the speaker (AVRCP Target)

A speaker, car head unit or headphone app shows what a phone sends it. Tape Deck sends the same:

| What | AVRCP | Source |
|------|-------|--------|
| Title, artist, album, genre | GetElementAttributes 0x1, 0x2, 0x3, 0x6 | file tags |
| Track n of N | 0x4, 0x5 | `trkn` / TRACKNUMBER, else position in the queue |
| Length | 0x7 PlayingTime | file duration |
| Cover art handle | 0x8 | 7-digit handle, new per track |
| Play status, position | GetPlayStatus | the player |
| Changes | notifications TRACK_CHANGED, PLAY_STATUS_CHANGED, PLAY_POS_CHANGED (1 s) | |
| Cover art image | BIP over OBEX/L2CAP: GetImageProperties, GetImage, GetLinkedThumbnail | the file's embedded cover, else the album's `cover.jpg`; thumbnail = the album's `thumb.jpg` (recordings keep the phone's 200×200 one), else the cover |
| Speaker buttons | passthrough PLAY/PAUSE/STOP/FORWARD/BACKWARD/FF/REW | STOP on the speaker pauses |
| Volume | SetAbsoluteVolume (Tape Deck as Controller) | VOL+/VOL− |

**Bluedroid needed a patch for this.** Stock ESP-IDF 6.1.1 rejects GetElementAttributes and
GetPlayStatus when it is the Target, advertises its Target SDP record as AVRCP 1.3, and has no
cover-art responder. `tools/bt_patch/patch_bt.py` runs before every build (PlatformIO
`extra_scripts`) and generates `components/bt`: the IDF component as symlinks, with three files
changed and two added:

- `btc_avrc.c`: GetElementAttributes / GetPlayStatus / InformDisplayCharset are answered from
  data the app sets (`esp_avrc_tg_set_media_info`, `esp_avrc_tg_set_play_status`).
- `avrc_sdp.c`: the Target record becomes AVRCP 1.6 / AVCTP 1.4 with the Cover Art feature bit
  and an additional protocol descriptor for OBEX on L2CAP PSM 0x1035.
- `btc_avrc_tg_media.c` (new): the attribute store and a small BIP responder on the existing
  OBEX server API (CONNECT with the BIP target UUID, GET of `x-bt/img-properties`,
  `x-bt/img-img`, `x-bt/img-thm`, no SRM).
- `esp_avrc_tg_media.h` (new): the public API, including `esp_avrc_tg_set_cover_art`.

The shared framework package is never modified. Without the patch the firmware still builds:
speakers get play status and buttons but no track info or art. Hardware unknowns: which head
units fetch art from a source (many only do with phones they recognise), and whether every
speaker accepts the 1.6 record; reverting to stock is deleting `components/bt` and the
`extra_scripts` line.

### 6.7 Listening history (as built)

- **What:** every song played for 30 s (or half its length, if shorter) and every song recorded, with start
  time, seconds heard, title, artist, album and file. Seeking doesn't count as listening, pausing doesn't split
  an entry, and a repeat is a new one. An entry is *heard*, *recorded* or both, not one of two types. Entries carry their own names, so they outlive the files.
- **Where:** `Sync/<device>/YYYY-MM.tsv`, tab-separated text, only ever added to and synced after each song. Every device writes only to its own folder; all of them, and the older `History/`, are shown together.
  Each line also has the song's and the file's ID and its length. A power
  cut loses at most the song playing. About 130 bytes each: 6 MB a year at 120 songs a day.
- **Heard while recorded:** the radio always; a phone for as long as the monitor was on (the recorder measures it, by the same 30 s
  rule); a microphone never. The third column says `played`, `recorded` or `played+recorded`; the seconds are those heard, or the
  recording's length if it wasn't.
- **One entry for a taped radio song:** the listening and the recording end at different moments, so each writes its own line when it is
  done and neither waits. Reading a month joins them: a radio line (no file) and a recording that overlap and have the same title, or
  a station that names no songs and a recording named after its date. The radio line keeps its time, the recording gives the file.
  One tape of many songs stays an entry of its own, recorded only, so hours never count twice. A spreadsheet shows both lines.
- **Added:** a song copied from a server (`TD_EVT_ADDED`), or one the library's scan didn't know (`library_on_new`; not the deck's own
  recordings, and not while the library was empty). One line each, kind `added`, with a ninth column: the playlist or album it came with.
  Reading makes one entry of those with the same ninth column that follow each other on a day, so a copy that was cut off has what came.
  An album plays in its track order, a playlist in its own. A song heard on the day it came has the tag too, and a tap on it goes on with what it came with.
  A file renamed or moved by a computer counts as new.
- **Reading:** one month is in memory at a time (about 0.5 MB for a heavy one), so the size of the whole
  history doesn't matter. `test/host/test_history.c` checks 80 years, 3.5 million entries.
- **Without a clock** entries go to `undated.tsv` with the time since power-on. Setting the clock dates
  the ones from this session; older ones stay listed as *Before the clock was set*.
- **Clock:** local time. With a time zone picked in Settings (`app/zones`: 59 zones, each an offset and one of seven rules) it is set over Wi-Fi (§9.2) and summer time begins and ends by itself. The clock chip runs on local time too, and the deck saves the offset it was set to, so it puts right at boot what changed while it was off. Without a zone it is set by hand, summer time included. Set to an hour the picked zone doesn't have, the zone is dropped. Waveshare: PCF85063A with a coin cell.
  Korvo-1: lost at power-off.
- **Erasing** all of it is in Settings, behind a question, away from the buttons used every day.
- **Screen:** a day's highlighter stroke grows up to 8 hours, a red dot means something was recorded, a blue one that something was added, faded titles
  are no longer on the card. **RECENT**, when it is marked, has the last song on top; else the day begins with its morning. Today starts marked, other days don't, and turning to another day forgets it. The music plays in the order it was heard either way.
  Tapping a song plays the day on from there, each song once, without the added ones; tapping those plays just them.

---

### 6.8 Songs and files (as built)

The first step of `docs/SYNC.md`. Groups, and playing the songs of other Tape Decks, are described there.

- **Two IDs:** a *track ID* for the song and a random *file ID* for each file (the component SongID). The track ID is a hash (UUID version 5) of artist, title, album and the length to 10 seconds, without capitals, accents and punctuation; for the deck's own recordings also of their date.
  Without names it is made by chance. File names and folders play no part in it. Lengths within 3 seconds count as the same, also across a rounding step.
- **Kept in** `Sync/<device>/songs.tsv`, to which lines are only added. So the IDs outlive the songs table. A file that was moved or renamed is known again by its size, length and names when its old place is empty; a copy gets a file ID of its own.
- **Which file plays:** the card's before a server's, a whole one before a partial one, then lossless, then the higher bitrate, then the one that was there first. The song's **i** shows its files one after the other, each with a **PLAY** for exactly that one. Shuffle has a song once.
- **The workbench** gives a converted file the song of its original. What *Effects* makes is another song.
- **Origin:** radio, music server, Bluetooth, imported, live or made by the deck; from where; when. It is that of the song's first line, so converting, copying or deleting the first file doesn't change it.
- **Plays** are added up from the history at start-up. All files of a song share them. Lines from before there were IDs count by path, or by artist and title when that file is gone.

### 6.9 Lyrics and karaoke (as built)

- **Lyrics:** a `.lrc` file with the song's name beside it (`Song.mp3`, `Song.lrc`), or else the song's own tags: ID3
  `SYLT` (in milliseconds) and `USLT`, M4A `©lyr`, Opus and FLAC `SYNCEDLYRICS` / `LYRICS`. Songs made by *Effects* don't inherit them. **LYRICS** on the deck swaps the cassette for
  the words: the current line large, the one before above it, the next ones below, and a count-in after long pauses. When the next line is sung, all glide up together in 0.35 s; after a jump in the song they are there at once. Without time stamps it's a
  page to scroll. The line follows what is being heard, not what has been decoded.
- **FIND LYRICS** (MusicWeb's `lyrics_find`, `radio/words`) asks lrclib.net, over https and only on a tap: first `/api/get` with title, artist and length, then
  `/api/search` with the title and artist without "(feat. …)" and "Remastered". From the search, title and artist have to agree (small and
  capital letters, Western accents and punctuation don't count); from both, the length has to be within 3 s. The nearest length wins. Only timed
  lyrics are taken. They go to `Song.lrc.tmp`, then `Song.lrc`; a file that is there is never replaced. A song played from a music server gets
  them for this once.
- **FIND ART** (MusicWeb's `art_find`, `radio/art`) asks musicbrainz.org for release groups by album and artist, over https and only on a tap, then coverartarchive.org for the
  front cover (500 pixels, JPEG) of up to six. Names are compared as for lyrics. One that agrees fully is saved at once; several, or only similar ones, are shown to pick
  from. It goes to `cover.jpg` in the album's folder, never over one that is there. "Busy" (503) is common and is asked again, up to 15 times, 2 s apart. MusicBrainz alone is told the project's page as a contact.
  A song from the radio (`FROM_RADIO`) is looked for by its own title, and its cover goes to `<song>.jpg`, which `lib/cover` prefers to `cover.jpg`.
  In a folder with songs of several albums the cover goes to `<song>.jpg`, too, for each song there of that album and artist (`library_album_next`).
- **Whose a folder's picture is:** `cover.jpg` and `folder.jpg` count only where all songs of the folder are of one album (`library_own_folder`). Its discs are one album, and a song without an album, or named by its folder, can be of any.
  In other folders `lib/cover` takes `AlbumArt_{number}_Large.jpg`, which Windows Media Player writes for each album; the number is in its MP3s (ID3 `PRIV`, `WM/WMCollectionID`; `media_wm_album`).
- **Word by word:** LRCLIB's answers have a second form of the words, `lyricsfile` (YAML), for many well-known songs with the start of each word. `lf_words` turns that
  into `.lrc` with `<mm:ss.xx>` before each word, but only if the words are those of the line and in order; else the line keeps its own time. A pause of 5 s or
  more gets an empty line. If the first answer is timed by the line only, the search is asked too, and its answer is taken only if it is by the word; there a
  second's difference in length counts less than having the words' times. The large line is then dim and lights up a word at a time (a label's selection, so only
  that label is drawn). A line with several times of its own is shown whole.
- **To check on hardware:** how well the words fit over Bluetooth, where a speaker's delay is an estimate.
- **The VOCALS fader** is on the deck while the lyrics are shown, if the voice can be told apart. The voice gets the square of the fader's position, and glides there.
  - **In the apps** (`mac/vocals.m`, behind `play/vocals.h`) Apple's voice isolation finds the voice, and the song without it is the music: added up, the two are the song to the bit. That runs
    while the song plays, at the output's rate and before the effects, only once the fader is down, and is given back a minute after its last use.
  - **On a board** only for a karaoke copy. The player goes over from the song to its copy at the same place when the fader goes down; title, cover, lyrics and queue stay the song's.
- **Karaoke copies** (`JOB_VOCALS` in the workbench, only in the apps): *Title.karaoke.opus* beside the song, two stereo Opus streams in one file (mapping family 1), the music first with 128 kbit/s, then the voice with 64.
  The tag `TAPEDECK_STEMS=music,vocals` marks it; a player that doesn't know the tag plays four channels, so nothing is missing. The album is *Album (Karaoke)*, the origin *Karaoke*.
  - In the library a copy is one more file of the same song. Its audio print is made of both streams added up.
  - Our own music server lists the copies under IDs of their own (`ka-`). A board finds a copy on the connected music server for a song from that server, not for one on its card.
  - The decks of a group don't lend each other the copies, only the songs.
- **To check on hardware:** two Opus streams at once, and how long a board takes to go over to the copy.
- **SING** mixes a USB microphone or the on-board ones into the music, with level and reverb in Settings. Only through *This
  device*: Bluetooth would return the voice at least 0.15 s late. The on-board microphones can howl; a USB one is better.
- **To check on hardware:** the delay from microphone to speaker, and howling.

### 6.10 USB speakers and channel mixing (as built)

- **Driver** (`audio/usb_spk`): Audio Class 1.0 and 2.0, full and high speed. It takes the setting with the most channels that fits in the
  packets the port can send, then 48 kHz if it has it (otherwise 44.1, 96, 88.2, 192, 176.4 kHz or a lower one, in that order, and the music is resampled), then more than 16 bits. 100 ms are queued; the player keeps that queue at a steady length, because
  the speaker runs on its own clock. Devices that say how fast they want data (asynchronous feedback) are followed.
  VOL moves the device's own volume control (all channels at once, or each channel's together) to the step above, never over 0 dB, and the samples make up the
  difference, over 50 dB; without such a control the samples do all of it. The buttons on a USB headset are not read. `audio/usb_client` shares the port with the microphone driver.
- **Mixing** (`audiofiles/chan_mix`) needs no settings: each channel goes to its own speaker if the output has it, and otherwise to the nearest ones.
  Centre and surrounds fold in at −3 dB, LFE is left out of a fold, and a limiter catches peaks. The same layout on both sides is passed on bit for bit. Stereo is not spread over a surround set.
  Channels that belong to no speaker go one to one where they fit, otherwise odd ones left and even ones right.
- **Layouts** come from the WAV channel mask, or from Opus mapping family 1. Family 255 and a mask of 0 mean "no particular speaker".
  Ambisonics in Opus is not rendered: the first stream plays. AAC with more than two channels is refused, the library decodes stereo at most.
- **Order:** channels are folded before resampling when that leaves fewer, and spread after it otherwise. Effects work in stereo.
- **Known limits:** a 7.1 dongle can't tell which sockets have something plugged in. No hubs. SING works on *This device* only.
- **To check on hardware:** everything, and first whether the host controller accepts our split of its buffers (without it full-speed 5.1 doesn't fit).

---

## 7. Nostalgia design language

| Element | Real-world reference | In Tape Deck |
|---------|----------------------|--------------|
| Cassette | Generic Type I blank with a cream paper label and coloured stripes | Main visual. Label = track info in a handwritten marker font + album art "taped" to the label. A title is written smaller to fit; what still doesn't, rests 2.5 s and crawls round |
| Reels | White toothed hubs over the deck's spindles, tape seen through a clear pane between them | Spin while recording/playing, stand still while the radio is only listened to. Wound-tape amount tracks progress, for a radio song too where the station sends its length |
| REC light | Red LED in the REC key | Blinks while ready and in a pause, steady while recording; the board's LED does the same |
| Transport keys | Thin silver keys of a deck with full logic, which spring back and have lights | Symbols only (●, ▶, ⏮, ⏭, ■ ⏏, ⏸, 🔁); SPLIT and VOL keep their words. 44 px tall, with 8 px more around them for the finger. Lights: REC red, PLAY green, PAUSE amber. PAUSE is lit with the key it pauses; REC and PLAY together only while the radio is recorded. REC blinks while it waits for the music, PLAY while the speaker or the station isn't there yet; ⏮ and ⏭ blink once (0.2 s) for each skip, whoever asked for it, and stay lit while they wind. A microphone in standby lights PAUSE, which starts the tape. With nothing to skip they do nothing: no light, no sound. 🔁, like an auto-reverse key, goes through off, all and one: green while on, with a 1 beside the arrows for one song |
| VU meter | Segmented LED level meters on a 90s deck | One meter driven by decoded PCM (≈30 Hz, VU ballistics): a 47-segment LED bar right across the deck, between the cassette and the keys (−36…0 dBFS). It follows the loudest channel, however many there are, so a clip on any of them shows; the inputs screen has one for each. M4A recordings and AAC passthrough are decoded on the side just for the meter; while playing, levels are delayed to match what the speaker is actually playing: queued audio, plus the delay a Bluetooth speaker reports (150 ms if it doesn't). Green with the top seven yellow while playing, yellow with them red while recording or ready to |
| Tuning dial | FM radio dial with a red needle | Speaker discovery, Wi-Fi networks and radio stations |
| Dymo labels | Embossed label-maker tape | Device names, tape names, section headers |
| Tape carousel | Spinning cassette rack on the shelf | Library |
| Sounds | *Clunk* of keys, motor whirr, auto-stop | Taken out: the deck makes no sounds of its own |

**Palette:** faceplate charcoal `#1A191D`, brushed-metal greys, label cream `#F2E8D0`, stripe
red/orange `#E0533D` / `#F29A3A`, amber display `#FFB547`, REC red `#FF3B30`, ink blue
`#1F2A5C`. **Type:** condensed sans for silkscreened panel text, a 7-segment/VFD face for
readouts, and a marker/handwriting face for label text.

---

## 8. Screens (800 × 480)

The interactive mockups on the design canvas are the visual reference. Summary:

1. **Boot:** cassette slides in, reels turn once, tagline "Record off the radio with Tape Deck".
2. **Deck (stopped):** cassette, amber display, VU meter at rest, transport keys (REC, PLAY, STOP/EJECT, REW, FF, PAUSE), status strip (SD free time, mode, BT, battery where fitted).
3. **Rec standby:** REC blinking, "Tape Deck is ready. Pick it on your phone", source list and what it sends.
4. **Recording:** label filled with title/artist/album + art, times (source and format are in the title bar), VU meter, SPLIT and PAUSE.
5. **Library:** tape carousel (Artists · Albums · Genres · Songs · Tapes), a connected music server's among them on blue paper with a Wi-Fi sign, open case with J-card list, letters on the base, mix tray.
6. **Speakers:** tuning dial with found speakers, list with signal bars, last used.
7. **Now playing:** cassette with the recording's art, speaker name + output codec, shuffle/repeat, progress.
8. **Settings:** one scrolling list in large type: recording, playing, deck, connections, history, storage, about.
9. **History:** spiral-bound wall calendar beside a leather diary open at the chosen day.
10. **Workbench:** jobs with progress; convert picker; effects with sliders and LISTEN; speech filter; duplicates; clean up (songs on tapes that the connected music server no longer has).
11. **Inputs:** gain, meter and REC for each input of a USB interface, with LINK and the rate.
12. **Name:** name, place, suggestions and keyboard, for a recording or a tape.
13. **Wi-Fi:** on/off, the tuning dial with up to 12 networks as stations, networks around and saved, with signal strength and FORGET; the same keyboard for the password.
14. **Radio stations:** the FM dial, MUSIC SERVERS (16), MY STATIONS and BROWSE (country, state, search), in two columns with a plus to save one and a bin to remove it; a tap plays and goes back to the deck.
15. **Radio on air:** the deck with the song and station on the label; REC records it.
16. **Music servers:** the servers found, with CONNECT and DISCONNECT, and *Another address*; of the connected one ALBUMS in seven orders, PLAYLISTS, SEARCH, and their songs with COPY; what is being copied, at the bottom, with STOP.

---

## 9. Settings reference

> **The amber display** says the same two things in every state: where the sound comes from (TAPE, MUSIC SERVER, RADIO, BLUETOOTH, MICROPHONES, USB MICROPHONE, BLUETOOTH HEADSET), and below it
> what the deck does with it: STOPPED, PLAYING, PAUSED, WAITING (for the speaker or the server), TUNING, NO SPEAKER, REC READY, RECORDING, REC PAUSED. A red dot stands before RECORDING, for the
> radio too, and nowhere else. The mark at the bottom left of the cassette is what the song is stored as, or while recording what the tape is recorded from.
>
> **The deck's top bar** is 56 px high, 8 more than on the other screens, for buttons of 48 px. It has two drop-downs with two lines each: the source over its format, and the output's name. Both are always equally wide. Left: what is recorded (WAIT FOR BLUETOOTH, microphones, USB microphone, and the Bluetooth headset by its name, once one is known) and for
> microphones, for which the list stays open, voice mode, the format (OPUS, FLAC or WAV) and its bitrate (Opus, 96 to 256 kbps) or highest rate (USB to FLAC or WAV); a phone that
> sends no AAC offers the bitrate too. Nowhere else, and fixed while a file is written. While the radio plays, the station is the only source: RECORD RADIO with its bitrate, if the directory has one. Bluetooth and USB carry their
> symbol in both lists, the deck's own microphones and speaker none. The calendar and the gear stand together at the right end, beside the battery. **LEVELS**, next to the source for microphones while stopped or recording, puts a stopped deck
> in standby so that the meter is live, and drops AUTO and a fader (INPUTS for a USB device with several). Right: the output (§6.1); while recording a phone, its name is there instead.
> The hours of blank tape stand on the cassette's body and at the foot of the source list, by the free space and the bitrate of the chosen format: for Opus the set one, which is for
> all channels together; for a phone's AAC what it sends, 256 kbps until one has; for WAV rate × channels × bits, a USB device's
> by its picked inputs and the highest rate until it runs; FLAC 60 % of that; with the radio on, the station's bitrate. Under an hour it is minutes.
>
> **As built in M4:** the Settings screen (gear on the deck's top bar) has, in large type,
> split on track change, keep partial songs, REC lamp on the board LED,
> history on/off, **Erase all history** (asks first), clock, time zone, Wi-Fi, music server, keep the server songs I play, microphones start the tape at PAUSE or 5 s before, karaoke voice and reverb,
> storage (free space, songs, **Rebuild library**, and on the iPhone **Import a folder**, which copies a folder of songs from a cloud drive in the Files app) and About (version, **Check for update**, §9.3). Tap a row to step through its
> choices. No settings: it always resumes and calls the last speaker, songs under 10 s from a phone aren't kept, Opus is used if a phone sends no AAC, and
> the microphone level is set on the deck, which remembers it. After a minute the screen goes black (the backlight also goes off on the Waveshare board); any
> tap or key brings it back, and each new song for 10 s. It stays on while recording or playing (the cassette shows the
> track), except on battery, detected by the fuel gauge reading a discharge (no pin senses USB or DC power); paused or stopped counts as idle, timed from the later of the last touch and when the
> tape stopped. Asleep on battery, a touch wakes it for 30 minutes, then only BOOT (§9.1). Rows below without a control on the device are not built yet.

| Group | Setting | Default |
|-------|---------|---------|
| Recording | Split on track change | On |
| | Split on silence (> 8 s) | Off |
| | Keep partial songs | On |
| | Skip songs already in library | Off |
| | Cover art max size | 1000 px |
| | Tape length (auto-stop) | Off (C60/C90/C120) |
| Playback | Brightness | 80 % |
| Storage | Free space, rebuild library index, format card | — |
| Bluetooth | Device name ("Tape Deck"), forget paired phones/speakers | — |
| About | Firmware, IDF version, licences | — |

### 9.1 Power (as built, not yet measured)

| When | What is saved |
|------|---------------|
| Always | The processor drops from 320 to 80 MHz whenever it has nothing to do |
| Screen dark | Backlight and display controller off, no more frames read from memory; no meters |
| On battery, dark, stopped, nobody holding it awake | Bluetooth off, light sleep. All memory is kept. A touch or BOOT wakes it |
| 30 minutes later | Touch controller asleep (0.07 to 0.12 mA instead of 3.3, by its datasheet) and card switched off. BOOT wakes it |

- **Stay-awake handles** (`app/awake`), like power assertions on iOS: whoever needs the deck awake holds one. Now: recording, playing,
  reading the card, workbench jobs, anything on USB, Wi-Fi while its radio is on. It sleeps once none are held. Each has a name, and in the dark on battery the log
  says who keeps it awake. Two things hold none, because sleep switches them off instead of waiting: a deck left paused (after 15 minutes), and idle Bluetooth.
- The rules are in `app/power_rule`, tested on a computer; `app/power` carries them out.
- **No deep sleep:** the board can't switch off its voltage converters, power LED or USB 5 V, so it would save little more, and waking is a restart.
- **`power.csv`** (`app/power_log`) shows what each state really costs.
- **To check on hardware:** both ways of waking, the display coming back, whether the panel minds being without a signal, Bluetooth
  starting again after it was switched off, and the figures. Then `CONFIG_BT_CTRL_SLEEP_ENABLE`, which rests the radio between packets.
- The Korvo-1 has no battery, so only the first row applies to it.

### 9.2 Wi-Fi (as built)

- **On demand** (NetKit's `net_hold`): whoever needs the network holds a handle, from a fixed set of ten. While anyone holds one the
  Wi-Fi tries to connect and keeps trying; when the last is let go it goes off and gives its memory back. A callback tells the holder when the network
  becomes available and when it no longer is, or can't be had for now. Nothing else switches it off but the user, neither Bluetooth nor sleep: the
  Wi-Fi holds a stay-awake handle while its radio is on.
- **The page** scans again and again, a second apart, and shows networks at their channel's frequency (2.4 GHz only: the chip has no 5 GHz). One the user picks closes it once connected.
- **Holders now:** the internet radio while tuned in (§5.16), the pages for it and for Wi-Fi (while the screen is lit), a music server while it is connected, asked or copied from (§5.17), a song from it while it is streamed, and the clock once a day (`net/net_clock`): it gives up after a minute, tries again half an hour later, and doesn't try while
  the screen is dark.
- **For the group** (`net/group`): held on a charger, on battery only for a while after somebody wanted something (`docs/SYNC.md`, 6). Then the holders are more than those above.
- **Its own network** (`net_own`): an access point instead of the usual Wi-Fi, for the group, off 10 minutes after the last guest. No internet meanwhile (`docs/SYNC.md`, 5).
- **Networks** (NetKit's `net_brain`): 16 saved, passwords in NVS, not encrypted. Joins the strongest saved one in range, then the next, then hidden ones by name; after a round in
  vain it waits 5 s to 5 min. A new network is saved once it has given an address. An open network with the name of a saved one with a password is never joined.
- **Security:** WPA2, WPA3 and open (with OWE where offered). No WEP, WPA, enterprise logins or web sign-in pages.
- **Time:** SNTP from `pool.ntp.org` gives UTC. Before that, another device of the group can say what time it is and in which zone. The offset is that of the picked time zone (§6.7, *Clock*). Without one it is what the hand-set clock differs from it, to the nearest quarter of an hour, if that is within 7 minutes.
- **Memory:** buffers in PSRAM where possible, none of the speed options that put code in internal RAM. What it takes is in the log each time it starts.
- **To check on hardware:** joining at all, internal memory with Bluetooth and Wi-Fi up together (fixed use is 123 KB of data on the Waveshare board), and Bluetooth recording while the clock connects, and while the Wi-Fi page scans. Espressif lists
  classic Bluetooth connections beside a Wi-Fi station as stable on this chip, but says nothing about A2DP in particular.

### 9.3 New firmware from GitHub (as built)

- **Where from:** the `latest-build` release, which `.github/workflows/build.yml` replaces after each push to `main` that builds for both boards. Only when the user taps
  **CHECK FOR UPDATE** (Settings, ABOUT); there is no login and nothing is sent. Without Wi-Fi the tap leads to the Wi-Fi page.
- **Is it newer?** Each firmware file says which board it is for and when its commit was made (`tools/version/stamp.py`), 288 bytes from its start, so the deck reads only the first few KB to
  know. Same or older: "This is the newest". A build of one's own from files not yet committed counts as its last commit.
- **Installing** (`app/update`) needs a stopped deck and no copying or workbench job; the transport keys are dead meanwhile. The file goes into the OTA slot that isn't running
  and is started only once all of it has come and ESP-IDF has checked its SHA-256 checksum. A power cut on the way costs nothing.
- **Fallback:** the bootloader starts the new one on trial (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). If it hasn't run for ten seconds after booting, the next start brings the old one back, and
  the deck says so when that version is offered again. The bootloader itself and the partition table are never updated this way.
- **Trust** rests on https and github.com's certificate. The files aren't signed: whoever can write to the repository can change the firmware.
- **GitHub's addresses** for a download have over 900 characters, so `radio/fetch` follows a redirect of up to 2047.
- **To check on hardware:** the whole way once, and one that crashes on purpose; whether the picture flickers while the flash is written.

---

## 10. Future features

### 10.1 Web playlist manager (Wi-Fi)

- Settings → *Web access* holds the Wi-Fi (§9.2) and starts an HTTP
  server with mDNS name `tapedeck.local`.
- A single-page web app (built into the firmware) for: browsing the library
  with art, editing tags, renaming/deleting tracks, building and reordering **mixtapes**
  (`.m3u8`), uploading/downloading files, and a REST API (`/api/tracks`, `/api/tapes`).
- Wi-Fi 6 + BT coexistence is handled by the IDF coexistence scheduler. Web access is
  disabled while RECORDING by default to protect the audio stream.

### 10.2 DJ mode (playback)

- **Two decks:** A and B as two cassettes side by side, with a crossfader. One Bluetooth output,
  mixed in PCM before encoding.
- **BPM detection** at record time (onset detection on the PCM already decoded for the VU meter),
  saved to the `tmpo` atom / `BPM` tag.
- **Beat matching:** tempo adjust ±8 % ("pitch fader") with time-stretching (WSOLA) so the key
  stays put; phase alignment from the beat grid.
- **Cue / loop**, auto-crossfade between shuffle tracks ("radio DJ" mode).
- Monitor (cue) on the onboard speaker. Low fidelity, but useful for pre-listening.

### 10.3 More than voice and music apart. *Idea*

Voice and music are done, without a separate program: see [§6.9](#69-lyrics-and-karaoke-as-built). The apps tell them apart, the boards play the copies.

What is left is drums, bass and the rest apart as well, for DJ mode (§10.2): decks with only the voice or only the music, EQ by part, cleaner transitions. That needs
another model than Apple's, which only knows voices (Demucs is one), run on a Mac or on the server of §10.4. More streams in the same kind of Opus file, named in
`TAPEDECK_STEMS`, would hold them. Beats, key and cue points of a song would need a place of their own. Nothing in the firmware is prepared for any of it.

### 10.4 Processing server on the home network. *Separate project*

For what the chip can't do itself: drums and bass apart (§10.3), genre and tag clean-up, transcripts of voice recordings.

- **The deck is the client.** A computer runs the server and advertises it over mDNS (Avahi, or Bonjour on a Mac); the deck
  finds it, submits tracks when it's idle and on Wi-Fi, and collects results when they're ready. It works one request
  at a time with small buffers, so it sets its own pace, and never while recording or playing.
- **Protocol, still open:** plain HTTP with JSON is the least to build. gRPC gives a typed interface, but would need an
  HTTP/2 and a protobuf library put together for this chip.
- Results go into files and tags on the card, so the deck plays on without the server.
- **WebDAV** on the deck is the simpler alternative for browsing the library from a computer.

### 10.5 Other ideas

- **Auracast "radio" mode** (§5.4) with a station memory, like presets on a car radio.
- **Dubbing:** "high-speed dub" one Tape (session) into a new mixtape.
- **Tap-along lyrics:** tap once per line while the song plays to time plain lyrics into a `.lrc`.
- **On-board microphones as a noise reference** for a USB microphone close to the mouth, once both work on hardware.
- **Line-in recording** from a future line-in board.
- **J-card printing:** export a printable cassette J-card (PDF via the web UI) for a Tape.
- **Scrobbling** to Last.fm/ListenBrainz when Wi-Fi is on.

---

## 11. Milestones

| Milestone | Contents |
|-----------|----------|
| **M0: Bring-up** | Display + touch, SD, buttons, boot screen, BT sink connects |
| **M1: Record M4A** ✅ code complete | AAC → .m4a remux, AVRCP metadata, thumbnail art, track splitting, Tapes (.m3u8), min-length / partial rules, power-loss recovery, deck screen + buttons |
| **M2: Record OPUS** ✅ code complete | SBC/AAC decode → 48 kHz → Opus (.opus), SBC fallback in M4A, HQ cover art, TYPE switch on the deck screen, Ogg power-loss recovery |
| **M3: Play** ✅ code complete | Speaker scan/connect + reconnect, AAC passthrough, AAC/Opus → SBC/AAC transcode (44.1⇄48 kHz), gapless queue, library index, browse screen, shuffle/repeat, AVRCP Target track info + cover art (Bluedroid patch) |
| **M4: Polish** 🔶 first pass code complete | Done: settings screen, resume where you left off, FM tuning-dial speaker picker, segment VU meter, REC light on the RGB LED, screen blanking, MP3 playback, large libraries, tape carousel with cover thumbnails, saved mixes, listening history with calendar, clock, Wi-Fi setup, internet radio with a station browser and recording, microphone recording (on-board, USB, headset; Opus, FLAC or WAV), names and places for recordings and tapes, inputs screen, monitoring, workbench (convert, effects, duplicates), board speaker, USB speakers with channel mixing, lyrics and karaoke, sleep and power log. Still to do: VFD and marker fonts, boot animation, Settings › Bluetooth name / forget devices, recording's split-on-silence and auto-stop tape length |
| **M5: LE Audio** | LC3 unicast sink, Auracast "radio" |
| **M6+** | Web manager, DJ mode, drums and bass apart |

---

## 12. Risks and open questions

| Risk | Impact | Mitigation |
|------|--------|------------|
| ESP32-S31 support in IDF is new (6.1.1) | Stack bugs | Pin the IDF version; soak-test 8 h recordings; track the IDF issues |
| AVRCP track-change timing vs. audio latency | Cuts a few hundred ms off | Compensate using the A2DP delay report; optional 250 ms pre-roll buffer |
| Phones that send no metadata/art | Untagged files | "Unknown Artist/Tape NN Track MM" naming; editable later with NAME IT (§5.15) |
| PSRAM bandwidth (RGB LCD refresh + audio) | UI tearing / audio underrun | Bounce buffers, 30 fps UI cap, audio tasks at higher priority |
| Bluedroid Target patch (track info, cover art) | Breaks on IDF updates; speakers reject the 1.6 record | Exact-match patching fails the build loudly on IDF changes; delete `components/bt` to fall back to stock |
| SD card removal mid-recording | Corrupt file | Journals + recovery on boot; the deck says the card has failed |
| Wi-Fi and a Bluetooth speaker on one antenna | Radio stutters | 512 KB buffer; the deck's own or a USB speaker doesn't need Bluetooth |

---

## References

- ESP32-S31-Korvo-1 user guide: https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-korvo-1/user_guide.html
- Waveshare ESP32-S31-Touch-LCD-4.3C: https://docs.waveshare.com/ESP32-S31-Touch-LCD-4.3C · pins: https://github.com/waveshareteam/waveshare_boards
- BSP: https://github.com/espressif/esp-bsp/tree/master/bsp/esp32_s31_korvo_1
- ESP-IDF A2DP / AVRCP APIs (v6.1.1): `components/bt/host/bluedroid/api/include/api/esp_a2dp_api.h`, `esp_avrc_api.h`
- pioarduino platform: https://github.com/pioarduino/platform-espressif32
- A2DP multipoint / coexistence discussion: https://github.com/espressif/esp-idf/issues/18925
