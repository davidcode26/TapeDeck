# Syncing Tape Decks: a plan

*All steps (§8) are built. The Mac and iPhone apps use 1 to 4 every day. The same code is in the firmware, and so are 5 and 6, but none of it has run on a board, and Bluetooth between an app and a board hasn't been tried at all.*

**Where step 1 differs from what is written below:** IDs are kept only in `Sync/<device>/songs.tsv`, not in the tags of the deck's own recordings. Songs of a single device are all there are, but the histories of others would be shown if their files were there.

Several Tape Decks (boards, iPhones, iPads, Macs) form a **group**. Everything they know about the music is the same on all of them. The music itself is not: each has the songs it has room for. A song that isn't here is streamed from a board that has it, or skipped.

## 1. What the deck keeps today

### To be synced

| What | Where it is now | What stands in the way |
|---|---|---|
| **History:** what was played, recorded and added, when, and for how long | `History/2026-12.tsv`, one line each | Points to songs by their file's path, which differs from device to device. Gets both IDs, §2 |
| **Tapes and mixes:** names and the order of their songs | `Tapes/*.m3u8` | Paths again |
| **Names given to recordings**, and their places | The recording's own tags | Only where the file is |
| **Source:** radio, server, Bluetooth, imported, live, soundscape | The file's tags; `from-server.txt` | Says how the song got onto *this* device. Becomes *origin*, §3 |
| **Radio stations** that were saved | `stations.m3u` | Nothing |
| **Names and places** offered when labelling | `labels.txt` | Nothing |
| **Covers and lyrics** found online | `cover.jpg`, `Song.jpg`, `Song.lrc` | Beside the file. Small enough to send along, but a device may know a song without having its file (§7) |
| **Soundscapes** | `Library/Soundscapes/*.scape` | Nothing: a few hundred bytes, so every device can have them all |
| **Song list:** title, artist, album, genre, track, length, format | The tags; `Tables/songs.tbl` | Each device knows only its own songs |
| **Music server's address and login** | Flash (`server`) | A password: only between paired devices, and encrypted |

New, and synced from the start: **how often each song was played** (§4).

### Stays on each device

| What | Why |
|---|---|
| Volumes, speaker, microphone and its level, recording format, lamp | They belong to the hardware |
| Wi-Fi networks, paired phones and speakers | The same. A board gets its Wi-Fi once, on its own screen |
| Shuffle, repeat, what plays, and where it stopped | Two people may be listening. "Go on where the other one stopped" could come later |
| Time zone and clock | The phone and the Mac follow the system's (`mac/zone.m`). A board takes both from the group (step 5) |
| `Tables/songs.tbl` and its notes, small covers, copying and converting jobs, `power.csv` | Made by the device, for itself |

## 2. Two IDs: the song, and the file

| | **Track ID** | **File ID** |
|---|---|---|
| Stands for | A song, whichever file it is in | One file |
| Made from | The sound decides. Until a song has its print, its tags stand in; never the file's name (below) | By chance, once |
| Changes | Seldom: when two turn out to be the same song | Never |
| Used for | Play counts, origin, tapes, finding the song elsewhere | History, a particular version on a tape, knowing a file whose name has changed |

### Where the track ID comes from: the sound

It works as in a fingerprint reader. The reader doesn't turn a thumb into the same number each time. It keeps a **print**, gives it a number, and later asks whether a thumb is close enough to print 12.

- **The print:** the slices by which a song is recognized in the room (§2a). Of every 5 seconds one narrow strip of the sound, chosen by the sound itself: 20 Hz wide, 1.4 KB for 4 minutes. They are in `Tables/narrow.tbl`.
- **Limits:** a soundscape gets no print, since it has an ID in its file. Of anything else the first hour counts. Two songs need 25 seconds in common.
- **Which pairs are compared:** those whose lengths are within 11 seconds and that chose the same strips in 42 % of the blocks, wherever one begins on the other. Of 100 pairs of different songs that leaves one.
- **The check:** one song's slices are slid along the other's, at every 20th of a second up to 15 seconds earlier or later, and correlated wherever both chose the same strip. Two copies often choose different ones, which says nothing against them. **It is the same recording if at least 90 % of the blocks where both chose the same strip fit, all at the best shift, and these are at least 45 % of the song.** Under 1 ms a pair on a Mac. Only the 20 Hz slices are needed for it, so a song without the wide ones is compared, too.
- **Different versions by their titles** (*remix*, *live*, *instrumental* in one of them and not in the other) need 95 %.
- **Never joined,** whatever they sound like: the deck's own microphone recordings, and what the workbench changed (*edited*, *speech*).
- **Tried** on a library of 39,198 songs, all pairs of it that are as long as each other (46 million), on January 1, 2027. 5,416 pairs are copies. Of the 5,253 that could be judged, 5,200 are one recording, 37 in part, and 16 are probably not. Until then both widths were needed and 80 % of all blocks: 5,397 pairs, of 5,230 judged 5,154, 51 and 25. The judge was the whole sound: in one recording the phases of its tones from 176 to 880 Hz go together all along, in two they don't.

This is built: `work/twins` compares each song once, when there is nothing else to do, and remembers it in `Tables/twins.tbl`. Before January 2027 it was done with another kind of print, 10 KB a song, which nothing makes any more; its files are deleted at the next start.

**The first try,** before that, had 32 bits five times a second and allowed for songs that run a little faster or slower:

- at most 22 % of the bits may differ, and no 6 seconds by more than 25 points above the rest;
- **The ends count little:** nothing in the first and last 2 seconds, all from 10 seconds on. Silence, a crossfade or a cut in another place doesn't make another song.
- **One track ID can have several prints,** joined by hand: *these are the same song*.
- All of it is made and compared on the group's own devices. No service, no internet.

**Tried** with an even smaller print of 17 bits a second and 464 songs, mostly MP3s, among them many remixes, live versions and doubles (107,416 pairs), and with altered copies of them:

| Compared with the original | Bits that differ, half of the songs below | 99 of 100 below |
|---|---|---|
| Opus / AAC at 64 kbit/s, MP3 at 80 | 3 to 4 % | 9 to 15 % |
| 2.7 seconds missing in front | 5 % | 9 % |
| "Remastered": more bass and treble, much louder | 8 % | 18 % |
| 1 % faster | 15 % | 19 % |
| **The 28 real pairs of one recording from two releases** | 12 % | 17 % at worst |
| **A club mix and its instrumental** | 27 % | *not joined* |
| **Different songs** | 45 % on average | |
| The larger print, from Opus packets against the same song's sound | 17 to 19 % | *9 of 10 below 24 %* |

- Opus's bands did better than 33 even ones at half the size. Finer steps than one bit didn't pay for their room.
- Silence and crossfades of 5 seconds at both ends made no difference. Those were put in after the analysis, so it is an easy test.
- A surround recording as WAV and FLAC was *not* recognized (32 %). Probably the test turned the two into mono differently. To be looked at.
- One real instrumental is few, and the added voice is a stand-in for more of them.

**What it can't do:** it knows a *recording*, not a composition. A live version, a cover or a new take has an ID of its own. A quiet voice in a loud mix may be missed. So there are *these are the same song* and *these are different songs* to be set by hand.

### How a song gets its ID

1. **A first ID at once, from the tags,** so that nothing has to wait: a print takes seconds a song, and a large library days. It is only a number to begin with, and what the tags say never overrules the sound. It is a UUID version 5 (a hash, RFC 9562) of artist, title, album and the length rounded to 10 seconds, without capitals, accents and punctuation. Most copies agree on every device already.
   Without a title or an artist: of the recording's date and time in the tags, else by chance. **File names and folders play no part in it.**
2. **Then the sound decides,** when there is time (`work/twins`). The slices are compared with those of the others.
   - It is like one of another ID: the two are one song from then on, whatever their tags say, with the ID of the one that was here first.
   - Same tags, but another sound (a studio and a live version of about the same length): it gets an ID of its own. **Not built yet:** until then such a pair counts as one song.
