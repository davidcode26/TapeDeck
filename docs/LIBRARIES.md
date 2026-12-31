# The technologies in Tape Deck

What the deck is made of that others could use too, and what it takes to make each piece a library of its own. This is a list to choose from: AudioPrints, StreamDB, AudioFiles (the sound files: writers, FLAC, reader, tag editor, big files, channel mixer) SoundKit (resampler, effects, voice filter, clock drift) and Soundscapes have been split off so far, each into a component inside this repository. AudioPrints and Soundscapes have repositories of their own, and are here as git submodules. Names in **bold** are only suggestions.

All of it is C, under the [Apache License 2.0](../LICENSE) like the deck, and runs in the Mac and iPhone apps. Most of it is tested on a computer. None of it has run on a real board yet.

**How ready:**

- **Ready:** plain C with nothing of the deck in it. Copy the files, add a README and an example.
- **Nearly:** one or two ties to cut, named below.
- **Tied in:** the idea is worth sharing, but the code is part of the deck.

## The two large ones

| | What it does | Files | Tests | How ready |
|---|---|---|---|---|
| **StreamDB** | Tables on a card, and questions put to them as a graph of small steps: read, merge, sort, add up, branch off, pick, join. Rows have columns and flow through one at a time, so a million take as little memory as ten. Lists go by number, with a small index; changes are noted beside a table and merged in later. Grids hold a byte for every song in each of many columns, for filters. A table of sums can be fed by files that only grow, and reads only what was added. A grid can have a small one beside it for what came since. No SQL. A damaged table says so, and a new one takes the old one's place only once it is whole | `components/streamdb` | `test_flow`, `test_plays` | **Done:** a component of its own, [components/streamdb](../components/streamdb/README.md), with a README, its tests and an example. Not a repository yet. Its functions may still change while [the library moves onto it](SYNC.md#the-library-on-the-card-for-50000-songs) |
| **AudioPrints** | Knows a recording by its sound: which song of a library is playing in the room, and which files are the same recording. No internet, no service. 36 tones an octave, 10 KB a song | `components/audioprints`: `tones` (sound to tones), `print` (compare, search, follow), `rough` (small prints that pick the few songs worth comparing) | `test_print` | **Done:** a component of its own, [components/audioprints](../components/audioprints/README.md), with a README, its tests and an example. Not a repository yet |
| · its files | The prints of a whole library on the card, read in pieces | `lib/prints`, `lib/roughs` | `test_prints`, `test_roughs` | **Nearly:** need big files, from the AudioFiles component |
| · its listener | When to search, holding on to a song through talk, when it is over | `audio/ear` | `test_ear` | **Tied in:** microphones, library, history, power. The rules could become a part without them |

## Lyrics and covers

