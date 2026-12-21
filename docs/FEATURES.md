# Tape Deck — Feature Specification

> **Record off the radio with Tape Deck**

Version 0.1 · December 2026 · Target: Espressif ESP32-S31-Korvo-1 V1.1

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
shows the track info and album art, reels that turn, VU needles that bounce, piano-key transport
buttons, a red REC lamp, and a mechanical tape counter.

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

- Hands-free calling / HFP.
- Recording multiple phones at once (ESP-IDF A2DP sink is single-connection today).
- DRM circumvention. Tape Deck records the audio a phone chooses to send to a Bluetooth speaker,
  exactly like holding a tape recorder up to the radio. You are responsible for respecting
  the terms of the services you record from; recordings are for personal use.

---

## 2. Hardware

| Item | Detail | Used for |
|------|--------|----------|
| SoC/module | ESP32-S31-WROOM-3: dual-core RISC-V @ 320 MHz, 16 MB flash, 16 MB PSRAM | Everything |
| Radio | Wi-Fi 6, **Bluetooth 5.x dual-mode (BR/EDR + LE)**, 802.15.4 | A2DP/AVRCP, LE Audio, future Wi-Fi |
| Display | 4.3" **800 × 480** RGB565 parallel RGB LCD subboard (ESP32-S3-LCD-EV-Board-SUB3), GT1151 capacitive touch | Cassette UI |
| Storage | microSD, 4-bit SDMMC (SDIO 3.0 capable) | Library |
| Audio | ES8389 codec + NS4150B 3 W amp, 2 mics | Local monitor speaker (see note), boot chime |
| Buttons | PLAY, SET, VOL−, VOL+ (+ BOOT, RESET) | Physical transport keys |
| LED | WS2812 RGB on GPIO37 | REC lamp mirror / status |

**Note on the local speaker:** the S31 MCLK pin is not connected on Korvo-1 and the BSP
recommends 16 kHz. The onboard speaker is used only for **monitoring** and UI sounds, never as the
main playback path.

### 2.1 Physical button mapping

As built in M1 (`src/app/app_controller.c`). The touch keys on the deck screen send the same
key events, so either works.

| Button | Short press | Long press |
|--------|-------------|------------|
| SET | **REC**: become visible as "Tape Deck" and start a new Tape | **SPLIT**: cut the track here |
| PLAY | Recording: pause / resume · in standby: tell the phone to play. Stopped: enter PLAY (library + speakers). Playing: pause / resume | **STOP** (playing: stop but keep the speaker; again: leave PLAY) |
| VOL+ / VOL− | Playing: speaker volume (AVRCP absolute volume) | Next / previous track: the phone's while recording, ours while playing |

Tapping the cassette (when not recording) opens the browse screen.

---

## 3. Software platform

| Layer | Choice |
|-------|--------|
| Build | PlatformIO, `framework = espidf`, **pioarduino platform 61.04.00** (bundles ESP-IDF **v6.1.1**, the first tagged IDF with official S31 support) |
| Board | `boards/esp32-s31-korvo-1.json` (local definition) |
| BSP | `espressif/esp32_s31_korvo_1` ^1.1 (LCD, touch, SD, codec, buttons, LVGL port) |
| BT stack | Bluedroid: A2DP sink + source with **external codec** data path, AVRCP CT with **cover art (BIP)** |
| Codecs | `espressif/esp_audio_codec` ^2.7 (SBC, AAC, LC3 decode; Opus, SBC, AAC encode) + custom aptX/LDAC decoders |
| Containers | `espressif/esp_muxer` ^1.2 (MP4/M4A, Ogg) + Tape Deck tag writers |
| UI | LVGL 9 via `esp_lvgl_port`, double-buffered in PSRAM, tear-free |

### 3.1 Task / core layout

