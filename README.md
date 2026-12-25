# Tape Deck

**A pocket cassette deck for the digital age.** It records, plays, and keeps everything in one library.

![Tape Deck playing a song, its level meter moving in green and the cassette's spindles turning, and then recording from a phone, with the meter in yellow and red](docs/screens/tape-deck.png)

| | |
|:---:|:---:|
| ![The deck: a cassette with the song's title and cover on its label, turning, beside an amber display that says PLAYING, over a level meter and a row of keys](docs/screens/deck.png)<br>The deck, playing | ![The tape's case held up: the cover large, with the title, artist and album beside it in marker](docs/screens/cover.png)<br>The cover, a tap away: swipe for songs and volume |
| ![The library: a rack of cassettes with their covers on the spines, sorted by song, that turns like a carousel](docs/screens/library.png)<br>The library, a rack of tapes that turns | ![The history: a wall calendar with highlighter strokes for the time listened each day, beside a diary of the day's songs, some marked ADDED or REC](docs/screens/calendar.png)<br>Everything played, recorded and added, by day |
| ![Lyrics in place of the cassette, lit up word by word](docs/screens/lyrics.png)<br>Lyrics, word by word | ![A radio song on the cassette's label, with the lights on REC and PLAY both on](docs/screens/radio.png)<br>Internet radio, recorded while you listen |

*The deck's own screens, drawn by its code on a Mac. The songs are made up.*

![Table comparing Tape Deck with an MP3 player, a field recorder, an internet radio, a Bluetooth speaker and a mobile phone. Only Tape Deck records what your phone is playing. It identifies songs of your library that play in the room without the internet, which only some phones can, and shows their lyrics in time with the room, which none of the others usually do. It streams songs from your other paired devices nearby. It makes soundscapes such as rain, surf and a brook, as phones do with an app. It keeps recordings, music files and a home server in one library with shared playlists and one calendar of everything played and recorded. It runs on a battery with the Waveshare board. It has no hi-fi speakers, and isn't ready to use out of the box, but can be tried on a Mac or iOS device first. It hasn't been tested on a real board yet. A column of its own shows the planned App Store version for Mac and iPhone: it does the same, but can't record a phone or internet radio, and doesn't look for lyrics online.](docs/comparison.png)

## What it does

Tape Deck is firmware for two small touch-screen boards, the Espressif [**ESP32-S31-Korvo-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-korvo-1/user_guide.html) and the
Waveshare [**ESP32-S31-Touch-LCD-4.3C**](https://www.waveshare.com/product/iot-communication/esp32-s31-touch-lcd-4.3c.htm). It looks and works like a cassette deck.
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
| The card: your recordings, and any music you copy to it | MP3, M4A (AAC, or Apple Lossless up to 24 bits and 192 kHz), Opus, Vorbis, FLAC, WAV |
| Internet radio, from all over the world | MP3, AAC |
| A music server at home (Subsonic, Navidrome, DLNA) | MP3; a Subsonic server turns everything else into it |

**Karaoke:** timed lyrics light up line by line, or word by word where the song has the times. The **SING** button mixes your voice into the music through a live
microphone, with reverb if you like.

**The library** has all of it in one place: recordings, your own files and the server's songs, by artist, album, genre or song. Pull out a few to make a mix, and
save it as a tape. The library also remembers: its **history** is a calendar and a diary of every song you played, recorded or added, also from
the radio. Tap a song to hear it again, or play a whole day; a radio song only if you recorded it.

It **identifies music offline:** when a song of your library plays in the room, on a record player or a neighbor's radio, the deck knows it by its sound and adds it to the history. No internet, no account, and no sound
leaves the deck.

A **workbench** converts recordings, adds an equalizer, compression or reverb, filters noise out of speech and finds duplicates.

Each part has its own section below, and [docs/FEATURES.md](docs/FEATURES.md) is the full specification.

## Hardware you need

None to try it: see [The deck on a Mac](#the-deck-on-a-mac). For the real thing:

| Part | Notes |
|------|-------|
| One of these boards | Both have the same module and an 800 × 480 touch LCD. |
| · [**Espressif ESP32-S31-Korvo-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-korvo-1/user_guide.html) | ESP32-S31-WROOM-3 module (dual-core RISC-V, 16 MB flash, 16 MB PSRAM, Bluetooth Classic + LE). Comes with the 4.3" 800 × 480 touch LCD subboard (ESP32-S3-LCD-EV-Board-SUB3) that the UI is drawn for. |
| · [**Waveshare ESP32-S31-Touch-LCD-4.3C**](https://www.waveshare.com/product/iot-communication/esp32-s31-touch-lcd-4.3c.htm) | Same module, 4.3" 800 × 480 touch LCD with a switchable backlight, and a Li-ion charger with a fuel gauge, so the top bar shows the battery level. Sold in three versions: **-BOX** has a case and a battery, **-BOX-EN** a case but no battery, the plain one neither. No volume keys: **VOL−/VOL+** appear on screen while playing. |
| · Planned: [**Guition ESP32-S31 4.3" IPS touch display board**](https://www.guition.com/esp32s31-display-module-/esp32-s31-4-3-inch-display-module) and the [**ESP32-S31-NRV16 knob board**](https://www.aliexpress.us/item/3256813478020992.html), named after [its chip](https://www.espressif.com/en/products/socs/esp32-s31), with a round 1.8" touch display in a knob | Both are ordered. The firmware doesn't support them yet. |
| microSD card | Holds the library. SDHC (FAT32) or SDXC (exFAT) up to 2 TB, as sold. |
| USB-C cable | For flashing and logs: the **UART** port on the Korvo-1, the Type-C port on the Waveshare. |
| USB microphone or speaker (optional) | Up to 32 channels, USB Audio Class 1.0 or 2.0. The Korvo-1 has a USB-A socket. The Waveshare's host port **J3** is a 4-pin MX1.25 connector, so it needs an MX1.25-to-USB-A-socket cable; check the pin order first, 5 V is always on. |
| Bluetooth speaker | For PLAY. Any A2DP speaker; AAC-capable ones get the recording untouched. |

> ### Tested on the Mac, the iPhone and in an emulator; real boards are next
> Tape Deck is in daily use as a [Mac](#the-deck-on-a-mac) and an iPhone app. Both run the deck's own code, so nearly all of it is tried
> there every day: the screens, playing, recording, the library, sharing between Tape Decks and recognizing music.
> The firmware for the boards builds for both of them and runs in an ESP32-S31 emulator, and the automatic tests go over the code with every change.
>
> **It hasn't run on a real board yet**; the first ones have been ordered. Display, touch, sound, Bluetooth and speed
> on the real chip still have to prove themselves there, so expect a few bugs at first. Reports and fixes are welcome.

## Build and flash

You need [VS Code](https://code.visualstudio.com/) with one extension, [Git](https://git-scm.com/downloads), about 10 GB of free disk space and a USB-C cable that carries data.

### Set up once

1. In VS Code, open **Extensions** and install **pioarduino IDE**, a version of PlatformIO for newer ESP32 chips. The regular **PlatformIO IDE** extension
   (Core 6.1+) should work too, but install only one of them: they can clash.
2. Wait until it has finished installing, then restart VS Code.
3. Get the code. On Windows, use a short path such as `C:\TapeDeck`.
   ```bash
   mkdir -p ~/Projects && cd ~/Projects
   git clone https://github.com/davidcode26/TapeDeck.git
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

### Build

Click the environment name in the bar at the bottom of VS Code and pick your board, then click **✓ (Build)**.

| Board | Environment | With debug output |
|-------|-------------|-------------------|
| Espressif ESP32-S31-Korvo-1 | `korvo1` (the default) | `korvo1-debug` |
| Waveshare ESP32-S31-Touch-LCD-4.3C | `ws43c` | `ws43c-debug` |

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

Then insert a microSD card: [Try recording](#try-recording) says how to format it.

### If flashing doesn't work

- **It can't connect:** hold **BOOT**, tap **RESET**, release **BOOT**, and upload again.
- **There is no port:** try another cable first, many only charge. On Linux you may need permission for the port: `sudo usermod -aG dialout $USER`, then log out and back in.
- **The port is busy:** close the Serial Monitor.
- **It stops partway:** change `upload_speed` in `platformio.ini` from `921600` to `460800`.
- **The screen stays dark, or the board keeps restarting:** flash the debug environment and open an issue with the log.

### Buttons and battery on the Waveshare board

- The only usable button is **BOOT**: short press is PLAY (while playing: pause), long press is STOP. Where the steps below
  say **SET**, use **REC** and **SPLIT** on the screen.
- The red USER LED lights with the REC key's light.
- The battery icon appears only when a battery is connected, because the fuel gauge (BQ27220) runs from it.
  The gauge estimates charge from a stored battery capacity that Tape Deck doesn't set, so the level it shows
  can be off if your battery's capacity is different.
- **On battery the screen also times out while recording or playing** (after a minute; tap
  to wake it), and comes on for ten seconds at each new song. Plugged in, it stays on. The board has no signal for external power, so Tape Deck checks
  whether the battery is discharging, which can take about 10 seconds to notice.
- **It sleeps to save the battery.** On battery, with the screen dark and nothing playing, recording or converting, the deck goes into
  light sleep after a few seconds and a tap wakes it. After 30 more minutes the touch
  screen and the SD card go off as well, and only **BOOT** wakes it. That press does nothing else. If it was left paused, or
  waiting for a phone or speaker, it stops after 15 minutes first; PLAY picks the song up where it was. It stays awake while anything is plugged into
  USB or the battery is charging.
- **Power log:** on battery the deck writes what it was doing and what that cost to `TapeDeck/power.csv`: seconds, mA, mW,
  volts and mAh for every stretch of playing, recording, idling or sleeping. The draw while asleep is worked out from the charge used, in whole mAh, so
  let it sleep for a few hours to get a good figure.
- The speaker amplifier carries only the left channel. Music played on *This device* is therefore
  mixed to mono there; the Korvo-1, the Mac app and Bluetooth speakers get stereo. A Waveshare with a stereo codec only needs `BOARD_SPK_CHANNELS` set to 2.

## Try recording

1. Insert a microSD card, **exFAT** or **FAT32**. Cards up to 2 TB work as they come from the shop. If you format
   one on a computer, choose the *Master Boot Record* (MBR) scheme: the deck can't read cards partitioned as GPT, which
   macOS calls *GUID Partition Map*. Formatting erases the card. SDUC cards, those over 2 TB, don't work.
2. Press **SET** (or **REC** on the screen). The deck shows *READY*. The first time it also appears on your phone as **Tape Deck**.
   Pick it there, and tap **ALLOW** on the deck.
3. Play music. Recording starts by itself when audio arrives. That phone connects by itself from now on.
   For another one, press REC and tap **PAIR A NEW PHONE**: for two minutes phones can see the deck.
4. **PAUSE** pauses and resumes; **PLAY** ends the recording and plays, as STOP and then PLAY would. Long-press **SET** (or **SPLIT** on screen) to cut a track by hand.
   Long-press **PLAY** (or **STOP**) to finish.

The keys on the screen carry symbols only: ● REC, ▶ PLAY, ⏮ REW, ⏭ F.FWD, ■ ⏏ STOP/EJECT and ⏸ PAUSE. They spring back, and their lights
show what the deck is doing: red for REC, green for PLAY, amber for PAUSE. PAUSE lights up together with the key it pauses, and REC and PLAY together only while you record the radio. REC blinks while it waits for the music, PLAY
while the speaker or the station isn't there yet, and ⏮ and ⏭ blink once for each skip. With a microphone, PAUSE is lit after REC: it starts the tape. On a stopped deck, ■ ⏏ ejects: it opens the library.

**Tap ⏮ or ⏭ to skip, hold them to wind.** Songs on the card are heard while they wind, forwards or backwards: quieter, an octave up, and
at 4 times the speed. Let go, and it plays on from there. Rewind and fast-forward on a
Bluetooth speaker do the same. Songs on a music server, the radio and a phone being recorded can't be wound, so holding does nothing there.

**The top bar has two lists.** The left one is what REC records; it can't be changed while a tape
is recorded. The right one is where PLAY plays.

- **Wait for Bluetooth** (a phone, or anything else that plays over it; connect it or pair it after REC) → `NN Title.m4a`: its AAC kept bit-for-bit. A phone that only sends SBC is recorded to `NN Title.opus`
  instead (the deck tells you, and the list then offers its bitrate). Otherwise there is nothing to set.
- **Microphones**, **USB microphone**, or your **Bluetooth headset**, by its name once you have connected one: pick one, and the same list shows **VOICE MODE**, OPUS, FLAC or WAV (next section), and
  the bitrate for Opus (96 to 256 kbps) or, for a USB microphone to FLAC or WAV, the highest rate (48, 96 or 192 kHz). Tap beside the list to close it.

With a microphone chosen, **LEVELS** in the top bar gets it ready, as REC does, and drops AUTO and a fader, with the meter live below; with
an audio interface it opens **INPUTS**. STOP goes back.

The cassette's body shows how many hours of blank tape are left, and so does the list. It follows every choice: source, format, bitrate, voice mode and, for
a USB device, its picked inputs. With the radio on it goes by the station's bitrate. For Opus it is close to exact; FLAC is a guess, at 60 % of WAV.

On an exFAT card one Opus recording can run until the card is full (about 14 hours per GB at 160 kbps). FAT32
allows 4 GB a file, about 58 hours; Tape Deck then goes on in a new file without a gap. An `.m4a` does the same
after about 6½ hours.

**MONITOR** lets you hear the recording: on a USB speaker or headphones, or the deck's own speaker. Tap it to go from one to the next to
off. It runs about 0.2 seconds behind the phone. A Bluetooth speaker can't do this, because the radio is busy receiving.

**Who may connect:** only phones you allowed and speakers you picked, eight of each. Nobody else can pair, record or listen in, and until you
have answered ALLOW nothing of a new phone is recorded or shown. **Settings › Phones and speakers** lists them; one you **FORGET** has to pair again.
A phone or speaker that has lost its own pairing (after a reset, say) must pair again too: PAIR A NEW PHONE, or tap the speaker in the list.

Files land in `/TapeDeck/Library/<Artist>/<Album>/` with `cover.jpg` (the biggest cover the phone offered,
up to 1000 px), and each session adds a playlist at `/TapeDeck/Tapes/Tape NN.m3u8`. On Android, Developer
options → Bluetooth audio codec picks AAC or SBC.

## Record with the microphones

1. Pick **Microphones** from the left list in the top bar, then press **REC**. The meter
   moves but nothing is recorded yet.
2. Tap **LEVELS** at the top. Leave it on **AUTO**, where the codec chip adjusts the gain, or move the
   fader so that loud moments stay just below the red. *TOO LOUD* means the sound is being clipped. On the
   Korvo-1, VOL± moves the fader too.
3. The deck waits, paused. Press **PAUSE** (or **REC** again) to start the tape, **PAUSE** again to leave something out, **SPLIT** to begin a new
   file, **STOP** to finish.

**The last seconds before the start** are on the tape too, so you don't miss a start: in standby the deck keeps the last 5 seconds in
memory and shows how many it has. It works for every microphone, and the clip is named after its real start. Eight inputs of 24 bits at
48 kHz leave room for about 1.8 seconds, stereo at 96 kHz for 3.6. Nothing is written to the card until the tape starts. To turn it off:
**Settings › Microphones start the tape**.

**VOICE MODE** (in the top bar's source list) is noise reduction for speech. The deck remembers it for each kind of microphone; for a Bluetooth
headset it's on from the start. It learns the steady background, such as a fan, hiss or
ventilation, and turns it down by up to 20 dB, recording 16 kHz mono at up to 32 kbps. It can't separate voices: with
people talking all around, as in a café, the pauses get quieter but the speaker stands out no better. Get the
microphones close, and leave it off for music. A recording made with it can't be undone; to decide later, record without it and use the
**speech filter** in the workbench.

Without it, files are 48 kHz stereo Opus at the bitrate picked in the source list. Either way they are named after the time they started and filed under
`Library/Microphones/Tape NN/`. Without the clock set they are called *Track NN*. Clips under a second are dropped.
Deck sounds are silent and the speaker amplifier is off meanwhile, so neither ends up on the tape.

### USB microphones

Plug it in, and the deck shows its name and offers **USB MIC**. Levels, tape keys, voice mode and files work as
above; the **LEVELS** fader runs from −6 to +27 dB. The deck uses 48 kHz where the microphone offers it and
otherwise converts. **MONITOR** lets you hear it. For microphones it works only over USB: use headphones, or it may howl. The **−** and **+**
beside it set how loud you hear it. Pulling the microphone out stops the tape and keeps what was recorded.

### Audio interfaces: gains and inputs

With a USB microphone or interface that has several inputs, **LEVELS** opens **INPUTS**, with a strip for each input, eight at a time:

- **REC** on a strip picks what goes on the tape. The meters run for all of them, so you can see which input is which.
- The **fader** sets the gain, −20 to +50 dB. The device's own gain is used where it has one (*on device*); the deck does the rest. Tap the figure
  for 0 dB. The red lamp means the sound is being clipped.
- **LINK** gives every input the same gain, as an ambisonic microphone needs. It's on by itself for microphones with four channels.
- **The kHz button** (for WAV and FLAC) shows the rate in use. Tap it to allow up to 48, 96 or 192 kHz; the deck takes the best the device offers.

Gains can be changed while recording, the inputs and the rate only before. The deck remembers all this for the last few devices.

### FLAC or WAV instead of Opus

The top bar's source list has two choices that keep every sample:

- **FLAC (no loss)**: typically 50 to 70 % of the size of WAV, and it holds the title, artist and cover. Up to 8 channels; above that the deck records WAV.
- **WAV**: for programs that don't read FLAC, and for more than 8 channels.

A USB microphone is then recorded at its own rate and resolution, up to the 48, 96 or 192 kHz you allow. AUTO level is off; set the gains on
the **INPUTS** screen. Turn voice mode off, or it's 16 kHz speech. More than two inputs never go to Opus: the deck
records WAV then, or FLAC if you chose it. It plays all the channels, mixed to fit the speaker. Eight channels of 24-bit
at 96 kHz fill 8 GB an hour as WAV, and not every card may keep up. How many channels the chip can pack into FLAC at high rates
is an estimate until it's measured on a board: stereo at any rate and 8 channels at 48 kHz should be fine, 8 channels at 192 kHz probably not.

### Bluetooth headsets

Connect the headset once as a speaker (the list at the top right, **FIND ANOTHER**). The deck asks it whether it has a microphone; if so,
its name appears in the list of sources, and stays there until you forget it or connect another headset. Choose it and press **REC**. The deck
calls it, the way a phone would, and says when the microphone is on. **PAUSE** starts the tape.

Bluetooth only opens a headset's microphone in a phone call, so the sound is mono at 16 kHz, or 8 kHz with older
headsets, and you can't listen to music while recording. For better sound use the on-board or a USB microphone.

## Try playing

1. Record a few songs first (above), or copy your own music onto the card (next section).
2. Press **PLAY**: it goes on where you stopped, with the same tape or mix, or tunes in again if the radio was on last. That holds after a restart too.
   It plays on the deck's own speaker. For a Bluetooth speaker, tap the list at the top right of the
   deck, then **FIND ANOTHER**. Put the speaker in pairing mode and tap it on the dial. From then on PLAY calls it by itself, and it is in the list.
   The library has the same list at its top right. To choose a tape, tap the cassette or press **STOP/EJECT** on a stopped deck: the tape carousel opens.
3. Drag or flick the carousel to turn it, or tap a letter on its base. Tap a tape to open the case,
   then a song. The library stays open, with the song that plays in red, so you can try another; **BACK** at the top goes one step back, **DECK** beside it straight to the cassette. The three keys at the bottom go back, play or pause, and go on to the next song.
4. **SEARCH** finds artists, albums and songs while you type. The beginnings of words are enough, in any order, and capitals, accents and apostrophes don't matter: `bey` finds Beyoncé, `acdc` AC/DC.
   Tap a song to play it, an artist or an album to open it, or a **+** for your mix. The words are still there the next time; the cross clears them.
5. The list at the top sorts the tapes by **ARTISTS**, **ALBUMS**, **GENRES**, **SONGS**, **MOST PLAYED** or **ORIGINS**, which is how they came to the deck: radio, music server, Bluetooth, imported, live from a microphone, and soundscapes. What you record from a radio station is one album with the station's name, whoever sings. The **+** on a tape pulls it out
   into your mix (an album or one song; with an artist or genre open, **ADD ALL** takes all its albums); then the **play** key, **SHUFFLE** or
   **SAVE TAPE** at the bottom. While your mix plays, it changes with you: a song you add comes at its end, one you put back is gone. Saved mixes and recording sessions are under **TAPES** in the same list.
6. To delete, tap the **bin** at the right edge of the library. Every song and tape gets a red bin, also in an opened album or tape; tap the
   edge one again when you're done. The deck asks first. A tape can go alone, which keeps its songs, or with all of them; the question says how many
   are on other tapes too. A deleted song leaves the library at once and the card when it isn't playing and nothing is being recorded. Until then,
   CANCEL in the workbench brings it back; afterwards nothing does.
7. The deck's display shows what plays **NEXT**. Tap it for the whole tape and tap a song to jump to it. A song you picked from an album keeps its place there: those before it stand above it, and it plays on to the album's end.
   Shuffle starts with songs you have never played, then those you haven't heard for longest. It goes by
   **History**, so what you play with History off, or erase, counts as never played.
   The key with the two circling arrows is **repeat**: press it for the whole tape, again for this one song (a **1** beside the arrows), and again for off. Its green light is on while something repeats.
8. Tap the photo on the cassette to hold up the tape's **case**, with the cover large. Swipe left or right for the next or previous song,
   and up or down for the volume; a large sign shows which way it went, or how loud it is while you swipe. Tap the reels at the bottom left to pause, and anywhere else to go back to the deck.
   With the tape stopped the case opens too: it stays on its song, and the reels play it.
   The label's two stripes take their colours from the cover, too; songs without one keep the red and orange.
9. The speaker (or car) should show title, artist, album, time and the cover. That needs the
   patched Bluetooth stack, which the build generates into `components/bt` (see
   docs/FEATURES.md §6.6); if `components/bt` is missing, run a build once.

**Volume:** VOL−/VOL+ set how loud you hear it, and the deck remembers that for each speaker. Turn a Bluetooth speaker up with its own
buttons and the deck follows. Some take no volume commands; then the deck tells you to use the speaker's buttons.

**No speaker with you?** Pick **This device**, first in the speaker list, to play on the board's own speaker.

**USB speakers**, headsets, sound cards and audio interfaces (USB Audio Class 1.0 or 2.0) work too. Plug one in and it's in
the list by name. Music goes there from then on, unless a song is already playing somewhere else. There's nothing to set for the channels:

- **VOL** turns the device's own volume control if it has one, and does the rest itself.
- Surround files (WAV, FLAC, or Opus with a surround layout) play with every channel in its place on a speaker set that has it, and are mixed down
  for smaller sets, stereo, mono and Bluetooth. A mix is only turned down where it would clip.
- Stereo stays on the front pair of a surround set.
- Recordings whose channels aren't tied to speakers, such as those from an 8-input interface, go one to one to an output with
  as many channels and no speaker layout of its own, and otherwise alternate left and right.
- **AAC and Apple Lossless (`.m4a`) and Vorbis with more than two channels can't be played**. The deck skips the song and says so.
- USB hubs aren't supported. On the Waveshare the device needs the same cable as a USB microphone.

## Lyrics and karaoke

Put a `.lrc` file with the same name next to a song (`Song.mp3`, `Song.lrc`), and **LYRICS** lights up on the deck while it
plays. Lyrics inside the song's own
tags (MP3, M4A, Opus, FLAC) work too; the `.lrc` file wins if there are both. With time stamps the deck shows the line being sung, and
the lines glide up as the song goes on; plain text scrolls by hand.

**FIND LYRICS** is there instead when a song has none, also with the tape stopped. It looks for timed ones on [LRCLIB](https://lrclib.net), a free collection that needs no
account, shows them at once and saves them as a `.lrc` file next to the song, so the next time they are there without Wi-Fi. On words without
time stamps the button is **FIND TIMED LYRICS**.

- It only asks when you tap, and tells LRCLIB the song's title, artist and length.
- Only words timed for a recording of the same length (within 3 seconds) are taken. If they are wrong all the same, delete the `.lrc` file on a computer.
- A `.lrc` file that is there already is never replaced.
- Words for a song that is still on your music server are shown, but not saved.

**What is this song?** The **i** in a circle, on the deck and beside each song in the library, shows its cover, its tags and file, and whether it has lyrics and of
which kind. What is missing can be looked for there, with **FIND LYRICS** and **FIND ART**.

**FIND ART**, also on the deck for a song without a cover, asks [MusicBrainz](https://musicbrainz.org) for the album and the [Cover Art Archive](https://coverartarchive.org) for its cover. Neither needs an account.

- If one album fits for certain, its cover is taken at once. If several could be it, their covers come up side by side: tap the right one, or **NONE OF THEM**.
- A song recorded from the radio has its station as the album, so the song itself is looked for, and its cover is saved for it alone, as `Song.jpg` beside `Song.m4a`.
- MusicBrainz is often too busy to answer. The deck keeps asking for up to a minute, then says so; try again later.
- It is saved as `cover.jpg` in the album's folder, for all its songs. A cover that is there already is never replaced.
- It only asks when you tap, and tells them the names of the album and the artist. It can take up to a minute.
- An album without a name, or a folder with songs of several albums, can't get one this way, nor can songs on a music server.
- Many well-known songs are timed word by word: then each word of the large line lights up as it is sung. The others are timed line by line. An `.lrc` file
  of your own with a time before each word (`<01:23.45>`) does the same. A file that is there already is never replaced: to get the words' times for it, delete it and look again.
- Not tried on a board yet.

The **SING** button mixes your voice into the music: a USB microphone if one is plugged in, tap again for the deck's own. It works only
with **This device** as the speaker, because Bluetooth is too late to sing to. If it howls, lower
**Settings › Voice** or move the microphone away from the speaker.

## The workbench

**Settings › WORKBENCH** does slow jobs in the background. They continue after a power cut and go on while you play or record,
with whatever that leaves of the processor and the card.

- **Convert:** pick WAV or FLAC recordings, choose FLAC or an Opus bitrate, and whether the originals are deleted once the new files are safely
  stored. Playlists follow. Nothing is converted unless you ask.
- **Effects:** a five-band parametric equalizer, a compressor and a reverb. **ADJUST** opens the equalizer: drag the points on the curve,
  or pick a band and set its frequency, gain and width. Press **LISTEN** and change things while the song plays, then **SAVE AS A NEW
  SONG**, in Opus, WAV or FLAC. The original stays as it is.
- **Speech filter** (a button on the Effects screen): the microphones' noise reduction, for a recording you already have. It saves a new 16 kHz mono
  file, *Title (speech)*, and leaves the original alone. **LISTEN** doesn't play it, and the sliders don't affect it.
- **Duplicates:** the same song recorded twice over Bluetooth. It lists recordings with the same artist and title and nearly the same
  length, and partial ones where a complete one exists, and suggests which to keep. Songs on different albums are listed but
  not ticked. Nothing is deleted until you confirm; playlists and the history then play the copy that stays.

With nothing on its list, the deck works out what each of your songs sounds like. **Copies of one recording,** on an album and a compilation for
example, then count as one song: their plays are added up and the best file plays. No file is changed or deleted, and every album stays complete.

## What a song is

An **i** in a circle opens a page about a song: album, track, genre, date, format, bit rate, sample rate, length, size, whether it has a cover, and where
its file is. For the deck's own recordings also when it was recorded, from what, and the place. *None* means the file doesn't say.

- On the deck it is at the top right of the display, for the song that plays or was stopped. The radio has none.
- In the library it is beside every song, in an open case and under **SONGS**.
- Songs of a music server show only what the server has told.

## Name a recording

What the deck records itself has no title: a microphone clip is called after its date and time, a tape is just *Tape 07*. You never have to
name anything, but a **pencil** is there where you might want to:

- on each of the deck's own recordings in **History**. Tapping the rest of the line plays it, as always;
- in the **library**, on the page behind a recording's **i** (**NAME IT**), and at the top right of the case for the tape or mix itself;
- on the deck, for 12 seconds beside **SAVED**, if the recording has no real name.

It opens a page with a **name**, a **place** (for recordings) and a keyboard. Tap one of the suggestions, which begin with what you used
last, or type. Leaving the name empty keeps the old one.

- The name and place go into the file's own tags, so other players show the name too. The sound isn't touched and the file name stays, so playlists and
  History keep working. Recordings from a phone can be renamed the same way.
- The screens show the new name at once. The file follows when it isn't playing and the deck isn't recording; until then it waits in the workbench's list.
- A tape keeps its number: *Tape 07* becomes *Tape 07 Choir* on the card.
- Only files this deck made have a pencil, not music you copied to the card. The keyboard has English letters, digits and signs, no accents.
- The suggestions are in `TapeDeck/labels.txt`, one to a line (`name Rehearsal`, `place Kitchen`).

## Your own music

Copy MP3, `.m4a` (AAC or Apple Lossless), `.opus`, `.ogg` (Vorbis or Opus), `.flac` or `.wav` files into `TapeDeck/Library/` on the card, in any folders you like (up to
8 deep). The deck checks the card at every start, in the background, and reads only what's new, so the
first start after copying thousands of songs takes a while but you can already play what it has found.

- **Sorting** uses the files' tags; untagged files go by their folder names (`Artist/Album/`).
- **Covers** come from the file, `Song.jpg` for that song alone, or `cover.jpg` / `folder.jpg` beside it. Small copies are made once and kept on
  the card (`thumbs.bin`). PNG and progressive JPEG covers can't be shown on the deck: those tapes get
  a coloured label instead, and no large picture.
- **MP3** is decoded and re-encoded for the speaker, since Bluetooth speakers rarely take MP3 itself.
- **Size:** tested on a Mac with 20,000 songs, about 270 bytes of memory each.
- **Names** in other alphabets: the screen's font has only basic Latin letters, so *Björk* shows as *Bjork* and
  Japanese as `???`. Speakers still get the real names.

## History

The calendar button on the deck (or **HISTORY** in the library) opens a paper calendar and a diary of every song
played, recorded or added. Highlighter strokes show how long you listened each day; tap a day to read it, tap a song
to play on from there, or play the whole day again. It stays open while you do, and the song that plays is red.

- **Each line is one thing that happened:** something you heard, something you recorded (marked **REC**), or both. A radio song
  you tape is one line, and so is a phone's song you record with **MONITOR** on. The hours count only what you heard; recording
  a microphone never counts as listening.
- **New songs** get a blue **ADDED** tag and a blue dot on the calendar: those copied from a music server, and those a computer put
  on the card, which the deck finds when it next starts or with **Rebuild library**. A playlist or album is one line; tap it to play it. Its songs have the tag as well where you played them that day; tapping one goes on with its album instead of the day. **PLAY THIS DAY** leaves
  them out, since you haven't heard them yet. The first look at a card full of music isn't written down.
- **What plays now** is at the top of today's page, and so is a song heard nearby. It is written down when it is over, if it counts.
- A song counts once you've heard 30 seconds of it, or half of a shorter one.
- **Streamed music is written down too**, recorded or not. A music server's songs play again from here while the deck is connected to it.
  Radio songs can't, unless you recorded them: then the line plays the recording.
- **Music you hear nearby** can count, too, marked *Nearby* and never **ADDED**: see [What is playing here?](#what-is-playing-here)
- **It needs the clock.** Pick your **Time zone** in the settings and Wi-Fi sets it, or set it by hand under **Settings › Clock** or on the calendar. On the Waveshare board a
  CR927 coin cell keeps it through power-offs; the Korvo-1 has no clock chip and asks again after each one, unless it
  can get the time over [Wi-Fi](#wi-fi). Songs heard
  before you set the clock are kept, and those since the last power-on get their dates after all.
- **Turn it off** with **WRITING: ON/OFF**. To delete every entry, use **Settings › Erase all history**; it asks first.
- It's kept for life in plain text, one file a month (`TapeDeck/Sync/<this deck>/2026-12.tsv`; older entries are in `TapeDeck/History`), which any
  spreadsheet opens. Seven hours a day comes to about 6 MB a year. In a test with 80 years of that (3.5 million
  songs) a month still opened in 2 ms on a Mac.

## What is playing here?

| | |
|:---:|:---:|
| ![The stopped deck has recognized a song in the room: the cassette's label shows its title and cover, with a small microphone in place of the A, and the display says NEARBY and Heard nearby](docs/screens/nearby.png)<br>A song that is playing in the room, recognized | ![The lyrics of that song in place of the cassette, with the line that is being sung large and bright, while the deck itself is stopped](docs/screens/nearby-lyrics.png)<br>Its lyrics, in time with the room |

The deck recognizes songs of your own library by their sound: a record in the living room, a neighbor's radio. It needs no internet and no
service; the board itself does it, and so do the apps.

1. **Prints first.** The deck listens through each of your songs once, in the background, and keeps an *audio print*: which tones there are, twice a second, whatever
   the octave. It takes about 10 KB a song. **Settings › WORKBENCH** shows how far it is. Soundscapes get none, and of very long files only the first 30 minutes count.
2. Switch on **Settings › Count music I hear nearby**. From then on the deck listens with its own microphones while it is stopped and awake. Its sounds are off meanwhile.
3. When it knows the song, usually after 10 to 20 seconds, its name is on the display until it is over. It goes into the history marked *Nearby*, and counts like a song you
   played here if it was on for 30 seconds, or for half of a shorter one.

- **The cassette becomes that song's:** its name, its cover, and a microphone in place of the *A*. **PLAY** still goes on with your own tape, where you left it, and that one is back on the display when the song is over. To play the heard song, tap it in the history.
- **Its lyrics, in time with the room.** Once the deck knows where in the song the music is, usually together with the name or a little later, there is a **LYRICS** button beside *RADIO*, or **FIND LYRICS** if the song
  has no timed ones yet. The beginning is always missed, as the song has to be recognized first. **FIND ART** looks for a missing cover. Nothing has to play for any of it.
- **It never gives up.** As long as there is something to recognize, one search follows the other, and each begins with the 40 seconds before it. A fan, hiss, hum or a quiet room starts none.
- **Talking doesn't throw it off.** Once it knows the song it knows what has to come next, so it holds on through talk as loud as the music. A refrain that comes twice doesn't confuse it: it follows both
  places until only one still fits. If the talk drowns the music, it remembers the place for a minute and is back a second or two after the talking stops.
- **It would rather say nothing than something wrong.** A song has to be clearly ahead of all others. Remixes, edits and live versions are songs of their own. Of nearly the same recording twice, such as two
  transfers of one tape, it takes the one that fits better.
- **Made for large libraries:** small prints of 1 and 3 bytes a second pick the few songs whose whole prints are worth comparing. They are read from the card, so they take next to no memory. In a trial with
  50,000 songs that picked the right one in 97 of 100 clear clips after 17 seconds, and in all after 23; in noisy rooms in 84. How fast a real board is with that many is still to be measured.
- **It only knows what is in your library,** at the speed it was recorded. Music from a server has no prints unless its songs are on the card.
- Nothing the microphones hear is kept, only the tones of the last 40 seconds, in memory. Nothing leaves the deck.
- The same prints find **copies of one recording** on several albums. The **(i)** window of a song lists them, with album, format and size, and a tap opens one. See also [the workbench](#the-workbench).

## Sharing between your Tape Decks

Your Macs and iPhones with Tape Deck can form a **group** and keep the same history and tapes. Go to **Settings › Tape Deck group** and start one; the others
join with its code of 16 letters and digits, or by scanning the QR code beside it.

- **What is shared:** the history, how often each song was played, and the covers and lyrics one of them found. So a cover you look for on
  the phone is on the Mac as well.
- **Play each other's songs:** what only another one has is in the library too, on blue paper, and plays from there like any other song. It is streamed, not copied; only the last few songs are kept for a moment.
  The display then says **BORROWED TAPE**. While the device that has it isn't there the song stays in the library, faded, and is skipped. Such songs are also recognized when they [play in the room](#what-is-playing-here).
- **Only the group can play your songs,** and nobody from the internet. Turn off *Settings › Only my group can play my songs*, and other music players on your network that speak Subsonic can play them, too. Their address
  and login are then on the page *Settings › Tape Deck group*.
- **Tapes and mixes:** make, rename or delete one on any device, and the others follow. Songs that a device doesn't have stay on its tape, are skipped, and play as soon as they
  are there. If a tape was changed on two devices before they met, the later one stays, and the other is kept as *Road Trip (iPhone)*. Recorded tapes keep their number: the phone's *Tape 07* is
  *iPhone Tape 07* on the Mac. Deleting a song on one device doesn't take it off the others' tapes.
- **Nobody is forgotten:** each device keeps track of what every other one has. As soon as one comes near that lacks something, they sync. The group's page names who doesn't have the newest yet.
- **By itself:** they find each other on the same Wi-Fi and exchange what is new, at once or within a minute. Tape Deck has to be running on both. The phone's is
  there while it is open, or plays, records or listens in the background.
- **Without a server:** they talk only to each other, never over the internet. History, tapes, covers and lyrics are encrypted with a key made from the code. Whoever has the code can read along, so treat it
  like a password. It is kept on the device, not encrypted. The songs, the list of them and the prints they are recognized by need a login made from the code, but aren't encrypted: others on your network could read along.
- Every device writes only its own file, so nothing gets lost when two change something at once. A song that one of them plays and another hears nearby counts once.
- **From a music server, too:** if no device that has a song is there, the same song is played from your connected music server.
- **The music port is closed while you are alone:** with *Only my group can play my songs* on, other devices can reach the songs only while one of the group is there.
- **Boards** join with *PAIR WITH A QR CODE* on the board and *ADD A BOARD* in the app, which scans it. A board on a charger or with its screen lit can be asked over Bluetooth to turn its Wi-Fi on when you play one of its songs. Without a Wi-Fi
  around, a board can make its own for the others. **None of this has been tried on a real board yet.**

How it works, and what is planned: [docs/SYNC.md](docs/SYNC.md). What Tape Deck sends anywhere at all: [PRIVACY.md](PRIVACY.md).

## Internet radio

Press **RADIO** on the deck while nothing is playing. It needs [Wi-Fi](#wi-fi), a speaker as for any other music, and no account.
If Wi-Fi is off or no network is saved yet, RADIO opens the Wi-Fi page first. Once the deck is online that page closes and the stations are there.

- **BROWSE** asks the free directory at [radio-browser.info](https://www.radio-browser.info/). Pick a country (it remembers) and a state, or
  **SEARCH** for a name, a city or a kind of music. The search stays on, lit and with a cross that turns it off; picking another place turns it off too. It lists up to 120 stations, those listened to most first. Tap one to play it.
- **The dial** shows stations whose name says where they are on FM ("WNYC-FM 93.9"). The others are in the list only.
- **MY STATIONS** are those you add with the plus beside them, up to 100; the bin takes one out again. While the radio plays, **F.FWD** and **REW** go from one to the next. They are in
  `TapeDeck/stations.m3u`, which you can edit on a computer to add an address of your own.
- **REC** records the station while you listen, and the reels turn; while you only listen they stand still. **STOP** ends the recording, once more
  the radio. **PAUSE** pauses the recording but not the station. **SPLIT** starts a new file; the volume is in the amber window meanwhile.
- **What it records** is the station's own MP3 or AAC, unchanged, as `.mp3` or `.m4a`. With *splitting* on there is a file for each song the station
  announces, under `Library/<Artist>/<Station>/`. Stations announce songs a little early or late, so the cuts aren't exact.
  A title that lasts less than 20 seconds, such as a jingle, doesn't get a file of its own. The first song is marked as incomplete.
- **In each file's tags** are the station's name and the address it came from; they stay when you rename the recording.
- After a gap in the connection it tries again by itself, for up to ten minutes. A recording goes on in the same file.
- Stations that send MP3 or AAC (also AAC+, and its version 2 with stereo hidden in one channel) work. HLS streams (`.m3u8`), Ogg and FLAC don't, and the directory's answers leave them out.
- **Addresses in your own network** work only for stations you wrote into `stations.m3u` yourself. One from the directory can't send the deck to your router.
- https stations must prove who they are with a certificate, as in a web browser, but it isn't checked whether that has expired.
- The directory is told which station you play, because its order is made of that. It isn't told anything else about you.
- Not tried on a board yet, least of all with a Bluetooth speaker, which shares its antenna with the Wi-Fi.

## Music from your own server

If you keep your music on a [Subsonic](https://www.subsonic.org/pages/api.jsp)-compatible server, such as [Navidrome](https://www.navidrome.org/) on a Mac, or on a DLNA (UPnP) media server,
such as [MiniDLNA](https://sourceforge.net/projects/minidlna/) or the one built into many network drives, the deck can play from it over [Wi-Fi](#wi-fi), and copy albums, songs and playlists to its card. **RADIO › MUSIC SERVERS** lists the servers in your network; **Settings › Music server** is the same page.

- **CONNECT** and **DISCONNECT** are up to you. While connected the Wi-Fi stays on, and the server's songs stand in the library among those on the card. After DISCONNECT they're gone from it, and the Wi-Fi may
  go off. The deck always starts disconnected; the first time it asks a Subsonic server's name and password. DLNA has neither. One server at a time.
- **In the library** what comes from the server is on blue paper with a Wi-Fi sign: songs, albums, and its playlists under **TAPES**. An artist or genre with songs in both places keeps the usual paper and gets the sign.
  The button at the bottom left switches between card and server, only the server, and only the card. A song that is in both places is shown once, from the card.
- **Played like any other song:** artists, albums, search by letter, shuffle, mixes, up next, pausing and winding. MP3 comes as it is, everything else as an MP3 made by the server, without gaps
  between the songs if the network keeps up. A mix saved as a tape can have songs of the server in it: they play while it is connected. They can't be deleted, renamed or put through the workbench: copy them first.
- **Tapes keep them.** While the server isn't connected its songs on a tape are skipped, and they play again after CONNECT. The open tape says how many there are.
- **DOWNLOAD** on an open tape, a playlist of the server or one of its albums copies the server's songs to the card. The tape then has the copies in the same places, and plays them without the server.
  A song that can't be copied stays on it as the server's.
- **Deleted on the server:** such a song is skipped, too. **Workbench › CLEAN UP** asks the connected server for all of its songs, lists those on your tapes that it no longer has, and takes them off when you say so.
  It only looks at songs put on a tape from that server, and does nothing if the server didn't give its whole list. A song that only moved is found again by its artist and title.
- **Copying:** tap the connected server.
- **DLNA servers** are listed by themselves. They can't make MP3s for the deck: it plays their MP3s, and other files only if the server offers those as MP3. The rest can be copied, then they play.
- **Finding a Subsonic server:** those that announce themselves with Bonjour (Avahi on Linux) as `_subsonic._tcp` are listed by themselves. Navidrome doesn't do that, but a Mac can
  do it for it, for as long as this runs in the Terminal: `dns-sd -R "Navidrome" _subsonic._tcp local 4533`. On Linux it is `avahi-publish -s "Navidrome" _subsonic._tcp 4533`.
  (If the server is in a folder, add `path=/folder`.)
- **Or type it:** *Another address* takes what you would open in a browser, such as `macbook.local:4533`. A `.local` name goes on working when the computer gets another number.
- **ALBUMS** has the server's own orders: newest, by artist, by title, most played, last played, starred, random. From a DLNA server only by artist, by title and random. **PLAYLISTS** become tapes when they are copied. **SEARCH** asks the server.
  Tap an album for its songs. **COPY** gets one song, or all of it. You can go on listening, and leave the page.
- **It downloads the files as they are.** If the server doesn't allow that, it asks for the unchanged stream instead. Only what the deck can't play (Apple Lossless, WMA, Ogg Vorbis)
  is fetched as an MP3 made by the server.
- They go to `Library/<Artist>/<Album>/` with the album's cover, and are then songs like any others. What is there already isn't copied again.
- **Settings › Keep the server songs I play** (off at first) copies every song you listen to for 30 seconds, while it plays. If the Wi-Fi is
  too slow for both, the music goes first and the copy waits.
- It waits while you record, and makes way when the music is about to stutter. After a break in the connection it goes on where it was. Songs still waiting are forgotten when you switch the deck off.
- **The login** is kept in the deck's flash, not encrypted, as the Wi-Fi passwords are. The password itself is never sent, only a checksum of it. With a plain `http` address others on your network
  could still read along and use that checksum, so a separate user on the server is a good idea.
- The page for copying lists up to 3,000 albums, and 500 songs in one; SEARCH finds the rest. The library takes all of the server's songs, as far as the memory goes.
- Not tried on a board yet.

## When the card is full

A recording ends by itself while there is still room to finish its files properly, with 32 MB left. REC comes back up with a clunk, and the deck says that the
card is full until you press a key. It says so beforehand too, when less than 10 minutes are left. Pressing REC on a full card does the same: it comes right back up.
PLAY still works. If the card fails in the middle of a recording, the deck says that, and what was written is repaired at the next start.

## Wi-Fi

**Settings › Wi-Fi**, off until you switch it on. Pick a network and type its password (**SHOW** lets you read it).
A network is saved once joining it has worked. The deck remembers 16 and joins the strongest one in range; **FORGET** removes one.
The tuning dial shows each network at its real frequency, up to 12 of them, and the list below has them all. It keeps scanning for as long as the page is open: the
needle sweeps, and stops at the one being joined. Once that is connected, you're back where you came from.

- **It connects only when something needs it.** That's the radio while it plays, a music server while it is connected or copied from, the clock for a few seconds once a day, and the radio's, the music server's and the Wi-Fi's
  own pages while they're in use. The rest of the time the radio is off, so it hardly matters to the battery.
- **The clock:** pick your time zone under **Settings › Time zone**. From then on the internet (`pool.ntp.org`) sets the clock and keeps it right, and
  daylight saving time begins and ends by itself, also while the deck is off. The rules are part of the firmware: if a country changes them, that takes an update.
  Without a zone, set the clock once by hand, to within 7 minutes; the deck works out how far you are from Greenwich, but daylight saving is then up to you.
- WPA2, WPA3 and open networks work, on 2.4 GHz. Old ones (WEP, the first WPA) and company networks with a user name don't, nor do
  hotel networks that want you to sign in on a web page. Passwords have 8 to 63 characters, any on a US keyboard.
- Passwords are kept in the deck's flash, not on the card, and aren't encrypted: whoever has the board and a cable can read them.
- Not tried on a board yet, nor how well it gets along with Bluetooth: the two share one antenna.

## Settings

Tap the gear on the deck's top bar: splitting rules, shuffle /
repeat, deck sounds, the REC lamp on the board LED, the clock and **Time zone**, Wi-Fi, **Music server**, **Phones and speakers** (who may connect), the **Workbench**,
**Erase all history**, and **Rebuild library** to check the card again without restarting.

## Soundscapes

A `.scape` file is a few lines of text that the deck turns into the sound of the sea, of rain or of a brook while it plays, for as long as you ask. It goes into the library like
any song, plays, winds and mixes with others, and gets a cover painted from its own settings: the hour, moon, tide, waves and wind, what the rain falls on, or how the brook runs.

To make one, open the library, tap the button at the top that says what it is sorted by, and pick **NEW SOUNDSCAPE**: a scene to begin with (waves, a stormy sea, a brook, a little waterfall,
light or steady rain, a tin roof, a thunderstorm), sliders for what is in it, and a length from 5 minutes to 49 days. **SAVE & PLAY** starts it at once. **FOLLOW THE TIDE** lets
the sea at Stinson Beach decide, from the moment it plays. Or write the file yourself:

```
scene  = surf
title  = Stinson at high tide
length = 45 min
time   = 2025-10-03 09:20
size   = 0.4 > 0.9
```

For every scene:

- **length:** `90 s`, `45 min`, `8 h` or `7 days`, at most 49 days. The file stays tiny: the sound is made while it plays.
- **seed:** a number makes the same waves or drops every time. **fade** is in seconds, **level** in dB.

`scene = surf`:

- **time:** the tide of that moment at Stinson Beach, California, and a typical breeze and swell for the hour. `now` is the moment it begins to play. Without it nothing follows the clock.
- **size, straight, foam, wind, far** (0 to 1; foam to 2) and **period** (seconds between waves), **rumble**, **highs**, **splash:** one value, or `from > to` over the whole length.

`scene = rain`, each likewise one value or `from > to`:

- **rain** (0 to 1): from a drizzle to a cloudburst. **changes** (0 to 1): how much it comes and goes by itself. **wind** (0 to 1): gusts.
- **leaves**, **ground**, **roof** (0 to 1): what it falls on, mixed as you like. The roof is sheet metal, and rings. **puddles** (0 to 1): how many drops plink in water. **drops** (0 to 2): how much one hears the near ones.
- **thunder** (0 to 1): none, to every 20 seconds or so. **distance** (0.3 to 20): km to the lightning. `distance = 12 > 1` is a storm on its way.
- **highs** (0 to 1). Here **time** is only for the cover.

`scene = brook`, likewise:

- **flow** (0 to 1): from a trickle to rushing. **deep** (0 to 1): thin water over gravel, with small high bubbles, to pools between boulders. **changes** (0 to 1): how much it swells and ebbs.
- **bubbles** (0 to 2): how much the single ones stand out. **gurgle** (0 to 1): air that is caught and breaks up into a cluster of them. **fall** (0 to 1): a small waterfall in it. **highs** (0 to 1).

## The deck on a Mac

Tape Deck as a Mac app has the same screens and the same code as on a board, with the mouse
as the finger. It needs some of the firmware's libraries: build the firmware once first, or get only those with
`python3 tools/libs/fetch.py`. Then:

```bash
sh mac/build.sh
```

That builds the app, signs it for this Mac, and starts it. It lands in `~/Library/Caches/tapedeck-mac/build`; from there it can go into the Dock.
It needs only the command line tools and no changed security settings: it runs in the App Sandbox, and macOS asks once for the
microphone and the local network, after a rebuild perhaps again. Of your files it sees only the folder you pick for the music, and the Music folder.

- **Window:** as large as the board's 4.3-inch display really is, on any screen that knows its own size. The dot at the top right is the board's LED.
- **The Mac's keyboard** types wherever the deck shows its own: Return is the key with the tick, Esc is CANCEL, Tab goes to the next field.
- **About:** *Settings › ABOUT* and the app's menu say what the app is, and show the licenses of the parts by others that are in it. The boards don't have that page.
- **Two fingers** on the trackpad scroll the lists, turn the rack of tapes and swipe the tape's case, as a finger would. The keys take no notice of them.
- **The window** has no title bar of its own: its buttons are above the deck's name, and it is dragged by the bar with the name.
- **Adding music:** drop songs or folders on the window. They are copied into the music folder, sorted into `ARTIST/ALBUM` by their tags, with lyrics (`.lrc`) and
  `cover.jpg` if a folder has them. Songs that are there already are left out, and nothing in the folder is replaced.
- **The music folder** takes the place of the SD card, with ordinary files, as in the iPhone app. At first it is *Tape Deck* in your Music folder, with 17 made-up songs in it; *Music › Choose the Music Folder…* takes any other.
  All music in it is in the library, whatever its folders are called, and what you add or take away in the Finder is noticed after a few seconds. Recordings go into it, and tapes into its folder `Tapes`. History, covers and the
  library's index stay in the app's private folder. A song you delete in Tape Deck is deleted from the folder, too, not put in the Trash. *Music › Show the Music Folder in the Finder* opens it.
- **A drive or card** works too, if macOS has it in the Finder: pick a folder on it. For the card of a board that is `TapeDeck/Library`. The app says so if the drive isn't there. The board's tapes and history aren't read from it.
- **The card file of older versions,** `Tape Deck Card.img`, isn't used any more, and isn't deleted. It is in `~/Library/Containers/local.tapedeck.mac/Data/Library/Application Support/Tape Deck`; a double click mounts it, and its songs are in `TapeDeck/Library`.
- **A card for a board** that you erase in Disk Utility needs *Master Boot Record* as the scheme and FAT32 or exFAT.
- **Mic mode:** macOS has a menu for it while the deck listens. Leave it on *Standard*: *Voice Isolation* takes music away. An app can't switch the menu off, but Tape Deck warns you if that one is chosen.
- **Sound** is the Mac's. The list of speakers has its outputs and the list of sources its inputs, by name. Until you pick one the deck uses what macOS does; a pick
  is for the deck only. VOL- and VOL+, or ⌘↓ and ⌘↑, set the volume of that output. The keyboard's own volume keys set that of the output macOS uses, which may be another one. An output that doesn't start within 5 seconds is given up, and the
  deck goes back to the Mac's.
- **Now Playing:** the Control Center and the lock screen show the song and its cover. Their buttons, the media keys on the keyboard and those on headphones play, pause and skip.
- **Live Activity:** with [Count music I hear nearby](#what-is-playing-here) on, a cassette near the clock in the menu bar shows that the deck listens. It turns into the cover of the song it hears, and the song's title is in the menu bar, too, as an item of its own: drag it with ⌘ held to where you want it. macOS may hide it when the menu bar is full. Clicked, the title opens today's page of the history. The cover, clicked, shows it larger, with a progress bar and the time left, as on the iPhone.
  Click that for today's page of the history. It is there from macOS 27.3, if the app was built with Xcode 27.3 or its command line tools; older ones leave it out. macOS lets an app begin one only while it is in front, and ends it after 8 hours: a click on Tape Deck's window brings it back. It goes when you quit the app.
- **Network:** the deck uses the Mac's own connection. There is no Wi-Fi to switch on in the settings, and the same goes for the iPhone. Radio, lyrics and music servers are the real ones. If the deck uses the
  network without having asked for it first, the app stops with an assertion: on the board that would be a bug.
- **Battery:** the sign in the corner shows the Mac's own level and whether it charges; a Mac without a battery has no sign. macOS decides when the Mac sleeps, not the deck.
- **Pictures:** *Music › Take a Picture* saves the deck's screen and shows it in the Finder.
- **Clock:** the Mac's, and at first its time zone, if the deck's list has it or one like it.
- **Bluetooth** speakers, AirPods and headsets are connected in macOS; both lists have a button that opens its Bluetooth settings, and then show them by name.
- **Not in it:** the deck's own Bluetooth, so no phone can play to it, and USB. AAC, Apple Lossless, MP3, Opus and Vorbis are done by the Mac's codecs, as Espressif's run only on its
  chips. Memory limits, speed and task priorities aren't the board's either.

`sh mac/build.sh store` leaves out what isn't meant for the App Store: recording internet radio, looking for lyrics online, keeping the server songs you play, and letting music players outside your group play your songs. `sh ios/build.sh store` does the same for the iPhone. **Neither app is in the store yet.**

`SAN=address sh mac/build.sh` and `SAN=thread sh mac/build.sh` build it with a sanitizer. `mac/click.py` works it by a script and takes pictures.

## The deck on an iPhone

![The deck on an iPhone held sideways: the cassette with a song's title and cover on its label, beside an amber display that says PLAYING, over a long level meter and wide keys](docs/screens/iphone-deck.png)

| | |
|:---:|:---:|
| ![The tape's case on an iPhone: the cover large, with the title, artist and album beside it in marker](docs/screens/iphone-cover.png)<br>The cover, a tap away | ![An album in the iPhone's library: its cover beside its four songs in two columns](docs/screens/iphone-album.png)<br>An album in the library |

<p align="center">
  <img src="docs/screens/iphone-lock.png" width="300" alt="An iPhone's lock screen: an album's cover, before it a cassette with the song's title and artist written on its label by hand, its reels turning, and iOS's player below"><br>
  On the lock screen, the reels turn while a song plays
</p>

*Taken in the simulator, an iPhone 16 Pro, but for the lock screen: that is a screenshot from a real iPhone, with the turning reels put in afterwards. The songs are the made-up ones that come with the app.*

The same code as an iPhone app, held sideways. The deck is as high as the phone's screen and uses the extra width of a long one: more room for the display, more lights
in the level meter, wider keys. It needs iOS 17, a Mac with Xcode, and the same libraries as the Mac app. **It is new,** but in daily use on a real iPhone: playing to Bluetooth headphones and speakers, their buttons, the lock screen and recording with the phone's microphone all work.

1. Open Xcode, then *Settings › Accounts*, and add your Apple account. A free one will do.
2. Plug in the iPhone, unlock it, and tap *Trust*. Switch on *Settings › Privacy & Security › Developer Mode* on the phone; it restarts.
3. Build it and put it on the phone:

   ```bash
   sh ios/build.sh
   ```

4. The first time, iOS wants to know that you trust yourself: *Settings › General › VPN & Device Management*.

With a free account the app opens for 7 days. The same command again gives it 7 more, and keeps the music, tapes and history that are in it. Deleting the app from the phone erases them.

The cable is only for the first time. After that the command finds the phone over Wi-Fi, if it is unlocked and on the same network as the Mac. For dragging music without the cable, switch on
*Show this iPhone when on Wi-Fi* once, on the phone's *General* page in the Finder.

- **Music in:** connect the phone, pick it in the Finder, open *Files* and drag a folder of songs onto *Tape Deck*. The Files app on the phone can do it too. The songs stay ordinary files where you put
  them; the deck finds them once all have arrived. The Finder replaces a folder of the same name, so give each one its own.
  *Error -3234* means that songs are only in the cloud (OneDrive, iCloud) and not on the Mac: download the folder first, or copy it on the phone from the cloud's folder in the Files app.
- **From other apps:** *Tape Deck* is in the share sheet and under *Open with* for MP3, M4A, FLAC, WAV, Opus and Ogg files. The song is copied to the folder *From Other Apps*, belongs to the
  library from then on, and is played, or only added while the deck records.
- **To other apps:** hold a finger on a song in an open case, in the search or in the list of the tape, and iOS's share sheet opens with its file.
- **Music out:** what you record is in the folder *Recordings*, to be dragged the other way. Copies of a music server's songs are in *From Servers*, tapes in *Tapes*.
- **Sound** goes where iOS sends it. *Other speakers* in the deck's list opens iOS's own. A call, or headphones pulled out, pauses the tape. Playing and recording go on when the app isn't in front.
- **Lock screen and Control Center** show the song and its cover, with play, pause and skip; the buttons on headphones do the same.
- **What is playing here?** With [Count music I hear nearby](#what-is-playing-here) on, the app goes on listening with the screen locked or another app in front. That takes battery. A **Live Activity** on the
  lock screen and in the Dynamic Island shows that it listens, and the song it hears with its cover, a progress bar and the time left; between songs it stays, as *Listening for music*. Tap it for today's page of the history. iOS lets an app begin one only while it is open, and ends it
  after 8 hours: opening Tape Deck brings it back. Music that another app plays aloud on the phone may be recognized, too.
  While another of your devices plays songs from the phone, it has a small icon for that, too.
- **In the car:** CarPlay's *Now Playing* shows the song, with play, pause and skip. To start the music without touching the phone, say to Siri *Start Tape Deck*, which goes on with what you
  heard last, or *Find music in Tape Deck*; Siri asks what, and an artist, an album, a tape or a song will do. The deck needn't be open. Both are in the Shortcuts app too, so that an automation can start the music when CarPlay connects.
  A screen of its own in CarPlay needs Apple's leave.
  With iOS 26 the lock screen's large picture is the cover with the cassette before it, its reels turning: a loop of 4 seconds that iOS plays by itself. While paused they stand still. The deck's own screen is off while the app isn't in front.
- **Music servers:** give a DLNA server's address by hand. To find one by itself an app needs a permission from Apple that free accounts don't get.
- **Not in it:** the deck's Bluetooth and USB, SD cards and drives. It can't record other apps; iOS doesn't let it.

`sh ios/build.sh sim` puts it into the simulator that is running. It is silent there unless `TD_LOUD=1` is set for the app.

## Host tests

GitHub runs all the tests below after each push to `main`, and builds both apps, each also as for the App Store: [apps.yml](.github/workflows/apps.yml).
It only checks; it signs and publishes nothing. `sh ios/build.sh check` builds the iPhone app like that here, without an Apple account.

The `.m4a`, `.mp3`, `.opus`, `.wav` and `.flac` writers (with crash recovery), the readers the player uses (tags, cover,
frames, seek), MP3 tags and seeking, the library index (up to 20,000 songs), playlists, the listening history, the resampler, the cover-art XML and JPEG
parsers, file naming and renaming finished recordings (with the power cut at thousands of points) are plain C. The USB and headset microphone code runs there too, against a pretend USB host and headset, the Wi-Fi's decisions against a pretend network, the internet radio against pretend stations that break off, refuse and come back, and who gets in over Bluetooth against pretend phones and speakers. The recorder is also tested with a card that fills up and one that fails while it is written. They're tested on the Mac against Apple's own encoders and decoders
(`afconvert`, `afinfo`). The MP3 and 20,000-song tests need `lame` and the FLAC exchange with the reference program needs `flac` (`brew install lame flac`); they are skipped without them:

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

`WIDE=904 test/ui/run.sh` runs them on a longer screen, as in the iPhone app.

The exFAT driver has its own test, against disk images of 64 GB and 2 TB, formatted and checked by macOS:

```bash
test/host/exfat.sh
```

Six tasks on one card at once, on that driver:

```bash
test/host/fatfs_tasks.sh
```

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
| `src/rec` | Recorder: ring buffer + task, `m4a_writer` (MP4 + iTunes tags + journal), `ogg_opus_writer`, `wav_file`, `flac_file` (our own FLAC writer and reader), `mp3_writer` (tags around a station's own frames), `resample` (any rate to any other, 8–192 kHz), `rec_files` (naming, playlists), `tag_edit` (another name and place in a finished file) |
| `mac` | The deck as a Mac app: `chip` (FreeRTOS and ESP-IDF on threads), `net`, `card` and `folder` (a folder of the Mac as the SD card), `sound`, `devices` (the Mac's inputs, outputs and volume), `codecs`, `board`, `main.m` (window and menus), `drop.m` (songs from the Mac), `remote.m` (Now Playing and media keys), `nearby` (what the Live Activity's extension needs; its code is in `ios`), `icon.m` (draws the icon) |
| `ios` | The deck as an iPhone app, with most of `mac` in it: `card` (the phone's own files as the card), `files.m` (notices new songs), `devices.m` (sound), `share.m` (songs from and to other apps), `tape.m` (the moving cover on the lock screen), `nearby.m` and `nearby` (the Live Activity: what is playing here; in the Mac app, too), `voice.m` (Siri and Shortcuts), `main.m` (screen and touch), `lib.sh` (compiles it all for the small Xcode project), `build.sh` |
| `test/host` | Host tests for the portable recorder code (`run.sh`) and the exFAT driver (`exfat.sh`) |
| `src/play` | `media_read` (.m4a/.opus/.ogg/.mp3/.flac/.wav demux + tags + cover), `mp3_file`, `player` (queue, AAC passthrough or decode → resample → SBC/AAC, pacing, gapless) |
| `src/lib` | `library` (index, background scan, shelves by artist / album / genre / song / plays / origin, shuffle), `song_id` and `device` (which song a file is, and which deck this is), `print` (what a song sounds like in 18 bytes per half second, and finding a clip from the room among all of them), `prints` (the file of them), `rough` and `roughs` (rough ones, which pick the songs worth comparing), `playlist` (.m3u8), `history` (what was played and recorded), `flow` (tables on the card, and questions put to them as a graph of small steps), `extras` (covers and lyrics from and for other devices), `plays` (how often each song was played, kept that way), `prints` (the file with the prints of all songs), `disk_use` (how busy the card is), `cover`, `thumbs` (cover thumbnails), `artwork` (the cover of the song that plays, large and small), `stripes` (the label's colours, from the cover), `bigfile` (files over 2 GB), `labels` (names and places used lately) |
| `src/radio` | Internet radio: `air` (takes a station's answer apart), `fetch` (http and https), `radio` (the tuner: keeps ahead, tries again), `stations` (the saved list, the directory's answers), `directory` (asks it), `words` (fetches timed lyrics) |
| `src/net` | Wi-Fi: `net_hold` (who needs it), `net_brain` (which network, when to try again), `net_wifi` (the radio), `net_clock` (the time from the internet), `group` and `share` (what the devices of a group tell each other) with `seal` (its encryption), `mdns_ask` (who in the house announces something, and where a `.local` name is), `mdns_say` and `group_find` (how a board announces itself), `wake` and `near.h` (waking a board over Bluetooth), `knows` (which device has what), `reach` (who needs the group's others) and `unsent` (when to sync by itself) |
| `src/server` | Music from a server: `subsonic` and `dlna` (what each kind is asked and answers), `server` (connecting, its songs for the library, the lists, and copying to the card). `radio/radio.c` streams the songs |
| `src/work` | The workbench: `jobs` (the list and the task that works through it), `render` (convert, effects, speech filter), `printer` (prints, and which songs are copies). It deletes songs and tapes, too. Duplicates are found by `library` |
| `src/dsp` | `surf`, `rain`, `brook`, `scape` (the sea, the rain, a brook, and the files that ask for them), `synth` (what they share), `scape_cover`, `chan_mix` (any number of channels to any other), `in_strip` (gain, meter and choice of inputs), `drift` (between two clocks), `effects` (equalizer, compressor, reverb), `pcm_conv` (sample formats and rates), `tones` (which tones are in a sound, for `lib/print`) |
| `src/ui` | LVGL screens: deck (VU meter, lyrics, this tape), workbench, inputs, browse (tape carousel, mixes, tuning dial), history (calendar and diary), name (names, places and the keyboard), radio, music server, Wi-Fi, settings, the cassette widget and the tape's case |
| `src/audio` | `vu` (level meter, side-decoding AAC), `mic`, `usb_client` (the USB port, shared), `usb_mic` and `usb_spk` (USB microphone and speaker drivers, with `usb_audio` and `usb_pcm`), `hfp_pcm` (headset call audio), `monitor` (hearing the recording), `spk_out` and `voice_mix` (the board's speaker, karaoke voice), `denoise` (noise reduction for speech), `ear` (which song plays in the room), `deck_sounds` (synthesized key clunks, whirr, auto-stop) |
| `tools/fatfs_patch` | Generates `components/fatfs` (git-ignored): ESP-IDF's FAT driver with exFAT switched on |
| `tools/bt_patch` | Generates `components/bt` (git-ignored): Bluedroid + AVRCP Target track info and cover-art server |
| `design/project` | Source of the UI mockup canvas (800×480 screens) |
| `docs/FEATURES.md` | Full feature specification |
| `docs/LIBRARIES.md` | The technologies in Tape Deck, and what it takes to make each a library of its own |
| `docs/comparison.html` | Source of the checklist at the top; `sh docs/comparison.sh` makes the picture, with Chrome |
| `docs/screens/` | The pictures above, taken with `mac/click.py` and the screen tests. The one that moves is made by `test/ui/film.sh` |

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
| [LVGL](https://lvgl.io) | User interface | MIT |
| [ESP32-S31-Korvo-1 BSP](https://components.espressif.com/components/espressif/esp32_s31_korvo_1), [esp_codec_dev](https://components.espressif.com/components/espressif/esp_codec_dev) | Display, touch, SD, buttons, LED, audio codec | Apache-2.0 |
| [esp_lcd_touch_gt911](https://components.espressif.com/components/espressif/esp_lcd_touch_gt911) | Touch on the Waveshare board | Apache-2.0 |
| [waveshare_boards](https://github.com/waveshareteam/waveshare_boards) | Pin map and LCD timings for the Waveshare board (not a dependency) | Apache-2.0 |

None of these are stored in this repository. The ESP-IDF component manager downloads them at
build time (versions are pinned in `dependencies.lock`), and each keeps its own license.