| | What it does | Files | Tests | How ready |
|---|---|---|---|---|
| **Timed lyrics** | Reads `.lrc` files and lyrics in tags, by line or by word, and says which line and word is due at a moment | `lib/lyrics` | `test_lyrics` | **Nearly:** the reading of tags (AudioFiles' `media_read`) should come in from outside. It is asked for the time; one that calls back when the next line is due would be a small addition |
| **Lyrics finder** | What to ask [lrclib.net](https://lrclib.net), and which answer is this song: names have to agree, and the length always | `components/musicweb` | `test_words` | **Done,** in the component [MusicWeb](../components/musicweb/README.md). It doesn't fetch, whoever uses it does: here `radio/words` |
| **Lyrics display** | Lines that glide, words that light up | `ui/ui_lyrics` | `test/ui/test_words` | **Tied in:** LVGL, and the deck's fonts and colors (`ui_parts`, `ui_text`). A widget of its own is possible |
| **Cover finder** | What to ask MusicBrainz and the Cover Art Archive, and which albums can be the one | `components/musicweb` | `test_art` | **Done,** in MusicWeb. The fetching is `radio/art` |
| **Cover shrinker** | A JPEG of any size made small, in little memory, and two colors that suit it | `lib/artwork`, `lib/stripes` | `test_stripes` | `stripes` stands alone, and stays here: too small for a part of its own; `artwork` **nearly**, it uses the JPEG decoder in LVGL |

The two finders, the station finder and the JSON reader belong together. One library, *finds things about music on the web*, may be better than four.

## Audio files

| | What it does | Files | Tests | How ready |
|---|---|---|---|---|
| **Recordings that survive a power cut** | Writers for M4A, Ogg Opus, MP3, FLAC and WAV. The sound is only ever added to; after a power cut the rest is put right from what is there | `components/audiofiles`: `m4a_writer`, `ogg_opus_writer`, `mp3_writer`, `flac_file`, `wav_file` | `test_m4a`, `test_ogg`, `test_mp3`, `test_flac`, `test_wav` | **Done:** in the component [components/audiofiles](../components/audiofiles/README.md). Not a repository yet. The test for MP3 is still with the deck's |
| **FLAC, both ways** | Encoder and decoder without a library behind it, up to 8 channels and 24 bits | `components/audiofiles`: `flac_file` | `test_flac` | **Done:** in the component [components/audiofiles](../components/audiofiles/README.md). Not a repository yet |
| **Media reader** | Tags, covers, lyrics, length and the encoded packets of M4A, Opus, Vorbis, MP3, WMA, FLAC and WAV, with jumping | `components/audiofiles`: `media_read`, `mp3_file`, `asf_file` | `test_media`, `test_mp3` | **Done:** in the component [components/audiofiles](../components/audiofiles/README.md). Not a repository yet. The soundscapes came out: the deck hands them in (`play/media_scape`). Its tests are still with the deck's |
| **Tag editor** | Other tags and covers in a finished file | `components/audiofiles`: `tag_edit` | `test_tags` | **Done:** in the component [components/audiofiles](../components/audiofiles/README.md). Not a repository yet. Its test is still with the deck's |
| **Big files** | Files over 2 GB on ESP-IDF, on exFAT cards | `components/audiofiles`: `bigfile` | `test_bigfile`, `test_exfat` | **Done:** in the component [components/audiofiles](../components/audiofiles/README.md). Not a repository yet. Its tests need a card image, and are still with the deck's |

## Sound

| | What it does | Files | Tests | How ready |
|---|---|---|---|---|
| **Soundscapes** | Surf, rain and a brook, made while they play, from a few lines of text. No loops, no samples | `components/soundscapes`: `scape`, `synth`, `surf`, `rain`, `brook`, `scape_cover` (paints a cover) | its own `test_scape`, and the deck's | **Done:** [a repository of its own](https://github.com/davidcode26/Soundscapes), here as a git submodule, with a README, pages on the file and on how it works, its tests and an example. The deck's `test_scape` plays them as songs of the library |
| **Resampler** | Any rate to any other, 8 to 192 kHz, up to 32 channels | `components/soundkit`: `resample` | `test_resample` | **Done:** in the component [components/soundkit](../components/soundkit/README.md). Not a repository yet |
| **Clock drift** | Keeps two sound devices together whose clocks differ a little | `components/soundkit`: `drift` | `test_monitor` | **Done:** in the component [components/soundkit](../components/soundkit/README.md). Not a repository yet. Its test is still the deck's `test_monitor` |
| **Effects** | Equalizer, compressor, reverb and limiter | `components/soundkit`: `effects` | `test_effects` | **Done:** in the component [components/soundkit](../components/soundkit/README.md). Not a repository yet |
| **Voice filter** | Takes steady noise out of speech, 48 kHz in and 16 kHz out | `components/soundkit`: `denoise` | `test_denoise` | **Done:** in the component [components/soundkit](../components/soundkit/README.md). Not a repository yet |
| **Channel mixer** | Many channels to two, two to many, and sample formats | `components/audiofiles`: `chan_mix`, `pcm_conv` | `test_chan_mix` | **Done:** in the component [components/audiofiles](../components/audiofiles/README.md). Not a repository yet, because the media reader needs it |
| **USB sound descriptors** | Which formats a USB microphone or speaker can do, Audio Class 1 and 2 | `audio/usb_audio` | `test_usb_mic`, `test_usb_spk` | **Stands alone, and stays here:** it is only of use to the drivers beside it (`usb_mic`, `usb_spk`), which are for ESP-IDF and the deck |

## Network

| | What it does | Files | Tests | How ready |
|---|---|---|---|---|
| **Sealed messages** | ChaCha20-Poly1305 (RFC 8439), and keys made from keys | `components/netkit` | `test_seal` | **Done,** in the component [NetKit](../components/netkit/README.md) |
| **Playlists shared by several devices** | Finds what was changed by comparing the files with what they say about themselves; two versions made apart are both kept, a new name and new songs go together, a deletion never beats a change | `lib/tapes` | `test_tapes` | **Nearly:** asks the library which file a song is |
| **Files that only grow, alike everywhere** | Two devices tell each other what they have and fetch only what is new, over any connection; broken off or tampered with, nothing is lost or made up | `net/share` | `test_share` | **Nearly:** knows Tape Deck's file names, and asks for covers and lyrics (`lib/extras`) |
| **Bonjour without Bonjour** | Announces a service in the house and answers those who look for it (mDNS and DNS-SD, RFC 6762 and 6763), says goodbye, and finds what others announce, with their TXT entries. One task and one socket, a fixed amount of memory | `components/minimdns` | its own | **Done,** as the component [MiniMDNS](../components/minimdns/README.md). Tried on a Mac with Apple's Bonjour, both ways; not on a board |
| **Waking a device over Bluetooth LE** | Eight bytes in the air that only the group knows, and a sealed request that can't be made by a stranger or sent twice | `components/netkit` | `test_wake` | **Done,** in NetKit. The radio is in `bt/bt_near` and `mac/near.m`, neither tried with the other yet |
| **Radio stream** | Takes a station's stream apart: MP3 or AAC frames, titles, playlists, and where one song ends | `components/musicweb` | `test_radio` | **Done,** in MusicWeb. It needs `mp3_file` from the AudioFiles component |
| **Station finder** | Asks radio-browser.info | `components/musicweb` | `test_radio` | **Done,** in MusicWeb |
| **Music servers** | Subsonic (Navidrome and others) and DLNA: what to ask, and reading the answers | `server/subsonic`, `server/dlna` | `test_server`, `test_tuner` | `dlna` **nearly** (a clock from ESP-IDF), `subsonic` **nearly** (MusicWeb's stream reader). `server/server` is **tied in** |
| **Wi-Fi only while needed** | Parts of a program hold the Wi-Fi while they need it; it goes off after the last. And which saved network to join when | `components/netkit` | `test_net` | **Done,** in NetKit. The radio itself is in `net/net_wifi` |

## Library and history

| | What it does | Files | Tests | How ready |
|---|---|---|---|---|
| **Song IDs** | The same ID for the same song on every device, from its names | `components/songid` | its own | **Done,** as the component [SongID](../components/songid/README.md) |
| **Parts of a song** | Where the sound of a song changes, and which parts are the same sound again: A, B, A; and a small record of how each sounds | `components/songparts` | its own | **Done,** as the component [SongParts](../components/songparts/README.md), with the script that makes its model from CLAP and what runs it with Core ML. Only the apps listen; a board gets the records |
| **Sound in words** | Which of 220 categories fit a song, from its record: moods, styles, instruments. And many sounds sorted into a few clusters | `components/soundcategories` | its own | **Done,** as the component [SoundCategories](../components/soundcategories/README.md). The tool that made its tables isn't in the repository |
| **Song search** | Finds songs while typing, whatever the accents | `lib/search` | `test_search` | **Nearly:** needs SongID for the letters, and the library |
| **Library** | Reads a card, and keeps songs by artist, album, genre and plays | `lib/library` | `test_library`, `test_big`, `test_paths` | **Tied in.** Its lists, and what finds a song by its file or its path, are StreamDB tables now, and a song takes 24 bytes of memory on a board. What plays is said as picks (`lib/pick`). Search, history and tapes still call it directly |
| **History** | A line for each song played, in text files that several devices can share | `lib/history`, `lib/plays`, `lib/device` | `test_history`, `test_plays` | **Nearly:** needs SongID and StreamDB |

## Screen

| | What it does | Files | How ready |
|---|---|---|---|
| **Cassette and case** | The turning cassette, the case with its cover | `ui/ui_cassette`, `ui_case` | **Tied in:** LVGL and the deck's look |
| **Screens tested without a screen** | Taps and swipes on the real screens on a computer, with a picture of each | `test/ui` | **Tied in**, but the idea works for any LVGL program |
| **ESP-IDF on a Mac and an iPhone** | Runs firmware as an app: tasks, queues, sound, Wi-Fi and a card made of a file | `mac`, `ios` | **Tied in:** it has what the deck uses, no more |

## What to do first

1. **AudioPrints:** done as a component. There is little like it for a microcontroller. Its trials are in [SYNC.md](SYNC.md).
2. **StreamDB:** done as a component.
3. **Big files**, the **recording writers**, the **media reader** and the **tag editor:** done, as one component, AudioFiles.
4. **The sound parts** that were ready: done, as one component, SoundKit. The soundscapes have since moved out of it into a repository of their own.
5. **One small JSON and web address reader:** done, as the component [WebText](../components/webtext/README.md). It unties the lyrics, the covers, the stations and Subsonic at once.
6. **What a player asks the web:** done, as the component [MusicWeb](../components/musicweb/README.md): the lyrics finder, the cover finder, the station finder and the radio stream reader.
7. **The network parts that were ready:** done, as the component [NetKit](../components/netkit/README.md): sealed messages, waking a board over Bluetooth LE, and Wi-Fi only while needed.
8. **Song IDs:** done, as the component [SongID](../components/songid/README.md). Search, history and the prints' files wait for the library, which is being rebuilt on StreamDB.
9. **Bonjour without Bonjour:** done, as the component [MiniMDNS](../components/minimdns/README.md).
10. **Parts of a song:** the component [SongParts](../components/songparts/README.md) finds them, and has a model describe them, which the app brings along. The app keeps the records and fills tables with them (`lib/sounds`, `lib/fits`); [SoundCategories](../components/soundcategories/README.md) says which categories fit.

**How:** each piece becomes a folder in `components/` first, with its own header, README, tests and an example, and the deck uses it from there. That shows whether it really stands alone. A repository of its own can follow, and the [ESP component registry](https://components.espressif.com) then lists it for others.