| Task | Core | Prio | Job |
|------|------|------|-----|
| BTC / BTU (Bluedroid) | 0 | high | Bluetooth stack |
| `rec` | 1 | 10 | Drain encoded ring buffer → remux or decode/encode → SD |
| `play` | 1 | 10 | SD → demux → (passthrough or decode/encode) → A2DP |
| `lvgl` | 1 | 4 | UI rendering at 30 fps |
| `sd_flush` | 1 | 6 | Batches writes into 32 KB aligned chunks for SD throughput |

---

## 4. Modes and state machine

Tape Deck works like a real deck. It is **either recording or playing, never both**.

```
          ┌──────────────── STOP ────────────────┐
          ▼                                       │
      [STOPPED] ──REC──▶ [REC STANDBY] ──audio──▶ [RECORDING] ⇄ [REC PAUSED]
          │                (discoverable)                │
          │                                              └─ track change → new file
          └──PLAY──▶ [SPEAKER PICK] ──connect──▶ [PLAYING] ⇄ [PAUSED]
                       (scanning)
```

| State | What the user sees | Bluetooth |
|-------|--------------------|-----------|
| STOPPED | Cassette at rest, "Press REC or PLAY" | Idle |
| REC STANDBY | REC lamp blinking, "Tape Deck is ready. Choose it on your phone." | Sink discoverable as **Tape Deck** |
| RECORDING | REC lamp solid red, reels turning, counter running, label fills in as metadata arrives | Sink streaming |
| REC PAUSED | Lamp blinking, reels stopped, "PAUSE" | Sink connected; audio discarded |
| SPEAKER PICK | Radio tuning dial scanning for speakers | Inquiry scan |
| PLAYING | Reels turning, VU meters, label shows the recording's own art/info | Source streaming |

---

## 5. RECORD: the "Tape Deck" Bluetooth sink

### 5.1 Pairing and discovery

- Pressing **REC** makes the device discoverable as **"Tape Deck"**, with Class of Device
  *Audio/Video → HiFi Audio Device* so phones show a speaker icon.
- Secure Simple Pairing, "just works" (no PIN). Up to 8 bonded phones are remembered in NVS.
- A bonded phone that reconnects while the deck is in REC STANDBY is accepted automatically.
- Once a phone connects, discoverability turns off (one source at a time).
- The screen shows the connected phone's name on a "dymo label" strip under the cassette.

### 5.2 Recording modes

The user picks a mode in Settings (and on the REC STANDBY screen) with a two-position
"tape type" switch, a nod to the **NORMAL / CrO₂** selector:

| Switch | Mode | File | Pipeline |
|--------|------|------|----------|
| **TYPE I · DIRECT** | Lossless remux | `.m4a` (MPEG-4 audio, AAC-LC) | AAC frames copied bit-for-bit; no decode/encode |
| **TYPE II · OPUS** | Transcode | `.opus` (Ogg Opus) | Best negotiated codec → PCM → Opus |

> **File extension.** The original brief said `.m2a`. That extension means MPEG-1/2 Audio Layer II,
> which cannot carry AAC. Bluetooth AAC is MPEG-4 AAC-LC, and the standard container for it with
> tags and cover art is MPEG-4 Part 14 audio, **`.m4a`**. Tape Deck writes `.m4a`. If raw frames
> are ever wanted, an ADTS `.aac` export can be added, but ADTS cannot hold cover art.

#### 5.2.1 TYPE I · DIRECT (lossless remux to .m4a)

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
- **If the source only sends SBC** (some Androids and PCs), the track is recorded as TYPE II
  (Opus) and the deck says "Phone sends SBC: recording as Opus". *(As built in M2. A Settings
  choice to refuse instead comes with the Settings screen, M4.)*

#### 5.2.2 TYPE II · OPUS (best quality, transcoded)

Tape Deck advertises every codec it can decode and lets the source pick the best. Preference
order, which also decides the order the endpoints are registered:

