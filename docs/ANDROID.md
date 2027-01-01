# Tape Deck for Android: a plan

*Steps 0 and 1 are done: the app opens, and its screens work. Steps 3 and 4 work on the virtual phone: songs come in or play from the phone's Music folder, radio plays, and two copies of the app shared one group, one playing the other's song. Still to be tried is a group with an iPhone, a Mac and a board. Step 2, sound, works: on a Pixel 11 every format plays with the screen off and without dropouts. Still to be tried on a real phone: an hour at a stretch, calls, headphones and other apps' sound. Written on December 31, 2026, from the code as it was then and Android's documentation of that day.*

**The goal:** the features of the iPhone app that is in the App Store, on Android phones and tablets, from the same code: the library with its search and filters, the player, internet radio, the ear, the group. No deck, no recording, no music servers and no looking for lyrics; `TD_STORE` leaves them out.

**The same features, not the same app:** the screens come from the ESP32's code, so they are nearly the same everywhere. What belongs to the phone's system is done Android's way: Back, the media notification, sharing, shortcuts, voice.

**In short**

- It becomes a third app in this repository, `android/`, beside `mac/` and `ios/`. The library, search, player, radio, sync and their screens are the C code there is.
- What has to be written is what the iPhone's own 26 or so files do: the display, sound, files, codecs, network and the phone's own features.
- **Two things can fail, so they come early:** the AI that listens to songs has to give the same answers as on Apple's devices (step 5), and sound mustn't skip on slower phones (step 2).
- **One thing can't be had the same way:** taking the singing out of a song uses Apple's voice isolation (§5).

## 1. How it is put together

```
Java     the window, permissions, the service that plays on, notifications, Android Auto, import
  │ JNI
C        android/*.c: display, sound, files, codecs, network      ← new; does what mac/*.c, *.m and ios/*.m do
C        mac/chip.c: FreeRTOS and ESP-IDF on threads              ← shared, after small changes (§2)
C        src/ and components/                                     ← unchanged
C        LVGL, Opus, Vorbis                                       ← unchanged
```

- **As little Java as possible.** It is there where Android has no way in from C. Java and not Kotlin, as `android/build.sh` then needs nothing but Android's own tools: no Gradle, no downloads.
- **The screens are LVGL's,** drawn into the window as on the iPhone. The app looks like Tape Deck, not like other Android apps.
- **Android 11 (API 30) and newer, 64-bit ARM.** From 11 on, C code can open songs in the phone's Music folder by their path, and Android can write JPEGs for us from C. The emulator on a Mac with Apple's chip runs the same 64-bit ARM code.
- **Built for Android 16 (API 36),** which Google Play demands today. From API 37 on, talking to devices on the Wi-Fi needs one more permission, so the app has to ask for it once Play demands 37.
- **Built with NDK r28 or newer.** It lays out native code for 16 KB memory pages, which Play insists on.

## 2. Changes to the code there is

**Done.** With them all of `src/`, `components/`, LVGL, Opus and Vorbis compile for Android, and `mac/chip.c` was tried on a Pixel 11. They have no effect on the boards or the Apple apps:

| What | Why |
|---|---|
| A new name, `TD_APP` (`mac/chip.h`), for "an app, not a board" | 21 files asked `__APPLE__` for that. Only real uses of Apple's libraries still do |
| `src/work/render.c`: a plain version of its sums beside Apple's Accelerate | Android has no Accelerate |
| `src/lib/jpeg_write.c`: a third way to write a JPEG | There was Apple's and the chip's. Android has `AndroidBitmap_compress` |
| `print.c` in AudioPrints, `record.c` in SongParts: their fast path for ARM also on Android | It was only on for Apple. Phones with only the oldest 64-bit cores don't have it, so Android is asked first |
| `src/lib/device.c`: a kind for Android | Others in the group then show it as "Android" |
| `mac/chip.c`, `chip.h`, `board.c`: a handful of calls only Apple has | Thread names and priorities, clocks, `malloc_size` |

`mac/chip.c` stays where it is. Moving it to a shared folder can wait until the Android app works.

## 3. What has to be written

Linked together, the shared code lacks 110 functions, and the parts below supply them: 35 for the codecs, 11 for the card, 9 for the Wi-Fi, 8 for https, 12 for boards nearby, and so on. For those that aren't written yet, `android/later.c` has stand-ins that say no, and a speaker nobody hears.

