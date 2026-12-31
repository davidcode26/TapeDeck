# Bringing Tape Deck up on the ESP32-S31

*As of 2026-12-30. The only S31 hardware here so far is one ESP32-S31-Function-CoreBoard-1, on USB since 2026-12-29. The boards with a screen are expected on 2027-01-06.*

This is a log of what has been tried on real hardware, what works, and what is still wrong. It is written to be continued: add to it when a board teaches something.

## Where it stands

The deck works on this board. Songs play from the stick and the library is read and searched. The ear recognised songs, their lyrics were fetched over Wi-Fi and followed along in time, and the chip made the ear's prints itself, slowly: about 40 s per song, so hours for a library, and 2 to 3 s for each of the ear's scans over about 450 songs.

On 2026-12-30 most of that second sentence was switched off again in the board builds, to get internal memory back and to have one decoder only: see "Switched off in the board builds" below. What is left is a player with a library. The problems further down (a weak microphone, a stick that hangs, little internal memory for what was switched off) are what stands between this and a deck to rely on.

| Part | State |
|---|---|
| Firmware starts, LVGL runs without a display | works |
| Screen as a web page, with touches, scrolling, typing | works; typing and the iPhone keyboard not checked again since their fixes |
| Memory stick as the card | works, but the stick hangs at some restarts (see below) |
| Library read from the stick | works (about 450 songs on the test stick) |
| Playing a song through the codec and speaker | works |
| Sound while the web page is scrolled | works since the fix of 2026-12-30 (see "Stutter while scrolling" below) |
| Wi-Fi, Bonjour (`tapedeck.local`) | works. A network of its own when it can join none ("Tape Deck", open): works |
| Bluetooth to a speaker | works with one speaker (a soundcore Boom 2 Plus): found on the dial, paired, plays AAC without dropouts. It takes 76 KB of internal memory (see "Bluetooth" below) |
| Recording from a phone over Bluetooth | works with one phone (an iPhone): pairs, the deck calls it by itself the next time, each song lands in the library as M4A with title, artist and cover, and is heard on the board's speaker meanwhile (see "Recording from a phone" below) |
| Bluetooth LE (sync) | not tried |
| HTTPS, internet radio, lyrics and cover search, the workbench | switched off (see below) |
| Making the ear's prints (slices) of the library | worked, but slow: about 40 s per song, hours for a library. Switched off now |
| The ear recognising a song | worked: found a song about 20 s after it started; each scan of about 450 songs took 2 to 3 s. Switched off now |
| Lyrics for the recognised song | worked: fetched over Wi-Fi, shown on the screen and followed in time with the song. Switched off now |
| The board's microphone | far too quiet, probably not getting its supply (see below) |
| Internal memory | 164 KB free at rest, 110 KB while a song plays, with the parts below switched off and before Bluetooth starts. With Bluetooth up: 47 to 58 KB at rest, 37 to 43 KB while a song plays to a speaker |
| Sync with the apps | not tried on a board |

## The board

Espressif ESP32-S31-Function-CoreBoard-1: the ESP32-S31-WROOM-3 module, an ES8311 codec with one electret microphone (J6) and an NS4150B speaker amplifier, Ethernet (not used), a USB Type-A host socket behind a 0.5 A limiter, an RGB LED and the BOOT button. No display, no touch, no card slot, no clock chip, no battery.

The chip: two RISC-V cores, a single-precision FPU (doubles are done in software), integer SIMD (PIE) on core 1 only, 512 KB of internal RAM, and PSRAM behind a shared 64 KB cache.

Pins, as found and as Espressif's schematic names them:

| Signal | GPIO |
|---|---|
| I2S BCLK / data from the codec / WS / data to the codec | 53 / 54 / 55 / 56 |
| Amplifier on (high) | 57 |
| RGB LED | 60 |
| BOOT button | 61 |
| Codec I2C and MCLK | among 50 to 52; the firmware finds out which by probing, because Espressif's board definition marks them as not confirmed and contradicts itself |