| Rank | Codec | Transport | Typical quality | Status in ESP-IDF 6.1.1 |
|------|-------|-----------|-----------------|-------------------------|
| 1 | **LDAC** 990/660 kbps, 48/96 kHz | A2DP vendor codec (Sony) | Best | ⚠️ Needs a Bluedroid vendor-codec patch and an LDAC decoder (see §5.3) |
| 2 | **aptX HD** 576 kbps, 24-bit | A2DP vendor codec (Qualcomm) | Very good | ⚠️ Vendor-codec patch + `libopenaptx`-style decoder |
| 3 | **aptX** 352 kbps | A2DP vendor codec | Good | ⚠️ as above |
| 4 | **AAC** ≈256 kbps | A2DP M24 | Good | ✅ Supported |
| 5 | **SBC** up to bitpool 53 (≈328 kbps), "SBC-XQ" bitpool 76 if offered | A2DP mandatory | OK | ✅ Supported |
| — | **LC3** (LE Audio) | **BLE ISO**, not A2DP | Very good at 124+ kbps | 🔶 Separate LE Audio path (see §5.4) |

Pipeline: `decode → int16 PCM → resample 44.1 → 48 kHz (Opus native) → Opus encode → Ogg pages`.

As built (M2, `src/rec/recorder.c`):

- **Decoders:** `esp_aac_dec` (raw access units) and `esp_sbc_dec` from `esp_audio_codec`.
- **Resampler:** `src/rec/resample.c`, a 160/147 polyphase windowed-sinc filter (56 taps per
  phase, Kaiser β=8). Host-measured: about 77 dB SNR from 1 to 19 kHz. 48 kHz sources go straight
  through. The decoder and resampler run continuously across track splits, so splits are
  sample-accurate and gapless.
- **Encoder:** `esp_opus_enc`, one fresh encoder per file. At the end it pads the last frame,
  encodes one silent frame to flush the lookahead, and the final granule trims the padding.
- **Ogg writer:** `src/rec/ogg_opus_writer.c`. OpusTags are padded at the start so complete tags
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

### 5.3 aptX and LDAC: what it takes

ESP-IDF's Bluedroid in v6.1.1 exposes codec-information elements only for SBC, MPEG-1/2,
MPEG-2/4 AAC and ATRAC (`esp_a2d_mcc_t`). Vendor codecs (`ESP_A2D_MCT_NON_A2DP`, 0xFF) are
defined but cannot yet be registered from the public API. Supporting them means:

1. **Stack:** a small patch (kept as `patches/bluedroid-vendor-codec.patch`, applied by a
   PlatformIO pre-build script) that adds a vendor CIE (`vendor_id`, `codec_id`, raw bytes) to
   `esp_a2d_mcc_t` and lets `esp_a2d_sink_register_stream_endpoint()` accept it. The changes
   are also worth sending upstream, since Espressif has signalled interest in more codecs.
2. **Decoders:**
   - *aptX / aptX HD*: open-source decoders exist (e.g. the libopenaptx lineage, LGPL). This is
     cheap on the S31.
   - *LDAC*: Sony publishes only the **encoder** (AOSP `libldac`, Apache-2.0). A **decoder**
     depends on community reverse-engineered implementations of uncertain licence and maturity.
     **Risk: high.**
3. **Licensing:** aptX and LDAC are licensed technologies. That is fine for a personal hobby build;
   a commercial product would need licences.
4. **Phones:** only Android offers aptX/LDAC. iPhones always use AAC, which goes through TYPE I.

**Plan:** ship v1 with SBC + AAC (both modes fully working), add aptX/aptX HD in v1.1, and
treat LDAC as an experiment behind a build flag.

### 5.4 LC3 / LE Audio

LC3 is not an A2DP codec. It travels over **Bluetooth LE Audio** (isochronous channels). The
S31's LE controller supports ISO, so Tape Deck can add a second capture path:

- **LE Audio unicast sink** "Tape Deck LE": for phones with LE Audio (recent Pixels, Galaxies).
- **Auracast™ broadcast sink.** This is literally *recording off the radio*: Tape Deck can tune
  to a nearby Auracast broadcast (TVs, venues, another phone) using a **tuning dial** UI and
  record it. Metadata comes from the broadcast's BASE/program info; there is no cover art.