3. **The prints are synced,** so each song has to be worked out only once in the group. Every deck does it in the background, a board with what is left of its processor and card. (Syncing them isn't built yet.)

**Nothing is compared twice.** Files found to be the same song share the ID, and the group remembers the print of each version it has met. Pairs that turned out to be different, though their names or lengths suggested otherwise, are to be written down too (not built). Only what is new has to be compared.

Naming a recording changes neither its sound nor its date: **its ID stays**.

### When a track ID does change

When the sound joins two IDs, or later also takes one apart, or when somebody does so by hand (not built). A corrected title changes nothing once there is a print. The device writes a line: *file F is song B*. If one file called *Blue* turns out to be *Angel*, only
what was played from that file moves over. The real *Blue*, on another device, keeps its plays.

History therefore writes down both IDs, the names as they were, and the song's length. Nothing written earlier is ever rewritten: what a file is now is looked up while reading.

### What is stored

- **On each device,** a list of its files: file ID, track ID, path, format, length and size. The songs table has most of that, but it is thrown away and made again when it is damaged, and the file IDs would be lost with it. So the IDs
  are in a small file of their own, to which lines are only added.
- **Synced:** the songs (track ID, names, origin), and which device has which file of them, in which format. Not the paths: they mean nothing elsewhere. A board is asked for a song by its file ID.
- **In the deck's own recordings** both IDs are also in the tags, so they survive moving, renaming and copying. Music from elsewhere is never written to. If such a file is moved, it is known again by its track ID, length and
  size when the old path is gone.
- Memory: about 16 bytes for each song.
- **Old history** has no IDs. They are worked out from its names, with the length from the library. Where the song is gone, the line keeps its names and counts by artist and title.

### Several files of one song

A song can have any number of files, also several of one format: an MP3 at 128 and one at 320 kbit/s, or the same FLAC in two folders. They share the track ID and have a file ID each.

- **The library shows the song once.** Its details list the files, here and on other devices, each with a PLAY of its own.
- **Which one plays:** the one on this device, before one that has to be streamed; of several, lossless before the others, then the higher bitrate, then the one that has been there longest.
- **Converted in the workbench:** the new file gets the track ID of the original, whatever its name. What *Effects* makes is another song.
- **Shuffle and play counts** have it once. History knows which file it was.
- Versions that sound nearly the same, such as a remaster or a stereo and a surround mix, are one song and told apart only by their files. That is one reason for the next part.

### On tapes

A line of a tape names the song, and the best file plays, on each device its own. It can also name **one file**: added from the list in the song's details, it is marked with what sets it apart from the song's other files: the format if that is enough (*FLAC*), else the bitrate, or the folder as well (*MP3 320*, *MP3 · Greatest Hits*). Then that file plays where it can be reached.
Where it can't, another file of the song plays rather than none.

Each device still writes ordinary `.m3u8` files with its own paths, so that other players can read them. The IDs are in comment lines, which those skip.

## 2a. What is playing here?

The same prints can tell which song of one's own library is playing in the room. **It should work on the board itself,** without a phone, a Mac or the internet.

- **Nearly the same recording twice** (two transfers of one tape): neither can ever be far ahead of the other, so "clearly ahead of all others" would never name one. Only unrelated songs have to be left far behind. If two recordings are 80 % alike or more at that place, a small lead counts for more the more alike they are, and once 29 s were compared any lead does. Remixes are less alike than that and still need the full lead. In 2,168 clips from eight kinds of rooms this named 21 more and none wrongly.
- **The next song:** the tones (no sound) of the last 40 s are kept. When the song that is on doesn't fit for a second, the search for the next one starts beside it, with what was heard since; the old one still counts as on for 6 to 20 s, in case somebody only talks.
- **Both ways:** nobody knows when a song began, and what was heard before may be another one, or talk. So a search with sound that was kept starts with the newest 5 s, goes on with what comes, and for each good song goes back as far as it fits. There is no point at which it gives up: every 9 s or so the next search begins like that with the last 40 s, for as long as there is something to look for. Clips with 26 s of another track before the song: 310 of 530 known by the next search instead of 130.
- **It only says what it hears,** when a song is recognized and when that is over. Not that it found nothing.
- **On the iPhone** it listens only while the app is in front.
- **On a Mac** a Live Activity (`ios/nearby.m`, `ios/nearby/`) shows it in the menu bar, from macOS 27.3. There it is taken away when the app quits.
- It is switched on by hand each time, with the ear button of the library. With **Settings › Write down what I listen to** a song it hears is a play like any other, for the counts, *Most played* and the shuffle. The history only marks it *Nearby*.
- **Not from another deck of the group (built).** What a deck of the group plays is in that deck's history already. So a *nearby* line doesn't count, and isn't shown, if another deck's line has the same track ID or title and the two overlap in time, or are less than a minute apart. If two decks both heard the same music from something else, it counts once.
  - It is decided wherever the history is read (`lib/history`). No line is held back or changed, so it also works for lines that arrive days later, and for those from before.
  - The table of plays only adds up. When a new line shows that a *nearby* one counted before was another deck's, one play is taken away again, once.
  - The clocks have to agree to about a minute, and both decks have to be in the same time zone, since the lines have local time. Until the other's line arrives, the song counts. The phone and the Mac follow the system's zone; one picked by hand in the settings stays until the system's changes.
  - **For the boards (to be built with step 5):** a phone or a Mac tells its time and its time zone at each sync, by the zone's name, so that summer time is right as well. A board takes them over, unless a zone was picked on it by hand. In the field, that is also how a board without the internet gets its clock set.
- Only the song's name and the time are kept, never the microphone's sound. It knows only songs that are on the card.
- **All prints on all devices (wanted, to be built with the later steps):** a song's print is made once, by a device that has the file, and the others get it with the rest of what is shared: 10 KB a song, 570 MB for 50,000. Then every device can name every song of the group, also those it doesn't have. For that the print has to travel with the song's names and its track ID, and a play heard that way counts for the song wherever its file is. The rough prints aren't sent: each device makes them from the others.
- **Songs that are only on a music server (not built):** recognizing them takes the print, not the file. **Decided:** the deck streams each song of the server once, makes its print and keeps only that, over Wi-Fi and at the lowest priority. The prints stay when the server is away. If the server is a deck, it is asked for its finished prints instead: a request of our own beside the ordinary Subsonic ones (*which prints are new since …*, then the prints, 11 KB a song), which other servers don't know and other apps don't use. Picked in the history, such a song is then streamed.
- **Songs that were deleted (not built):** their prints are thrown out today when the file of prints is tidied. They could stay, at 11 KB a song, so that such a song is still named and counted when it plays nearby. For that a print has to carry the song's names and track ID, as it does for a server's songs, and *Erase all history* or a new setting has to be able to clear them.

### As built for the board: `components/audioprints`, `audio/ear`

The search and what makes the prints are in the firmware as plain C, and run the same on a Mac. This print is the one to go on with; the 32 bits below were the first try.

**The listening task** (`audio/ear`) has the on-board microphones while the deck is stopped and awake. Playing, recording or a USB microphone comes first and takes them away at once.

- **When it searches:** all the time while there is something to recognize, one search after the other, with no pause and no giving up. Whether there is goes not by loudness but by the tones themselves (`tones_worth`), over the last 5 to 10 s: in music, talk or birdsong a few things move, each with many of the 36 tones; in hiss, hum, a fan or a quiet room each tone goes its own way. As long as it is only that, neither the card nor the prints are touched. Tried: white, pink and brown noise, hum and a fan with a wobble never open it; talk, typing, a brook and rain on a roof do. With it no more songs are missed than without, and beside noise it saves two thirds or more of the searches.
- **How far back:** each search begins with the last 40 s and looks at up to 49. It was 20 and 29 before. Tried with 2,314 songs, each after unknown music, 1,872 of them on for 30 s and 442 for 90 s:

  | Kept, compared at most | Known in clear rooms | Known in difficult rooms | Wrong names | Read from the card |
  |---|---|---|---|---|
  | 20 s, 29 s (before) | 1,107 of 1,157 | 908 of 1,157 | 8 | 40 to 44 KB/s |
  | **40 s, 49 s** | **1,127** | **916** | **2** | 32 to 35 KB/s |
  | 63 s, 72 s | 1,038 | 831 | 26 | 27 to 31 KB/s |

  More isn't better: with 72 s a song that was on for 30 s is lost among what came before it. A lead isn't worth more for being longer than 29 s, and it has to be a little larger than before (0.29 instead of 0.27): that is what keeps wrong names away. An answer comes 1 to 2 s later. The read amounts are for 1,085 songs.
- **One recording on two decks:** the library joins copies only among its own files, so a song that is here and in the list of another deck of the group is two songs to it. Their prints are as like as can be, and neither was ever clearly ahead of the other: with 26,075 prints on a phone, 89 songs of them on a Mac as well, one such song was named after 143 s. Now two prints of which `print_same` says that they are one recording count as one song in the search and while it is followed, and the file on this deck is named before the lent one: 10 s. The same phone's prints, 64 songs one after another: 90 % named within 23 s instead of 29, the last after 30 s instead of 142.
- A song it found is followed: sound is contiguous, so each step that comes only has to be like the song's next step, and nothing is searched any more. The song is over at its end, or when nothing has fitted for 6 seconds and there is nothing else to hear; then the search begins anew. Of 1,886 clips from simulated rooms, 3 lost the right song by mistake. Found again within a minute, it is still one listen.
- **Where in the song it is** can still be open when its name is known: a refrain comes more than once. So all places where the sound fits are followed, 8 at most, and each one goes when it has fitted clearly worse than the best for 6 s, until one is left. In 595 tries with 85 songs, 6 lost the song when only the best place was followed, and none with all of them; at the end the place was right in 594.
- **Other files that fit about as well** are followed beside it, up to 3: another copy, or an edit that has nearly the same part. While two songs sound exactly alike, neither is named. If the named one drops out and another still fits, it was that one: its name is told at once, without a new search, and only that song goes into the history. If it is only another file of the same song, nobody has to be told.
- **Two events inside the deck:** `TD_EVT_NEARBY` says which song it is, and `TD_EVT_NEARBY_AT` where in it, to about a tenth of a second, once only one place is left. The second one keeps the lyrics in time (`app_controller`): the time belongs to the very file the sound was compared with, so its lyrics are taken, or those of a copy that is as long to within a second. What still waited in the listener's queue is added.
- **Talking** doesn't end it. While there is other sound the name stays for 20 s, and the song's place is remembered for a minute: if it is still on, it has to go on exactly there, so nothing has to be searched. To come back it has to fit better than to stay (0.35 instead of 0.25). Tried with 85 songs and a minute of computer voices over each, at once and without a pause:

  | The voices are | Its name went away, before | Now | Back after they stop |
  |---|---|---|---|
  | as loud as the music | 13 of 85 | 6 | at once |
  | 8 dB louder | 47 | 25 | 0.2 s |
  | 16 dB louder | 83 | 77 | 0.9 s |

  Another song fits at such a place by chance in 3 of 100 cases, at some moment of the minute. When another song follows, the old one's name stays some seconds longer than it did, unless the new one is known first.
- The display names the song as long as it is on. If a search ends without an answer it says so once, not again and again while people talk.
- When the song is over, a line goes into the history, if it was heard for long enough to count (30 seconds, or half of a shorter one).
- **Only slices of 20 Hz are made, searched and passed on** (`lib/slicebook`, AudioPrints' `slices_find`). All of them are in memory while the ear listens. Until January 2027 there were some of 160 Hz as well, 10 KB a song: in a library of 39,198 songs the narrow ones alone named 66.0 % of 432 clips in all kinds of noise, both together 66.9 %. A device deletes its wide ones (`Tables/wide.*`) at the next start. To one with an older version it says that it has none (`wide="0"`), and gives none when asked with `w=1`.
    - Before a song is named, 1,000 are picked instead of 200. Without that 4 of 952 names were wrong, all remixes and the like whose right song had been left out; with it none. In 476 clear clips as many were found as without thin prints (457), in 476 noisy ones 363 instead of 375. That was with 1,085 songs and proportionally fewer picks.
    - With 49,910 songs, in keys of their own or backwards, the right one was among the 200 in 97 of 100 clear clips after 17 s and in all after 23 s; in noisy rooms in 77 and 84.
  - **Tried and not built:**
    - *An index:* pieces of 4 s sorted into 4,096 groups that sound alike, and only the likeliest 10 % opened. With 21,700 songs the right one was among the first 100 in 94 of 100 clear clips and 89 noisy ones after 28 s (reading everything: 100 and 96), with 86,800 songs in 95 and 77 (100 and 93). It would read far less for 50,000 songs, but is much more to build.
    - *Every third second instead of a third of the bits:* the same size, and nearly as good.
    - *256 typical patterns* instead of 8 signs: no better.
    - *Packing without loss:* the prints would shrink to about 62 %, the thin and rough ones to 88 %, and they would have to be unpacked for each comparison.
  - The search has 36 KB at hand that should be in the chip's own memory. In the emulator there wasn't so much in one piece, so then it takes PSRAM.
- **50,000 songs on a board: recognition should work.** Going by the emulator and by tests with 49,910 songs:

  | Songs | Read by one search | At 10 MB/s (assumed) | Computing | Right song among the 200 picked |
  |---|---|---|---|---|
  | 1,000 | 0.3 MB | under 0.1 s | 0.15 s | |
  | 16,000 | 4.5 to 5 MB | 0.5 s | 2.4 s | |
  | 50,000 | 14 to 15 MB | 1.5 s | 7.5 s | clear: 97 % after 17 s, all after 23 s. Noisy: 77 and 84 % |

  - Besides that come the 200 to 1,000 rough prints that were picked and 30 to 130 whole ones, some 1 MB. Before a song is named, the library is searched a second time.
  - So with 50,000 songs an answer comes some 10 to 20 s later than with 1,000, and in noisy rooms fewer are found. No names of 50,000 songs were tried from end to end, only whether the right one is picked.
  - What still stands in the way is the memory for the library's own list: see [The library on the card](#the-library-on-the-card-for-50000-songs).
- In the early blocks the last seconds of each song are left out: from there the song would be over before there is an answer. That saves 4 % of the comparing and changes next to nothing in what is found (1,823 instead of 1,824 of 2,168 clips).

| | |
|---|---|
| The print | 36 tones an octave in 16 levels, each 0.48 s: 18 bytes. **9 KB for 4 minutes, about 0.5 GB for 50,000 songs** |
| What 16 levels lose | Nothing that can be measured: 37 to 39 of 39 clips right, 36 to 38 with the full values. 4 levels lose one or two clips |
| Tried with | 1,085 songs, among them many remixes, edits and live versions; 2,168 clips, a sound from each of 271 songs in eight places. The rooms and speakers are computed, not recorded. The settings were found with half of the songs; the other half came out about 3 points lower |
| Found | **84 %, and never another song.** In a room with noise or talk 92 to 98 %, in a hall 92 %, from a tiny speaker 88 %, through a wall 64 %, from a boomy speaker with talk as well 50 % |
| The song isn't in the library | "Not found" in 1,778 of 1,784 cases. The other 6 gave another version of the same song |
| How long it listens | as long as there is something to recognize. Of those it found, half were found within 12 s and 9 of 10 within 22 s |
| Memory while it listens and searches | about 180 KB, half of it in the slower memory, the same for ten songs and for 50,000 |

**How the search goes.** At the start every song is possible. Songs are ruled out block by block while it listens, a new block every 2.4 s:

1. **A new block thins out first.** It only has to fit where the earlier ones did, so it just adds to the scores of the candidates. The worst go. A candidate is a place in a song, 12 bytes; 1,000 are kept, at most 8 of one song.
2. **Then come songs not yet looked at,** as many as fit in until the next block, compared with all that was heard so far. A song that wasn't looked at yet stays possible. A new one has to beat the worst candidate, and that gets harder with each block.
3. Once every song had its turn, the candidates are halved with each block, down to 60.
4. **No answer before every song had its turn.** Then the best one has to be clearly ahead of all others. How far ahead depends on the time: an early lead has to be larger. Copies of the best one, files with the same track ID, don't count as rivals, and the best of those files is taken. Another length or a mastering of its own does count, but there is a second look: if both prints are 80 % alike at the place that was heard, a small lead is enough, the smaller the more alike they are.

- **Nothing has a deadline.** A slow card just gets through fewer songs between two blocks. What is left when a search has heard its 49 s is still read, and then there is an answer.
- **It makes no difference how many blocks the library is spread over,** as long as rule 4 holds: 84 % found with the library read in one go or over four blocks, 83 % over ten, and never another song. Only the answer comes later, over ten blocks after 26 s. In an earlier test that could answer before all was read, a few answers were wrong.
- **What weighs how much: only what changes, on both sides.** The average of each tone over what was heard is taken out, and that of the song over the same steps: the correlation of the two. The prints stay as they are. What is always there says little: a drone, a steady beat, or what the room and the speaker make louder.
  - *Before* 80 % of the average was taken out, of what is heard only. A loud, steady song (drums and bass all the way through) at a real iPhone was then not named for minutes: the fifth that was left fitted every song with a like drone, up to 0.58, and the right one came as far down as place 2,247 of 26,102. Now it is first from 13 of 14 places after 19 s.
  - Taking out all of it on the listening side only found that song, but lost others: 3 of 45 songs were never named in a quiet room, before none.
  - Tried with 26,102 prints and 45 songs in computed rooms, before and now: quiet, half of them named within 12 and 9 s, 9 of 10 within 17 and 15; with noise 5 dB below the music 20 and 17, 35 and 32 s; 2 dB below it 26 and 23, 59 and 44 s, wrong names 1 and 0. With the song itself hidden from the search nothing wrong was named in 90 tries, but for another copy of the same recording under another title. With a smaller lead (0.21 instead of 0.29) 5 were wrong.
  - A song that was named is followed in the same way, by averages over the last 12 s. At that song the old rule was below its limit 31 % of the time, up to 31 s at once, so its name went away; now never. Another song is above the limit in 0.1 to 0.3 % of the moments instead of 1.2.
  - It needs the sums of each candidate's steps, 90 KB for the 1,000 candidates, in the slower memory.
  - The rough and thin prints still go by the 80 %. Without their average they pick no better.
- **A song is compared again when half as much more was heard.** Only its 8 best places are kept, and after 5 s, some of them from before the song began, the right one may not be among them. It was never looked at again in that search, so one of two songs that are nearly the same could be named without the other being followed beside it. In the 45 songs above it changes little: the last name in a quiet room comes after 40 s instead of 51.
- **When a song began** is looked for in all that was heard, also later than where the search began. Listens were written down up to 5 s too long.
- **Before it gives up, a phone or a Mac looks further down:** at 4,000 thin prints and the 1,000 best whole ones. That takes them a moment. A board stays with 1,000 and 100.
- **Speed:** songs are taken to run at their normal speed. A song that is played faster or slower isn't found, and a remix at another speed isn't mistaken for the original.

**What the card has to deliver:** the table above. Before there were small prints every search read the whole ones, 570 MB for 50,000 songs, which would have taken a minute.

- **From Opus packets, without making sound of them (tried, not built in):** the packets are unpacked, and that is where it ends for 800 of a frame's 960 values. The lowest 160 go through one tiny transform, which gives just the 8 kHz the tones need. No full transform, no 48 kHz, no resampling. All songs were turned into Opus and their prints made that way: **38 of 39 clips right in all four noises, the same as from the sound** (with the first search, among 459 songs). On the Mac 68 ms instead of 108 ms for 68 s of music; 59 of them are the unpacking.
  - What it needs: the codec's pitch filter has to be applied, and short blocks handled. Without the filter and with fewer values around each tone it was 34 to 37 of 39.
  - What is in the way: the deck's decoder comes from Espressif as a finished library that gives only sound. The unpacking would have to come from the official Opus source (C, BSD licence).
  - An Opus **encoder** as the way in for the microphone and other formats doesn't pay: for 10 s of sound 9 to 27 ms on the Mac, the tones by themselves 3 ms.
- **Who gets the card:** a processor's time goes by priority, the card's doesn't. So the deck counts how long the card is busy, for the background and for everything else (`app/disk`). The background may use what is left up to 70 % in all; beyond that it waits. The numbers are in the workbench and in the log.
- **Writing the prints:** in pieces of 128 KB, since small writes make a card move whole blocks around. A power cut loses at most the last piece, and those prints are made again.
- **SIMD:** the S31 has it on core 1 only, where the background jobs run. The comparing is one long row of multiplying and adding, 16 values at a time. Elsewhere plain C does the same, and before SIMD is used the first time, both have to give the same sum.
- **Expected on the board, not measured:** listening takes a few percent of one core.
- **Which files are the same recording:** the print of one is laid over the other in pieces of 9.6 s, and it counts how many fit at one common shift. Tried on 1,394 pairs, those with the same title and those that sound alike anywhere:

  | Fits at one shift | Pairs | What they are |
  |---|---|---|
  | 82 to 100 % | 37 | the same recording, often on another album, nine of them under quite another title. One was wrong: two test songs of our own, put together from the same few tones |
  | 25 to 60 % | about 10 | edits, extended mixes and an instrumental of the same recording |
  | below 25 % | all others | remixes, live versions, other songs |

  So a track ID can be joined from about 80 % up, and mixes, instrumentals and live versions stay apart. Joined for the ID, edits stay separate; when a clip is looked for, a small lead over them is enough where they are the same.
- **Copies have to be put together first** (§2). Otherwise two copies of a song are close to each other, and neither is ahead.
- **Which songs were joined isn't synced yet:** the pairs are in `Tables/same.notes`, which stays on the device that found them.
- **Copies are linked, not deleted.** Every file stays on its album, so a compilation keeps all its songs. The copies share a track ID and count as one song for plays and recognition. The workbench's DUPLICATES stays what it is: a list for songs recorded from a phone more than once.
- **Several files of the same recording are one match.** Then the best file is taken: lossless before lossy, then the higher bitrate. Edits, remixes and live versions remain songs of their own, and between those the sound decides. The library picks among files with the same track ID that way.

### How it came to that

**Tried** on a Mac: 39 clips of 10 seconds among 459 songs, with a pretended small speaker, room and noise. No real microphone has been used yet.

| 10 seconds of a song, with | Right song first |
|---|---|
| a small speaker | 92 % |
| and a living room, noise 10 dB below the music | 89 % |
| noise as loud as the music | 92 % |
| talk 5 dB below the music | 89 % |
| talk as loud as the music | 84 % |

With 50,000 songs instead of 459 there are more to mistake it for. Estimated from the same test: 88 % with noise 10 dB below, 70 % with talk as loud as the music.

**How to search quickly.** The clip has to be laid over every place of every song.

| Way | Time for 459 songs, one core of the Mac | Right song |
|---|---|---|
| Compare everything in full | 253 ms | 84 to 92 % |
| A rough pass with half of the print, then the best tenth in full | about 95 ms | the right song is in that tenth for 89 to 97 of 100; not measured to the end |
| Give up a place that can't beat the best one any more | 101 to 176 ms | exactly the same |
| **Give up after a quarter of the clip where it fits badly** | **47 ms** | **the same, in all five tests** |
| An alphabet of 256 typical moments, one letter (1 byte) for each moment instead of 4 bytes | 50 ms, before giving up early | 74 to 92 % first; in the best tenth 79 to 100 % |
| Two letters for each moment (2 bytes) | 72 ms, before giving up early | 79 to 92 % first; in the best tenth 89 to 100 % |
| An index of pieces of the print | 5 ms | 5 to 43 % |
| A larger index: 8 tables, 3 GB for 50,000 songs | | 46 to 48 % |

- **An index doesn't pay here.** Noise changes about a quarter of the bits, so each moment has to be looked up in many places. For 50,000 songs the large index means 30,000 separate reads and 630 MB from the card for each search. Reading all prints from end to end is 240 MB in one go, and finds more.
- **The alphabet is for the first pass:** its scores are worked out once for each clip and then only looked up. With one letter 60 MB are read from the card instead of 240, with two 120 MB. The full prints are then needed only for the best few songs. *Together with giving up early, and with the full check after it, still to be tried.*
- **A rainbow table doesn't fit:** it finds only what is exactly equal, and noise changes a quarter of the bits.
- **Loops and choruses** save little. Leaving out places whose next 9 seconds nearly equal an earlier stretch (up to 25 % of the bits differ) leaves 90 % of the places, or 83 % if the stretches may start at any 20 ms. No song was lost by the first. A dictionary, as in a zip program, finds nothing, because two equal bars never give exactly equal prints. That doesn't make them random: about 30 % of each bit can be guessed from its neighbours and the best repeat.
- **Real values instead of yes and no** recognize no more songs: 92, 89 and 84 % in the three noisiest tests, exactly as with single bits.
- **Compressed from Opus's continuous loudness** (blocks of 1.6 s, transformed and rounded as a sound codec does, size worked out from the entropy):

| 4 minutes in | Noise as loud | Talk 5 dB below | Talk as loud |
|---|---|---|---|
| 4.8 KB, single bits | 92 % | 89 % | 84 % |
| 3.0 KB, compressed | 92 % | 92 % | 76 % |
| 1.0 KB, compressed | 79 % | 74 % | 66 % |
| 0.2 KB, compressed | 15 % | 20 % | 5 % |

  Smaller, but not faster: compared without unpacking, the 3 KB take 349 ms, against 253 for the single bits, which fit the processor better. Good for sending prints between devices, and for the card if reading it is what takes the time.
- **Prints in an order,** so that only the neighbourhood has to be searched. On a line, sorted by what differs most, looking at 28 % of it has the right song among the best 1 % for 43 to 69 % of the clips. In 1,024 groups of similar sounds, looking at the nearest 12 % has it for 56 to 84 %. Everything looked at in the same rough way: 69 to 87 %. So groups beat a line, but noise still puts too many clips into the wrong ones.
- **For the print as it is, then:** single bits, read from end to end, and given up early.

**A better print: the notes.** The one above hears loudness in 18 broad bands. Measured instead: how loud each of the 12 notes of the scale is, whatever the octave.

| Right song first, of 39 clips | Noise 10 dB below | Noise as loud | Talk 5 dB below | Talk as loud |
|---|---|---|---|---|
| Today's print, 32 bits five times a second | 89 % | 92 % | 89 % | 84 % |
| 12 notes, 12 bits five times a second (1.8 KB) | | 89 % | 89 % | 92 % |
| Both together | | 92 % | 92 % | 94 % |
| 12 notes, real values, one step each 0.48 s | 89 % | | 89 % | |
| the same, **only stretches that hadn't come before in the song** (52 % of the places) | **94 %** | | **92 %** | |
| the same for each beat of the music, all places | 79 % | | 82 % | |
| 0.48 s, each step only one of 32 letters | 71 % | | 66 % | |

- **Notes make repetition visible.** For 59 % of a song, the next 4 seconds or so closely match an earlier stretch of it. By the same measure another song, in the best fitting key, matches in 5 %. Cut at the beats and written in 32 letters, exact repeats of 4 beats and more cover 57 % (10 % between songs), and zip leaves 41 % of the size.
- **No musical form is assumed.** Plain steps of 0.48 s did better than steps from beat to beat, since a beat is easily misheard in noise. A repeat is any stretch that is close enough to an earlier one. A song without repeats simply keeps everything.
- **Phrases that return in another key:** a repeat was also looked for in all 12 keys, and kept as the phrase plus its shift. Only 1 % of the places in this library are such repeats, so it saves almost nothing here. Ignoring the key altogether finds 82 to 92 % of the clips instead of 84 to 94 %: one clip fewer in each test. That is a small price for finding a song played in another key, but it means 12 times the comparing.
- **Tones between the 12 notes:** 36 steps an octave, a third of a semitone each, measured from 440 Hz up, with near repeats left out (about three quarters of the places kept): 94 % right with noise 10 dB below, 97 % with noise as loud, 94 % with talk 5 dB below and 94 % with talk as loud. The same measurement folded into 12 steps gave 87, 92, 89 and 92 %. It assumes no scale and no exact tuning, but takes three times the values. Moving the 12 steps to each song's own tuning did not help (84 to 89 %). Not tried: a recording played slightly too fast or slow.
- **Not known yet:** how coarsely the 12 values can be stored (one of 32 letters is too coarse), how much room leaving out repeats saves (the places overlap, so it is less than half), how it does with 50,000 songs, with music that has hardly any notes, and with a real microphone. Differences of 3 to 5 % are only one or two of the 39 clips. The notes were measured from the decoded sound. Since then they have been read from Opus packets just as well, see above: the steps of 25 Hz are too coarse only within one packet, not over several.
- **It doesn't replace the print for the track ID:** a mix and its instrumental have much the same notes, and are to stay apart.
- **Listening all day** must not mean searching all day. Once a song is known, the next seconds are only checked against the place where they should be. As long as it isn't, each new second is added to the scores of the best candidates. A full search comes only when neither fits, and none in silence or talk. *Not tried yet.*
- **For the board:** whole numbers instead of floating point, Espressif's DSP library for the spectrum, and the S31's SIMD instructions to compare many bits at once. How long a search takes there, most of it reading the card, can only be measured on one. A small library's prints could stay in its memory (1,000 songs: 5 MB of its 16).

## 3. Origin instead of source

One record for each song (track ID): **what** (radio, server, Bluetooth, imported, live, soundscape), **from** (the station, the phone, the server), **which device**, and **when**. It is written once, when the song first enters the group. If two devices claim it, the earlier one is right. Copying a song between devices never changes it.

So the phone says *Recorded from WNYC on Kitchen Deck, December 22*, even when the phone doesn't have the file. The library's *Sources* shelf becomes *Origins*.

## 4. How it is stored: nobody edits another's file

Each device only adds lines to files of its own, and keeps copies of the others':

```
Sync/
├── kitchen-3f2a/2026-12.tsv      written by the kitchen deck only
├── iphone-91bc/2026-12.tsv       written by the phone only
└── mac-07de/2026-12.tsv
```

- **Syncing (built, `net/share` and `net/group`: history and play counts between the apps) is asking "what do you have after byte 41200?"** for each file. A device asks once a minute, and tells the others at once when it has written something. It takes 12 KB of memory: a piece, and the other's list, which goes to the card only if it is longer than 8 KB. When nothing is new, nothing is written at all: `test/host/test_idle.c` lets three Tape Decks sync and then sit there, and counts what they ask each other and which files they write. iOS stops an app some seconds after it has left the screen, unless it plays, records or listens: the iPhone app then leaves the network, so that nobody waits for it, and asks at once when it is back.  Cut off halfway, it goes on from there. Nothing can conflict, and nothing is sent twice.
- **News travels through others.** A board that was off for a month gets it all from whichever device it meets first. No device is in charge.
- **History** shows all files together, by time. An entry can say where it was played.
- **Tapes and mixes (built: `lib/tapes`, only in a group; not tried on a board).** The `.m3u8` file stays what plays. Two kinds of comments in it say which tape it is, in which version, and which song (track ID) each line is, so nothing else has to report a change: about once a minute, and at once after a change on the screen, the files are compared with that. What is new is written whole to `Sync/<device>/tapes.tsv`, with the version it was made from.
  - From everyone's files each device works out the same tapes. A version that nothing was made from counts. If there are several, the latest wins, and the others become tapes of their own with an ID made from theirs, so two devices that settle it at once make the same one.
  - A new name on one device and new songs on another go together. Of two new names the later one stays, without a second tape. A change beats a deletion.
  - A line plays its file, else the best file of that song, found by its ID or by artist, title and length. A song that isn't here stays on the tape without a file.
  - Deleting a song's file takes it off no tape of the group. *CLEAN UP* in the workbench does.
  - Tapes with the same name and songs, made before the devices met, are one tape. Others of one name are told apart by the device. Recorded tapes carry their number and device, so no recorder adds to another's.
  - A tape is left alone while something is being recorded on it, and so is whatever the lines don't explain: if a device's lines are missing for a while, nothing is deleted.
  - Not yet: naming one particular file on a tape.
- **Saved filters (built: `lib/filters`, used by the search screen).** A saved set of filters has no name: it is what is in it. `;Open=2` at its end is how far the list is opened. Saving it and taking it away are a line each in `Sync/<device>/filters.tsv`, with the time, and the latest line about a set counts. A song or artist in it is given by a track ID, so that it means the same everywhere.
- **What songs sound like (built: `lib/sounds`, `work/listener`).** Each device adds the records of the songs it listened to to its own `Sync/<device>/sounds.rec`, and reads those of all, so a song needs to be listened to only once in a group. A device that is done with its own songs fetches those of another one that is there, one that nobody has listened to yet, and deletes the file right after: the Mac has few songs of its own but is much faster than the phone. The tables made of them (`lib/fits`) are each device's own.
  - **Prints come along (built: `work/borrowed`).** The boards make none, but they keep those of the others and pass them on. So the prints of a board's songs are made of the same file while it is here to be listened to, and what is without them after that is fetched for them, on a device that is plugged in. Any deck then gives the others those prints too, also the one of its own copy of the song (`tapeDeckPrinted` in `server/own`). The newer slices (`TD_SLICES`) aren't passed on: each device makes its own.
  - **By track ID,** as the file IDs are different on each device. When two songs turn out to be one, the record of either counts for it.
  - **Who listens to what:** each song has the devices that listen (those that have written a record) in an order of its own, which all of them work out alike from the IDs, without asking each other. A device first does the songs that have it in front, then those that have it second, and so on, so what a slow or absent one leaves is shared out among the others. So a device on its own still gets through all the songs it has files for.
  - **Last in a meeting,** after plays, covers and lyrics: about 30 MB for 26,000 songs. A meeting that breaks off goes on from there the next time.
  - **Nobody is woken for it.** It isn't counted when two devices look whether they are alike, or a sleeping board would be woken for every song that a phone has listened to. A board gets it when it syncs anyway.
  - What others sent is taken in every ten minutes at most.
  - Erasing the history leaves it alone.
- **Things that change** (a tape, a name, a station) are lines too: *this tape is now these songs*. The latest line wins. If a tape is changed on two devices before they meet, the later one stays, and the other is kept as "Road Trip (iPhone)" so that no work is lost.
- **Erasing the history (built)** gives the device's folder a new *edition*. Whoever has copies of an older one throws them away, so a device that was off doesn't bring them back.
- **Deleting** is a line as well, or a device that was away would bring the thing back.
- **Play counts** are added up from history while it is read at start-up, which happens already for the shuffle. That is about 4 bytes of memory for each song, and no new file. Everything written so far counts.
- **Clocks:** a board without a coin cell forgets the time. A device never writes an earlier time than the latest it has seen, and boards take the time from the group.

- **Covers and lyrics go along (built: `lib/extras`, `net/share`; not tried on a board).** After the lines, whoever asks goes through the songs the other device has written down (`songs.tsv`, and `extras.tsv` for what it found online later) and asks for what it lacks itself, one thing at a time and in pieces of 4 KB. How far it got is kept (`Known/.<device>.at`), so each line is looked at once.
  - The sender takes the cover from the song's file, else the one beside it (`Song.jpg`, or `cover.jpg` in the album's folder, if that has no other album's songs). It is asked for with the word `art`: with `cover`, as it was until December 2026, a device gave a mixed folder's one picture for all albums in it. Such covers are dropped once from `Known/`, and asked for anew (`Known/.renewed2`; a second time in January 2027, since some had been put beside songs and went on from there). Up to 40 KB it goes as it is. A larger one is made small and sent as a JPEG of its own, by the encoder the machine has: the S31's hardware, or that of macOS and iOS.
  - If the receiver has the song, it is saved beside it as if it had been found there, and one that is there is never replaced. Else it goes to `Known/` (§7).
  - The answer names size and checksum first. If the same picture has just come for another song of the album, it isn't sent again.
  - Timed lyrics go before plain ones, and to a file only if it is as long to within a second. For a song the other doesn't have, the length is written into the lyrics.
  - What comes is written to a file of its own, read back and compared with its checksum, and only then given its name. If it breaks off, that one is asked for again.
  - At most 100 at a time, then the history has its turn again, so plays never wait long for a large library's covers.
  - So a cover or lyrics looked for once, on any device, are there on all of them. **Not covered:** a cover put beside a song by hand after its line was gone through; and a device passes on only its own songs' covers, not a third one's.

**Size:** about 150 bytes for each play, so 120 songs a day on all devices together are about 7 MB a year.

### Text files, or SQLite?

SQLite is as solid as its name, and songs, files, plays, tapes and origins are linked the way a relational database likes it. It was tried with 50,000 songs and 365,000 plays (10 years), its page memory held at 256 KB:

| | Measured on the Mac |
|---|---|
| Memory for everyday questions | about 0.4 MB; 1.5 MB to count all plays |
| Memory to add ten years of history at once and sort it | 36 MB: too much for a board, so it would have to be done in small steps |
| The database on the card | 61 MB |
| Writing down one play | 24 KB in 15 writes, waiting for the card 4 times. As a line of text: about 150 bytes |
| A month of history | 336 KB read |
| *Most played*, counted anew | 35 MB read, 1.8 MB written |
| Its code | 590 to 750 KB by [its own figures](https://sqlite.org/footprint.html). The firmware has 3 MB to spare |

- **It can compare prints:** a function of one's own in C, `ORDER BY print_match(print, :clip)`, worked at once. It goes through all prints, a row at a time, with little memory.
- **It doesn't sync by itself.** Two databases can't simply be copied over each other; lines that are only added can.
- **On a card without a journal of its own** (FAT) SQLite is safe only as far as the card tells the truth about what it has written ([how to corrupt a database](https://sqlite.org/howtocorrupt.html)).

- **It would save memory.** The library was kept in memory whole then, about 270 bytes a song on a board: 50,000 would have taken 13.5 of its 16 MB. SQLite reads what it needs from the card.

**Tried again, with less memory:** the 36 MB above came from the way that test was set up. With small settings SQLite added the same songs and plays with 0.3 to 0.4 MB, needed 1.3 to 1.5 MB to sort them for an index, and 0.3 to 0.4 MB for *Most played*. (The Mac's copy ignored the hard limit it was to be given.)

### Or tables that flow together

Each table is a file kept in order. A question is a graph, like the one sound flows through: the tables are its sources, and rows run through small steps that read, merge, add up, join or keep the first 100. Nothing is loaded first. One table feeding several branches at once has not been tried yet. Tried in 60 lines of C with the same 50,000 songs and 365,000 plays:

| | Flowing tables | SQLite |
|---|---|---|
| *Most played*, the first 100 | **9 KB** of memory, 1.5 MB read | 0.3 to 0.4 MB |
| One play more | a line added at the end; the next question merges it in, with 15 KB | 0.3 to 0.4 MB |
| Sorting everything once | 76 KB | 1.3 to 1.5 MB |

- **No SQL:** nothing is taken apart, understood and planned while the deck runs. Each question's graph is laid out in C. That saves the code and the memory for it, but nobody picks the best way by itself: fine for the handful of questions the deck has.
- **What it costs:** *Most played* reads its two tables from end to end each time. A question by another order (by artist, by date) needs a second small file in that order.
- **What exists already:** [EmbedDB](https://github.com/ubco-db/EmbedDB) (C, BSD licence, from 4 KB of memory) has just such steps: select, add up, join. Rows must go in in rising order, it doesn't merge several files, and it promises nothing about a power cut. [SQLite's LSM store](https://sqlite.org/src4/doc/trunk/www/lsmusr.wiki) merges and survives power cuts, but has no such steps and isn't offered by itself. [loxdb](https://github.com/Vanderhell/loxdb) has neither merging nor joining.

**So:** the text files stay what is kept and synced, and can be read in 50 years. Beside them each device keeps tables that flow together, instead of SQLite. If one is damaged, it is made again from the text. The steps are our own: merging files, the heart of it, is what EmbedDB doesn't do.

**Built: `components/streamdb`, and with it the play counts, `lib/plays`.** Until now every start read the whole history. Now a table keeps the sums, and how far each of the history's files has been read:

```
plays.tbl ───────────────────┐
new lines of the history ─ sort ─ merge ─ sum ─ tee ─ merge ─ sum ─ to the library
                                            │      │
                              new plays.tbl ┘      └─ sort ─ lines without a date
```

| Ten years: 365,000 lines, 56,000 songs, on a Mac | Whole history | From the table |
|---|---|---|
| Read from the card | 56 MB | 6.3 MB |
| Memory | a line | about 110 KB; 930 KB the first time |
| Time | 0.4 s | 0.03 to 0.08 s; 1.3 to 1.8 s the first time |

- **The same counts** as from the whole history, after torn lines, zeros, files that were shortened, changed, deleted or came from another device, a table damaged in 120 places, and power cuts while it is replaced.
- **A table is replaced only once the new one is whole,** and only after 16 KB of new lines, some 80 songs. Until then the few new lines are read again.
- **If the card is full,** the deck reads the whole history, as before.
- **The library puts *Most played* in order itself,** in memory, where its songs still are. The steps for picking, joining and the first 100 come with the first question that needs them.

### The library on the card, for 50,000 songs

**Done: the paths, the titles, the list of prints, and what an album's songs have in common.** The library's list of songs was the last large thing that was kept in memory whole, and it grew with every song:

| In memory, for each song on a board | At first | Now |
|---|---|---|
| The song | about 270 bytes | 24 bytes |
| Its places in three lists, and to find its file | with that | 17 to 19 bytes |
| Its part of what the album has in common | with that | about 14 bytes |
| Prints | 58 bytes | 7 to 11 bytes |
| **50,000 songs** | **16 MB** | **about 5 MB** |

The 24 bytes are the track's number, its row in the table, what its album has in common, its place by title, and its track number and marks. The file's number, its length and its date are read from `songs.tbl` when wanted; `files.tbl` finds a song by its file and `paths.tbl` by its folder and name, so the table of paths that was in memory is gone. The other rows and the sum were worked out before that and not again.

A board has about 8.6 MB free with a small library, and 3 of them have to stay free for everything else. So 50,000 songs should fit; it was full at 17,000 at first. That is worked out, not tried on a board. On a Mac, where a pointer is twice as long, 50,000 made-up songs went from 294 to 198, 149 and now 108 bytes each.

**How the paths are kept** (`lib/library`):

- They were in the index all along. Now a song has only the place in there, its folder, which it shares with the others in it, and a number of 64 bits made of its path. That number finds a song by its path without reading anything, so a start with 50,000 songs still only looks at the folders.
- A path is read when a file is really opened: to play it, for its cover, lyrics, print or a tape. Lists on the screen don't need it.
- New songs keep theirs in memory until the index has it, 2,000 at most while a card is read, and all of them only if the card can't be written to.
- What is read is checked with that number. If the index is damaged or gone while the deck is on, a song has no path until the next start, but never a wrong one.
- A music server's songs keep theirs in memory: they aren't in the index.

**The files of slices** (`lib/slicebook`, `lib/book`): a song's slices lie one after the other in `narrow.tbl`; where each song's begin is in `narrow.list` beside it, 24 bytes a song. In memory are 5 to 9 bytes a song, which find its row. Songs are only added, many at once. A `.list` is made of its `.tbl` when it is missing or damaged. `twins.tbl`, of what a song is a copy, is such a file, too.

**Who has which slices** (`tapeDeckSliced`, `server/decks.c`) is a list that only gets longer, 24 bytes a song: 800 KB from a large library. So each device keeps in `Tables/sliced-<deck>-<0 or 1>.tbl` how far it has looked through another one's list, and the rows whose song it doesn't know yet, and asks only for what has come since. After a start it asks for the last page once more, to see that it is still the same list; once a week, or if that page is another one, for all of it.

**The songs of the group's other devices** (`lib/library`, `server/decks`) are rows of the same tables since 2027-01-01, not a list in memory. A board whose phone had 34,000 songs had run out of memory and started over.

- **Only what was added to a list is read**: where the last look ended, and a sum of what was there then, are kept. Those lines are sorted by song, as the library's table is, and of two lines about a song the later counts. A new edition of a list is read from its beginning.
- **Who has a song** is 16 bits a song, in memory and in `Tables/lent.tbl`. It is written after the songs and has a sum over them, so after a power cut between the two, or damage, all lists are read again; nothing is written for a song that is as it was.
- **A song that is on this card as well keeps its row** and is passed over. Deleting the card's file brings it back without reading any list.
- **Many new songs at once** don't wait in memory: their rows are made one by one, sorted with at most 1 MB, and merged into the tables.
- With the real lists of a phone (34,434 songs), a Mac and another phone, on a Mac: the same songs, names and devices as before, 2.5 MB instead of 7.1, 0.6 s the first time and 5 ms at the next start. On a CoreBoard-1 with a USB stick, which has 1,596 songs of its own: 33,158 of the others' came in within four and a half minutes, with 8.2 MB of PSRAM free after it, and at each start the library is there after 3 s.

**What an album's songs have in common** (`lib/library`): artist, album, genre, folder and the sort of file are in memory once for all songs that have the same, and a song points to them.

**The songs** (`lib/library`): `Tables/songs.tbl` is a list of `streamdb/flow` with a row for each song: path, title, size, date, IDs, and its tags. It took the place of `index.bin`, which is read once more and then removed.

- **A change is a note.** A new song, a new name, a song that is gone: each is one row added to `Tables/songs.notes` and brought to the card at once, about 260 bytes. Nothing else is written for it. With 50,000 songs that took 1.2 ms on a Mac.
- **The table is written anew** from itself and its notes when there are more than 128 notes and a 64th of the songs, about 900 at 50,000: read once from first to last, merged with the sorted notes, the last row of each song kept. The 13 MB of 50,000 songs took 0.16 s on a Mac. While a card is read for the first time it waits for more, 1,024 and an 8th, since songs come by the thousand then.
- **At a start** the table is read once, and of a song with notes the last one counts. Those songs stay in memory until the table is written again, so at most some hundreds do.
- **After a power cut** a note that was torn off is skipped, and a table that was just being replaced is whole under one of its two names. A table that is damaged otherwise is thrown away, and the card is read again as if for the first time.
- **Two songs that are one** are a pair in `Tables/same.notes`: this track ID is that one from now on. No file's row is written anew for it. Whoever reads a track ID gets the one that counts.
- **Not measured on a real card.** A path or title read alone is now a piece of the table of up to 64 rows, about 17 KB at 50,000 songs, where it was 4 KB before.

**The orders** are tables too, so that memory needs no list of all songs: `Tables/titles.tbl` (by title), `Tables/order.tbl` (as the shelves have them: artist, album, track) and `Tables/tracks.tbl` (by song, the best file first). Each row's text is made so that plain byte order is the order wanted. Memory has only the songs these tables don't have yet: new and changed ones, and those of a server or another deck. Once there are more than 32 + 1/64 of the library of those, the three tables are written anew in one pass each. A table that can't be read is dropped and made again; until then all songs are in memory, as before.

**How often a song was heard** is `Tables/heard.tbl`, made from the history at each start: a row for each song heard, with the count and when last. What is heard after that is in memory until the next start.

**What plays** is said, not listed (`lib/pick.h`): a few *picks*, each of which takes songs by something they have: all of an artist, an album, a genre, a title, words as the search takes them, a tape by its name, or a plain list. A name is matched whole or by its words. The tape that plays is the songs of all picks, pick after pick, each song once. A pick can also leave out: what it takes is dropped from what the others give. And a group of picks can be given the order of a shelf (`picks_in_order`): it is then read through that shelf's table as one, so the mix plays as the list that was looked at last has it.

**Nobody holds that tape**, in memory or on the card (`play/play_queue`). The player has the picks and where it stands. Kept are the song that plays and the 31 after it, which is what a screen shows; when others are needed, the picks are read again from the library's tables. So a song that comes to the library, or to a tape that was picked, is on what plays without anything being updated. In order, a song's place is its number as the picks give it. Shuffled, it is a number between 0 and 2³², made from the song and the shuffle's seed, later the more lately the song was heard (as `heard.tbl` has it, which stays the same until the next start). So a song that is added goes between two others and one that is removed leaves a gap; nothing else moves. Row 20,000 of a shuffled tape is found by counting how many songs have a place in each 1024th of the range, then reading from there: two readings, and nothing sorted.

**A list on the screen** of what picks take (`pick_view` for one, `picks_view` for several) reads the order table from where it stands, forwards or backwards, and keeps nothing of what it has passed.

- **A list by title** reads its lines from the table, where they are beside each other: a screen of them is one or two short reads.
- **A title that is known, or a letter,** is found by halving: some 16 looks, most of them short reads.
- **A part of a title** can be anywhere in it, so the search reads all of them, from first to last. How long that takes with 50,000 songs on a real card is open.
- **Sorting** the other lists doesn't read titles: a song's place in the order by title stands for it.
- **New songs come in batches.** While a card is read they are collected, up to 2,000. A batch is sorted in memory and then merged with the table, which is read once from first to last and written anew on the way. One by one, each song took some 16 looks all over the card: for 12,000 test files on a Mac 280,000 reads and 1.1 GB, now 1,800 and 2 MB. A small library shows its first songs after a few seconds. If the power goes, only the batch has to be read again.
- **The table is also written anew in the background** when enough songs aren't in it, renamed ones for example. Until then their titles come from the index. When it is missing, damaged or older than the index, it is made again; each title is checked against the index at the start.
- **Also in the index only:** the full track ID, size, date and where the song's line in `songs.tsv` is. Memory has a number of 64 bits made of the track ID, and one of 32 bits made of size and date, to see whether a file has changed.
- **A song that changes** is in memory until the index is written.

**What is still open:** how long a card takes for all this, above all while something is recorded. That can only be tried on a real board.

- **One engine for all of it, not a file format for each purpose:** StreamDB (`components/streamdb`), the tables that flow together, which runs the play counts today. Memory goes to the rows on their way, never to the library. What it could do: read, merge, sort, add up, branch off. **What it has, of which the library uses the lists:**

  | Step | For |
  |---|---|
  | Rows with more columns than a text and two numbers (`flow_add_text`, `flow_add_num`) | songs, files, prints, origins |
  | Pick rows by any column, and make others of them (`flow_pick`, `flow_map`) | search, *only this genre*, *added this week* |
  | Join two tables (`flow_join`) | plays with songs, files with their track IDs, tapes with what is still there |
  | Any row by its number, and from a place on (`flow_list`) | every list on the screen, scrolling both ways |
  | A sparse index: where each block of a table begins. 1,024 marks at most, 16 KB (`flow_list_find`) | to go to a letter or an ID without reading the rest |
  | New rows and deleted ones in a small file, merged in later (`flow_note`, `flow_latest`) | changes at once, without writing everything anew |

  Tried with 50,000 made-up songs, on a Mac (a card is slower; the memory is the same on a board):

  | | Time | Memory | Files open |
  |---|---|---|---|
  | Sort all songs into a table | 145 ms | 104 KB | 5 |
  | Read it with 1,800 changes | 14 ms | 90 KB | 3 |
  | Make the list by title | 145 ms | 108 KB | 6 |
  | Any row of that list | 0.01 ms | 22 KB | 1 |
  | Where a title begins | 0.03 ms | the same | 1 |
  | Search all titles for a word | 12 ms | 1 KB | 1 |
  | Join 100,000 plays with 2,500 pairs of tracks that are one, and add up | 210 ms | 104 KB | 6 |

  Each piece of a list has a checksum of its own: of 400 damaged files none gave out a wrong row. A change that a power cut tore apart is passed over, and the ones after it count.

- **Joining track IDs is such a question, too.** That two songs are one is a row in a table, *song A is song B*. Files, plays and tapes keep the ID they had, and the join puts the one in place of the other while reading. So nothing is written anew when a pair is found, not even with 50,000 songs, and it can be undone. Between devices these rows are merged like all others.
- **What it can't be:** as quick as memory. A sorted list needs its own small table, or each look at it would sort anew; the deck makes those in the background.
- **How to go about it:** first the paths (done); then the missing steps of StreamDB, tested by themselves (done, `test_flow`); then the list of prints (done), what songs have in common (done), and the titles with their order (done). What is left is measuring on a real card. Each step makes room for more songs and can be tested by itself, always with 50,000 made-up songs and with as little memory as a board has.

## 5. Groups and pairing

A group is a name and a long random **group key**. Whoever has the key belongs to it. Two groups on one Wi-Fi don't see each other's music, and can't wake each other's boards.

- **A board joins (built, not tried):** *Settings › Tape Deck group › PAIR WITH A QR CODE* shows a QR code for two minutes, with a key made for this once. *ADD A BOARD* in an app scans it, finds that very board over Bluetooth LE, and gives it the group's code, sealed with that key.
  Nothing is typed, and the system's own Bluetooth pairing isn't used: the board says it has neither keys nor a screen (*NoInputNoOutput*), and all of the security is Tape Deck's own. The iPhone's Camera app can scan it, too; then Tape Deck asks first. Without a camera, the group's code can be typed on the board.
- **An iPhone, iPad or Mac joins (built):** *Settings › Tape Deck group* starts a group and shows its code, 16 letters and digits (80 bits by chance), also as a QR code. The others type it, or scan it with *SCAN ITS QR CODE*. The iPhone's own Camera app
  reads it, too: the code is a link, and since any web page can have such a link, Tape Deck asks before it joins.
- **On the network (built):** the devices find each other with Bonjour under a name made of the key, which doesn't give the key away. Everything they say is sealed with ChaCha20-Poly1305 (NetKit's `seal`), under a key made anew for each connection from the group's
  key and a random number of each side.
- **One pairing for each device**, not for each pair of them: any member can then wake and talk to all boards.
- **Leaving:** taking a lost device out means a new key for the others.

### The protocol is fixed

An app with it is in the App Store, so devices with **version 1** will be around for years. What they say to each other, and the files they pass on, stay as they are. The host tests fail if a byte changes: `test_protocol` replays a whole meeting written down in `test/host/protocol_v1.txt`, from either end, with what goes over Bluetooth and what is made of the group's code; `test/host/shape.h` has what a line of each file looks like. **Don't make those anew to get a test to pass.**

- **Its version** is in the first four bytes of each connection, `TDG1`. Records of what songs sound like begin with `SND2`, and say which model made them. The other files have no number: there the name of the file is the version.
- **Something new to ask for** is a new word. An older device answers `?` to words it doesn't know, and whoever asks takes that as "it has none". That is how lyrics, the time and *who has what* came in.
- **Something new to pass on** is a file with a new name. An older device leaves out names it doesn't know. It doesn't pass them on either.
- **A line in an existing file** keeps its columns, their order and their meaning. If something else is to be in it, that is a new file, and the old one goes on being written.
- **If the pieces themselves have to change** (sealing, lengths, the first bytes), that is `TDG2`. A device that knows it still answers `TDG1`, and asks with it when the other one hangs up on `TDG2`: version 1 hangs up on everything else without a word, so it can't say that it is older.
- **What isn't part of it:** the tables in `Tables/`. Each device makes its own from those files, so they may change with any version.

### Version 2 (a plan; its first step is built)

What a group of an iPhone, two Macs and a Pixel with 34,000 songs showed, and what version 2 does about it:

| Now | Measured | Version 2 |
|---|---|---|
| A cover that was sent can't be taken back. A wrong one spread for a week, and each device had to drop all it had been sent | 33 songs with another album's cover | `covers.tsv`: for each song which picture it is (a checksum) and where it came from. Another one replaces it, and a line can take it back. What was put beside a song by syncing is noted, so that it can go, too |
| After a meeting a device only knows that something came, and looks through everything | | Who takes the files in is told which device's file grew, and from where to where: only those lines are read, and only what they are about is made again |
| Files only grow. To shorten one, all of the device's files have to start anew | `have.tsv` of the iPhone: 8.7 MB, of which 4.6 still count | An edition for each file, not only for each device. A list that is half out of date is written anew, one at a time and never the history |
| Text goes as it is | The iPhone's history, songs and list: 26 MB | Packed in pieces of 4 KB, each by itself: 30 to 48 % of the size, about 10 MB. The board needs only the unpacking to begin with |
| Prints of the old kind are passed on | about 10 KB a song, 260 MB on the Pixel | **Gone from syncing entirely** (decided by the user, January 1, 2027), also towards devices of version 1: they aren't given out, asked for, or made of other devices' songs, and those that came from others are thrown out. Slices take their place. They go to everybody: about 1.4 KB for 4 minutes, some 50 MB for 34,000 songs. **Built** |
| Headings of the library say `iphone-b0cc` | | **A name for people:** each device writes the one it has in its system's settings (a board: the one in its own) to `name.tsv` beside its files: a new line when it changes, and the last one counts. It goes along with whatever else there is to sync. The library's headings and the group's page show it, two of one name with the digits after it: *iPhone (b0cc)*. Folders and everything else go on using the short one, so a device can be renamed at any time. An older version doesn't send the file, and is shown by its kind, *iPhone (b0cc)*; in the list it reads the file's size as 0, so it doesn't keep asking for it. iOS tells an app only "iPhone" or "iPad", but the phone's host on the network has its name (*Annas-iPhone.local*): whoever finds it there makes *Anna's iPhone* of it and keeps that for itself (`Sync/.hosts.tsv`). **Built** (`lib/names`) |
| A device that is gone for good leaves its songs in the group | | A line that says so, written on any device of the group |

- **Version 1 goes on being answered.** All of this are new words and new files, as above: an older device says `?` or leaves the file out. So the first four bytes stay `TDG1`, and a new word, `can`, tells what the other one knows. Old files go on being written as long as a device of version 1 is in the group.
- **Left alone:** the group, its code and key, pairing and waking.
- **Steps,** each tested and usable by itself: 1. slices in the apps and in syncing, and in the same step the old prints out of it: on their own, the apps would no longer know a song by ear that only another device has; and the devices' names; 2. covers that can be corrected; 3. only what changed is taken in; 4. packing, and files that are written anew; 5. devices that are gone. The recorded meeting of version 1 has to pass after each of them, and version 2 gets one of its own.
- **Slices have taken over from the old prints everywhere** (the user's goal, January 1, 2027), not only in syncing. **Built:**
  - **The ear** of the phones and Macs uses them. The boards have no ear at present (`TD_NO_EAR`).
  - **Who makes them:** phones and Macs. A new song's are made while the model listens to it, in one decoding; songs that were listened to before get theirs by themselves. Songs of a board are fetched from it, and it gets their slices. Devices that make their own do so for themselves.
  - **Which files are the same recording:** §2, `work/twins`.
  - **Where a song's parts begin** needs no stored print: SongParts measures the tones itself while the model listens, and keeps nothing of it.
  - `prints.tbl`, `list.tbl`, `rough.tbl` and `thin.tbl` are deleted, on every device.
- **A device of version 1** recognizes only its own songs after that. Everything else goes on as before.
- **Open:** how long the S31 takes to unpack 10 MB.

### In the field: a board makes its own Wi-Fi (built, not tried)

Without a router or the internet, a board can be the network the others meet on.

- **Switched on by hand**, on the group's page (*WI-FI*), or by an app over Bluetooth LE (§6, *USE A BOARD'S OWN WI-FI*). The board makes a Wi-Fi access point with WPA2, and ESP-IDF's DHCP server gives the others their addresses. The board itself is 192.168.4.1. What it costs in internal memory while it runs is to be measured.
- **Joining:** the page shows a second QR code, the usual kind for a Wi-Fi network, which the iPhone's Camera app can join by. The name and password can also be read and typed. Both are made from the group key (`share_wifi`), so other boards of the group need neither: they join when they see it, after their saved networks.
- **On a usual Wi-Fi, too:** the board knows that one's name and password as well, so the same page can show its QR code, to bring a phone or a guest onto it. Only after a tap: whoever scans it has the password.
- **Finding each other:** the apps have Bonjour from the system. A board has to ask and answer by itself; MiniMDNS's `mdns_ask` can ask already, answering came with this step. The boards need that on any Wi-Fi. **Built:** `net/mdns_say` answers, `net/group_find` does both for the group; tried on a Mac against Apple's Bonjour, both ways.
- **Syncing is the same** as on any other Wi-Fi, sealed with the group key. Being on the board's network alone gives nobody anything.
- **One board makes the network, the others join.** To begin with, that board leaves its usual Wi-Fi meanwhile, so no radio or music server on it.
- **It goes off by itself** once nobody has been on it for 10 minutes, to save the battery, and the board goes back to its usual Wi-Fi.
- **To be tried on a board and an iPhone:** whether the phone stays on a network without internet, how many devices fit, and Wi-Fi beside Bluetooth sound.

## 6. Waking a board's Wi-Fi

*Built, not tried: NetKit's `wake` (what is said), `bt/bt_near` (the board), `mac/near.m` (the apps).* With Bluetooth LE characteristics:

1. A board in a group advertises a short tag made from the key, and a number for all it has, about twice a second (every 546.25 ms, and every 152.5 ms while it shows its QR code). **Only while it is awake:** on a charger always, on battery while its screen is lit. Asleep its Bluetooth is off, and nobody can wake it.
   **Not while its network stays by itself:** because the cable is in, because it is plugged in, or because the deck itself needs the network (with the Wi-Fi on *Always* it does all the time; one without a screen is always set so). With the Wi-Fi on *Prohibit* it doesn't advertise either, as nobody could be given what they ask for. Then the others find it by Bonjour. It advertises again as soon as only another device's request keeps the network going, so that it can be asked for more, or when it has been on no network for a minute, or is one itself. While it doesn't, it can't wake an iPhone whose app is in the background, and can't be asked over Bluetooth to make its own Wi-Fi.
2. The app connects and reads the board's state: whether its Wi-Fi is on, whether it is busy, and a random number.
3. It writes back *on, for ten minutes*, sealed with the group key and that number. A stranger can't make one, and an old one can't be sent again.
4. The board joins the Wi-Fi, and the app finds it there like any other device of the group.
   - **Which Wi-Fi** the request says, too: the shared one, or, if the two can't get on the same one, the board's own (§5, *In the field*). Then the board starts its access point. Its name and password don't need to be sent: the app knows them by the key, and shows them.
   - The app asks for the shared one by itself, for a song or *SYNC NOW*, and for the board's own only when the user taps the button. The user then joins it with the QR code or by typing the password.
5. The board lets go of the Wi-Fi ten minutes after the last request, through the "who needs the Wi-Fi" list that is there already (`net/net_hold`).

**When a board has its Wi-Fi on for the group:** on a charger always; on battery while it syncs with one that is near, for 10 minutes after *SYNC NOW*, a borrowed song or being woken, and while the radio, a server or its own network needs it anyway. When it is off by choice, the others' songs don't turn pale on it.

**When a device syncs by itself** (`net/unsent`, tested on the Mac with two copies): only if both are true: another device is near, and one of the two has something the other lacks. Then it takes a handle on the others (`net/reach`), and lets go as soon as they are alike.

- **Who has what** (`net/knows`): each device keeps a table of how far every other one has come with everybody's files. It comes from the list a device sends when asked, from what it has fetched here, and from what others know of it, which they pass on. So the phone learns that a board got its news from the Mac. The table is on the card (`Sync/.knows.tsv`).
- **Who is near:** on the Wi-Fi by Bonjour, once a minute; boards over Bluetooth, too. A device that is far away costs nothing, however much it lacks. It gets everything when it comes near, from whichever has it.
- **A board says in the air what it has,** as a number of 8 bits. Who hears it compares that with the table, and knows whether waking it is worth it. One time in 256 a change goes unseen, until the next one.
- **With the handle,** a board turns its Wi-Fi on and doesn't fall asleep; an app wakes a board that is near. Two boards on battery hear each other, and each turns on its own Wi-Fi. A board can't hear an app: there the app has to hear the board.
- **Not for each song:** while it plays or records, a device collects for up to 10 minutes. Once it stops, it goes ahead after 10 seconds.
- **Near, and yet it doesn't work:** an attempt lasts 90 seconds at most, and the next one comes after 5, 15 and then every 60 minutes.
- **Gone for good:** a device nobody has seen for 90 days is no longer named as waiting. If it comes back, it gets everything all the same.
- **A board on battery that sleeps** isn't found at all. It syncs when somebody wakes it and another device is near.
- **The iPhone listens in the background, too** (built, not tried): iOS looks for boards while the app is asleep, at a pace of its own, and wakes the app when one turns up. If the board or the phone has something new, the app has the board turn its Wi-Fi on and syncs, for 26 seconds at most, and sleeps again. iOS tells of each address only once while it listens, so a board takes a new address when it has something new, and at no other time, or it would wake the phone for nothing. iOS may start the app again for this after ending it, but not after the user has swiped it away.
A board that is recording a phone over Bluetooth says *busy*, and is asked again later: Wi-Fi and Bluetooth share one radio, and a recording can't be repeated.

Apps find each other on the Wi-Fi with Bonjour. That works with a free Apple account, unlike the search for DLNA servers.

## 7. Playing songs that are elsewhere

*Built. Waking a board hasn't been tried with a real one.*

- Each board runs a small **Subsonic server** for its card. The apps already speak Subsonic, so most of their side exists. Other Subsonic players can use it too, with a login of their own.
- A song is looked for in this order: on this device; on a board whose Wi-Fi is on; on the house's music server; on a board that has to be woken; else it is **skipped**, with a short note.
- The next song is looked for while the current one plays, so that waking a board makes no gap.
- Songs that aren't here stand in the library on blue paper, as a server's do now, and faded when nobody can be reached.

**As built** (`server/own`, `server/decks`):

- **Who can use it:** only the group's devices, unless *Only my group can play my songs* is turned off. They are known by their addresses: those found on the network, and those that have synced with the group's key, for 3 minutes after each time. For an
  unknown one it looks once more who is there before it hangs up. That keeps songs from being shared by accident; it isn't strong security. Callers from internet addresses are always refused; those of VPNs such as Tailscale (100.64.0.0/10) count as local.
- **The login:** only members of a group run the server. The login is *tapedeck* with a password made from the group's key, shown under *Settings › Tape Deck group* if others may play, too. It answers in XML, on port 4540 if that is free. Songs, song lists and prints cross the network unencrypted, as in any Subsonic server without https.
- **The list of the songs:** each device writes its own to `Sync/<device>/have.tsv`: a line for each song (track ID, file ID, length, size, format, track number, title, artist, album, genre), another one when that changes, and `-` with the track ID when it is gone. The last line about a song counts. The year a song came out, if its file says one, is a line of its own right after the song's: `#y` and the year; a version that knows nothing of it skips that line. It is only added to, so it is synced as the history is, only what is new, and **through others**: a deck also has the songs of one it has never met, if a third one has met it.
  So all of the group's songs are there on every device at once after a start, and stay when the others are away. The copies go when this one leaves the group. Nothing is written as gone until the card has been read to the end. A line takes about 150 bytes.
- **An older version** doesn't write that file. It is asked for its list, which is kept in `Tables/lent-<device>.tsv` until its file comes, and fetched again only if it has changed. A list that breaks off on the way changes nothing.
- **Not solved:** a device that never comes back, or an app that was deleted and installed again under a new name, leaves its songs in the group, faded, unless another device has them.
- **Away** is a deck that wasn't found twice in a row, which takes up to two minutes, or at once without a network.
- **Its songs count once:** one that is here already, by its track ID, isn't shown a second time. If several decks have it, one that is here now is asked.
- **Playing:** the song's file is fetched, and the next one ahead. A board begins to play an MP3, FLAC, WAV or M4A once so much of it is there that the rest comes sooner than it is needed; other kinds, an M4A with its index at its end, and the apps wait for all of it. The last three are kept in `.lent`, and nothing is added to the library's folders.
- **Who else has it:** if no deck that is there has the song, the same one (by its track ID) is played from the connected music server. If that has none either, the board that has it is woken, which may take 45 seconds. A board that can be woken counts as there, so its songs aren't faded.
- **Its port is open only while it is needed:** if only the group may play, the server starts when another device of the group is there, and stops some minutes after the last one has gone. Otherwise it is always on. Finding each other and syncing don't need it.
- **Prints** come along, 16 files at a time, so a song of another deck is recognized in the room and counted as *nearby*. Copies are looked for only among a deck's own songs.

**In the car none of the boards can be reached.** What should play there has to be on the phone. *DOWNLOAD* on a tape does that today, and would work for a group's songs too.

### Songs that are known, but not here

*Built for the songs that another deck of the group has (above). For songs that no deck has any more, not built.* With the prints of all devices a deck recognizes songs it has no file of. Today it names only songs whose files are on it. To show such a song like any other it needs:

- **Its name and length,** from the synced song list: title, artist, album, by track ID.
- **Its cover and lyrics,** in a place that needs no file: `Known/<track ID>.jpg` and `.lrc`. Files on the card keep theirs beside them, as other programs look for them there. If a song has neither beside it, this is the second place to look. **Built,** in 256 folders by the ID's first two characters. Nothing shows them yet for a song without a file: that comes with the prints of other devices' songs. A song whose file comes later finds them. Each takes at least one block of the card, up to 128 KB on large exFAT cards, so 10,000 of them can take over 1 GB there.
- **Finding them online,** which works without the file as it is: covers are asked for by artist and album, lyrics by title, artist and length.
- **The right moment for the lyrics.** The place in the song is that of the file the print was made from. Lyrics found for the song's length fit it; those of a file with a longer pause at the beginning don't, so the length goes along with them.
- **What it can't do:** be played, unless a device that has it is there to stream it. In the library it doesn't show up, only in the history and while it is heard.

A cover for the screen has some 10 to 40 KB and lyrics have 2 to 4 KB (estimated), so 1,000 such songs take about 40 MB at most: nothing on a card.

## 8. In what order

| Step | What you get | Needs a board? |
|---|---|---|
| 1. Track and file IDs, songs shown once, a file for each device, origin, play counts | *Most played* in the library; better history | No |
| 2. Prints: the same song by its sound (built, not tried on a board) | Copies with other tags, or none, become one song | No |
| 3. Groups and syncing between the apps, covers and lyrics included, and *nearby* songs that a deck of the group played left out | The iPhone, the iPad and the Macs agree | No |
| 4. The Subsonic server in the deck, which also gives out its prints (built, not tried on a board) | Songs from one Mac or board on the phone | To be tried on one |
| 5. Bluetooth LE pairing and waking (built, not tried) | The boards join in | Yes |
| 6. A board's own Wi-Fi, with DHCP (§5; built, not tried) | Syncing in the field, without a router or the internet | Yes |

Recognizing what plays in the room (§2a) needs step 2, and nothing of the later ones. **It is built for the board first,** within the board's memory; the apps run the same code.

Steps 1 to 4 can be written and tested before there is a board. Step 1 comes first because it changes how history is written: the sooner it is in, the less old history there is to match up.

## 9. Not certain yet

- How long a real board takes to make a print and to search 50,000 of them. The emulator says 9 s for a search with the card's part guessed; what the card really delivers beside everything else is open.
- How fast lists and search are with the library on the card.
- How well a song is recognized with a real microphone in a real room.
- Whether a board manages Bluetooth sound, Bluetooth LE and Wi-Fi at the same time, and how much memory that leaves.
- What advertising costs a board that runs on its battery.
- iOS stops an app soon after it leaves the screen, unless it plays. So the phone syncs while Tape Deck is open or playing. In the background it does so only when a board comes near over Bluetooth (§6), not with a Mac.
- The app is made for the iPhone. On an iPad it runs in an iPhone's window until it gets a layout of its own.

- Whether an iPhone stays on a network without internet.
- The apps listen for boards for 4 s of every 30, for as long as they run in a group, once Bluetooth was allowed. What that costs the iPhone's battery isn't measured. In the background iOS does the listening, which should cost less; that isn't measured either.

## 10. To be decided

1. **Deleting a song's file on one device:** it stays on the others, and so does another format of it on the same device. (Proposed)
2. **Erasing history:** on all devices, after a question that says so. (Proposed)
3. **Two people in one house:** two groups, or one history for both? Proposed: two groups. A board can then be in only one of them.