Sources: Espressif's `esp-board-manager` (`esp_boards/esp32_s31_function_coreboard_1`) and the schematic `esp32-s31-function-coreboard-1-schematics.pdf` (V1.0, 2026-05-13).

## Building and driving it

- Build and flash: `pio run -e coreboard1 -t upload --upload-port /dev/cu.usbmodem101`. The env sets `TD_HEADLESS=1` and `TD_SLICES=1` and adds `sdkconfig.coreboard1.defaults`.
- The screen is a web page at `http://tapedeck.local/` (480 by 800). The board pushes a JPEG, made by the chip's hardware encoder, when the screen has changed. `/touch?x=&y=&d=` puts a finger down or lifts it, `/mem` gives the memory figures.
- `tools/headless/deck.py` does the same over the USB console: `shot`, `tap`, `swipe`, `key`, `wifi`, `ip`, `log`.
- Console commands beyond those: `mem`, `cpu`, `who` (memory per task), `ls <folder>`, `stick` (USB port off and on), `log <part> <0..5>` (how much one part of the log says while the board runs, for example `log BT_BTM 4`), `unpair` (drops every Bluetooth pairing key the stack keeps).
- A flash takes three to four minutes, longer when a setting of the Bluetooth stack changed. Collect changes and flash once.
- Wi-Fi names and passwords are entered once with `deck.py wifi` and kept in the board's own flash. There is no secrets file in the source.
- Opening the USB console port from the Mac can restart the board. A program that holds the port also makes an upload fail.
- The emulator and host tests (`test/emulator/run.sh`, `test/host/run.sh`) are quicker than a flash for anything that is not about the hardware.

## What was done, in order

1. **A headless build.** LVGL draws into memory; touches and pictures go through the console (`src/board/headless.c`, `board_coreboard1.c`).
2. **A memory stick as the card.** The board has no card slot, so the USB host socket takes a stick (`src/board/usb_stick.c`). The USB host's buffer had to be enlarged for the stick's packets of 512 bytes. A stick plugged in later is found and mounted.
3. **Internal memory.** Variables that live for good were moved to PSRAM: 154 KB of internal memory free after the start instead of 36. FreeRTOS tasks were merged to save stacks.
4. **Wi-Fi and the web screen.** Bonjour name, screen as a page, clicks and drags, two-finger scrolling, typing into search fields.
5. **Sound.** The ES8311 and the amplifier play. I2S buffers were cut to 4 × 480 frames (40 ms).
6. **Covers.** The hardware JPEG decoder and the 2D scaler are used for covers, the hardware JPEG encoder for the web screen.
7. **MP3 decoding.** minimp3 (CC0) replaced the earlier decoder; the player's decoder sits in internal memory when 24 KB stay free, the workbench's in PSRAM.
8. **The ear's prints.** Making the slices of one song took 60 s and now takes about 40 s, with identical prints (details below).
9. **The ear.** It scans the prints on the stick, in a file ordered by layers, and no longer loads them into memory.
10. **The microphone.** Silent at first, then found to be very weak (details below).
11. **Parts switched off** in the board builds, the play key playing from the list on the screen, the library's lists in PSRAM (details below).
12. **Outputs on the library screen.** A list behind the now-playing line: volume, this device, a Bluetooth speaker (the dial, over the library screen), recording from Bluetooth (its own screen, `src/ui/ui_taping.c`).
13. **Bluetooth back on, and a speaker playing.** Three faults were in the way, one after the other (details below).

Committed on `main` up to step 8 (`689a948`, and `94b6c8e` in the slices library). Everything after it is in the working tree, not committed.

## Switched off in the board builds

On 2026-12-30, for every board (not for the Mac and iPhone apps). Each is a name in one line of `src/CMakeLists.txt`; taking the name out brings the part back.