LC3 is decoded with `esp_audio_codec` and recorded as Opus (TYPE II). It is never stored raw,
because no common player plays raw LC3.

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
| Recorded on | device clock (set by SNTP whenever Wi-Fi has been used; the board has no backup RTC) | `----:com.tapedeck:recorded` / `RECORDED_ON` (`©day`/`DATE` are left for the album year) |
| Source | phone name + codec | `©cmt` / `COMMENT`: "Recorded by Tape Deck from Pixel 9 · AAC 256k" |
| Encoder | firmware version | `©too` / `ENCODER` |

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

### 5.7 Splitting tracks

| Situation | Behaviour |
|-----------|-----------|
| AVRCP `TRACK_CHANGE` | Close the current file and open a new one. The cut lands *Split delay* (default 150 ms) after the frame where the notification arrived, because phones notify slightly before the new song's audio reaches us. Metadata and art that arrive in that window go to the new file. |
| User presses **SPLIT** (the "pause-unpause" trick) | Manual cut. Metadata is re-requested. |
| Joined mid-song (position > 5 s at first notification) | The file is marked *partial*: a little torn-tape icon in the library. Setting: *Keep partial songs* (default on). |
| Track shorter than *Minimum length* (default 20 s) | Discarded: ads, previews, skipped songs. |
| Silence > 8 s while streaming | Optional auto-split for sources without AVRCP (DJ mixes, radio apps). |
| Same title/artist recorded again | Kept as "Title (2)". A setting can instead *skip songs already in the library*. |

### 5.8 Recording sessions = "Tapes"

Every press of REC starts a **Tape**: a recording session saved as an `.m3u8` playlist in
`/TapeDeck/Tapes/`. Tapes are named automatically ("Tape 07 · Sat Dec 20") and can be renamed with
an on-screen keyboard styled as a label maker. Optional **C60 / C90 / C120 length**: when the tape
"runs out" the deck plays the *clunk* of the auto-stop and stops, purely for nostalgia (off by
default).

### 5.9 Storage

```
/sdcard/TapeDeck/
├── Library/
│   └── <Artist>/<Album>/
│       ├── 01 <Title>.m4a | .opus
│       ├── 01 <Title>.tdmeta.json     (optional sidecar, see §10.3)
│       └── cover.jpg
├── Tapes/<Tape name>.m3u8
├── Stems/                              (reserved for the separation companion, §10.3)
├── .rec/                               (in-progress files; recovered on boot after power loss)
└── index.bin                           (library cache, rebuilt if missing)
```

- **Card:** SDHC/SDXC formatted **FAT32**, Class 10 / U1 or better. ESP-IDF's FatFs is built
  with exFAT off (`FF_FS_EXFAT 0` is hard-coded, no Kconfig option), and SDXC cards (64 GB+) ship
  as exFAT, so reformat them first (macOS: `diskutil eraseDisk FAT32 TAPEDECK MBRFormat diskN`).
  The deck never formats a card itself. exFAT would need a patched `ffconf.h` (M4).
- **Throughput:** the worst case is 256 kbps Opus or about 320 kbps AAC, tiny. Writes are
  batched in 32 KB aligned chunks and `fsync`'d every 5 s so power loss costs at most 5 s.
