# Tape Deck: the manual

How to use the deck, on a board or as the Mac and iPhone app. What it is, the hardware and how to build and flash it are in the [README](../README.md);
how it works inside is in [FEATURES.md](FEATURES.md) and [SYNC.md](SYNC.md).

This is about the full version. The App Store app and the firmware of the Function-CoreBoard-1 do less: [what each of them does](../README.md#two-versions). The boards with a touch screen
haven't been tried yet; the steps here are tried in the full Mac and iPhone apps, which run the same code.

| | |
|---|---|
| **Recording** | [Try recording](#try-recording) · [Record with the microphones](#record-with-the-microphones) |
| **Playing** | [Try playing](#try-playing) · [Lyrics and karaoke](#lyrics-and-karaoke) · [Your own music](#your-own-music) · [Soundscapes](#soundscapes) |
| **The library** | [What a song is](#what-a-song-is) · [Name a recording](#name-a-recording) · [History](#history) · [The workbench](#the-workbench) |
| **Listening and sharing** | [What is playing here?](#what-is-playing-here) · [Sharing between your Tape Decks](#sharing-between-your-tape-decks) |
| **From the network** | [Internet radio](#internet-radio) · [Music from your own server](#music-from-your-own-server) · [Wi-Fi](#wi-fi) |
| **The deck itself** | [Settings](#settings) · [When the card is full](#when-the-card-is-full) · [Buttons and battery on the Waveshare board](#buttons-and-battery-on-the-waveshare-board) |
| **The apps** | [The deck on a Mac](#the-deck-on-a-mac) · [The deck on an iPhone](#the-deck-on-an-iphone) |

## Finding your way

The deck is held **upright**, and starts on the [library](#the-library-screen): that is where you find and play music. Its button with the **cassette** opens the deck, and **LIBRARY** on the deck goes back.

- **The deck** records and plays, and has the lists of sources and speakers, the **RADIO**, **NEW SOUNDSCAPE**, the lyrics and the level meter.
- **The calendar** at the top of the deck is the [history](#history), and **the gear** the [settings](#settings).

## Try recording

1. Insert a microSD card, **exFAT** or **FAT32**. Cards up to 2 TB work as they come from the shop. If you format
   one on a computer, choose the *Master Boot Record* (MBR) scheme: the deck can't read cards partitioned as GPT, which
   macOS calls *GUID Partition Map*. Formatting erases the card. SDUC cards, those over 2 TB, don't work.
2. Press **SET** (or **REC** on the screen). The deck shows *READY*. The first time it also appears on your phone as **Tape Deck**.
   Pick it there, and tap **ALLOW** on the deck.
3. Play music. Recording starts by itself when audio arrives. That phone connects by itself from now on.
   For another one, press REC and tap **PAIR A NEW PHONE**: for two minutes phones can see the deck. In the list that comes up from what plays,
   the **+** beside **Record from Bluetooth** does the same, also while a phone is connected: that one is disconnected.
4. **PAUSE** pauses and resumes; **PLAY** ends the recording and plays, as STOP and then PLAY would. Long-press **SET** (or **SPLIT** on screen) to cut a track by hand.
   Long-press **PLAY** (or **STOP**) to finish.

The keys on the screen carry symbols only, in three sizes: ● REC and ⏸ PAUSE, then ⏮ REW, a wide ▶ PLAY and ⏭ F.FWD, then ■ ⏏ STOP/EJECT, and repeat and shuffle at the right. PLAY starts and resumes; it does nothing while a song plays, PAUSE is for that. A board's one button does both. They spring back, and their lights
show what the deck is doing: red for REC, green for PLAY, amber for PAUSE. PAUSE lights up together with the key it pauses, and REC and PLAY together only while you record the radio. REC blinks while it waits for the music, also when a phone that is being recorded is paused, PLAY
while the speaker or the station isn't there yet, and ⏮ and ⏭ blink once for each skip. With a microphone, PAUSE is lit after REC: it starts the tape. On a stopped deck, ■ ⏏ ejects: it opens the library.

**Tap ⏮ or ⏭ to skip, hold them to wind.** Songs on the card are heard while they wind, forwards or backwards: quieter, an octave up, and
at 4 times the speed. Let go, and it plays on from there. Rewind and fast-forward on a
Bluetooth speaker do the same. Songs on a music server, the radio and a phone being recorded can't be wound, so holding does nothing there.

**The top bar has two lists.** The left one is what REC records; it can't be changed while a tape
is recorded. The right one is where PLAY plays.

- **Wait for Bluetooth** (a phone, or anything else that plays over it; connect it or pair it after REC) → `NN Title.m4a`: its AAC kept bit-for-bit. A phone that only sends SBC is recorded to `NN Title.opus`
  instead (the deck tells you, and the list then offers its bitrate). Otherwise there is nothing to set.
- **Microphones**, **USB microphone**, or your **Bluetooth headset**, by its name once you have connected one: pick one, and the same list shows **VOICE MODE**, OPUS, FLAC or WAV ([Record with the microphones](#record-with-the-microphones)), and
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

Files land in `/TapeDeck/Library/Recorded/<Artist>/<Album>/` with `cover.jpg` (the small cover that the
phone sends, 200 px), and each session adds a playlist at `/TapeDeck/Tapes/Tape NN.m3u8`. On Android, Developer
options → Bluetooth audio codec picks AAC or SBC.

A song from a phone gets the first number that no recorded song of its album has, from 1 on: `01 Title`, `02 Title`. A song that is skipped
takes no number, and a gap, after one was deleted, is filled by the next song. The number the phone sends isn't used: it is the place in
its playlist.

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
`Library/Recorded/Microphones/Tape NN/`. Without the clock set they are called *Track NN*. Clips under a second are dropped.
The speaker amplifier is off meanwhile, so it doesn't end up on the tape.

### USB microphones

Plug it in, and the deck shows its name and offers **USB MIC**. Levels, tape keys, voice mode and files work as
above; the **LEVELS** fader runs from −6 to +27 dB. The deck uses 48 kHz where the microphone offers it and
otherwise converts. **MONITOR** lets you hear it. For microphones it works only over USB: use headphones, or it may howl. The **−** and **+**
beside it set how loud you hear it. Pulling the microphone out stops the tape and keeps what was recorded.

### Audio interfaces: gains and inputs

With a USB microphone or interface that has several inputs, **LEVELS** opens **INPUTS**, with a row for each input, eight at a time; the **1-8** button at the top goes to the next ones:

- **REC** in a row picks what goes on the tape. The meters run for all of them, so you can see which input is which.
- The **fader** sets the gain, −20 to +50 dB. The device's own gain is used where it has one (*on device*); the deck does the rest. Tap the figure at the right
  for 0 dB; the line across the fader marks it. The red lamp means the sound is being clipped.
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

1. Record a few songs first (above), or copy your own music onto the card ([Your own music](#your-own-music)).
2. Press **PLAY**: it goes on where you stopped, with the same tape or mix, or tunes in again if the radio was on last. That holds after a restart too.
   It plays on the deck's own speaker. For a Bluetooth speaker, tap the list at the top right of the
   deck, then **FIND ANOTHER**. Put the speaker in pairing mode and tap it on the dial. From then on PLAY calls it by itself, and it is in the list.
   Speakers are picked on the deck only. To choose a song, press **LIBRARY**, tap the cassette, or press **STOP/EJECT** on a stopped deck.
3. Tap a song in the library and it plays, and the list goes on after it. The library stays open, so you can try another. [More about it](#the-library-screen).
4. To delete a song, play it, tap the **i** on the deck, and then **DELETE**. The deck asks first, and says how many tapes the song is on. It leaves the library at once and the card when it isn't playing and nothing is being recorded. Until then,
   CANCEL in the workbench brings it back; afterwards nothing does.
5. The deck's display shows what plays **NEXT**. Tap it for the whole tape and tap a song to jump to it. A song you picked from an album keeps its place there: those before it stand above it, and it plays on to the album's end.
   Shuffle starts with songs you have never played, then those you haven't heard for longest. It goes by
   **History**, so what you play with History off, or erase, counts as never played.
   The key with the two circling arrows is **repeat**: press it for the whole tape, again for this one song (a **1** beside the arrows), and again for off. Its green light is on while something repeats.
6. Tap the photo on the cassette, or its empty place, to hold up the tape's **case**, with the cover large and how far the song is. It opens for whatever is on, also the radio or a recording. Swipe left or right for the next or previous song,
   and up or down for the volume; a large sign shows which way it went, or how loud it is while you swipe. Tap the reels at the bottom left to pause, and anywhere else to go back to the deck.
   With the tape stopped the case opens too: it stays on its song, and the reels play it.
   The label's two stripes take their colours from the cover, too; songs without one keep the red and orange.
7. The speaker (or car) should show title, artist, album, time and the cover. That needs the
   patched Bluetooth stack, which the build generates into `components/bt` (see
   docs/FEATURES.md §6.6); if `components/bt` is missing, run a build once.

**Volume:** VOL−/VOL+ set how loud you hear it, and the deck remembers that for each speaker. Turn a Bluetooth speaker up with its own
buttons and the deck follows. Some take no volume commands; then the deck tells you to use the speaker's buttons.

**No speaker with you?** Pick **This device**, first in the speaker list, to play on the board's own speaker.

**External speakers:** a Function-CoreBoard-1 with an MA12070P amplifier, and the firmware made for it, can play on a pair of them. Tap what plays and pick **Internal Speaker**
(mono), **External Speakers** (stereo) or Bluetooth. The deck remembers it, and how loud each one was. If the amplifier has no power, the internal speaker plays and the list says
*no answer*. How to connect it: *An amplifier on the header* in `docs/BRINGUP.md`.

**USB speakers**, headsets, sound cards and audio interfaces (USB Audio Class 1.0 or 2.0) work too. Plug one in and it's in
the list by name. Music goes there from then on, unless a song is already playing somewhere else. There's nothing to set for the channels:

- **VOL** turns the device's own volume control if it has one, and does the rest itself.
- Surround files (WAV, FLAC, or Opus with a surround layout) play with every channel in its place on a speaker set that has it, and are mixed down
  for smaller sets, stereo, mono and Bluetooth. A mix is only turned down where it would clip.
- Stereo stays on the front pair of a surround set.
- Recordings whose channels aren't tied to speakers, such as those from an 8-input interface, go one to one to an output with
  as many channels and no speaker layout of its own, and otherwise alternate left and right.
- **AAC and Apple Lossless (`.m4a`) and Ogg Vorbis with more than two channels can't be played**. The deck skips the song and says so.
- USB hubs aren't supported. On the Waveshare the device needs the same cable as a USB microphone.

## The library screen

This is the screen the deck starts on; **DECK**, with the cassette, leaves it, and **LIBRARY** on the deck comes back. Here you look for *sad*, *bells* or *a woman's voice* as well as for names.

What songs sound like is found out by the apps: a Mac or an iPhone listens to each song once, and passes on what it heard to the other decks of the [group](#sharing-between-your-tape-decks). A board alone can't, so without an app in its group it only searches by names, genre, format and plays.

| | |
|:---:|:---:|
| ![The library screen, upright: Sad is chosen, the songs that fit are listed, and under the i of the one that plays are its parts as boxes A, B and A'](screens/search.png)<br>Sad songs, and the parts of the one that plays | ![The same by artist and album: Crew 06 is open and shows its two albums](screens/search-headings.png)<br>The same by artist, then album |

- **Songs** is always the first header. Without a filter it stands for all your songs, and says how many hours they play; with filters under it, for the songs that fit. Its play key plays those, and a tap on it opens or closes what is under it. **FILTER**, then **Everything**, goes back to that.
- **FILTER** lists the filters there are; the one you tap puts a header over the list, and the list is divided by it: *Moods*, *Artists*, *Decades*. Such a header has a funnel and a line under it; the albums, artists and so on in the list stand in boxes. Tap the header to choose which one you want: *Sad*. *Path* and *Track* ask for the words at once. **BACK** there returns to the list of filters, to pick another. There are *Album, Artist, Decade, Duplicate, Format, Genre, Instrument, Mood, Newest first, Order by plays, Path, Release year, Sound, Sound group, Style, Tempo, Track* (words of a title: the tracks that have them are listed while you type, with their artist; tap one, or the first row for all of them; *Path* is any piece of a folder's or file's name, so "compilations" finds all that is in such a folder. While you type, the folders and files that have it are listed: tap one, or the first row for all of them. A **/** at the end means a folder of exactly that name, and lists what is in it) or *Voice*. Several of them have to fit all at once. To change one, tap it. An artist or album is written there already, and has a check mark among the names that match; the **✕** in the field empties it. **AND ANOTHER** adds a second of the kind, and both have to fit (not for what a file has only one of, like its release year); with **OR ANOTHER** either is enough. If there are several, each has a **✕** of its own there.
- **More than one that divides:** add *Artist*, then *Album*, and the albums stand in the artists. To change the order, keep a finger on a header until it lights up, and drag it. Albums and tracks always stay below whatever goes by sound or genre. Songs whose files name no album are under *No album*, last. A heading says *8 of 17 songs* if only some of an album fit. **Duplicate** shows only songs you have more than once: open one, and each of its files is there with its format and folder. If no song is there twice, it says so. Tape Deck deletes none of them. **+/-** at the top opens all of it one step deeper with each tap, down to the songs, and then closes it again.
- **GROUP BY** there goes back a step: *Sad* becomes *Moods*, and the list is divided by mood. **REMOVE** takes the header away. It is under the **i**, too, with a funnel; or swipe the header out of the list to either side: once it is pale, let go. The **bent arrow** brings it back.
- **A song of several artists** (*A feat. B*, *A vs B*, *A & B*) is found under each of them, and its **i** has a button for each. *A & B* and *A, B* are taken apart only if one of them has other songs of their own, so *Simon & Garfunkel* stay together. Whoever a title names, *(feat. C)* or *(D Remix)*, gets a button too, and so does everybody on an album in its **i**. So does whose song it is, where a compilation has that in the title: *E _ Song*, and *E - Song*, *E / Song* or *Song - E* if *E* is an artist you have. A mix that has a name of its own, like *(Sunset Mix)*, can look like a person.
- **The finer kinds** are headings in the broad one: open *Percussion* and there are *Bells | Percussion* and the others, and *Other* for the rest of it. A kind without finer ones opens to its songs, or to what the next header divides by.
- **What is heard** (moods, styles, instruments, decades and the like) is found for each part of a song by itself, never for an average of it. A part that is clearly so is enough to bring the song in; if it is only just so, more of the song has to be. That is how a song with a ballad, an opera and a rock ending is under *Rock*, too. Tempo and *No Voice* are about at least half of the song. The **sound groups** are what a large library falls into by its sound alone, the largest first.
- **Newest first** puts the songs that came last first; the songs of an album stay in its order. Songs that were there before Tape Deck first looked have no date and come after those.
- **Order by plays** puts what you have played most first.
- **Tap a heading**, one of those in the list under the headers, to open it and again to close it. An album you filter by has both: the header at the top is the filter, and under it is a heading for the album, or for each one whose name has the words you typed; inside the decades, moods and so on, if the list is divided by those. A heading opens to what the next header divides by, or to the songs. An album says *3 of 10 songs* if only some of it fits; other headings have no counts. **Tap a song** to play it.
- **The round play key** before a song plays it as well, and its list goes on after it. The one on **an album** plays all of it, in its order and with the gray songs that don't fit; if it has any, the key is half orange and half gray. The one on the header **Albums** plays all the albums in the list like that. The one on **anything else**, such as a decade, a mood, an artist or another header at the top, is orange, plays only the songs that fit and skips the gray ones. A heading is like a filter: a song you start in *80s Pop & Grooves* is followed by the rest of its album and then by what else fits there, not by the other groups. An album is under every decade that some of its songs fit. While it plays, the list goes along, always if you started it here. A song can be under several headings: it is followed in the one you started it in. With other filters than those it was started with, the **arrow** at the top is gray and nothing is followed. Nothing is opened for that: the background of what plays is lit, the song and, if its **i** is open, the part of it, else the closed heading that it is under; move the song that plays out of view and it stays where you put it, until you tap the **arrow** at the top. The parts of the song that plays, if its **i** is open, go along sideways.
- **Orange** names fit what you look for. A pale song is on another deck that isn't here now; the player skips it, also when that deck leaves while the music plays. Only when you tap such a song's own play key does the player try to get it. The song that plays has a bright orange outline, and a brown background as far as it has played, and so has the part of it that plays. The arrow at the top opens the headings down to each song as it begins. If you close one, it shows that instead until the next song.
- A title or an artist that is too long for the bar at the bottom goes by slowly.
- **Lyrics:** if the song that plays has some ([Lyrics](#lyrics-and-karaoke)), a speech bubble is in the bar at the bottom, beside its name. It opens them in a panel between the list and the player. The list gets shorter, keeps the song that plays in view and can be used as always. For a song without lyrics the panel goes away, and comes back with the next one that has some, until you close it.
- The letter in the bar at the bottom, beside two circles, is the part that plays now: tap it for songs with a part that sounds like it. The iPhone and the Mac find the parts of the song that plays first, on battery too, but not in Low Power Mode or while they are hot; the others have their turn while the device is plugged in.
- **i** says what is heard in a song, an album or whatever the heading is. For a song it also says the year it came out, if its file does, the format of its file and how long it is, and it has its parts: A, B, then A' where A comes back changed. Tap a part to play from there. Each word is a filter, **SIMILAR** finds what sounds like it, and under a heading's **i**, **ONLY THIS** leaves out all the others. If you already look for an artist and tap another one, you are asked: **+** finds the songs of both, **Only** just those of the new one. It is the same with albums, genres, release years and formats.
- **Sync group** is there once the device is in a [group](#sharing-between-your-tape-decks): a heading for each of its devices, with the songs that are on it. A song that several have is under each of them. The sender before a name is crossed out while that device can't be reached. Pick one, and the list has only what is on it; **AND ANOTHER** then leaves what both have. The **(i)** of a song names the devices that have it, and a tap on one asks for that device's songs.
- **Release year** is what the songs' files say, so on a collection it can be the year of that. Songs without one are under *Other*. **Decade** is something else: whether a song sounds like what was in the charts then, whatever year it is from. A library from before there were release years gets them once, while Tape Deck looks through all the files.
- **SAVE** keeps a search, and how far you opened it with **+/-**. It is then in the list under **SAVED**, on all decks of the group; the **✕** there deletes it. Each filter has the icon of its kind there, as on its header; one that only divides the list has the name of its headings, such as **Decades**. The **bent arrow** at the top has the last 24 searches, as you left them. They and the search you are in are still there after a restart, on this deck only.

## Lyrics and karaoke

Put a `.lrc` file with the same name next to a song (`Song.mp3`, `Song.lrc`), and **LYRICS** lights up on the deck while it
plays. Lyrics inside the song's own
tags (MP3, M4A, Opus, Ogg Vorbis, WMA, FLAC) work too; the `.lrc` file wins if there are both. With time stamps the deck shows the line being sung, and
the lines glide up as the song goes on; plain text scrolls by hand.

**FIND LYRICS** is there instead when a song has none, also with the tape stopped. It looks for timed ones on [LRCLIB](https://lrclib.net), a free collection that needs no
account, shows them at once and saves them as a `.lrc` file next to the song, so the next time they are there without Wi-Fi. On words without
time stamps the button is **FIND TIMED LYRICS**.

- It only asks when you tap, and tells LRCLIB the song's title, artist and length.
- Only words timed for a recording of the same length (within 3 seconds) are taken. If they are wrong all the same, delete the `.lrc` file on a computer.
- A `.lrc` file that is there already is never replaced: to get the words' times for it, delete it and look again.
- Many well-known songs are timed word by word: then each word of the large line lights up as it is sung. The others are timed line by line. An `.lrc` file
  of your own with a time before each word (`<01:23.45>`) does the same.
- Words for a song that is still on your music server are shown, but not saved.

The song's page behind the **i** in a circle ([What a song is](#what-a-song-is)) has **FIND LYRICS** and **FIND ART**, too, for what is missing.

**FIND ART**, also on the deck for a song without a cover, asks [MusicBrainz](https://musicbrainz.org) for the album and the [Cover Art Archive](https://coverartarchive.org) for its cover. Neither needs an account.

- If one album fits for certain, its cover is taken at once. If several could be it, their covers come up side by side: tap the right one, or **NONE OF THEM**.
- A song recorded from the radio has its station as the album, so the song itself is looked for, and its cover is saved for it alone, as `Song.jpg` beside `Song.m4a`.
- MusicBrainz is often too busy to answer. The deck keeps asking for up to a minute, then says so; try again later.
- It is saved as `cover.jpg` in the album's folder, for all its songs. In a folder with songs of several albums each song of that album and artist gets it as `Song.jpg` instead. A cover that is there already is never replaced.
- It only asks when you tap, and tells them the names of the album and the artist. It can take up to a minute.
- An album without a name can't get one this way, nor can songs on a music server.

**The VOCALS fader** turns the singer down, or off, so that you can sing it yourself. It is on the deck while the lyrics are shown:

- **In the Mac and iPhone apps** for every song with lyrics. The app takes the voice out of the music while it plays, with Apple's voice isolation. The first time it takes a moment to begin.
- **On a board** for songs with a karaoke copy. The copy may be on your music server, if the song comes from there too; the song then pauses for a moment when the fader first goes down. **Workbench › Effects › KARAOKE** in one of the apps makes one: *Title.karaoke.opus*, with music and voice apart in one file, about as large as an Opus file of the whole song.
  Copy it to the card, or have it on your music server.
- The fader stays where it is for the next songs with lyrics. Without the lyrics on the screen the whole song is heard.
- All the way up, a song sounds as it always did. All the way down, a trace of the voice stays, and instruments that sound like one may get quieter.
- **The karaoke copy is the same song,** not another one. The original isn't touched, and plays unless the fader is down. The copy only shows in the list of the
  song's files, on its **i** page; if the original isn't there, the copy takes its place everywhere. Its album is called *Album (Karaoke)*, for other music players. Those play it as a whole song, or in four channels.
- **From this Tape Deck to others:** music players that use it as a server see that album. The Tape Decks of your group, which play each other's songs, get the original; copy the karaoke file to them for the fader.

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
- **Karaoke** (a button on the Effects screen, only in the apps): a copy of the song with the voice apart, for the [VOCALS fader](#lyrics-and-karaoke).
- **Duplicates:** the same song recorded twice over Bluetooth. It lists recordings with the same artist and title and nearly the same
  length, and partial ones where a complete one exists, and suggests which to keep. Songs on different albums are listed but
  not ticked. Nothing is deleted until you confirm; playlists and the history then play the copy that stays.

With nothing on its list, the deck works out what each of your songs sounds like. **Copies of one recording,** on an album and a compilation for
example, then count as one song: their plays are added up and the best file plays. No file is changed or deleted, and every album stays complete.

The workbench needs the song's file. If the song that plays is on another device or a music server, **EFFECTS** says so at once and shows the songs that are on this
device, to pick another one. **CONVERT** lists only what is on this device, too.

## What a song is

An **i** in a circle opens a page about a song: album, track, genre, date, format, bit rate, sample rate, length, size, whether it has a cover and lyrics, and of which kind, and where
its file is. For the deck's own recordings also when it was recorded, from what, and the place. *None* means the file doesn't say.

- On the deck it is at the top right of the display, for the song that plays or was stopped. The radio has none.
- Its buttons are **NAME IT** for the deck's own recordings, **FIND ART**, **FIND LYRICS** and **DELETE**, as far as they apply. A song with several files has **FILE 1 OF 2** to look at the others.
- Songs of a music server show only what the server has told.

## Name a recording

What the deck records itself has no title: a microphone clip is called after its date and time, a tape is just *Tape 07*. You never have to
name anything, but a **pencil** is there where you might want to:

- on each of the deck's own recordings in **History**. Tapping the rest of the line plays it, as always;
- on the page behind a recording's **i** (**NAME IT**);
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

Copy MP3, `.m4a` (AAC or Apple Lossless), `.opus`, `.ogg` (Ogg Vorbis or Opus), `.wma`, `.flac`, `.wav` or `.aiff` files into `TapeDeck/Library/` on the card, in any folders you like (up to
8 deep). The deck checks the card at every start, in the background, and reads only what's new, so the
first start after copying thousands of songs takes a while but you can already play what it has found.

WMA files play if they are Windows Media Audio 1 or 2, as nearly all are. Songs with **copy protection**, from the music shops of the 2000s, can't be played: the deck says so and
goes on to the next one. Nor can WMA Pro, WMA Lossless and WMA Voice.

- **Sorting** uses the files' tags. What they don't say comes from the path, and the files aren't changed:
  - The folder is the album, and what is above it the artist (`Artist/Album/`); `Artist - Album` works too. `CD2` is a part of the album above it. Folders that only keep things, like `Music` or `misc`, say nothing.
  - The file's name gives the track number, the artist and the title: `07 Title`, `07 - Artist - Title`, `Artist - Album - 07 - Title`, `07-some_artist-some_title`. A missing track number is taken from there even if the other tags are fine.
  - If each song in a folder is by somebody else, as in a DJ's mix, the DJ's name stays with the album: `A DJ - Night Drive`.
  - A library sorted by artist takes a compilation apart: `Ada/The Album`, `Finch/The Album`. Three folders or more like that, most with no more than three songs, are shown as one album. Names that many albums have, like *Greatest Hits*, are not joined.
- **Covers** come from the file, `Song.jpg` for that song alone, or `cover.jpg` / `folder.jpg` beside it. Those two count only if all songs in the folder are of one album (its discs may be together); in a folder of many albums the deck takes the covers that Windows Media Player left there for each. Small copies are made once and kept on
  the card (`thumbs.bin`). PNG and progressive JPEG covers can't be shown on the deck: those tapes get
  a coloured label instead, and no large picture.
- **MP3** is decoded and re-encoded for the speaker, since Bluetooth speakers rarely take MP3 itself.
- **Size:** made for 50,000 songs, at about 100 bytes of a board's memory each; titles and paths stay on the card. Tested on a Mac with 50,000 made-up songs.
- **Names** in other alphabets: the screen's font has only basic Latin letters, so *Björk* shows as *Bjork* and
  Japanese as `???`. Speakers still get the real names.

## History

The calendar button on the deck opens a paper calendar, and below it a diary of every song
played, recorded or added. Highlighter strokes show how long you listened each day; tap a day to read it, tap a song
to play on from there, or play the whole day again. It stays open while you do, and the song that plays is red.

- **Each line is one thing that happened:** something you heard, something you recorded (marked **REC**), or both. A radio song
  you tape is one line, and so is a phone's song you record with **MONITOR** on. The hours count only what you heard; recording
  a microphone never counts as listening.
- **New songs** get a blue **ADDED** tag and a blue dot on the calendar: those copied from a music server, and those a computer put
  on the card, which the deck finds when it next starts or with **Rebuild library**. A playlist or album is one line; tap it to play it. Its songs have the tag as well where you played them that day; tapping one goes on with its album instead of the day. **▶ DAY** leaves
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
| ![The stopped deck has recognized a song in the room: the cassette's label shows its title and cover, with a small microphone in place of the A, and the display says NEARBY and Heard nearby](screens/nearby.png)<br>A song that is playing in the room, recognized | ![The lyrics of that song in place of the cassette, with the line that is being sung large and bright, while the deck itself is stopped](screens/nearby-lyrics.png)<br>Its lyrics, in time with the room |

The deck recognizes songs of your own library by their sound: a record in the living room, a neighbor's radio. It needs no internet and no
service; the board itself does it, and so do the apps.

1. **Prints first.** The deck listens through each of your songs once, in the background, and keeps an *audio print*: which tones there are, twice a second, whatever
   the octave. It takes about 1.4 KB a song. **Settings › WORKBENCH** shows how far it is. Soundscapes get none, and of very long files only the first 30 minutes count.
2. Tap the **ear** at the top of the **LIBRARY**. It is there while nothing plays; while something does, that button is the arrow that follows it: tap it, and the list or the radio goes to the filters it plays from and to the song or station itself, whatever you were looking at. The deck listens with its own microphones until you tap the ear again, something plays, or the deck goes to sleep. It never listens by itself. Until it knows a song it says how many days of audio it searches, and a bar goes from the left, where it could be any song, towards the right, where only a few are left; the last part of it is how sure the best one is. In a loud room that can take several rounds, and each adds to what the one before found. Its sounds are off meanwhile.
   In the iPhone app it also ends when the app goes to the background or you lock the iPhone, and doesn't come back by itself. The screen stays on while a song is known, and for 3 minutes without one.
3. When it knows the song, usually after 10 to 20 seconds, its name is on the display until it is over. With **Settings › Write down what I listen to** it goes into the history marked *Nearby*, and counts like a song you
   played here if it was on for 30 seconds, or for half of a shorter one.

- **The ear wiggles, and the library opens at that song:** the ear sets it to all songs by album, and the album opens. What you looked for before is under the button to go back. Once the deck knows where in the song the music is, the background of the song fills up along with it, as for one that plays. Before that it shows every place where the music may be, such as each of its refrains: what was heard of it there, with a bright edge that moves on. The wrong ones go away as soon as they don't fit any more. When it is over it stays there, full, until another one is recognized or you play something.
- **The cassette becomes that song's**, if the deck is stopped and not paused: its name, its cover, and a microphone in place of the *A*. **PLAY** still goes on with your own tape, where you left it, and that one is back on the display when the song is over. To play the heard song, tap it in the history.
- **Its lyrics, in time with the room.** As soon as the ear knows a song that has no timed lyrics, it looks for them on LRCLIB, which gets its title, artist and length. Without a network it waits for one as long as the song is on. If there are any, a window with them opens over whatever is on the screen once the place in the song is known, with the song's name above it. It closes when the song is over, and opens again with the next one. That works with a tape paused, too. If you close it by hand, the ear stops listening. Once the deck knows where in the song the music is, usually together with the name or a little later, there is a **LYRICS** button beside *RADIO*, or **FIND LYRICS** if the song
  has no timed ones yet. The beginning is always missed, as the song has to be recognized first. **FIND ART** looks for a missing cover. Nothing has to play for any of it.
- **It never gives up.** As long as there is something to recognize, one search follows the other, and each begins with the 40 seconds before it. A fan, hiss, hum or a quiet room starts none.
- **Talking doesn't throw it off.** Once it knows the song it knows what has to come next, so it holds on through talk as loud as the music. A refrain that comes twice doesn't confuse it: it follows both
  places until only one still fits, and the song's row shows each of them. Should the place turn out wrong later, or somebody skip within the song, it looks again and moves. If the talk drowns the music, it remembers the place for a minute and is back a second or two after the talking stops.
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
- **Play each other's songs:** what only another one has is in the library too, and plays like any other song. It is streamed, not copied; only the last few songs are kept for a moment.
  The display then says **BORROWED TAPE**. In the lists such a song has a small antenna. While the device that has it isn't there the antenna is crossed out; the song stays in the library and is skipped. Such songs are also recognized when they [play in the room](#what-is-playing-here).
- **Only the group can play your songs,** and nobody from the internet. Turn off *Settings › Only my group can play my songs*, and other music players on your network that speak Subsonic can play them, too. Their address
  and login are then on the page *Settings › Tape Deck group*.
- **Tapes and mixes:** make, rename or delete one on any device, and the others follow. Songs that a device doesn't have stay on its tape, are skipped, and play as soon as they
  are there. If a tape was changed on two devices before they met, the later one stays, and the other is kept as *Road Trip (iPhone)*. Recorded tapes keep their number: the phone's *Tape 07* is
  *iPhone Tape 07* on the Mac. Deleting a song on one device doesn't take it off the others' tapes.
- **A board that records has time for nothing else:** from the moment it waits for your phone until the recording is over, it syncs with nobody and plays its songs to nobody, other Subsonic players
  included. What is playing from it on another device then stops. Afterwards it catches up by itself. Macs and phones go on as usual.
- **Nobody is forgotten:** each device keeps track of what every other one has. As soon as one comes near that lacks something, they sync. The group's page names who doesn't have the newest yet.
- **By itself:** they find each other on the same Wi-Fi and exchange what is new, at once or within a minute. Tape Deck has to be running on both. The phone's is
  there while it is open, or plays, records or listens in the background.
- **Without a server:** they talk only to each other, never over the internet. History, tapes, covers and lyrics are encrypted with a key made from the code. Whoever has the code can read along, so treat it
  like a password. It is kept on the device, not encrypted. The songs, the list of them and the prints they are recognized by need a login made from the code, but aren't encrypted: others on your network could read along.
- Every device writes only its own file, so nothing gets lost when two change something at once. A song that one of them plays and another hears nearby counts once.
- **From a music server, too:** if no device that has a song is there, the same song is played from your connected music server.
- **The music port is closed while you are alone:** with *Only my group can play my songs* on, other devices can reach the songs only while one of the group is there.
- **Boards** join with *PAIR WITH A QR CODE* on the board and *ADD A BOARD* in the app, which scans it. A board on a charger or with its screen lit can be asked over Bluetooth to turn its Wi-Fi on when you play one of its songs. Without a Wi-Fi
  around, a board can make its own for the others. **The apps can't try this part without a board, so it is untested.**

How it works, and what is planned: [docs/SYNC.md](SYNC.md). What Tape Deck sends anywhere at all: [PRIVACY.md](../PRIVACY.md).

## Internet radio

On the Function-CoreBoard-1, which has no deck screen, the stations are in the library: **FILTER**, then the tab **Radio**. The header over them then says *Radio* in place of *Songs*. **Location** opens layer by layer, as *Path* does: countries, their states, the stations. **Genre** can stand under it, or be there alone. **Name** takes a part of a station's name and asks the directory for all that have it, and the others then divide only those; this needs the internet each time. Each has a header under *Radio*. Tap a header to choose one value of it, one country, state or genre, from a list you can narrow by typing; its **i** has **REMOVE**, which takes it away, and so does swiping it out of the list to either side. The **i** of a country, state or genre in the list has **ONLY THIS**: it becomes a header, and only what is in it is left. The **i** of a station has its tags: tap one for all stations that have it. Any other tag can be typed after a tap on *Genres*. The ✕ of *Radio* goes back to the songs. What you looked at is among the earlier searches (the key with the bent arrow), with what was open and how far it was scrolled, and is there again after a restart. Tap a station to hear it.
The heart at the right of a station makes it a favorite: outlined, it isn't one; filled in, it is. **Favorites** is a heading right under *Radio*, over whatever you filter: scroll to the top and your stations are there. Tap it to close or open it. In it, an unchecked station goes after two seconds.
The rest of this section is about the decks that have a **RADIO** button.

Press **RADIO** on the deck while nothing is playing. It needs [Wi-Fi](#wi-fi), a speaker as for any other music, and no account.
If Wi-Fi is prohibited or no network is saved yet, RADIO opens the Wi-Fi page first. Once the deck is online that page closes and the stations are there.

- **BROWSE** asks the free directory at [radio-browser.info](https://www.radio-browser.info/). Pick a country (it remembers) and a state, or
  **SEARCH** for a name, a city or a kind of music. The search stays on, lit and with a cross that turns it off; picking another place turns it off too. It lists up to 120 stations, those listened to most first. Tap one to play it.
- **The dial** shows stations whose name says where they are on FM ("WNYC-FM 93.9"). The others are in the list only.
- **MY STATIONS** are those you add with the plus beside them, up to 100; the bin takes one out again. While the radio plays, **F.FWD** and **REW** go from one to the next. They are in
  `TapeDeck/stations.m3u`, which you can edit on a computer to add an address of your own.
- **REC** records the station while you listen, and the reels turn; while you only listen they stand still. **STOP** ends the recording, once more
  the radio. **PAUSE** pauses the recording but not the station. **SPLIT** starts a new file; the volume is in the amber window meanwhile.
- **What it records** is the station's own MP3 or AAC, unchanged, as `.mp3` or `.m4a`. With *splitting* on there is a file for each song the station
  announces, under `Library/Recorded/<Artist>/<Station>/`. Stations announce songs a little early or late, so the cuts aren't exact.
  A title that lasts less than 20 seconds, such as a jingle, doesn't get a file of its own. The first song is marked as incomplete.
- **In each file's tags** are the station's name and the address it came from; they stay when you rename the recording.
- After a gap in the connection it tries again by itself, for up to ten minutes. A recording goes on in the same file.
- Stations that send MP3 or AAC (also AAC+, and its version 2 with stereo hidden in one channel) work. HLS streams (`.m3u8`), Ogg and FLAC don't, and the directory's answers leave them out.
- **Addresses in your own network** work only for stations you wrote into `stations.m3u` yourself. One from the directory can't send the deck to your router.
- https stations must prove who they are with a certificate, as in a web browser, but it isn't checked whether that has expired.
- The directory is told which station you play, because its order is made of that. It isn't told anything else about you.
- Still to be seen on a board: how well it goes with a Bluetooth speaker, which shares its antenna with the Wi-Fi.

## Music from your own server

If you keep your music on a [Subsonic](https://www.subsonic.org/pages/api.jsp)-compatible server, such as [Navidrome](https://www.navidrome.org/) on a Mac, or on a DLNA (UPnP) media server,
such as [MiniDLNA](https://sourceforge.net/projects/minidlna/) or the one built into many network drives, the deck can play from it over [Wi-Fi](#wi-fi), and copy albums, songs and playlists to its card. **RADIO › MUSIC SERVERS** lists the servers in your network; **Settings › Music server** is the same page.

- **CONNECT** and **DISCONNECT** are up to you. While connected the Wi-Fi stays on, and the server's songs stand in the library among those on the card. After DISCONNECT they're gone from it, and the Wi-Fi may
  go off. The deck always starts disconnected; the first time it asks a Subsonic server's name and password. DLNA has neither. One server at a time.
- A song that is in both places is shown once, from the card.
- **Played like any other song:** shuffle, up next, pausing and winding. Every song comes as it is on the server, in full quality, without gaps
  between the songs if the network keeps up. FLAC and WAV need a good deal more of the Wi-Fi than the others; if it is too slow the deck waits a moment and goes on where it was.
  Only what the deck can't play, or a server doesn't give out unchanged, comes as an MP3 made by the server. They can't be deleted, renamed or put through the workbench: copy them first.
- **Tapes keep them.** While the server isn't connected its songs on a tape are skipped, and they play again after CONNECT. The open tape says how many there are.
- **DOWNLOAD** on an open tape, a playlist of the server or one of its albums copies the server's songs to the card. The tape then has the copies in the same places, and plays them without the server.
  A song that can't be copied stays on it as the server's.
- **Deleted on the server:** such a song is skipped, too. **Workbench › CLEAN UP** asks the connected server for all of its songs, lists those on your tapes that it no longer has, and takes them off when you say so.
  It only looks at songs put on a tape from that server, and does nothing if the server didn't give its whole list. A song that only moved is found again by its artist and title.
- **Copying:** tap the connected server.
- **DLNA servers** are listed by themselves. Their songs play as they are, too. They can't make MP3s for the deck: what it can't play is skipped, unless the server offers it as MP3.
- **Finding a Subsonic server:** those that announce themselves with Bonjour (Avahi on Linux) as `_subsonic._tcp` are listed by themselves. Navidrome doesn't do that, but a Mac can
  do it for it, for as long as this runs in the Terminal: `dns-sd -R "Navidrome" _subsonic._tcp local 4533`. On Linux it is `avahi-publish -s "Navidrome" _subsonic._tcp 4533`.
  (If the server is in a folder, add `path=/folder`.)
- **Or type it:** *Another address* takes what you would open in a browser, such as `macbook.local:4533`. A `.local` name goes on working when the computer gets another number.
- **ALBUMS** has the server's own orders: newest, by artist, by title, most played, last played, starred, random. From a DLNA server only by artist, by title and random. **PLAYLISTS** become tapes when they are copied. **SEARCH** asks the server.
  Tap an album for its songs. **COPY** gets one song, or all of it. You can go on listening, and leave the page.
- **It downloads the files as they are.** If the server doesn't allow that, it asks for the unchanged stream instead. Only what the deck can't play (Monkey's Audio, for example)
  is fetched as an MP3 made by the server.
- They go to `Library/<Artist>/<Album>/` with the album's cover, and are then songs like any others. What is there already isn't copied again.
- **Settings › Keep the server songs I play** (off at first) copies every song you listen to for 30 seconds, while it plays. If the Wi-Fi is
  too slow for both, the music goes first and the copy waits.
- It waits while you record, and makes way when the music is about to stutter. After a break in the connection it goes on where it was. Songs still waiting are forgotten when you switch the deck off.
- **The login** is kept in the deck's flash, not encrypted, as the Wi-Fi passwords are. The password itself is never sent, only a checksum of it. With a plain `http` address others on your network
  could still read along and use that checksum, so a separate user on the server is a good idea.
- The page for copying lists up to 3,000 albums, and 500 songs in one; SEARCH finds the rest. The library takes all of the server's songs, as far as the memory goes.

## When the card is full

A recording ends by itself while there is still room to finish its files properly, with 32 MB left. REC comes back up, and the deck says that the
card is full until you press a key. It says so beforehand too, when less than 10 minutes are left. Pressing REC on a full card does the same: it comes right back up.
PLAY still works. If the card fails in the middle of a recording, the deck says that, and what was written is repaired at the next start.

**A dim green light** on the ESP32-S31-Function-CoreBoard-1 means that the deck is reading its memory stick, **a dim red one** that it is writing to it. While it records, or a Bluetooth device is paired, the light
is theirs, bright red or blue. If it stays green or dim red for many seconds while nothing else happens, the stick is slow. If it blinks slowly, the stick is out or has stopped answering: take it out and put it back. The setting for the REC lamp on the board LED switches it off as well.
**White flashes:** five slow ones as the deck starts mean that it didn't end properly before: it crashed, hung, or the power dipped. Five quick ones mean that the
saved Wi-Fi networks are forgotten, after BOOT was held for 3 seconds.

## Wi-Fi

**Settings › NETWORK** (on the boards) says what the deck is on: **WiFi** with the network's name, **WiFi AP** when it makes the network itself, **Ethernet**, or **Inactive**. Below that are its IP address
and its Bonjour name, which other devices on the network can use in place of the address. A board with a screen has such a name only while it is in a Tape Deck group. Then comes the Wi-Fi's switch, which is also at the top of the page **Wi-Fi**:

| | When the Wi-Fi is on |
|---|---|
| **PROHIBIT** | Never, also not when another Tape Deck asks for it over Bluetooth. A new deck starts with this |
| **ALLOW** | While something on the deck needs it, or another Tape Deck has asked for it over Bluetooth |
| **ALWAYS** | All the time, so nobody has to ask. Where it can join no saved network it makes one itself: your group's, with its password, or an open one if the deck is in no group. It keeps the deck awake, which uses up the battery |

If you have the deck make its own network by hand (**Settings › Tape Deck group › WI-FI**), it ends 10 minutes after the last device has left. With **ALWAYS** it stays until you turn it off there.
A deck without a screen is always on **ALWAYS**, whatever was set. A network cable comes before all three: while it is in, there is no Wi-Fi.

Pick a network and type its password (**SHOW** lets you read it).
A network is saved once joining it has worked. The deck remembers 16 and joins the strongest one in range; **FORGET** removes one.
The tuning dial shows each network at its real frequency, up to 12 of them, and the list below has them all. It keeps scanning for as long as the page is open: the
needle sweeps, and stops at the one being joined. Once that is connected, you're back where you came from.

- **A network cable** in the ESP32-S31-Function-CoreBoard-1 takes the place of the Wi-Fi: as soon as the cable is connected at both ends the Wi-Fi goes off, and if it is in when the deck starts, the Wi-Fi
  never comes on. Pull it out and the Wi-Fi comes back by itself. The address by cable is another one than by Wi-Fi, the name `tapedeck.local` stays. A cable to a network that doesn't
  work leaves the deck out of reach until it is pulled out. This board's Wi-Fi can't be switched off in the settings, because its screen comes over the network. Without a cable its Wi-Fi takes about 7 seconds to begin at the start: the deck looks for a cable first.
- **With ALLOW it connects only when something needs it.** That's the radio while it plays, a music server while it is connected or copied from, the clock for a few seconds once a day, and the radio's, the music server's and the Wi-Fi's
  own pages while they're in use. The rest of the time the radio is off, so it hardly matters to the battery.
- **The clock:** pick your time zone under **Settings › Time zone**. From then on the internet (`pool.ntp.org`) sets the clock and keeps it right, and
  daylight saving time begins and ends by itself, also while the deck is off. The rules are part of the firmware: if a country changes them, that takes an update.
  Without a zone, set the clock once by hand, to within 7 minutes; the deck works out how far you are from Greenwich, but daylight saving is then up to you.
- WPA2, WPA3 and open networks work, on 2.4 GHz. Old ones (WEP, the first WPA) and company networks with a user name don't, nor do
  hotel networks that want you to sign in on a web page. Passwords have 8 to 63 characters, any on a US keyboard.
- Passwords are kept in the deck's flash, not on the card, and aren't encrypted: whoever has the board and a cable can read them.
- Still to be seen on a board: how well it gets along with Bluetooth, as the two share one antenna.

## Settings

Tap the gear on the deck's top bar: splitting rules, the REC lamp on the board LED, the clock and **Time zone**, Wi-Fi, **Music server**, **Phones and speakers** (who may connect), the **Workbench**,
**Erase all history**, and **Rebuild library** to check the card again without restarting. Shuffle and repeat are keys on the deck, not settings. The iPhone app also has **Import a folder** here.

## Soundscapes

A `.scape` file is a few lines of text that the deck turns into the sound of the sea, of rain or of a brook while it plays, for as long as you ask. It goes into the library like
any song, plays, winds and mixes with others, and gets a cover painted from its own settings: the hour, moon, tide, waves and wind, what the rain falls on, or how the brook runs.

The part that makes the sound is a library of its own, [Soundscapes](https://github.com/davidcode26/Soundscapes): it says [how each scene is made](https://github.com/davidcode26/Soundscapes/blob/main/docs/HOW-IT-WORKS.md), and lists [every setting](https://github.com/davidcode26/Soundscapes/blob/main/docs/FORMAT.md) with its range.

To make one, tap **NEW SOUNDSCAPE** on the stopped deck: a scene to begin with (waves, a stormy sea, a brook, a little waterfall,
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

## Buttons and battery on the Waveshare board

- The only usable button is **BOOT**: short press is PLAY (while playing: pause), long press is STOP. Where this manual
  says **SET**, use **REC** and **SPLIT** on the screen.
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

## The deck on a Mac

Tape Deck as a Mac app has the same screens and the same code as on a board, with the mouse
as the finger. It needs some libraries first: get them with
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
- **Two fingers** on the trackpad scroll the lists and swipe the tape's case, as a finger would. The keys take no notice of them.
- **The window** has no title bar of its own: its buttons are above the deck's name, and it is dragged by the bar with the name.
- **Adding music:** drop songs or folders on the window. They are copied into the music folder, sorted into `ARTIST/ALBUM` by their tags, with lyrics (`.lrc`) and
  `cover.jpg` if a folder has them. Songs that are there already are left out, and nothing in the folder is replaced.
- **The music folder** takes the place of the SD card, with ordinary files, as in the iPhone app. At first it is *Tape Deck* in your Music folder, with 17 demo songs in it, written by AI, with covers drawn by AI, and four soundscapes; *Music › Choose the Music Folder…* takes any other.
  All music in it is in the library, whatever its folders are called, and what you add or take away in the Finder is noticed after a few seconds. Recordings go into it, and tapes into its folder `Tapes`. History, covers and the
  library's index stay in the app's private folder. A song you delete in Tape Deck is deleted from the folder, too, not put in the Trash. *Music › Show the Music Folder in the Finder* opens it.
- **A drive or card** works too, if macOS has it in the Finder: pick a folder on it. For the card of a board that is `TapeDeck/Library`. The app says so if the drive isn't there. The board's tapes and history aren't read from it.
- **The card file of older versions,** `Tape Deck Card.img`, isn't used any more, and isn't deleted. It is in `~/Library/Containers/local.tapedeck.mac/Data/Library/Application Support/Tape Deck`; a double click mounts it, and its songs are in `TapeDeck/Library`.
- **A card for a board** that you erase in Disk Utility: [Try recording](#try-recording) says which scheme and format.
- **Mic mode:** macOS has a menu for it while the deck listens. Leave it on *Standard*: *Voice Isolation* takes music away. An app can't switch the menu off, but Tape Deck warns you if that one is chosen.
- **Sound** is the Mac's. The list of speakers has its outputs and the list of sources its inputs, by name. Until you pick one the deck uses what macOS does; a pick
  is for the deck only. VOL- and VOL+, or ⌘↓ and ⌘↑, set the volume of that output. The keyboard's own volume keys set that of the output macOS uses, which may be another one. An output that doesn't start within 5 seconds is given up, and the
  deck goes back to the Mac's.
- **Now Playing:** the Control Center and the lock screen show the song and its cover. Their buttons, the media keys on the keyboard and those on headphones play, pause and skip.
- **Live Activity:** while the [ear](#what-is-playing-here) is on, a cassette near the clock in the menu bar shows that the deck listens. It turns into the cover of the song it hears, and the song's title is in the menu bar, too, as an item of its own: drag it with ⌘ held to where you want it. macOS may hide it when the menu bar is full. Clicked, the title opens today's page of the history. The cover, clicked, shows it larger, with a progress bar and the time left, as on the iPhone.
  Click that for today's page of the history. It is there from macOS 27.3, if the app was built with Xcode 27.3 or its command line tools; older ones leave it out. macOS lets an app begin one only while it is in front, and ends it after 8 hours: a click on Tape Deck's window brings it back. It goes when you quit the app.
- **Network:** the deck uses the Mac's own connection. There is no Wi-Fi to switch on in the settings, and the same goes for the iPhone. Radio, lyrics and music servers are the real ones. If the deck uses the
  network without having asked for it first, the app stops with an assertion: on the board that would be a bug.
- **Battery:** there is no battery sign, as macOS has its own. macOS decides when the Mac sleeps, not the deck.
- **Pictures:** *Music › Take a Picture* saves the deck's screen and shows it in the Finder.
- **Clock:** the Mac's, and at first its time zone, if the deck's list has it or one like it.
- **Bluetooth** speakers, AirPods and headsets are connected in macOS; both lists have a button that opens its Bluetooth settings, and then show them by name.
- **Not in it:** the deck's own Bluetooth, so no phone can play to it, and USB. AAC, Apple Lossless and MP3 are done by the Mac's codecs, Opus by libopus and Ogg Vorbis by libvorbis, as Espressif's run only on its
  chips. Memory limits, speed and task priorities aren't the board's either.

`sh mac/build.sh store` builds the simple version that is meant for the App Store, and `sh ios/build.sh store` does the same for the iPhone. **Neither app is in the store yet.** It has only the **LIBRARY**:

- It opens there and stays there. Where **DECK** is, it has **SETTINGS**, and those are few: the Tape Deck group, the storage with **REBUILD LIBRARY** and the import, and **ABOUT**.
- It plays, listens to your songs to find their parts and what they sound like, hears with the ear which song is on in the room, and shares what it knows with the other devices of your group.
- **Not in it:** the deck with its cassette, recording of any kind, the radio, music servers, the workbench, the history's pages, the clock, and looking for covers or lyrics on the internet. Music players outside your group can't play your songs.
- **Lyrics** are those you already have: in the song's file, or in a `.lrc` file with the same name beside it. A speech bubble beside the name of the song that plays opens them, and if they are timed, a window shows them when the ear recognizes the song. If one device of your group has them, they sync to the others. Put the `.lrc` file there together with its song, as one that is added later may not be passed on.
- **What you play is still written down,** though the history's pages are gone: *Order by plays* needs it. It stays in the app and in your group.
- **Siri** knows the library, but neither *Record* nor radio stations.

In the code all of that is behind `TD_STORE`. `STORE=1 sh test/ui/run.sh` tries its screens.

`SAN=address sh mac/build.sh` and `SAN=thread sh mac/build.sh` build it with a sanitizer. `mac/click.py` works it by a script and takes pictures.

## The deck on an iPhone

| | |
|:---:|:---:|
| ![The deck on an iPhone, upright: the cassette above an amber display, a level meter and the keys](screens/iphone-deck.png)<br>The deck | ![The tape's case on an iPhone: the cover large, with the title, artist and album below it in marker](screens/iphone-cover.png)<br>The cover, a tap away |

<p align="center">
  <img src="screens/iphone-lock.png" width="300" alt="An iPhone's lock screen: an album's cover, before it a cassette with the song's title and artist written on its label by hand, its reels turning, and iOS's player below"><br>
  On the lock screen, the reels turn while a song plays (tap the small cover if the large picture isn't there)
</p>

*Taken in the simulator, an iPhone 16 Pro, but for the lock screen: that is a screenshot from a real iPhone, with the turning reels put in afterwards. The songs are the demo songs that come with the app, written by AI, with covers drawn by AI.*

The same code as an iPhone app, held upright. The deck is as wide as the phone and uses the extra height of a long one: more room for the cassette and the display,
higher keys. Where you type, the phone's own keyboard comes up. It needs iOS 17, a Mac with Xcode, and the same libraries as the Mac app. **It is new,** but in daily use on a real iPhone: playing to Bluetooth headphones and speakers, their buttons, the lock screen and recording with the phone's microphone all work.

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

- **Demo songs:** the app comes with 17 of them, on five albums, written by AI, with covers drawn by AI. The artists and albums are invented. Four [soundscapes](#soundscapes) come with it, too: waves, steady rain, a thunderstorm and a brook.
- **Music in:** connect the phone, pick it in the Finder, open *Files* and drag a folder of songs onto *Tape Deck*. The Files app on the phone can do it too. The songs stay ordinary files where you put
  them; the deck finds them once all have arrived. The Finder replaces a folder of the same name, so give each one its own.
  *Error -3234* means that songs are only in the cloud (OneDrive, iCloud) and not on the Mac: download the folder first, or copy it on the phone from the cloud's folder in the Files app.
- **A whole folder from the cloud or a drive:** *Settings › STORAGE › IMPORT A FOLDER* opens the phone's own list of places, with iCloud Drive, OneDrive, Google Drive and a drive in the plug, as far as they are in the Files app. Pick the folder with your music. Tape Deck fetches its songs one by one, with the covers and `.lrc` lyrics beside them, and copies them into a folder of the same name, so nothing has to be downloaded to a Mac first. While it goes on the button says **STOP THE IMPORT**; after that, pick the same folder again and it passes over what is there already.
  - The deck's display says how many songs have come, and they are in the library within two minutes while it goes on.
  - It goes on by itself where it left off when the app is opened again, and passes over what is there already. Tap the button again while it runs to stop it for good.
  - **How far it is stays on the screen** while it runs, under the deck's name and above the player of the library page: how many songs are new, how many were here already, how many are to be tried again, and when it waits, for how long. The ✕ beside it stops the import.
  - **A file that can't be fetched doesn't stop it.** It is set aside and the import goes on with the others. When nothing comes any more (no network, or the cloud drive's helper has stopped), it waits and tries again by itself:
    after 30 seconds at first, then twice as long each time, up to a quarter of an hour. What was set aside is tried again at the end, up to four times.
  - **Songs you have already are not copied twice,** even if the folder has another name or lies elsewhere this time. A song with the same file name and exactly the same size as one on the phone is
    passed over without being downloaded; one with a name like *Track 01* only if the album's and the artist's folder have the same names, too. One with another name has to be downloaded once; if it is the same to the last byte, the copy is thrown away again. So the same file on two albums comes only once.
  - With the phone on the charger and a network, iOS may let it go on at night with the app closed, and make the songs' AudioPrints. When and for how long is up to iOS: for a large library, leave Tape Deck open on the charger.
  - Not tried with a library of hundreds of gigabytes.
- **A folder from another app:** hold a finger on a folder in the Files app, tap *Share* and pick *Tape Deck*: it is imported like one picked with *IMPORT A FOLDER*, and songs that are here already are passed over. Other apps that can share a folder work the same way.
- **A link:** share a link with *Tape Deck* and open it. If the link leads to a song and needs no sign-in, the song is fetched and belongs to the library. A page with music on it, or a link to a folder in a cloud drive, is not enough.
- **From other apps:** *Tape Deck* is in the share sheet and under *Open with* for MP3, M4A, FLAC, WAV, AIFF, WMA, Opus and Ogg Vorbis files. The song is copied to the folder *From Other Apps*, belongs to the
  library from then on, and is played, or only added while the deck records. If the very same file is in the library already, that one is played and no copy is made.
- **To other apps:** hold a finger on a song in an open case or in the list of the tape, and iOS's share sheet opens with its file.
- **Music out:** what you record is in the folder *Recordings*, to be dragged the other way. Copies of a music server's songs are in *From Servers*, tapes in *Tapes*.
- **Sound** goes where iOS sends it. *Other speakers* in the deck's list opens iOS's own. A call, or headphones pulled out, pauses the tape. Playing and recording go on when the app isn't in front.
- **Lock screen and Control Center** show the song and its cover, with play, pause and skip; the buttons on headphones do the same.
- **What is playing here?** Tap the [ear](#what-is-playing-here) in the **LIBRARY** and the app listens for as long as it is in front. With another app in front, or the iPhone locked, it stops, and doesn't begin again by itself. Music that another app plays aloud on the phone may be recognized, too.
  While another of your devices plays songs from the phone, it has a small icon for that, too.
- **In the car:** CarPlay's *Now Playing* shows the song, with play, pause and skip. To start the music without touching the phone, say to Siri *Start Tape Deck*, which goes on with what you
  heard last, or *Find music in Tape Deck*; Siri asks what, and an artist, an album, a tape or a song will do. The deck needn't be open. Both are in the Shortcuts app too, so that an automation can start the music when CarPlay connects.
  A screen of its own in CarPlay needs Apple's leave.
- **Siri:** say the app's name with it. *Start Tape Deck* (or *Resume*, *Play*, *Continue*) goes on with what you heard last; *Stop Tape Deck* stops. *Next song in Tape Deck* and *Previous song in Tape Deck* skip. *Find music in Tape Deck* asks what, and plays an artist, an album, a tape or a song. *Play something in Tape Deck*, *Shuffle Tape Deck* or *Play my favorites in Tape Deck* plays the songs you played most, in any order. *What's playing in Tape Deck* says the song that plays, or the one that is heard in the room. *Record with Tape Deck* records from the microphones, and a saved radio station can be asked for by its name; neither is in the app for the App Store. With iOS 27 Siri also takes *play* and the name of an artist, an album, a tape or a song, and *add this song to the tape Summer*. All of these are in the Shortcuts app as well.
  For that the app tells iOS the names of what you have, and what begins to play. It stays on the iPhone, in iOS's own index, where the phone's search finds your artists, albums and tapes too; Tape Deck sends it to nobody.
  With iOS 26 the lock screen's large picture is the cover with the cassette before it, its reels turning: a loop of 4 seconds that iOS plays by itself. If you see only iOS's small player, tap the little cover in it: that opens the large picture. While paused they stand still. The deck's own screen is off while the app isn't in front.
- **Music servers:** give a DLNA server's address by hand. To find one by itself an app needs a permission from Apple that free accounts don't get.
- **Not in it:** the deck's Bluetooth and USB, SD cards and drives. It can't record other apps; iOS doesn't let it.

`sh ios/build.sh sim` puts it into the simulator that is running. It is silent there unless `TD_LOUD=1` is set for the app.