| Name | What is gone | Why |
|---|---|---|
| `TD_NO_HTTPS` | Any `https` address is refused, with a line in the log | A secure connection takes tens of KB of internal memory |
| `TD_NO_LYRICS_FIND` | Looking for a song's lyrics on the internet | Needs https |
| `TD_NO_COVER_FIND` | Looking for an album's cover on the internet | Needs https |
| `TD_NO_RADIO` | Internet radio: no RADIO button, no station list, no tuning in, and so no recording of a station | Most stations and the station list want https |
| `TD_NO_EAR` | The ear: nothing listens to the room. Its button is hidden while nothing plays; while a song plays the same key still follows it | 3.3 MB of PSRAM and about 30 KB of internal memory while it listened, and the microphone is weak |
| `TD_NO_PRINTS` | Making both kinds of audio print (slices and the older prints) in the background | A second decoder running for hours beside the player |
| `TD_NO_WORKBENCH` | The workbench: its screen, its button in the settings, and its jobs (convert, effects, vocals, speech) | The only other user of a second decoder |

More went the same day, to make a small deck of it. These are also names in `src/CMakeLists.txt`:

| Name | What is gone |
|---|---|
| `TD_NO_DECK` | The deck screen's cassette, the case, the history screen and the inputs screen. It starts on the library, and a gear there opens the settings. The deck screen's own layout in `ui.c` is still built, unseen |
| `TD_FEW_SETTINGS` | All settings but the Tape Deck group, Wi-Fi, the clock and the time zone. What is played is always written down. The music server page and the list of phones and speakers |
| `TD_NO_DLNA` | Finding and asking DLNA servers in the house |
| `TD_NO_USB_SOUND` | USB microphones and USB speakers |
| `TD_NO_UPDATE` | New firmware over the network |
| `TD_NO_BOOT_SCREEN` | The greeting while it starts |

With `TD_NO_RADIO` the page of stations and the station directory are left out too. Together about 250 KB less firmware (5.18 MB to 4.93 MB); in fixed variables about 0.4 KB of internal memory and 4 KB of PSRAM, so the gain in memory is small.

What stays:

- Songs that another deck or a music server in the house sends: they use the player's decoder.
- Lyrics and covers that are in a song's file or beside it.
- Prints that are already on the stick. Nothing reads them while the ear is off.
- Labels and deleting, which the workbench's task also does.
- The listener's tables. The listener itself never listened on a board: only the apps have its model.

With these, one decoder is all a board ever runs: the player's. The small JSON reader that the lyrics, cover and station searches used needs no switch of its own; with nobody calling it the linker leaves it out.

State: the coreboard1 build compiles and runs with all seven. Seen on the board: the library screen without the ear button, a song playing, the stopped deck screen without the RADIO button, the settings without the WORKBENCH button. The settings' "Work on the library" card is left out with `TD_NO_PRINTS`, since nothing works on the library there. The emulator and host tests have not run on these changes. Not built: the korvo1 and ws43c envs.

Also changed the same day, for the web screen: its JPEG pictures are made straight from the buffer LVGL draws into, with no copy of 768 KB per picture (a picture may be torn if LVGL draws meanwhile; the next one puts it right).

## Findings

### Internal memory is the scarce thing