- **Power-loss recovery:** in-progress `.m4a` files sit in `.rec/` with two small companions: a
  `.idx` journal of AAC frame sizes (fsync'd with the audio every 5 s) and a `.tag` sidecar holding
  the song's tags. On boot, `m4a_recover` trims the file to the last journalled frame, writes the
  `moov`, tags it *partial*, and files it into the library. Plain (non-fragmented) MP4 keeps the
  files maximally compatible. `.opus` files need no journal: Ogg pages carry CRCs, so
  `oo_recover` keeps every complete page, cuts the torn tail, sets EOS and marks the tags *partial*.
- **Free-space gauge:** shown as remaining "minutes of tape" at the current bitrate.

---

## 6. PLAY: Bluetooth speaker playback

> **As built in M3 + M4 (first pass)** (code complete, not yet run on hardware). The browse
> screen has two tabs: **SONGS** (one list sorted Artist → Album → track) and **GENRES** (§6.3.1).
> Speakers sit on an FM tuning dial beside it (§6.1). REW/FF tap skip tracks; the speaker's own
> FF/REW hold seeks ±10 s. The song and position survive a reboot when *Resume* is on. Not built
> yet: Tapes/Artists/Albums views, the shoebox of spines and the A–Z strip. See §6.6 for how
> track info and cover art reach the speaker.

### 6.1 Finding a speaker

- **PLAY** with no speaker connected opens the **tuning dial**: a horizontal FM-style dial whose
  needle sweeps while an inquiry scan runs (10 s). Each audio sink found appears as a station
  marker on the dial and as a row in the list below (name, signal bars).
- Tap a station to connect. The last speaker is remembered and reconnects automatically the next
  time PLAY is pressed. A long press on PLAY forces a rescan.
- Only devices whose Class of Device includes *Rendering/Audio* are listed.

### 6.2 Codec to the speaker

| Recording | Speaker supports AAC | Output |
|-----------|----------------------|--------|
| `.m4a` | Yes | **Passthrough**: AAC access units go out as-is (the stack adds LATM). Needs the same rate/channels as the link, AAC-LC, and every AU ≤ MTU − 20 bytes; otherwise it is decoded and re-encoded. |
| `.m4a` | No | Decode AAC → SBC (bitpool 53, or the highest the speaker accepts) |
| `.opus` | Yes | Decode Opus → AAC 256k |
| `.opus` | No | Decode Opus → SBC |

Tape Deck asks the speaker for 44.1 kHz stereo (what recordings and almost all music are), so
`.m4a` passes through and Opus is resampled 48 → 44.1 kHz once. Tracks join gaplessly: the PCM
FIFO carries over between files, Opus pre-skip and end padding are trimmed, and AAC priming is
cut using the file's duration. Sending is paced to real time with ~120 ms queued in the stack.

aptX/LDAC *source* output (the LDAC encoder is open-source) is a stretch goal tied to the §5.3
vendor-codec patch.

### 6.3 Library browsing (the "shoebox of tapes")

- Browse by **Tapes** (sessions), **Artists**, **Albums**, **Songs**, **Recently recorded**.
- Kinetic touch scrolling plus an **A–Z index strip** on the right edge. VOL+/VOL− long-press
  steps through the list when you're across the room.
- Albums appear as **cassette spines in a shoebox**, each spine showing a thumbnail of the art and a
  handwritten title. Songs are a ruled J-card track list.
- Tapping a song plays it in the context of the current list (album, tape, artist or all songs).

#### 6.3.1 Genres (as built)

The GENRES tab lists every genre in the library with its song count, A–Z, and songs with no
genre tag last as *No genre*. Genre comes from each file's own tag (`©gen` in `.m4a`, `GENRE`
in Opus; for recordings, whatever the phone sent). Tags are grouped ignoring case and spaces at
the ends, so "Rock" and "rock " are one genre. **Tap any number of genres to tick them**; the bar
at the bottom shows how many genres and songs are picked, with **▶ PLAY** (browse order),
**SHUFFLE** and **CLEAR**. Picks are kept while you move around and dropped only if a genre
disappears from the library. Up to 16 genres at once.

### 6.4 Transport and play order

| Control | Behaviour |
|---------|-----------|
| ▶ PLAY / ❚❚ PAUSE | Toggle |
| ■ STOP/EJECT | Stop; a second press returns to the library |
| ◀◀ REW / ▶▶ FF | Tap: previous/next track. Hold: cue/review at 4× with reels spinning fast. Previous restarts the track if more than 3 s in. |
| 🔀 SHUFFLE | Off / **Shuffle** (Fisher–Yates, no repeats until the list is exhausted) / **Smart shuffle** (avoids the same artist twice in a row) |
| 🔁 REPEAT | Off / All / One |
| Volume | AVRCP absolute volume to the speaker, shown as a rotary knob |

Play position and queue survive reboot ("the tape stays where you left it").

