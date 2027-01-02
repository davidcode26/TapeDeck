# Bringing Tape Deck up on the ESP32-S31

*As of 2026-12-31. The only S31 hardware here so far is one ESP32-S31-Function-CoreBoard-1, on USB since 2026-12-29. The boards with a screen are expected on 2027-01-06.*

This is a log of what has been tried on real hardware, what works, and what is still wrong. It is written to be continued: add to it when a board teaches something.

## Where it stands

On this board Tape Deck is a small deck with its screen in a browser. It plays the songs on a memory stick and internet radio, on its own speaker or a Bluetooth speaker. It records what a phone sends over Bluetooth, and takes and gives songs over the web page.

The ear, the making of prints, and fetching a song's lyrics worked here too, and were then switched off to get internal memory back: see "Switched off in the board builds". What still stands between this and a deck to rely on: a long recording without a restart, now that the cause of two of them is mended (see "Restarts between two songs"); the stick sometimes stops answering, an iPad can't be recorded from (an iPhone can), and the microphone is far too quiet.

### What it does now

| | |
|---|---|
| **The library** | Reads the songs on the stick, with covers. It starts here. Best matches come first; the list can be grouped and opened level by level |
| **Filters** | *FILTER* puts headers over the list: album, artist, decade, genre, path, track, mood, sound, duplicates and more. Tap a header to choose a value, swipe it away, carry it to another place. An undo list of earlier searches, saved searches, and all of it back after a restart |
| **Playing** | MP3, AAC, Apple Lossless, Opus, Vorbis, WMA (not tried on the board yet), FLAC, WAV and AIFF. Lyrics that are in the file or beside it, in time with the song. The one-line player at the bottom opens the list of outputs with the volume |
| **Internet radio** | Under *FILTER*, *Radio*: stations by location, genre, name or tag, and the most popular ones; the favorites are a heading at the top of all of them. MP3, AAC and AAC+, also in pieces (HLS). Undo list, restart and swiping as for songs |
| **Outputs** | The board's own speaker, or a Bluetooth speaker, which it calls by itself the next time |
| **Recording** | From a phone over Bluetooth, each song as it arrives, with title, artist and cover, into `Library/Recorded`. The + beside it in the list of outputs lets a new phone in |
| **Web page** | The screen in any browser: taps, scrolling, typing. While a phone's own keyboard is up, only the part above the deck's keyboard is shown. Its Enter is the key with the tick. *ADD FILES* and *ADD FOLDER* under it put songs on the stick; *DOWNLOAD* under the i of a song or a heading saves them on the computer |
| **Wi-Fi** | Its own open network when it can join none, for the first setup. A name for each deck. BOOT held for 3 s forgets the networks |
| **Settings** | The Tape Deck group, Wi-Fi, the clock and the time zone. Built, not tried on the board: sharing in a group |
| **BOOT button, LED** | Play, pause, stop; the LED shows recording and pairing |

What it leaves out is under "Switched off in the board builds".

### State of each part