- `malloc` of less than 4096 bytes comes from internal RAM (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`). Many small allocations can exhaust it while megabytes of PSRAM are free.
- That is what crashed the deck when the ear first ran: its per-song prints were small allocations. The aborts showed up in unrelated places (a lock being made, the USB host parsing a buffer), which made it look like a USB fault.
- Low points seen: 20 to 41 KB at the start, 24 KB and once 4 KB while the ear listened. Playback wants about 35 KB.
- With everything above switched off, measured per task: 138 KB free at rest, 83 KB while a song plays. Of those 55 KB the player's task holds 30 (its decoder and buffers) and the controller's task 26 (the codec and the speaker's buffers).
- The "least ever" figure in the log and in `/mem` is not a moment that happened. The chip's own memory is several regions, and ESP-IDF adds up each region's own lowest point, whenever that was. The readings of 0, 4 and 14 KB "least ever" came from that.
- Measured properly (free memory read after every request, in a build with `CONFIG_HEAP_USE_HOOKS`), a song's start goes from 145 KB free to 86 KB at its lowest and settles at 91 KB. There is no spike.
- What a song's start asks for: the library's task 68 KB in 41 requests (lists of 2 to 4 KB, nearly all given back), the controller 39 KB (ten 1.9 KB buffers for the codec, kept), the player 42 KB (22.9 KB for its decoder, 5.1 KB for the speaker task's stack, kept).
- Why the library's task asked at all: the play key gave the search worker a question of its own, "which songs follow this one" (`J_PLAY` in `ui_find.c`, answered by `finder_order` in `finder.c`), which asks the list's whole question a second time with one list per song for each step, all by plain `malloc`; under 4 KB that means internal memory. StreamDB itself asks for nothing there.
- Two changes for that. The play key now plays from the list on the screen when all of the pressed heading is loaded there (`play_there` in `ui_find.c`); the worker is asked only for a heading with parts never opened, after the library changed (so also the first press after a start), or for a song's list of files. And every list in `finder.c` goes to PSRAM on a board, to internal memory only if PSRAM is full.
- After both: 164 KB free at rest, 110 KB while a song plays (before: 138 to 145, and 83 to 91).
- The 215 ms question seen in the log at a song's start is not the play key's: it is the song's sections (`J_PARTS`), asked once a song plays. It takes that long only the first time after a start; 0 ms for the songs after it.
- An earlier guess, that the dips came from the lyrics download's secure connection, was not shown either.
- Bluetooth was switched off for a while to free internal memory and is on again. It starts when it is first needed (a song is played, or the speaker dial is opened) and then takes 76 KB. It refuses to start with less than 104 KB free (128 before, which a deck that had already played a song no longer had: the dial then listed nothing and said nothing; it now says why).
- A screen will make this tighter: frame buffers and the display driver come on top.

### PSRAM

Of 13.8 MB free with no stick in, measured with the player stopped:

| What | Takes |
|---|---|
| The library, once it is read | about 6 MB |
| The ear while it listens | 3.3 MB (4.1 MB before its ring was shortened), all given back when it stops |
| The web screen's JPEG pictures, from the first time a browser asks | 0.25 MB (1 MB before they were made straight from the screen's buffer), kept |
| The uncompressed `/screen` picture, if anything asks for it | 1.9 MB, kept |

- The ear's share: 3.0 MB for what it keeps of the sound (30 s in two forms, about 1 MB each, and the scan's own 0.65 MB), 0.15 MB for its table of the songs, and 0.16 MB for a ring of ten seconds of microphone sound. The ring was a minute long (0.94 MB); the search runs 40 ms behind, so ten seconds is plenty. A song was recognised 26 s after the ear was switched on with the short ring.
- The 30 s stores hold floats. As 16-bit numbers they would be half the size, about 1 MB less; not tried.
- An earlier reading of under 0.4 MB free was the ear, the uncompressed screen picture and the player's memory together. There is no leak.
- With the ear switched off, its share is not taken at all.

### Speed

- Doubles are slow here. Half the cost of a spectrum in the slices was sums kept as doubles; as floats the prints are bit for bit the same.
- Data inside the chip instead of in PSRAM gained about 10 % for 80 KB of internal memory. Not worth it.
- Two workers on two cores were no faster than one (10.7 s per minute of music against 9.75), so one is used.
- Comparing in whole numbers with SIMD instead of float spectra was twice as slow on the board.
- One song (295 s long) on a quiet board: 46.3 s at the start of this work, 38.3 s with float sums; shorter spectra took off roughly another quarter of the block time. A clean final timing has not been taken. The whole library still takes hours.

### The memory stick

- FatFs is built with file locking (`CONFIG_FATFS_FS_LOCK`): a file open for writing cannot be opened a second time. The workbench kept `slices.bin` open for writing, so the ear could never open it and reported that no song had a print. Both now open it only for a moment.
- The stick sometimes does not answer after the board restarts. The cause is not known.
- The firmware can switch the root port off and on (`usb_stick_again()`, console command `stick`). That brings back a stick that is merely confused, in about 2 s. It did not bring back a stick that had truly hung; that needed pulling the stick out.
- One suspect is the stick browning out: the socket's 5 V is limited to 0.5 A, and the test stick is a 128 GB one. Not shown yet. A powered hub or a smaller stick would tell.
- The firmware cannot cut the stick's power as the board is built. The socket's 5 V goes through a TPS2051C switch (U5) whose enable pin is tied to 5 V through R25; the net `VBUS_EN` goes to no pin of the chip. A wire from the unfitted R29's pad on that net to a transistor driven by a spare GPIO would add the control.
- The switch's fault flag is on test point TP1, pulled up to 5 V: it goes low when the limiter trips. A meter or scope there would show a brown-out. It is not wired to the chip either.
- `TapeDeck/Tables.bad` on the test stick needs First Aid in Disk Utility.

### Bluetooth: a speaker plays, after three faults

All of this is from one speaker, a soundcore Boom 2 Plus, on 2026-12-30. It is the first time Bluetooth was used on S31 hardware here.

**What the dial lists.** Only devices that answer a classic scan and say they are for sound. A speaker shows only while it is in pairing mode; one that has connected to a phone does not answer. Each device a scan finds is in the log with its name and whether it was kept.

**1. The controller never encrypts once a least key length is set.**

- The deck told the controller to refuse encryption keys shorter than 16 bytes (`esp_bt_gap_set_min_enc_key_size(16)` in `bt_core.c`).
- With that set, the link comes up, the speaker's sound service is found, authentication succeeds (with a stored key, or with a fresh pairing: both were tried), the host asks "encrypt this link", the controller accepts the command, and no answer ever comes: no result, no error, no timeout in 45 s. The sound channel needs an encrypted link, so nothing connects and a song waits in PAUSED.
- Without that call the link encrypts in 15 ms and the speaker connects in about 2 s.
- The call is left out on this board (`#ifdef TAPEDECK_BOARD_COREBOARD1`), with a warning line in the log. The other boards keep it. The gap: someone within radio range can talk a link down to a short key.
- The controller is Espressif's binary. At each connection it also logs `OLM_LMP: acl lmp unpack failed, err:260` / `opcode:47`, a message from the speaker it cannot read. That did not stop anything.
- To see this, the stack's own logging had to be raised twice: its build setting (`CONFIG_BT_LOG_*_TRACE_LEVEL`, default warnings only) and, for debug lines, the log's level while running (`log BT_BTM 4`). The build setting alone shows nothing below "info".

**2. A stalled connection blocked every later one.**

- The stack takes one connection attempt at a time, and the stalled one never ended. Every later pick on the dial was ignored until a restart; the dial stayed on "tuning in…".
- An attempt now gives up after 45 s and hangs up (`bt_source_connecting` in `bt_source.c`). The dial does not scan during those 45 s (it did after 20, into a pairing that was still under way).
- A pairing that never finished left its key in the stack's store, where "Phones and speakers" does not show it and so cannot forget it. `unpair` on the console drops it.

**3. One sound packet in eight was too large for the link, and left out without a word.**

- The speaker's link takes packets of 666 bytes. The AAC encoder's bitrate was set so that the average packet is 80 % of that (178 kbps, 516 bytes). AAC packets are not all alike: a constant bitrate is a constant average, and a single packet may hold up to 1536 bytes in stereo.
- A packet too large for the link was refused by `bt_source_send`, and that one refusal was the only error the player did not log. It still counted as played.
- Measured over 20 s: 782 packets sent where 879 were due. About a hundred gaps were 41 to 51 ms where 23 ms is right. Heard as dropouts and as the speaker changing its speed.
- The bitrate is now 60 % of what the link takes (133 kbps on this speaker), so a packet 1.6 times the average fits. A packet left out is in the log. After that: 45 s with none left out, and no dropouts heard.
- That margin is from one song, not a guarantee. Espressif's encoder (esp_audio_codec 2.7.0) has no setting for a largest packet, only `esp_aac_enc_set_bitrate`. The FDK AAC encoder is said to have one (not checked here); it would cost processor time, memory and a licence question. Splitting a packet in two, or SBC for a small link, are the other ways. None of the three is done.
- While the cause was looked for, the debug logging itself made dropouts: about 540 log lines a second.
- Not the cause, though suspected first: the web page's pictures sharing the radio. The sound is given the radio first while a speaker plays all the same (`esp_coex_preference_set` in `bt_source.c`).

**What the speaker offers.** Every codec a speaker offers is logged when it connects. The Boom 2 Plus: SBC (all rates and modes, bitpool 2 to 53) and AAC-LC (44.1 and 48 kHz, variable bitrate, up to 320 kbps). Whether the stack passes on a maker's own codec (aptX, LDAC) is not known: this speaker has none.

**Recording from a phone.** The deck now says its own link takes 672 bytes (`BTA_AV_MAX_A2DP_MTU` in the patched Bluetooth component, 1008 before), so that a phone's packets can be passed on as they are to a speaker with a link this small. This holds for all three boards and lowers the bitrate a phone sends. Not tried with a phone.

**Memory.** Bluetooth takes 76 KB of internal memory. With it up and Wi-Fi on: 47 to 58 KB free at rest, 37 to 43 KB while a song plays to the speaker. On the board's own speaker with Bluetooth up, 15 to 17 KB were seen once.

### The codec keeps its registers through a restart

- Restarts and reflashes reset the chip, not the ES8311. Only cutting the board's power resets the codec.
- The microphone code once wrote four registers meant for the ES8389 of the screen boards. On the ES8311 those belong to the microphone path, and it then delivered pure silence until the power was cut. The writes are gone for this board.
- When the codec behaves oddly: cut the power before believing a register dump.

### The microphone is probably not powered

- With the codec set up as Espressif's driver intends (preamplifier 30 dB, digital gain 18 dB), a quiet room reads peaks of about 18 of 32768, and a 1 kHz tone from a Mac's speakers right beside the board reads about 70.
- That tone does come in through the microphone input: it scales with the preamplifier gain and vanishes when the input is deselected.
- Twenty analog settings (power, bias, reference, low-power bits) were changed one at a time while the tone played. None changed its level.
- The signal at the codec's input works out to a few microvolts. A powered electret capsule there should give around a millivolt (an estimate).
- The schematic feeds the capsule from the codec's `ADCVREF` pin through 200 Ω and 2.2 kΩ. No register switches that path.
- So the capsule seems to get no supply, or is fitted the wrong way round. A tap on the board still gives a large reading, which fits.
- To check: with the ear on, measure the DC voltage across J6. Roughly 1 to 2.5 V is healthy; near 0 V means no supply; near 3.3 V means an open or reversed capsule.
- More gain or the codec's automatic level control would not help: they raise hiss and music together.
- The ear did recognise a song at this level, with little margin. A USB microphone works around it, but shares the socket with the stick and so needs a hub.

### Recording from a phone

From one iPhone, on 2026-12-30.

- **"Not supported" on the phone.** The deck offered only part of what a Bluetooth speaker must be able to take; with the whole mandatory set of SBC the phone pairs. The iPhone then picks AAC, 44.1 kHz, 256 kbit/s, and the deck writes it to an `.m4a` as it comes.
- **No task for the recorder.** With a phone connected 21 to 34 KB of internal memory are free. The recorder's stack is taken from PSRAM when the chip's own memory is short.
- **Very quiet on the board's speaker.** The phone turned the sound down itself, because the deck offered no volume control. The deck is now an AVRCP target with absolute volume: the phone sends at full level and its volume keys set the board's speaker.
- **The controller hung for 30 s** (task watchdog, `btdm` on core 0) once, when the saved speaker's link was closed as the phone's came up. While it records, the deck now refuses calls from the saved speaker (`esp_td_refuse`, in the project's patch of the Bluetooth stack). Not tried again with the speaker left on.
- **The deck calls the phone** when recording from Bluetooth is picked, and shows its screen of phones only if that fails. The same for the speaker: the one of last time is called, the dial comes if it does not answer.
- **The link's packet size** is back at 1008 bytes; what a phone sends is recorded at its best, and a song whose packets are too large for a speaker is encoded anew when it plays.
- **The lamp:** blue blinking while a phone is waited for or a pairing screen is up, red blinking until sound comes, red while it records.
- **Newest first** missed songs: the board has no clock chip and takes the time from the network only once a time zone is picked, so recordings had no date. Songs without one now come after all dated ones before them.

### Stutter while scrolling: found and fixed

On the board's own speaker the sound ran dry 40 to 60 times in 15 s of scrolling, 50 to 100 ms late each time. Not so on a Bluetooth speaker.

- The player was not the slow part: it had sound ready. The speaker task's write to the codec took 80 to 110 ms where 8 is right, and the codec's I2S holds 40 ms.
- Not the pictures of the screen: the same with no browser open. Not interrupts: the I2S interrupt came every 10 ms throughout. Not the allocator: 4 to 24 allocations inside the chip per stall (LVGL's hundreds come from PSRAM).
- A probe every 5 ms during the write showed the speaker's task ready, not blocked, and the drawing task running at priority 22. Its own is 4, the speaker's 16.
- The cause: Espressif's LVGL port counts LVGL's time with a timer every 5 ms, which takes a mutex. The drawing task holds that mutex for as long as it handles a touch, a whole scroll's work. The timer runs in the system's timer task, priority 22; it waits, and priority inheritance lifts the drawing task to 22 until it lets go. Nothing below 22 on that core runs meanwhile.
- The fix (`headless.c`, `board_ws43c.c`): the port's timer is stopped and LVGL reads the chip's clock when it wants the time (`lv_tick_set_cb`). After it: no dry spell in the same 15 s. Not tried on the Waveshare board.
- The probes are still in `spk_out.c` and `board_coreboard1.c`; they are built only with FreeRTOS' run-time statistics on (`CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS`, `USE_TRACE_FACILITY`, `VTASKLIST_INCLUDE_COREID`, `CONFIG_HEAP_USE_HOOKS`).
- Left: the drawing task shares core 0 with the speaker and Wi-Fi; core 1 is mostly idle.

### Internal memory at nothing

With a song playing, 27 KB (MP3) or 51 KB (FLAC) of internal memory are free, of 160 KB at rest, with Bluetooth off; the lowest point reads 0 KB. The MP3 decoder's 23 KB, taken inside the chip when a song opens, are the difference between the two. What takes the rest is not known yet.

## Open

- Measure the microphone's supply at J6.
- A true lowest point of internal memory in `/mem`, in place of the sum of the regions' lowest points.
- Bluetooth's 76 KB of internal memory: what of it can go to PSRAM or be switched off.
- Bluetooth: a second speaker picked while the first is still connecting leaves the dial on "tuning in…" for one that is never called.
- Bluetooth: a pairing that did not finish leaves a key the settings cannot forget.
- Bluetooth: at its start the deck calls the last speaker by itself; that failed once while a phone held the speaker. Not looked into.
- Bluetooth: an AAC packet can still be too large on a demanding passage (see above). Watch the log for it.
- Bluetooth: the missing least key length on this board. Try again with a newer controller from Espressif.
- Bluetooth: more than one speaker. Everything above is from one.
- The switched-off parts: the settings and stopped deck screens looked at, the emulator and host tests, the korvo1 and ws43c builds.
- Which of the switched-off parts come back once there is memory for them.
- Internal memory: who holds it while a song plays.
- Scrolling asks for memory 450 to 900 times per 200 to 300 ms, from PSRAM: rows kept and refilled instead.
- Recording from a phone with the saved speaker left on.
- The larger cover in the song's and album's sheets, the names on the outputs list's rows, the blue lamp on the pairing screens: built, not all seen on the board.
- Sharing with a Tape Deck group: built, not tried on a board.
- Why the stick hangs at restarts: watch TP1, try a powered hub or a smaller stick.
- A song listened to with the 40 ms I2S buffers and minimp3.
- The volume swipe, typing, and the iPhone keyboard on the web page.
- The screen boards (ES8389, two microphones, a display): everything above about memory will matter more there.