### 6.5 Now playing

The cassette label shows the recording's embedded art and tags, the counter shows elapsed time
(mechanical-digit style, or real m:ss in Settings), and the tape visibly moves from the left reel to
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

---

## 7. Nostalgia design language

| Element | Real-world reference | In Tape Deck |
|---------|----------------------|--------------|
| Cassette | Generic Type I blank with a cream paper label and coloured stripes | Main visual. Label = track info in a handwritten marker font + album art "taped" to the label |
| Reels | Hubs visible through the window | Spin while recording/playing. Wound-tape amount tracks progress |
| REC lamp | Red LED next to the REC key | Blinks in standby, solid while recording, mirrored on the RGB LED |
| Transport keys | Chunky silver piano keys | Touch buttons with a 3D "pressed down" state; REC is red |
| Tape counter | 3-digit mechanical counter with reset button | Rolling digits. Tap to reset, like the real thing |
| VU meters | Analogue needle meters, amber backlight | Two meters driven by decoded PCM (≈30 Hz, VU ballistics). *As built:* 20-segment LED-bar meters in the display window (−36…0 dBFS, top three red). DIRECT recordings and AAC passthrough are decoded on the side just for the meters; while playing, levels are delayed to match what the speaker is actually playing (queued audio + ~150 ms) |
| Tuning dial | FM radio dial with a red needle | Speaker discovery and Auracast stations |
| Dymo labels | Embossed label-maker tape | Device names, tape names, section headers |
| Shoebox | Box of tapes under the bed | Library album view |
| Sounds (optional) | *Clunk* of keys, motor whirr, auto-stop | Short samples on the onboard speaker; can be muted. *As built:* synthesized at boot (no sample files) at 16 kHz: clunk for REC/PLAY/STOP/PAUSE, click for SPLIT/TYPE, motor whirr for FF/REW, auto-stop thunk at the end of the tape. The speaker's own buttons don't clunk |

**Palette:** faceplate charcoal `#1A191D`, brushed-metal greys, label cream `#F2E8D0`, stripe
red/orange `#E0533D` / `#F29A3A`, amber display `#FFB547`, REC red `#FF3B30`, ink blue
`#1F2A5C`. **Type:** condensed sans for silkscreened panel text, a 7-segment/VFD face for
readouts, and a marker/handwriting face for label text.

---

## 8. Screens (800 × 480)

The interactive mockups on the design canvas are the visual reference. Summary:

1. **Boot:** cassette slides in, reels turn once, tagline "Record off the radio with Tape Deck".
2. **Deck (stopped):** cassette, counter, VU meters at rest, transport keys (REC, PLAY, STOP/EJECT, REW, FF, PAUSE), status strip (SD free time, mode, BT).
3. **Rec standby:** blinking REC lamp, "Tape Deck is ready. Pick it on your phone", tape-type switch (DIRECT / OPUS).
4. **Recording:** label filled with title/artist/album + art, codec badge ("AAC 256k → .m4a, bit-perfect"), counter, VU meters, SPLIT and PAUSE.
5. **Library:** tabs (Tapes · Artists · Albums · Songs), shoebox of spines / J-card list, A–Z strip.
6. **Speakers:** tuning dial with found speakers, list with signal bars, last used.
7. **Now playing:** cassette with the recording's art, speaker name + output codec, shuffle/repeat, progress.
8. **Settings:** recording mode, Opus bitrate, AAC fallback, splitting rules, art size, sounds, counter style, storage, about.

---

## 9. Settings reference