| Part | On the iPhone | On Android |
|---|---|---|
| Display, finger, rotation, keyboard | `ios/main.m` | **There:** `android/screen.c` and `Deck.java`. Back presses the page's own BACK or CLOSE, and in the library leaves the app |
| Sound out and in | `mac/sound.c` | AAudio. It tells when headphones are pulled out; the stream is then opened again |
| Calls, other apps' sound, volume, choice of output | `ios/devices.m` | Audio focus, `AudioManager` |
| Playing on in the background, lock screen buttons, cover | `mac/remote.m` | A `mediaPlayback` service with a `MediaSession` |
| Files | `ios/card.c` | **There:** `android/card.c`, with real folders and paths, as on the iPhone (§4) |
| AAC | Apple's | Android's (`MediaCodec`, `android/codecs.c`); every phone has to have it. It holds two packets back, which are fetched at the end of a song (`decoder_rest`); without that 46 ms were missing between songs. Only recordings need the other way, and the app makes none |
| MP3, Apple Lossless | Apple's | `src/play/minimp3.h`, as on the boards, and a decoder of our own (`android/alac.c`). Compared with Apple's: lossless is the same to the last bit, MP3 and AAC differ by 1 or 2 of 65,536 steps, AAC+ by up to 26 |
| Apple Lossless | Apple's | **Not among Android's formats.** Apple's own decoder is open source (Apache 2.0) |
| Opus, Vorbis, FLAC, WMA, WAV, AIFF | Ours | **There:** the same code |
| https | Apple's | **There:** Android's own TLS, through Java (`android/tls.c`, `Net.java`): it is on every phone, Android keeps it up to date and says whether a certificate is good |
| Coming and going of the Wi-Fi | `mac/net.c` | **There:** the same file, told by `ConnectivityManager` |
| Finding the group | Bonjour | **There:** MiniMDNS, as on the boards, and a lock that keeps the Wi-Fi listening |
| Boards nearby, over Bluetooth | `mac/near.m` | `BluetoothLeScanner` and GATT. **Not yet tried between an iPhone and a board either** |
| QR code of the group | `mac/scan.m` | **There:** a page with the camera (`Scan.java`) and a small reader of our own (`android/qr.c`, tested by `sh android/test/run.sh`), as Android gives apps none. The code is also a link (`tapedeck:join/…`): the phone's camera app can open the app with it, which then asks before it joins (`android/invite.c`) |

The group's protocol has nothing of Apple's in it. An Android phone should be able to join a group of iPhones, Macs and boards as it is, also with the version that is in the App Store.

## 4. Where the songs are

**First as on the iPhone:** the app has its own folder, and songs are copied into it: single ones, whole folders, from cloud apps through Android's file picker, or shared from other apps. Everything then works unchanged: covers and `.lrc` files beside songs, changing tags, playlists.

- A long import goes on in the background as a service with a notification, and picks up where it stopped when the app is opened again. Android gives such a service six hours a day.
- Single songs, shared or picked, come without their folders, so their tags say where they go: `Artist/Album`, or `Various Artists/Album` if songs that came together have one album, several artists, and no track number twice. Without an artist: `From Other Apps`. Whole folders stay as they are.
- From a computer: `python3 android/songs.py ~/Music/Erasure` copies over USB. What is there already is passed over, and so is what OneDrive or iCloud only has in the cloud.
- **Uninstalling deletes that folder.** Android can offer to keep it (`hasFragileUserData`), and the app should say so once.

**Then the phone's own Music folder, without copying.** An exception to "the same features as on the iPhone": many Android phones have music there already, and copying needs the room twice. A button in the settings asks for the permission to read audio; the songs are then in the library as the folder `Phone Music`.

- It is read only, which takes nothing away: this version of the app neither deletes nor changes songs.
- Covers and lyrics that come from other devices of the group are kept in the app's own folder (`card/beside`), as if they lay beside the song (`android/card.c`).
- Pictures and `.lrc` files that lie beside those songs can't be seen: the permission is for audio files. Covers inside the songs work.

**Not planned,** as the iPhone's App Store app hasn't it: sending a song's file to another app.

## 5. The AI, and the singing

**The AI (`Ear8`)** hears what a song sounds like: 1 × 1001 × 64 numbers go in, 512 come out. It is made from CLAP with PyTorch and turned into Apple's format. What goes in is made by our own C code, so only the model itself has to be turned into another format.