| Part | State |
|---|---|
| Firmware starts, LVGL runs without a display | works |
| Screen as a web page, with touches, scrolling, typing | works; typing and the iPhone keyboard not checked again since their fixes |
| Memory stick as the card | works. The stick stops answering at some restarts and sometimes under a lot of writing; the deck now brings it back by itself where that is possible (see "The memory stick" below) |
| Library read from the stick | works (1,394 songs on the test stick) |
| Playing a song through the codec and speaker | works |
| Sound while the web page is scrolled | works since the fix of 2026-12-30 (see "Stutter while scrolling" below) |
| Wi-Fi, Bonjour | works: `tapedeck.local`, and with more than one deck around `tapedeck-3f2a.local`, a name for each. A network of its own when it can join none ("Tape Deck 3f2a", open; the digits are the end of the chip's address, `src/app/called.h`): works |
| Bluetooth to a speaker | works with one speaker (a soundcore Boom 2 Plus): found on the dial, paired, plays AAC without dropouts. It takes 76 KB of internal memory (see "Bluetooth" below) |
| Recording from an iPhone over Bluetooth | works with one: pairs, the deck calls it by itself the next time, each song lands in the library as M4A with title, artist and cover, and is heard on the board's speaker meanwhile. On 2026-12-31 15 songs in a row, 50 minutes, until the restart that is now mended (see "Recording from a phone" and "Restarts between two songs" below) |
| Recording from an iPad over Bluetooth | worked with the one tried since no large covers are asked for, 2027-01-02 (see "An iPad's link dies once sound comes in" below) |
| Recording from a Mac over Bluetooth | the sound arrives, but no title, artist or cover (see "A Mac sends no titles" below) |
| Bluetooth LE (sync) | not tried |
| Internet radio, and https for it | works on this board since 2026-12-30: stations are found, played, and kept as favorites. Two faults were found on the way (see "Radio stations that didn't answer" and "Bent bass at AAC+ stations" below) |
| The ear, prints, lyrics of the song it recognised | worked, now switched off: a song was found about 20 s after it started, making prints took 40 s per song |
| Cover search, the workbench | switched off (see below) |
| The board's microphone | far too quiet, probably not getting its supply (see below) |
| Internal memory | 230 to 246 KB free half a minute after the start, about 200 KB later on, 125 to 148 KB while a station plays, all with Bluetooth off. Bluetooth takes 73 to 76 KB more: 110 to 126 KB were free while an iPhone was recorded, the largest piece 61 KB (2026-12-31) |
| Sync with the apps | not tried on a board |

## The board

Espressif ESP32-S31-Function-CoreBoard-1: the ESP32-S31-WROOM-3 module, an ES8311 codec with one electret microphone (J6) and an NS4150B speaker amplifier, gigabit Ethernet (a YT8531; `src/net/net_wire.c`, which works with a cable since 2027-01-02: put in while the deck ran, the Wi-Fi went off and an address came 2 s later; 70 pings without a loss. Started with it in, the Wi-Fi never comes on; without carrier the Wi-Fi is back within seconds, with its own address. It needs the audio PLL: the PSRAM's can't be divided to its 125 MHz. It takes about 25 KB of internal memory, cable or not), a USB Type-A host socket behind a 0.5 A limiter, an RGB LED and the BOOT button. No display, no touch, no card slot, no clock chip, no battery.

The chip: two RISC-V cores, a single-precision FPU (doubles are done in software), integer SIMD (PIE) on core 1 only, 512 KB of internal RAM, and PSRAM behind a shared 64 KB cache.

Pins, as found and as Espressif's schematic names them:

| Signal | GPIO |
|---|---|
| I2S BCLK / data from the codec / WS / data to the codec | 53 / 54 / 55 / 56 |
| Amplifier on (high) | 57 |
| RGB LED | 60 |
| BOOT button (short: play or pause; long: stop; held for 3 s: forgets the saved Wi-Fi networks, the LED flashes white) | 61 |
| Codec I2C and MCLK | among 50 to 52; the firmware finds out which by probing, because Espressif's board definition marks them as not confirmed and contradicts itself |

Sources: Espressif's `esp-board-manager` (`esp_boards/esp32_s31_function_coreboard_1`) and the schematic `esp32-s31-function-coreboard-1-schematics.pdf` (V1.0, 2026-05-13).

## An amplifier on the header

InnoMaker's *AMP Pro* and *AMP Pro Mini* hats for the Raspberry Pi ("2x80W", Infineon MA12070P) on the Function-CoreBoard-1. **Written from the data sheets on 2027-01-02, not tried on a hat yet.** Only built with `TD_AMP_MA12070P`:

`pio run -e coreboard1-amp -t upload --upload-port /dev/cu.usbmodem101`

**With jumper wires only. Never push the hat onto the CoreBoard:** J2 has 40 pins too, but in another order; the hat's 5 V output would meet signal pins. Nine wires, the signals side by side on J2. Keep them short (10 cm), with a ground wire beside the clocks. J5, the jumper for measuring the current, stays on.

| CoreBoard J2 | GPIO | Hat, pin of the Raspberry Pi's 40 | What |
|---|---|---|---|
| 1 or 2 | GND | 6 | Ground. First on, last off |
| 8 | GND | 39 | Ground, beside the clocks |
| 13 | 47 | 12 | I2S bit clock, which is the chip's own clock too |
| 14 | 48 | 35 | I2S left/right clock |
| 15 | 45 | 40 | I2S data to the amplifier |
| 18 | 44 | 3 | I2C data |
| 19 | 40 | 5 | I2C clock |
| 16 | 46 | 8 | /ENABLE: high = off |
| 17 | 43 | 10 | /MUTE: high = plays |

- **4.7 kΩ each from SDA and from SCL to 3.3 V** (J2 pin 35 or 36): on a Raspberry Pi those are on the Pi, so the hat may have none. The chip's own, which are switched on, are weak for that.
- **Not needed:** a master clock (by its manual the hat takes only the three I2S wires), 3.3 V to the hat (its manual lists no use of those pins; the chip takes 3.3 V signals), and the error pin, pin 16 in `merus-amp` (the firmware asks over I2C every 2 s). No pin needs a fixed level: the firmware drives /ENABLE and /MUTE. Until it has started, those two are open, and nobody here knows if the hat holds them.
- All seven GPIOs are free here: the Ethernet has 5 to 19, the codec 50 to 57, the LED 60, BOOT 61.
- Pins 8 and 10 are those of Raspberry Pi's driver for this chip (`merus-amp`), which InnoMaker tells people to use. Its manual lists them as unused, so the hat may not have them connected. The driver does without them: it mutes over I2C as well.
- **The hat's 5 V (its pins 2 and 4) stay unconnected.** They are an output, for the Pi. With the CoreBoard on USB two supplies would work against each other. Without any USB cable they can feed the CoreBoard, to J2 pin 39 or 40; then never plug in USB.
- **The hat's own supply:** 9 to 24 V DC on its round socket or its green terminals, never both. Wire everything first, then switch it on at the wall: InnoMaker warns that plugging in under power can destroy the chip. The plus is the terminals' pin 1; InnoMaker doesn't say which way round the plug is, so measure, or use the terminals. 12 V with 2 A or more is a good start, 19 to 20 V with 6 A is what InnoMaker names for loud playing.
- **Speakers:** 4 to 8 Ω, each on its own pair of terminals. The order of the terminals differs between Pro and Mini: go by the print on the board. No speaker wire may touch ground or another one; both sides of each are driven.
- **Small speakers:** a full signal is about U²/2R: at 12 V 9 W into 8 Ω, at 24 V 36 W. So full volume is held 12 dB below that, a sixteenth of the power. `-DTD_AMP_MAX_DB=0` in `build_flags` allows all of it.

**Internal or external:** the list that comes up from the player has both, and Bluetooth; both can stay connected. Internal is the board's own speaker, mono with both channels mixed, and the amplifier stays off. External is the amplifier, in stereo, and the board's own speaker is off. The choice is kept over a restart, each has a volume of its own, and it can be changed while music plays. At first it is internal. The microphone is always the board's.

The amplifier is switched on by the first sound and off when playing ends. If it doesn't answer, or stops doing so, the internal speaker plays, the screen says so, and the list has *External Speakers: no answer*. It is asked again when it is picked again and when the next playing begins. It can't tell whether speakers are connected to it: external without any is silent.

In the source: `src/board/ma12070p.c` is the chip, `ma12070p_wire.c` the wires to it, `amp_pick.c` which speaker plays, and `board_coreboard1.c` puts them behind the codec.

`codec` on the console says what the amplifier is set to and what it complains about (the last two numbers, `7C` now and `6D` since the start: 04 no usable clock, 08 supply too low, 02 over-current, 80 DC on a speaker). *CHECK FOR UPDATE* fetches the build without it: only the internal speaker plays then, until this one is flashed again.

**Not known until a hat is connected:** whether it answers at 0x20, whether pins 8 and 10 and the pull-ups are on it, whether left and right are the right way round, clicks when it starts and stops, how loud it is, and how clean it sounds with a clock divided from the crystal (the audio PLL belongs to the Ethernet).

The screen boards suit it less: on both, GPIO 40 and 43 to 45 drive the display, so it would need other pins, and the Korvo-1 has a stereo output already. `board.h` refuses to build it for them.

Why it has I2S and I2C ports of its own: at 48 kHz the chip runs only from a bit clock of 64 times that, the codec's has 32, and the codec's pins are not on the header.

Sources: [data sheet V1.1](https://www.infineon.com/assets/row/public/documents/24/49/infineon-ma12070p-datasheet-en.pdf), [InnoMaker's repository](https://github.com/INNO-MAKER/AMP-Pro) with its manual V1.2, [merus-amp-overlay.dts](https://github.com/raspberrypi/linux/blob/rpi-6.6.y/arch/arm/boot/dts/overlays/merus-amp-overlay.dts), [the CoreBoard's user guide](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-function-coreboard-1/user_guide.html) for J2.

## Building and driving it

- Build and flash: `pio run -e coreboard1 -t upload --upload-port /dev/cu.usbmodem101`. The env sets `TD_HEADLESS=1` and `TD_SLICES=1` and adds `sdkconfig.coreboard1.defaults`.
- The screen is a web page at `http://tapedeck.local/` (480 by 800; `http://tapedeck-3f2a.local/` with the digits of the board when there are several). The board pushes a JPEG, made by the chip's hardware encoder, when the screen has changed. `/touch?x=&y=&d=` puts a finger down or lifts it, `/mem` gives the free memory, how far ahead the radio is and how often the stick stopped answering; `/stacks` the least each task's stack ever had left.
- `tools/headless/deck.py` does the same over the USB console: `shot`, `tap`, `swipe`, `key`, `wifi`, `ip`, `log`.
- Console commands beyond those: `mem`, `cpu`, `who` (memory per task), `ls <folder>`, `stick` (USB port off and on), `log <part> <0..5>` (how much one part of the log says while the board runs, for example `log BT_BTM 4`), `unpair` (drops every Bluetooth pairing key the stack keeps).
- Writing the firmware takes 35 s; building it before that a minute or more, and several when a setting of the Bluetooth stack changed. Collect changes and flash once.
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

14. **The stick brought back** when it stops answering, without a restart (details below).
15. **Songs over the web page**, to the deck and from it.
16. **Internet radio on the library screen**, with https back for it, filters (location, name, genre, popular, favorites) and the stations' tags. Two faults on the way: stations that didn't answer, and bent bass (details below).
17. **The volume slider moves the phone's**, too, while a phone is recorded. On the board, not yet tried with a phone.
18. **Restarts between two songs** traced to a fault in the C library, and mended (details below).
19. **WMA files**, with a decoder made from FFmpeg's (`components/wma`). On the Mac it plays real songs without errors; its load on the chip isn't measured, and it hasn't been heard on the board.
20. **New firmware from GitHub**: Settings, ABOUT, CHECK FOR UPDATE is back. The first try on the board, on 2027-01-01, crashed (details below); with that mended, an update went through the same day.

All of it is committed on `main`. The memory check that found the restarts' cause was never committed, and is taken out of the source again since 2026-12-31; the firmware on the board has it until the next flash.

## Switched off in the board builds

On 2026-12-30, for every board (not for the Mac and iPhone apps), but for the radio, which the Function-CoreBoard-1 has back. Each is a name in one line of `src/CMakeLists.txt`; taking the name out brings the part back.

| Name | What is gone | Why |
|---|---|---|
| `TD_NO_HTTPS` | Any `https` address is refused, with a line in the log | A secure connection takes tens of KB of internal memory |
| `TD_NO_LYRICS_FIND` | Looking for a song's lyrics on the internet | Needs https |
| `TD_NO_COVER_FIND` | Looking for an album's cover on the internet | Needs https |
| `TD_NO_RADIO` | Internet radio: no RADIO button, no station list, no tuning in, and so no recording of a station | Most stations and the station list want https |
| `TD_NO_EAR` | The ear: nothing listens to the room. Its button is the arrow at all times, also while paused and over the radio: it goes to the filters that what plays was started in, and to the song or station | 3.3 MB of PSRAM and about 30 KB of internal memory while it listened, and the microphone is weak |
| `TD_NO_PRINTS` | Making audio prints (slices) in the background, and looking for copies with them. Those of the other decks are still kept and passed on. Also the sections of a song: none are looked up or shown, also not those that an app of the group found. What the app says a song sounds like, and *SIMILAR*, stay | A second decoder running for hours beside the player |
| `TD_NO_WORKBENCH` | The workbench: its screen, its button in the settings, and its jobs (convert, effects, vocals, speech) | The only other user of a second decoder |

More went the same day, to make a small deck of it. These are also names in `src/CMakeLists.txt`:

| Name | What is gone |
|---|---|
| `TD_NO_DECK` | The deck screen's cassette, the case, the history screen and the inputs screen. It starts on the library, and a gear there opens the settings. The deck screen's own layout in `ui.c` is still built, unseen |
| `TD_FEW_SETTINGS` | All settings but the Tape Deck group, Wi-Fi, the clock and the time zone. What is played is always written down. The music server page and the list of phones and speakers |
| `TD_NO_DLNA` | Finding and asking DLNA servers in the house |
| `TD_NO_USB_SOUND` | USB microphones and USB speakers |
| `TD_NO_UPDATE` | New firmware from GitHub, which is https. Not set on the Function-CoreBoard-1 any more since 2026-12-31: Settings, *ABOUT*, *CHECK FOR UPDATE*. Works since 2027-01-01 |
| `TD_NO_BOOT_SCREEN` | The greeting while it starts |

All seven of the first table made the firmware about 250 KB smaller (5.18 MB to 4.93 MB); in fixed variables that is about 0.4 KB of internal memory and 4 KB of PSRAM, so the gain is in what they no longer take while running. With the radio back the firmware is 5.08 MB.

**The Function-CoreBoard-1 has the radio back**, with https for it: `-DTAPEDECK_RADIO=1` in its `platformio.ini` section defines `TD_RADIO_FIND` in place of `TD_NO_RADIO` and `TD_NO_HTTPS`. Its stations are not on a page of the deck screen but on the library screen (`src/ui/ui_find_air.h`):

- *Filter* has two tabs, Songs and Radio. A filter of the radio (Location, which is countries and in them states, Name, Genre, Popular) takes the place of the search for songs, until the radio's x or *Everything* brings the songs back. Location, Name and Genre stand together; a header is swiped away or removed under its i. *Favorites* is no filter but a heading between *Radio* and those, always there, open or closed; with more of them than half a screen a new filter begins at its own header, and they are over it.
- A station's i shows its tags, and a tap on one finds the others that have it. The filters and the place in the list are kept over a restart and in the undo list.
- The first header says *Songs*, or *Radio* while the stations are there; its x brings the songs back.
- The tab Radio is gray, with the reason, without a network, while the board is an access point itself, and until the clock is set (a certificate has dates).
- The lists come from radio-browser.info. Each is asked for once, when it is opened, and then kept in the folder `Radio` on the stick for 30 days (not the searches by name): `src/radio/browse.c`, `components/musicweb/src/station_list.c`. Germany's 9,000 stations are an answer of 10.7 MB and a file of 1.3 MB. Only what is open is in memory.
- Stations that are cut in pieces (HLS, 12 % of the 1,000 most popular) are played by `components/musicweb/src/hls.c` and `listen_cut` in `src/radio/radio.c`. Not those that are encrypted or MP4; none of the 117 that were looked at was. Each piece is a connection of its own.

What stays:

- Songs that another deck or a music server in the house sends: they use the player's decoder.
- Lyrics and covers that are in a song's file or beside it.
- Prints of the other decks of the group: it makes none and uses none, but fetches them, for its own songs too, and gives them to whoever asks. So two devices that are never on together get each other's through the board.
- Labels and deleting, which the workbench's task also does.
- The listener's tables. The listener itself never listened on a board: only the apps have its model.

With these, one decoder is all a board ever runs: the player's. The small JSON reader that the lyrics, cover and station searches used needs no switch of its own; with nobody calling it the linker leaves it out.

State: all three board builds compile, and the emulator tests and the tests of the screen pass.

Also changed the same day, for the web screen: its JPEG pictures are made straight from the buffer LVGL draws into, with no copy of 768 KB per picture (a picture may be torn if LVGL draws meanwhile; the next one puts it right).

## Findings

### Internal memory is the scarce thing

- `malloc` of less than a set size comes from internal RAM (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL`). Many small allocations can exhaust it while megabytes of PSRAM are free. It was 4096 bytes when most of the figures here were taken, and is 1024 now.
- That is what crashed the deck when the ear first ran: its per-song prints were small allocations. The aborts showed up in unrelated places (a lock being made, the USB host parsing a buffer), which made it look like a USB fault.
- Low points seen: 20 to 41 KB at the start, 24 KB and once 4 KB while the ear listened. Playback wants about 35 KB.
- With the parts above switched off, measured per task on 2026-12-30: 138 KB free at rest, 83 KB while a song plays. Of those 55 KB the player's task holds 30 (its decoder and buffers) and the controller's task 26 (the codec and the speaker's buffers).
- The "least ever" figure in the log and in `/mem` is not a moment that happened. The chip's own memory is several regions, and ESP-IDF adds up each region's own lowest point, whenever that was. The readings of 0, 4 and 14 KB "least ever" came from that.
- Measured properly (free memory read after every request, in a build with `CONFIG_HEAP_USE_HOOKS`), a song's start goes from 145 KB free to 86 KB at its lowest and settles at 91 KB. There is no spike.
- What a song's start asks for: the library's task 68 KB in 41 requests (lists of 2 to 4 KB, nearly all given back), the controller 39 KB (ten 1.9 KB buffers for the codec, kept), the player 42 KB (22.9 KB for its decoder, 5.1 KB for the speaker task's stack, kept).
- Why the library's task asked at all: the play key gave the search worker a question of its own, "which songs follow this one" (`J_PLAY` in `ui_find.c`, answered by `finder_order` in `finder.c`), which asks the list's whole question a second time with one list per song for each step, all by plain `malloc`; under 4 KB that means internal memory. StreamDB itself asks for nothing there.
- Two changes for that. The play key now plays from the list on the screen when all of the pressed heading is loaded there (`play_there` in `ui_find.c`); the worker is asked only for a heading with parts never opened, after the library changed (so also the first press after a start), or for a song's list of files. And every list in `finder.c` goes to PSRAM on a board, to internal memory only if PSRAM is full.
- After both: 164 KB free at rest, 110 KB while a song plays (before: 138 to 145, and 83 to 91).
- The 215 ms question seen in the log at a song's start is not the play key's: it is the song's sections (`J_PARTS`), asked once a song plays. It takes that long only the first time after a start; 0 ms for the songs after it. Since 2026-12-31 the boards don't ask at all.
- An earlier guess, that the dips came from the lyrics download's secure connection, was not shown either.
- Bluetooth was switched off for a while to free internal memory and is on again. It starts when it is first needed (a song is played to a speaker, a phone is recorded, the speaker dial or a pairing page is opened) and then takes 76 KB. In a group it was up all the time, to be found by the apps; since 2027-01-02 a board does that only while its network wouldn't stay by itself, which this one's always does (`found_anyway()` in `bt_near.c`), and some 10 s after nobody needs it any more it is off. A Bluetooth speaker that is picked counts as needed while music plays and for a minute after; PLAY then calls it again (`speaker_on()` in `app_controller.c`). It refuses to start with less than 92 KB free (128 at first, which a deck that had already played a song no longer had: the dial then listed nothing and said nothing; it now says why).
- A screen will make this tighter: frame buffers and the display driver come on top.

### PSRAM

Now, with 1,361 songs and the radio: 10 MB free after the start, 8.4 MB while a station plays. The figures below are older, from before parts were switched off, of 13.8 MB free with no stick in and the player stopped:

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

### A song plays and nothing is heard

- On 2027-01-01 the board's speaker fell silent in the middle of a song, and the songs went on. It was the speaker's wires: loose, and touching each other. Look there first.
- What the log showed meanwhile: a song took exactly as long as it is, so the I2S ran; the codec answered; opening it anew with another song changed nothing.
- The console command `codec` tells the two apart: the loudest sample that went to the codec since it was last asked, the level at the amplifier's pin, and the codec's settings. If those are right, it is the wires.

### The memory stick

- **Silence of 10 to 40 s, and everything else waiting, too (2027-01-01).** FatFs looks for room from where it found some last. When a file is written anew it sets that back to the file's old place, to use the hole; the next file that is longer than the hole makes it read its table from there on, past all that is stored: some 4,000 reads in one go for 17 GB, with the volume locked. The log said so as soon as it had who waits for whom ("waited 3327 ms for "group": 3638 reads"). `app/disk.c` wraps `f_open` and puts the place back: 3 reads instead of 4,153, with FatFs itself on a made-up stick of 128 GB.
- The same log lines stay: who waited for the stick for more than 3 s and for whom, and each read or write that took the stick 0.12 s or more, with its sector.
- FatFs is built with file locking (`CONFIG_FATFS_FS_LOCK`): a file open for writing cannot be opened a second time. The workbench kept `slices.bin` open for writing, so the ear could never open it and reported that no song had a print. Both now open it only for a moment.
- The stick sometimes does not answer after the board restarts, and sometimes stops under a lot of writing. Why is not known.
- **The disk light:** the RGB LED is dim (5 %) while the stick is asked for something, green for a read and red for a write (red if there was both), from the question to the answer. A timer sends that to the LED, not who reads, and looks every 30 ms (`light_look` in `src/app/disk.c`), so short accesses one after another look like one. Without a stick, or when it is lost, it blinks slowly, a second on and a second off. Who has the LED is decided in one place, `src/app/led.c`: white flashes, then REC and Bluetooth, then the missing stick, then the disk. Five slow white flashes at the start mean that a crash, a watchdog or a dip of the power ended the run before (`flash_dirty`, there too); the log says which. It replaces the small drive on the screen. The screen itself never reads from it (`src/lib/lines.h`); if it ever does, the log says "the SCREEN waits for the card".
- **Slow spells.** For half a minute to two minutes single reads take 0.15 to 1.5 s, then all is quick again; the log says when one begins and ends, and what was written before. They come after small writes, but one came 25 s after a start with 5 KB written. Why is not known, but it is inside the stick: there is no idle time between the requests, and the driver adds none. It is strikingly regular: each request takes 0.1 s longer than the one before, up to 1.5 s, and after 16 of them it begins again, about 14 s a round, whether 1 sector is read or 11. So what counts is how many requests there are. The library's tables are read in pieces of about 5 KB, two requests each. So `src/board/stick_ahead.c` always reads the 64 KB around a sector, under the file system, and keeps the last 8 of them; writes go through to the stick and into what is kept. Not seen in a slow spell yet; `/mem` says how many reads took how many requests.
- **While the deck records, or waits for the phone to start, the background work and the group rest** (`tape_first` in `src/work/jobs.c`, `group_too` in `src/app/app_controller.c`), so the stick is there for the recorder. Seen on 2027-01-01: in a slow spell they had as much of it as the recorder, and the tape began 4 s after the song.
- **A stick that left the bus by itself crashed the deck** (2027-01-01, while it recorded): the port was switched off as well, and the USB host (`root_port_recycle` in
  `hub.c`) aborts when a device is freed at a port without power. Now the port is switched off only if the host hasn't said within a second that the stick is gone. Before both times the
  stick's reads took 100 ms longer each, up to 1.5 s, and then it answered nothing. It did so again a minute after its file system had been repaired on a Mac.
- **Without its card the group rests**, until the deck starts anew with one: it tried to write down 36,000 songs it couldn't read, over and over, which kept a core busy.
- **The test stick (04e8:6300) can't be told which sectors are free again** (TRIM, for SCSI *UNMAP*). FatFs says so when a file is deleted, but ESP-IDF's driver for sticks has no such command. The board asks the stick after power-on or flashing, and logs `does it take word of free sectors?`; on 2027-01-01 this one said NO. A stick that was full once may therefore go on keeping all of it. It isn't asked after a restart of the deck's own, as a stick may hang on a question it doesn't know.
- What the deck does about it (`src/board/usb_stick.c`): a request without an answer is followed by the USB storage standard's own reset, and asked again, up to three times. If that doesn't help, the port is switched off and on (`usb_stick_again()`, console command `stick`), which brings back a stick that is merely confused in about 2 s. Before that the lost stick is let go of, and only when nobody reads from it any more: its file system's way in is shut for good (`src/app/gate.h`; it used to be taken away under its readers, and the deck crashed). Songs and lists then end with an error, and when a stick is there again the deck starts anew. One that has truly hung still has to be pulled out. `/mem` counts how often it happened.
- Before a planned restart (an update, a stick put in) `stick_close` waits until nobody is at the file system, keeps everybody away from it, and switches the port off half a second before. Until 2027-01-01 nothing waited: after an update the stick had hung, maybe cut off in a transfer. A crash, a power cut and flashing over the cable still cut it off.
- One transfer may be 128 KB less a byte at most. A cover of 150 KB in one piece was refused, and the stick said nothing more until it was pulled. Reads and writes now go in pieces of 64 KB.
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

**Memory.** Bluetooth takes 76 KB of internal memory. With it up and Wi-Fi on, 47 to 58 KB were free at rest and 37 to 43 KB while a song played to the speaker; on the board's own speaker, 15 to 17 KB were seen once. That was before more was moved to PSRAM, and has not been measured again.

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
- **It said "recording" with nothing playing.** An iPad opens its sound channel as it connects and sends silence. The tape now starts when the phone says that it plays, or at the first piece of AAC that isn't silence.
- **"Nothing happens" when recording was picked again.** The stack refuses to start its receiver while it still ends the connection of before; the deck took no notice, and no phone could connect. It now asks again once the stack is done.
- **Volume, both ways.** The phone's volume keys set the board's speaker. The other way, the deck's slider moves the phone's: built and tested on the Mac on 2026-12-31, and on the board since. Not yet tried with a phone.
- **The deck calls the phone** that was here last when recording from Bluetooth is picked, and waits if it doesn't answer. A new phone gets in with the + in the list of outputs, also while another is connected. There is no list of phones any more. For the speaker: the one of last time is called, the dial comes if it does not answer.
- **The link's packet size** is 1008 bytes (672 was tried, so that a phone's packets fit a speaker with a small link); what a phone sends is recorded at its best, and a song whose packets are too large for a speaker is encoded anew when it plays.
- **The lamp:** blue blinking while a phone is waited for or a pairing screen is up, red blinking until sound comes, red while it records, and red blinking again when the phone says it is paused or its sound ends. The file stays open meanwhile. When the recording screen is closed after a recording, the library shows the newest albums first.
- **Newest first** missed songs: the board has no clock chip and takes the time from the network only once a time zone is picked, so recordings had no date. Songs without one now come after all dated ones before them.

### An iPad's link dies once sound comes in

From one iPad, on 2026-12-30 and 31. Found on 2027-01-02: **it was the question for a larger cover** (GetImageProperties), which the deck asked as soon as it had the small one. With that question the sound stopped after 6 s, four times out of four, when the iPad had been newly paired and began the link. Without it the same kind of link held twice, for 2:14 and for over a minute. In the log no answer to the question is ever seen. Why it stops everything else, in the iPad or in the stack, isn't known. No phone is asked for it any more, so recordings get the cover of 200 px. What follows is how it looked before that.

The deck connects and starts to record, and then the iPad or the deck's controller hangs up. With an iPhone, the same firmware recorded a song of 5:23 and went on.

**What is seen.** One of two things:

- 6 s after the iPad has sent its volume it stops the sound, and the link closes later. Four times.
- 32 to 40 s after connecting, the controller hangs up: `OLM_PROC: PEER_LMP_RSP_TO`, then `hcif disc complete ... rsn 0x22`. Six times. Each time the answer to the iPad's request for another transmit power was stuck (`type:0x800A`), and a message about radio channels as well (`0x000F` or `0x000D`).

**What it means.** The sound goes on arriving, but what the deck has to say to the iPad doesn't get out. Before the music, the same kind of message took 0.1 s; during it 16 s, or it never went. One link of the iPad didn't break as far as it was watched, 32 s into the music: there the music began 37 s after connecting. With the iPhone it was 30 s; with the iPad otherwise 1 to 10 s. That the wait makes the difference is a guess, not tried on purpose.

**A known fault, or a relative of it.** [espressif/esp-idf 19575](https://github.com/espressif/esp-idf/issues/19575) has the same chip, the same ESP-IDF 6.1.1, the same message and 30 s, with an iPhone in a call: the other side says "don't send now", the packet waits in the controller, and all behind it. There it needed 2.4 GHz Wi-Fi on the iPhone; this iPad was on 5 GHz.

- Espressif's repaired library for 6.1.1 (build a30c9a9, in place of 57b4495) is in `tools/bt_patch/files/libbredr_app.a`. `patch_bt.py` swaps it for exactly that one library in the project's copy of the stack; ESP-IDF itself is left as it is. 6.1.2 is to have the repair, and then both can go.
- With it the iPad's link broke all the same. Its repair did step in once (`OLC: link 0 tx router 1 withdraw 1`), but only as the link was already being closed.

**Tried:**

| | |
|---|---|
| Keep the link from sleeping (`esp_td_awake`) | A fault of its own, kept: the stack sent the link to sleep after 3 s without sound, and couldn't wake it for 16 s as the music began |
| Bluetooth before Wi-Fi on the radio (`esp_coex_preference_set` in `bt_sink.c`) | Kept. No cure |
| The deck stays the master of the link | No cure, taken out again |
| The deck says that it takes no requests for transmit power (the controller's command 0xFDA5) | Accepted by the controller. No cure, taken out again |
| The radio never dozes while phones are let in (`bt_core_doze`) | No cure, but still in, and not yet tried without since the large covers went, 2027-01-01: 6 s after the volume the sound stopped, and the link closed 20 s later. Before `tools/bt_patch` also changed `btdm_lp.c`, starting Bluetooth that way crashed |
| Espressif's example, `tools/bt_sink_demo` | Held, 2027-01-01: over 4 minutes, and with Wi-Fi as far as it was watched, 95 s. It has no remote control (AVRCP). |
| Without the remote control, and then with titles and volume but no covers and no place in the song | Both held, 2027-01-02: 6:40 minutes, and 3:18. One run each, with the radio awake |
| All of the remote control, by who began the link | Called by the deck: held, 3:41 minutes, two songs saved. Begun by the iPad, newly paired: the sound stopped after 6 s, all four times on 2027-01-01 and 02. So the fault can be brought back: forget the deck on the iPad, press +, pair |
| All but the large covers, begun by the iPad, newly paired | Held both times, 2027-01-02. The deck asks for the sizes that a cover comes in (GetImageProperties) as soon as the small one is there; in the log no answer of this iPad to that is ever seen |
| Calling the phone back after a break | Only if the link had held for a minute: else it breaks every 30 s and leaves a silent file each time |

**Not likely:** the deck's tasks starving Bluetooth. Bluetooth's run at priority 19 to 23, the sound's at 14 to 17, and the sound that comes in isn't lost. That is from the code and the log; the load was not measured.

### A Mac sends no titles

From one Mac with macOS 27.3.1, playing from Music, on 2026-12-31.

- The deck gets the sound (AAC, 44.1 kHz, 256 kbit/s) and is told when the Mac plays and stops. It got no title, and the Mac doesn't offer covers as the iPhone does.
- It seems to be macOS: in its Bluetooth log it asks Music only whether it plays, never for the song, and the names in the Mac part of its Bluetooth program are only of play state and playback keys. The deck doesn't log an empty answer to its question for the title, so what came back wasn't seen.
- No change of song was seen either, so songs probably run together into one recording. Not tried to the end.
- A way around it, not built: the Mac app reads what Music plays and sends it to the deck over Wi-Fi.

### Silence between two recorded songs, on the speaker only

- While recording from a phone the deck's own speaker ran dry for a moment between two songs. The recording had everything.
- The recorder's task also decoded the phone's AAC for the speaker and the meters. At the end of a song it finishes one file and opens the next, which takes 0.2 s and more on the memory stick; the speaker has 0.2 s in reserve.
- Now the packets go to the speaker's `monitor` task as they arrive, and it decodes them (`monitor_feed_phone` in `src/audio/monitor.c`). No new task; its stack grew from 4 to 12 KB and moved to PSRAM.
- SBC the same way since 2026-12-31, after AAC: the monitor and the recorder each decode it, the second one to make Opus of it. Two of Espressif's SBC decoders at a time give exactly what each gives alone, on two cores as well, and the second takes 2 KB (`test/emulator`, on the emulated chip). Not yet tried on the board with a phone that sends SBC.
- In the test on the Mac, with a stick that takes 0.4 s between songs, no packet waits. Heard on the board on 2026-12-31, over the first four songs of an album: the stutter is gone, and the songs follow each other on the speaker without a seam.

### Radio stations that didn't answer

"This station doesn't answer" came up for one `http` station after another (KFJC, for one), with 125 KB of internal memory free. The log had `no answer` 1 to 2 ms after each try, while the Mac reached the same address in 0.2 s.

- **Cause.** `connect_to` in `src/radio/fetch.c` took `getpeername` as the sign that a connection stands. In lwIP it succeeds while the connection is still being made. So the request was sent too early, `send` gave `EINPROGRESS`, and that counted as no answer. Stations with `https` were not affected.
- **Now.** It waits until the socket can be written to and looks at `SO_ERROR` before it sends. On the board since the evening of 2026-12-30: KIIS and one other station played, and the log of four minutes had no failed connection.

### Bent bass at AAC+ stations: a fault in the decoder library

KIIS sounded clipped in the bass, at any volume. It sends HE-AAC v2 at 48 kbit/s: one channel at half the sample rate, with hints for the treble (SBR) and for the stereo (PS).

- **How it was found.** 12 s of the stream went through the board's own decoder (esp_audio_codec 2.7.0) in the emulator, and through the Mac's; then the two were compared. They agree to 65 to 75 dB, except in a few passages that are up to 0.8 of full scale off.
- **Cause.** Before the treble is added, the library splits the sound into bands (`calc_sbr_anafilterbank`), in whole numbers. Loud bass runs over in that step. The SIMD and the plain C build of the library make the same mistakes. Turning down the last step, or what comes out of the splitting, doesn't help: by then it has happened.
- **Who has it.** In the bass alone, of blocks of 21 ms: KIIS 4 of about 540, RMF FM 77 of about 380. NRJ, Süper FM and Mix, which send two channels, had none: they go through simpler steps (`..._LC`). A tone of 60 Hz at 0.93 of full scale shows it best: a third of what came out wasn't in it, and 0.02 is left with the fix.
- **Fix.** `src/play/aac_room.c`. The linker wraps two functions of the library (`--wrap`, in `src/CMakeLists.txt`): the splitting gets the sound at half its level, and the last step gets the upper bands at half of theirs, so all of it comes out at half. Then it is made as loud as it was. It takes 7 % more decoding time in the emulator, which doesn't count the chip's cycles exactly.
- **Too loud at the station.** Decoded, KIIS goes up to 1.4 of full scale, as squeezing sound to 48 kbit/s moves its peaks. Those were cut flat; now the sound is turned down around them.
- **With another version of the library** look at `test/emulator` first: its test "aac room" plays that tone, and fails if the two functions are no longer used or no longer mean the same.
- **State.** Tested in the emulator with the recordings, not yet heard on the board.

### Restarts between two songs: a fault in the C library

- While recording from an iPhone on 2026-12-31 the deck restarted twice, after 34 and 50 minutes, each time as one song ended and the next began.
- ESP-IDF 6.1's `open_memstream` writes the 0 at the end of its text one byte behind its buffer when the text just fills it: at 128, 192, 288, 432... characters. The listening history made its lines with it, and the line of the song before the second restart was 192 long. The first restart fits, but its log can't prove it.
- The history now fills a buffer of its own (`src/lib/history.c`). Nothing else in Tape Deck used that function.
- It was not only recording: every line of the history was made that way, so also a song that was only played.
- Found with `CONFIG_HEAP_POISONING_LIGHT`, which names the damaged block, and the ELF file of the very build that ran: keep one for each flash.
- With that setting a task of the lowest priority also looked over all of the memory every 2 s (taken out again since; `heap_caps_check_integrity_all` does the work); `/mem` said "in order" or since when it wasn't. A look took 4.2 ms at most, with the memory locked meanwhile. In this case the setting alone had found the damage first, as the block was given back.
- What was lost: the songs that were done were all saved. Of the one just begun, the first time 139 s could be recovered; the second time it was 0.3 s old, and its file stays unreadable in `.rec`.
- With the fix, on 2026-12-31: 16 songs of an album recorded one after the other from an iPhone, 65 minutes after the start and still running. No restart, the memory in order each time it was looked over, and the stick never stopped answering. The two restarts had come after 34 and 50 minutes. One packet of AAC, 26 s into "Ok Pal", couldn't be decoded for the speaker; it is in the file as it came. Why isn't known.

### A crash while an update was written: a core may not wait long for a read

On 2027-01-01 the first update from GitHub on the board ended in a restart (`Load access fault`) about 45 s after the check. The old firmware came up again, undamaged.

- **How it was found.** A test firmware wrote the slot that wasn't running, sector by sector, while tasks read constants and the Mac kept asking for the web page's pictures. So busy, the board crashed within seconds; idle, it hardly ever did.
- **Cause.** The chip lets a core wait for a read for 65535 ticks; then the read counts as failed (`HP_SYSTEM_CORE_IBUS_TIMEOUT_CONF_REG` and the one for `DBUS`, on after a reset; ESP-IDF 6.1.1 doesn't touch them). With `CONFIG_SPI_FLASH_AUTO_SUSPEND` the flash is erased and written while the firmware goes on reading it, and some reads wait longer than that. It hit reads of the PSRAM as well as of the flash.
- **Fix.** `wait_for_reads` in `src/main.c` switches the limit off as the first thing at the start. A core that waits for ever is left to the watchdog. Only for builds with that setting, so only the Function-CoreBoard-1: the others stop all reads while they write.
- **Numbers.** Under that load, writing 64 KB at a time: with the limit 9 of 30 runs crashed, without it none of 61, nor did 4 MB in one go; all that was written and read was right. The same day a real update from GitHub went through: fetched, written and started in about a minute.
- **Not the cause.** Giving the flash more time to pause, or asking it whether it has: both seemed to help, and then the second crashed too. A fixed processor speed: crashed as well. Writing with all reads stopped locks this build up, as its interrupt code is in the flash.

### Stutter while scrolling: found and fixed

On the board's own speaker the sound ran dry 40 to 60 times in 15 s of scrolling, 50 to 100 ms late each time. Not so on a Bluetooth speaker.

- The player was not the slow part: it had sound ready. The speaker task's write to the codec took 80 to 110 ms where 8 is right, and the codec's I2S holds 40 ms.
- Not the pictures of the screen: the same with no browser open. Not interrupts: the I2S interrupt came every 10 ms throughout. Not the allocator: 4 to 24 allocations inside the chip per stall (LVGL's hundreds come from PSRAM).
- A probe every 5 ms during the write showed the speaker's task ready, not blocked, and the drawing task running at priority 22. Its own is 4, the speaker's 16.
- The cause: Espressif's LVGL port counts LVGL's time with a timer every 5 ms, which takes a mutex. The drawing task holds that mutex for as long as it handles a touch, a whole scroll's work. The timer runs in the system's timer task, priority 22; it waits, and priority inheritance lifts the drawing task to 22 until it lets go. Nothing below 22 on that core runs meanwhile.
- The fix (`headless.c`, `board_ws43c.c`): the port's timer is stopped and LVGL reads the chip's clock when it wants the time (`lv_tick_set_cb`). After it: no dry spell in the same 15 s. Not tried on the Waveshare board.
- The probes are still in `spk_out.c` and `board_coreboard1.c`; they are built only with FreeRTOS' run-time statistics on (`CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS`, `USE_TRACE_FACILITY`, `VTASKLIST_INCLUDE_COREID`, `CONFIG_HEAP_USE_HOOKS`).
- Left: the drawing task shares core 0 with the speaker and Wi-Fi; core 1 is mostly idle.

## Open

- One task for everything that reads or writes the stick, asked by the others: planned, so that a slow stick never holds up the sound or the screen.
- Radio: KIIS and RMF FM listened to on the board with the bent bass fixed.
- Radio: the fault in the AAC+ decoder reported to Espressif, with the test tone (`test/emulator/main/bass.aac`).
- Measure the microphone's supply at J6.
- A true lowest point of internal memory in `/mem`, in place of the sum of the regions' lowest points.
- Internal memory with Bluetooth up, measured again; and of its 76 KB, what can go to PSRAM or be switched off.
- Bluetooth: a second speaker picked while the first is still connecting leaves the dial on "tuning in…" for one that is never called.
- Bluetooth: a pairing that did not finish leaves a key the settings cannot forget.
- Bluetooth: at its start the deck calls the last speaker by itself; that failed once while a phone held the speaker. Not looked into.
- Bluetooth: an AAC packet can still be too large on a demanding passage (see above). Watch the log for it.
- Bluetooth: the missing least key length on this board. Try again with a newer controller from Espressif.
- Bluetooth: more than one speaker. Everything above is from one.
- Recording from the iPad: for an hour, and with the radio dozing again (`bt_core_doze`).
- The volume slider moving the iPhone's: tried with a phone.
- `open_memstream`: a long recording with the fix, then the memory check taken out and the fault reported to Espressif.
- ESP-IDF 6.1.2, once it is out: the repaired Bluetooth library from Espressif itself, in place of the one in `tools/bt_patch/files`.
- Which of the switched-off parts come back once there is memory for them.
- Scrolling asks for memory 450 to 900 times per 200 to 300 ms, from PSRAM: rows kept and refilled instead.
- Recording from a phone with the saved speaker left on.
- The larger cover in the song's and album's sheets, the names on the outputs list's rows, the blue lamp on the pairing screens: built, not all seen on the board.
- Sharing with a Tape Deck group: built, not tried on a board.
- Another stick, one that was never full: does it have slow spells, too?
- Why the stick stops answering: watch TP1, try a powered hub or a smaller stick.
- A song listened to with the 40 ms I2S buffers and minimp3.
- Typing, and the iPhone keyboard on the web page.
- The screen boards (ES8389, two microphones, a display): everything above about memory will matter more there.
