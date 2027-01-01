# Developing Tape Deck

The tests, and where everything is. Building the firmware is in the [README](../README.md#build-and-flash); building the apps is in the manual,
for [the Mac](MANUAL.md#the-deck-on-a-mac) and [the iPhone](MANUAL.md#the-deck-on-an-iphone).

## Host tests

GitHub runs all the tests below after each push to `main`, on Linux, beside building the firmware: every library's own tests, Tape Deck's tests, the screen tests,
and the libraries on an emulated ESP32-S31: [build.yml](../.github/workflows/build.yml). One Mac builds both apps, each also as for the App Store,
and runs the few checks that need a Mac: [apps.yml](../.github/workflows/apps.yml). It only checks; it signs and publishes nothing. `sh ios/build.sh check` builds the iPhone app like that here, without an Apple account.

The `.m4a`, `.mp3`, `.opus`, `.wav` and `.flac` writers (with crash recovery), the readers the player uses (tags, cover,
frames, seek), MP3 tags and seeking, the library index (up to 50,000 songs), playlists, the listening history, the resampler, the cover-art XML and JPEG
parsers, file naming and renaming finished recordings (with the power cut at thousands of points) are plain C. The USB and headset microphone code runs there too, against a pretend USB host and headset, the Wi-Fi's decisions against a pretend network, the internet radio against pretend stations that break off, refuse and come back, and who gets in over Bluetooth against pretend phones and speakers. Three Tape Decks sync with each other, each a program of its own, and then have to leave each other and their cards alone. The recorder is also tested with a card that fills up and one that fails while it is written. They're tested on the Mac against Apple's own encoders and decoders
(`afconvert`, `afinfo`); on Linux the same tone is taken as macOS encoded it once, and only macOS reading the files back is left out. The MP3 and 20,000-song tests need `lame` and the FLAC exchange with the reference program needs `flac` (`brew install lame flac`, or `apt-get install lame flac`); they are skipped without them:

```bash
test/host/run.sh
```

It ends with the checks for threads and memory: the recorder, microphones, speaker, workbench and the Wi-Fi and stay-awake handles under ThreadSanitizer,
memory growth and leaks, the converter killed forty times, and the deleting of a 200-song tape killed twenty times. On their own:

```bash
test/host/soak.sh
```

The deck's real screen code runs on the computer too, with a pretended finger and a small card of songs. This checks the deck, the tape's case with its gestures,
the lyrics, the library with names and deleting, the speakers, the history, settings, Wi-Fi, radio, inputs and the workbench
(not the music server's page yet), and leaves a picture of each screen to look at. It works on macOS and Linux, needs no board, and takes LVGL from the
firmware's build, so build that once first, or get it with `export LVGL=$(python3 tools/libs/fetch.py)`:

```bash
test/ui/run.sh
```

The libraries also run on the boards' chip, in [Espressif's emulator](https://github.com/espressif/esp-emulator): StreamDB with FAT in flash, Soundscapes, AudioPrints
and SongID, built with ESP-IDF 6.1 for the ESP32-S31. It needs `idf.py` and `esp-emu` on the path:

```bash
test/emulator/run.sh
```

`WIDE=904 test/ui/run.sh` runs them on a longer screen, as in the iPhone app.

The exFAT driver has its own test, against disk images of 64 GB and 2 TB, formatted and checked by macOS:

```bash
test/host/exfat.sh
```

Six tasks on one card at once, on that driver:

```bash
test/host/fatfs_tasks.sh
```

It also takes the card away in the middle of all that, 20 times under each sanitizer (`test_gone.c`), as when a memory stick is pulled or hangs.

Recordings over 4 GB, written, cut off, repaired and played on that driver (each needs 5 GB of free disk space):

```bash
test/host/bigfile.sh exfat
```

```bash
test/host/bigfile.sh fat32
```

## Layout

| Path | Purpose |
|------|---------|
| `boards/` | PlatformIO board definitions, one per board |
| `src/board` | Everything that differs between the boards: display, touch, SD, speaker and microphones, buttons, LED, battery |
| `sdkconfig.defaults` | Bluetooth Classic (A2DP/AVRCP + cover art, HFP for headset microphones), Wi-Fi, PSRAM, FatFs LFN, LVGL |
| `partitions.csv` | 2 × 7.9 MB for the firmware: the one that runs, and the one an update goes into |
| `src/app` | Event bus and deck state machine, `power` (sleep) with `power_rule` and `power_log`, `awake` (who needs the deck awake), `clock`, `inputs` (gains and input choice, remembered per USB device), `volume` (one for each speaker) |
| `src/bt` | A2DP sink (record), A2DP source (play), AVRCP: metadata & cover art in from phones (`bt_sink`), out to speakers (`bt_avrc_play`), `bt_mic` (headset microphone) |
| `src/rec` | Recorder: ring buffer + task, `rec_files` (naming, playlists), `tag_edit` (another name and place in a finished file) |
| `mac` | The deck as a Mac app: `chip` (FreeRTOS and ESP-IDF on threads), `net`, `card` and `folder` (a folder of the Mac as the SD card), `sound`, `devices` (the Mac's inputs, outputs and volume), `codecs`, `board`, `main.m` (window and menus), `drop.m` (songs from the Mac), `remote.m` (Now Playing and media keys), `nearby` (what the Live Activity's extension needs; its code is in `ios`), `icon.m` (draws the icon) |
| `ios` | The deck as an iPhone app, with most of `mac` in it: `card` (the phone's own files as the card), `files.m` (notices new songs), `devices.m` (sound), `share.m` (songs from and to other apps), `tape.m` (the moving cover on the lock screen), `nearby.m` and `nearby` (the Live Activity: what is playing here; in the Mac app, too), `voice.m` (Siri and Shortcuts), `main.m` (screen and touch), `lib.sh` (compiles it all for the small Xcode project), `build.sh` |
| `test/host` | Host tests for the portable recorder code (`run.sh`) and the exFAT driver (`exfat.sh`) |
| `src/play` | `media_scape` (hands the soundscapes to the media reader), `vocals` (singing and music apart, only in the apps; there it is `mac/vocals.m`), `player` (queue, AAC passthrough or decode → resample → SBC/AAC, pacing, gapless) |
| `src/lib` | `lines` (on a board, what the screen shows of a song that is on the card: fetched by a task of its own, as the screen never waits for the card), `library` (index, background scan, shelves by artist / album / genre / song / plays / origin, shuffle), `song_id` and `device` (which song a file is, and which deck this is), `names` (what people call the devices), `book` (a file with something about many songs) and `slicebook` (the audio prints of all songs, two of those), `playlist` (.m3u8), `history` (what was played and recorded), `extras` (covers and lyrics from and for other devices), `plays` (how often each song was played, kept that way), `disk_use` (how busy the card is), `cover`, `thumbs` (cover thumbnails), `artwork` (the cover of the song that plays, large and small), `stripes` (the label's colours, from the cover), `bigfile` (files over 2 GB), `sounds` (what each song sounds like, from all devices), `tags` (which of 216 tags fit it), `fits` (the tables of that, for searching), `labels` (names and places used lately) |
| `src/radio` | Internet radio: `air` (takes a station's answer apart), `fetch` (http and https), `far` (a server's file, read as if it were here), `radio` (the tuner: keeps ahead, tries again), `stations` (the saved list, the directory's answers), `directory` (asks it), `words` (fetches timed lyrics) |
| `src/net` | Wi-Fi: `net_wifi` (the radio; who needs it and which network to join are in NetKit), `net_clock` (the time from the internet), `group` and `share` (what the devices of a group tell each other), sealed with NetKit's `seal`, `group_find` (how a board announces itself, with MiniMDNS), `wake` and `near.h` (waking a board over Bluetooth), `knows` (which device has what), `reach` (who needs the group's others) and `unsent` (when to sync by itself) |
| `src/server` | Music from a server: `subsonic` and `dlna` (what each kind is asked and answers), `server` (connecting, its songs for the library, the lists, and copying to the card). `radio/radio.c` reads the songs through `radio/far.c` |
| `src/work` | The workbench: `jobs` (the list and the task that works through it), `render` (convert, effects, speech filter), `slicer` (audio prints), `twins` (which songs are copies), `listener` (what songs sound like, with the model of `hearing`, only in the apps: `mac/hearing.m` says when, SongParts' `apple/coreml.m` runs it). It deletes songs and tapes, too. Duplicates are found by `library` |
| `src/dsp` | `in_strip` (gain, meter and choice of inputs) |
| `src/ui` | LVGL screens: deck (VU meter, lyrics, this tape), workbench, inputs, browse (tape carousel, mixes, tuning dial), history (calendar and diary), name (names, places and the keyboard), radio, music server, Wi-Fi, settings, the cassette widget and the tape's case |
| `src/audio` | `vu` (level meter, side-decoding AAC), `mic`, `usb_client` (the USB port, shared), `usb_mic` and `usb_spk` (USB microphone and speaker drivers, with `usb_audio` and `usb_pcm`), `hfp_pcm` (headset call audio), `monitor` (hearing the recording), `spk_out` and `voice_mix` (the board's speaker, karaoke voice), `ear` (which song plays in the room) |
| `tools/fatfs_patch` | Generates `components/fatfs` (git-ignored): ESP-IDF's FAT driver with exFAT switched on, folders opened where a listing found them, and SD cards told which sectors are free again |
| `components/audioprints` | AudioPrints, a library with [a repository of its own](https://github.com/davidcode26/AudioPrints), here as a git submodule (`git submodule update --init` if the folder is empty): `tones` (which tones are in a sound), `print` (what a song sounds like in 18 bytes per half second, and finding a clip from the room among all of them), `rough` (small prints that pick the songs worth comparing). Its own README, tests and example |
| `components/streamdb` | StreamDB, a library of its own: `flow` (tables on the card, and questions put to them as a graph of small steps; grids for filters). Its own README, tests and example |
| `components/audiofiles` | AudioFiles, a library of its own: `m4a_writer` (MP4 + iTunes tags + journal), `ogg_opus_writer`, `wav_file`, `flac_file` (our own FLAC writer and reader), `mp3_writer` (tags around a station's own frames), `media_read` (.m4a/.opus/.ogg/.mp3/.wma/.flac/.wav demux + tags + cover), `mp3_file`, `asf_file` (what .wma files are wrapped in), `tag_edit`, `bigfile` (files over 2 GB), `chan_mix` (any number of channels to any other), `pcm_conv`. Its own README, tests and example |
| `components/wma` | The WMA decoder, made from FFmpeg's. **Under the LGPL 2.1 or later**, unlike the rest: changes to it stay in that folder, and nothing of it is copied elsewhere. Its test makes WMA itself |
| `components/soundscapes` | Soundscapes, a library with [a repository of its own](https://github.com/davidcode26/Soundscapes), here as a git submodule like AudioPrints: `surf`, `rain`, `brook`, `scape` (the sea, the rain, a brook, and the files that ask for them), `synth` (what they share), `scape_cover`. Its own README, tests, example and pages on how it works |
| `components/soundkit` | SoundKit, a library of its own: `resample` (any rate to any other, 8–192 kHz), `drift` (between two clocks), `effects` (equalizer, compressor, reverb), `denoise` (noise reduction for speech). Its own README, tests and example |
| `components/webtext` | WebText, a library of its own: a JSON reader that takes an answer as it comes in, web addresses taken apart and put together, and text made proper UTF-8. Its own README, tests and example |
| `components/musicweb` | MusicWeb, a library of its own: what to ask the web for timed lyrics, album covers and radio stations and which answers to take, and a station's stream taken apart into frames and song titles. No network in it. Its own README, tests and example |
| `components/netkit` | NetKit, a library of its own: messages sealed for a group of devices (ChaCha20-Poly1305), what a board and an app say to wake the board over Bluetooth LE, a list of who needs the Wi-Fi, and which saved network to join when. No radio in it. Its own README, tests and example |
| `components/songid` | SongID, a library of its own: the same ID for the same song on every device, from what its tags say, and file IDs made by chance. Its own README, tests and example |
| `components/songparts` | SongParts, a library of its own: where a song changes and which of its parts are the same sound again, from PCM; with a model plugged in, a small record of how each part sounds. It has the script that makes that model from CLAP (`tools/make_model.py`), `model/ear.bin`, and what runs it with Core ML (`apple/coreml.m`). The apps' search by sound stands on it. Its own README, tests and example |
| `components/soundcategories` | SoundCategories, a library of its own: which of 220 categories fit a song, from its record (`tags`, with the tables in `tags_data`), a sentence for each (`says`), and sounds sorted into clusters (`clusters`). Its own README and tests |
| `components/minimdns` | MiniMDNS, a library of its own: finds services on the local network and announces one, the way Bonjour does (mDNS and DNS-SD). Its own README, tests and example |
| `tools/bt_patch` | Generates `components/bt` (git-ignored): Bluedroid + AVRCP Target track info and cover-art server |
| `design/project` | Source of the UI mockup canvas (800×480 screens) |
| `docs/MANUAL.md` | How to use the deck and the apps |
| `docs/FEATURES.md` | Full feature specification |
| `docs/SYNC.md` | How Tape Decks share, and how songs are recognized |
| `docs/LIBRARIES.md` | The technologies in Tape Deck, and what it takes to make each a library of its own |
| `docs/comparison.html` | Source of the checklist at the top of the README; `sh docs/comparison.sh` makes the picture, with Chrome |
| `docs/screens/` | The pictures in the README and the manual, taken with `mac/click.py` and the screen tests: `app-*` is the App Store version, `board-*` the Function-CoreBoard-1's screens. `tape-deck.png`, which moves, is made by `test/ui/film.sh` |