**Built, and tried on a Pixel 11.** Neither LiteRT nor ONNX Runtime was needed: the model is one fixed chain of few kinds of steps, and 400 lines of C run it (`components/songparts/src/net.c`). They take the 8-bit weights out of Apple's file as they are, so both have the same model; `android/build.sh` makes the file and puts it into the app, if `models/Ear8.mlpackage` is there. `android/hearing.c` says when it may run, as on the iPhone: only while the phone is charging, not hot and not saving power.

Compared with Core ML on 300 songs: 288 got the same sections, and the records are 0.9999 alike, 0.9998 at worst. On 120 songs both were compared with the original CLAP, uncut: the C code is as close to it as the Neural Engine is (`components/songparts/README.md` has the table).

It uses the matrix unit of new processors (SME2: 3.5 times as fast on a Mac), 16-bit vector code on those since about 2018, and 32-bit vector code on the rest. How many songs are heard at once, and on which cores, each phone finds out for itself (`android/at_once.h`): with a matrix unit two, on the smallest cores that aren't much too small; without one two on all but the biggest, and a third if that turns out to be faster. One while the phone is warm. Settings says how long the rest will take.

Measured on a Pixel 11 with its energy meter, eight songs each, above the 0.95 W that the phone takes with the app open and idle. The first three were run twice and came out within 5 %:

| With the matrix unit | Music heard in a minute | Power | For a minute of music |
|---|---|---|---|
| 2 songs, middle cores | 60 min | 3.1 W | 3.1 J |
| 1 song, any core (it takes the big one) | 54 min | 4.2 W | 4.6 J |
| 1 song, middle cores | 43 min | 2.2 W | 3.1 J |
| **2 songs, small cores** | 57 min | 2.3 W | **2.4 J** |
| 1 song, small cores | 38 min | 1.6 W | 2.5 J |

Three and four songs were hardly faster than two. Without the unit the middle cores heard 24 min in a minute and the small ones 11. To measure again: `android/test/again.c`.

So an Android phone shares what it heard, under the same version number.

It goes on while the phone is locked or another app is in front, as long as the phone is plugged in (`android/java/tapedeck/Hear.java`): as a service with a notification, for which Android allows six hours a day, counted anew when the app is opened; then, or when the phone is plugged in later, as a job that Android runs while it charges. Once Android has ended the app, the rest waits until it is opened. Tried in the emulator: locked, unplugged, plugged in and opened again.

**Still to do:** a whole night of it on a real phone, for the heat. Its AI chip could come later, as a third way to run the model behind the same interface: on the Pixel that takes Google's own tools, and access to them.

The model is about 70 MB and not in the repository.

**The singing.** `vocals.h` takes a song apart into voice and music with Apple's `AUSoundIsolation`, which Android lacks. Songs that a Mac or iPhone has taken apart play on Android, too. Doing it there needs another model, with its own licence, size and quality. That is a project of its own and not in this plan.

## 6. The iPhone's own features