> **As built in M4:** the Settings screen (gear on the deck's top bar) has Type, Opus bitrate,
> split on track change, shortest song kept, keep partial songs, shuffle, repeat, resume,
> reconnect last speaker, tape counter, blank screen after, deck sounds, REC lamp on the RGB LED,
> storage (free space, songs, **Rebuild library**) and About. Tap a row to step through its
> choices. The Korvo-1 LCD has no backlight control, so "screen dim" is a black screen that any
> tap or key brings back. It never blanks while recording or playing (the cassette shows the
> track); paused or stopped counts as idle, timed from the later of the last touch and when the
> tape stopped. Rows below without a control on the device are not built yet.

| Group | Setting | Default |
|-------|---------|---------|
| Recording | Mode | TYPE I · DIRECT |
| | If AAC isn't available | Fall back to Opus |
| | Opus bitrate | 160 kbps |
| | Split on track change | On |
| | Split on silence (> 8 s) | Off |
| | Minimum track length | 20 s |
| | Keep partial songs | On |
| | Skip songs already in library | Off |
| | Cover art max size | 1000 px |
| | Tape length (auto-stop) | Off (C60/C90/C120) |
| Playback | Shuffle | Off |
| | Repeat | Off |
| | Resume where I left off | On |
| | Auto-reconnect last speaker | On |
| Display | Tape counter | Mechanical (000–999) / Time |
| | Brightness, screen dim after | 80 %, 2 min |
| Sound | Deck sounds (clunks, whirr) | On, low |
| Storage | Free space, rebuild library index, format card | — |
| Bluetooth | Device name ("Tape Deck"), forget paired phones/speakers | — |
| About | Firmware, IDF version, licences | — |

---

## 10. Future features

### 10.1 Web playlist manager (Wi-Fi)

- Settings → *Web access* starts Wi-Fi (station mode, or a "TapeDeck-XXXX" AP) and an HTTP
  server with mDNS name `tapedeck.local`.
- A single-page web app (served from the `assets` LittleFS partition) for: browsing the library
  with art, editing tags, renaming/deleting tracks, building and reordering **mixtapes**
  (`.m3u8`), uploading/downloading files, and a REST API (`/api/tracks`, `/api/tapes`).
- Wi-Fi 6 + BT coexistence is handled by the IDF coexistence scheduler. Web access is
  disabled while RECORDING by default to protect the audio stream.

### 10.2 DJ mode (playback)

- **Two decks:** A and B as two cassettes side by side, with a crossfader. One Bluetooth output,
  mixed in PCM before encoding.
- **BPM detection** at record time (onset detection on the PCM already decoded for VU meters),
  saved to the sidecar and the `tmpo` atom / `BPM` tag.
- **Beat matching:** tempo adjust ±8 % ("pitch fader") with time-stretching (WSOLA) so the key
  stays put; phase alignment from the beat grid.
- **Cue / loop**, auto-crossfade between shuffle tracks ("radio DJ" mode).
- Monitor (cue) on the onboard speaker. Low fidelity, but useful for pre-listening.

### 10.3 Stem separation companion (Karaoke & DJ). *Separate project*

Source separation (vocals / drums / bass / other) is far beyond the S31. It will run as a
**companion app** on a PC or a high-performance board (e.g. Arduino UNO Q / similar Linux SBC
with an NPU) that processes the SDXC card offline:

1. Insert the card into the computer, or sync it over Wi-Fi later.
2. The companion scans `/TapeDeck/Library`, runs a separation model (Demucs/HT-Demucs-class
   models) on new tracks, and writes:
   - `/TapeDeck/Stems/<track-id>/{vocals,drums,bass,other}.opus`
   - analysis into the track's **`.tdmeta.json` sidecar**: BPM, beat grid, key, cue points,
     lyrics timing if available, and stem file references.
3. Back on Tape Deck:
   - **Karaoke:** play with vocals muted or ducked (mix `drums+bass+other`), with timed lyrics on the
     cassette label when present.
   - **DJ:** acapella/instrumental decks, EQ-by-stem, cleaner beat-matched transitions.

**What the firmware does now so this works later:**
- Each track gets a stable **track id** (a hash of the audio payload) stored in a custom tag (`----:com.tapedeck:id`
  / `TAPEDECK_ID`) so stems and sidecars survive renames.
- The `Stems/` directory and the sidecar schema (`"schema": "tapedeck.meta/1"`) are reserved,
  and the library indexer already looks for them.
- Library index entries carry `has_stems`, `bpm` and `key` fields (empty in v1).

### 10.4 Other ideas

- **Auracast "radio" mode** (§5.4) with a station memory, like presets on a car radio.
- **Dubbing:** "high-speed dub" one Tape (session) into a new mixtape.
- **Line-in recording** from the onboard mics or a future line-in board, like taping the radio by mic.
- **J-card printing:** export a printable cassette J-card (PDF via the web UI) for a Tape.
- **Scrobbling** to Last.fm/ListenBrainz when Wi-Fi is on.

---

## 11. Milestones

| Milestone | Contents |
|-----------|----------|
| **M0: Bring-up** | Display + touch, SD, buttons, boot screen, BT sink connects (this scaffold) |
| **M1: Record DIRECT** ✅ code complete, not yet run on hardware | AAC → .m4a remux, AVRCP metadata, thumbnail art, track splitting, Tapes (.m3u8), min-length / partial rules, power-loss recovery, deck screen + buttons |
| **M2: Record OPUS** ✅ code complete, not yet run on hardware | SBC/AAC decode → 48 kHz → Opus (.opus), SBC fallback in DIRECT, HQ cover art, TYPE switch on the deck screen, Ogg power-loss recovery |
| **M3: Play** ✅ code complete, not yet run on hardware | Speaker scan/connect + reconnect, AAC passthrough, AAC/Opus → SBC/AAC transcode (44.1⇄48 kHz), gapless queue, library index, browse screen, shuffle/repeat, AVRCP Target track info + cover art (Bluedroid patch) |
| **M4: Polish** 🔶 first pass code complete, not yet run on hardware | Done: settings screen, resume where you left off, FM tuning-dial speaker picker, segment VU meters, synthesized deck sounds, REC lamp on the RGB LED, tap-to-zero counter (mechanical or m:ss), screen blanking, multi-genre play. Still to do: Tapes/Artists/Albums views + shoebox + A–Z strip, VFD and marker fonts, boot animation, Settings › Bluetooth name / forget devices, recording's split-on-silence and auto-stop tape length |
| **M5: More codecs** | aptX / aptX HD (vendor-codec patch), LDAC experiment |
| **M6: LE Audio** | LC3 unicast sink, Auracast "radio" |
| **M7+** | Web manager, DJ mode, stem companion |

---

## 12. Risks and open questions

| Risk | Impact | Mitigation |
|------|--------|------------|
| ESP32-S31 support in IDF is new (6.1.1) | Stack bugs | Pin the IDF version; soak-test 8 h recordings; track the IDF issues |
| aptX/LDAC need stack changes; LDAC decoder availability | M5 slips | v1 ships with SBC+AAC; LDAC behind a flag |
| AVRCP track-change timing vs. audio latency | Cuts a few hundred ms off | Compensate using the A2DP delay report; optional 250 ms pre-roll buffer |
| Phones that send no metadata/art | Untagged files | "Unknown Artist/Tape NN Track MM" naming; editable later via the web UI |
| PSRAM bandwidth (RGB LCD refresh + audio) | UI tearing / audio underrun | Bounce buffers, 30 fps UI cap, audio tasks at higher priority |
| Bluedroid Target patch (track info, cover art) | Breaks on IDF updates; speakers reject the 1.6 record | Exact-match patching fails the build loudly on IDF changes; delete `components/bt` to fall back to stock |
| SD card removal mid-recording | Corrupt file | Fragmented MP4 + recovery on boot; "Don't eject the tape!" warning |

---

## References

- ESP32-S31-Korvo-1 user guide: https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-korvo-1/user_guide.html
- BSP: https://github.com/espressif/esp-bsp/tree/master/bsp/esp32_s31_korvo_1
- ESP-IDF A2DP / AVRCP APIs (v6.1.1): `components/bt/host/bluedroid/api/include/api/esp_a2dp_api.h`, `esp_avrc_api.h`
- pioarduino platform: https://github.com/pioarduino/platform-espressif32
- A2DP multipoint / coexistence discussion: https://github.com/espressif/esp-idf/issues/18925