| On the iPhone | On Android |
|---|---|
| Lock screen, Control Center | The media notification |
| Moving cassette cover (iOS 26) | None; the still cover |
| Live Activity: what is on in the room | A notification that stays while the app listens |
| Listening with the ear | **There,** while the app is open, as on the iPhone. Android asks for the microphone at the first tap on the ear (`android/sound.c`) |
| Siri, the car | Android Auto and Google's assistant browse the library through Android's own `MediaBrowserService` (`Car.java`, `car.c`): artists, albums, genres and the saved stations, only what can be played at the moment. Names that were said come the same way. Tried with Android Auto on a Pixel 11 and Google's head unit program, also with songs that another device of the group has; a real car not yet. By voice, "play … on Tape Deck" went to YouTube on that Pixel, and Tape Deck was never asked, although it registers for `MEDIA_PLAY_FROM_SEARCH`. On the phone itself the assistant said that it has no access to Tape Deck and to try another "supported provider": the music apps in Gemini's list are YouTube Music, Spotify, Pandora and iHeartRadio. The way in for others is [AppFunctions](https://developer.android.com/ai/appfunctions) (Android 16): a "play this" function, an application for Google's developer preview, and the app on a testing track of Google Play. To be looked at with step 8 |
| Shortcuts, Spotlight | App shortcuts. Search from the home screen: later |
| Songs and links shared from other apps | **There:** Android's Share menu |
| `tapedeck:` links | The same |
| Syncing in the background when a board is near | `WorkManager`; Android decides when |

## 7. Steps

Each ends with something to try on a phone. The one after it isn't started before that works.

| | Step | Done when |
|---|---|---|
| 0 | **Prepare:** §2's changes; Android's tools on the Mac. *Done* | All tests pass; boards and Apple apps behave as before |
| 1 | **It opens:** C code built with the NDK, screens, finger, keyboard, tablets. *Done:* `sh android/build.sh install` | You can go through all screens with the demo songs |
| 2 | **It plays:** sound, all formats, background, lock screen, calls and headphones | An album without gaps plays for an hour with the phone locked, on a cheap phone too |
| 3 | **Your songs:** import, taking in what is shared, and the Music folder without copying. *Done* | A library of 1,000 songs is in, and is found again after a restart |
| 4 | **Radio and the group:** https, stations, joining by QR code, sync, streaming from each other. *Built, and tried between two copies of the app* | A phone joins a group of an iPhone, a Mac and a board, and each plays the others' songs |
| 5 | **The AI:** the model in C, comparison, then sections, filters by mood, "similar". *Built, and measured on a Pixel 11* | The comparison of §5 is passed, or it is decided that Android doesn't share |
| 6 | **The ear:** recognizing songs through the microphone. *Built, and it recognizes songs on a Pixel 11. In the emulator, given two songs as its microphone's sound, it named both within 10 s. Not yet compared with an iPhone* | Songs in the room are recognized about as often as by an iPhone beside it |
| 7 | **The rest of §6:** Android Auto (works; a real car to be tried; the voice assistant passes nothing on to it so far), boards over Bluetooth, shortcuts | Each by itself |
| 8 | **The store** | See below |

Steps 5 and 6 don't depend on each other. The comparison in step 5 only needs a Mac and can be done at any time, also first.

**Google Play.** A developer account costs $25 once. A new personal account has to have 12 people test the app for 14 days before it may be published, so those people should be found during step 6. Outside the store, the app can be offered as an APK under GitHub's Releases from step 2 on. Before publishing: the licences in the About window (the WMA decoder is LGPL), and `PRIVACY.md`.

## 8. Testing

- **The tests there are** run the shared code and need no change.
- **GitHub** builds the app in a workflow of its own, on Linux, only when code changes (`.github/workflows/android.yml`). Each run keeps its APK for 14 days. That app is called `local.tapedeck.test` inside and stands beside the one built at home, because each run signs with a key of its own.
- **In the emulator:** screens, import, codecs. Every format is decoded and compared with what the Mac makes of it.
- **Only on real phones:** skipping sound, battery, playing on in the background, Bluetooth, the microphone. Makers stop background apps in different ways. One Pixel and one cheap Samsung would cover most of it.

## 9. To be decided

1. **A second phone, a cheap one.** There is a Pixel 11 (Android 17); step 2 asks for a slow phone as well.
2. **Google Play or only GitHub** at first. This plan goes by GitHub first.
3. **Android 11 as the oldest version.** Older ones would cost extra work in files and pictures.

## 10. What it rests on

Read in Android's documentation: [formats](https://developer.android.com/media/platform/supported-formats), [Play's API level](https://developer.android.com/google/play/requirements/target-sdk), [16 KB pages](https://developer.android.com/guide/practices/page-sizes), [local network](https://developer.android.com/privacy-and-security/local-network-permission), [services in the background](https://developer.android.com/develop/background-work/services/fgs/restrictions-bg-start), [songs of other apps](https://developer.android.com/training/data-storage/shared/media), [folders](https://developer.android.com/training/data-storage/shared/documents-files), [AAudio](https://developer.android.com/ndk/guides/audio/aaudio/aaudio), [JPEG from C](https://developer.android.com/ndk/reference/group/bitmap), [the car](https://developer.android.com/training/cars/media). And [LiteRT](https://developers.google.com/edge/litert), [ONNX Runtime](https://onnxruntime.ai/docs/tutorials/mobile/), [Apple Lossless](https://github.com/macosforge/alac), Play's [testing rule](https://support.google.com/googleplay/android-developer/answer/14151465) and [fee](https://support.google.com/googleplay/android-developer/answer/6112435).

Not tried, only expected: that songs join without gaps through Android's decoders, and that the App Store version accepts an Android device in its group.
