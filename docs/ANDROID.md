# Tape Deck for Android: a plan

*Steps 0 and 1 are done: the app opens, and its screens work. Step 2, sound, works: on a Pixel 11 every format plays with the screen off and without dropouts. Still to be tried on a real phone: an hour at a stretch, calls, headphones and other apps' sound. Written on December 31, 2026, from the code as it was then and Android's documentation of that day.*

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
| https | Apple's | mbedTLS, which the boards use; whether a certificate is good is left to Android |
| Coming and going of the Wi-Fi | `mac/net.c` | `ConnectivityManager` |
| Finding the group | Bonjour | MiniMDNS, as on the boards, and a lock that keeps the Wi-Fi listening |
| Boards nearby, over Bluetooth | `mac/near.m` | `BluetoothLeScanner` and GATT. **Not yet tried between an iPhone and a board either** |
| QR code of the group | `mac/scan.m` | CameraX, and a reader that needs no Google services |

The group's protocol has nothing of Apple's in it. An Android phone should be able to join a group of iPhones, Macs and boards as it is, also with the version that is in the App Store.

## 4. Where the songs are

**First as on the iPhone:** the app has its own folder, and songs are copied into it: single ones, whole folders, from cloud apps through Android's file picker, or shared from other apps. Everything then works unchanged: covers and `.lrc` files beside songs, changing tags, playlists.

- A long import goes on in the background as a service with a notification, and picks up where it stopped when the app is opened again. Android gives such a service six hours a day.
- Single songs, shared or picked, come without their folders, so their tags say where they go: `Artist/Album`, or `Various Artists/Album` if songs that came together have one album, several artists, and no track number twice. Without an artist: `From Other Apps`. Whole folders stay as they are.
- From a computer: `python3 android/songs.py ~/Music/Erasure` copies over USB. What is there already is passed over, and so is what OneDrive or iCloud only has in the cloud.
- **Uninstalling deletes that folder.** Android can offer to keep it (`hasFragileUserData`), and the app should say so once.

**Then the phone's own Music folder, without copying.** Many Android phones have music there already, and copying needs the room twice. With permission to read audio, songs there can be opened by their path. It would be read only: a changed tag or a cover found online is kept in the app's folder instead of in the file. Lyrics and covers beside the songs need trying: the permission is for audio files.

## 5. The AI, and the singing

**The AI (`Ear8`)** hears what a song sounds like: 1 × 1001 × 64 numbers go in, 512 come out. It is made from CLAP with PyTorch and turned into Apple's format. What goes in is made by our own C code, so only the model itself has to be turned into another format.

1. Export it from the same PyTorch code twice: for **LiteRT** (Google's) and for **ONNX Runtime**. Both can be called from C.
2. **Compare them with Core ML on real songs,** at least 200 of different kinds. This decides whether an Android phone may share its results with the group: a group's records only fit together if they come from the same model. No such test exists for the Apple apps today, so it is to be written first.
3. Measure time and battery on the phone, on its main processor first. Its AI chips differ from maker to maker.

If the answers are close but not close enough, Android gets a version number of its own and doesn't share what it heard. It can still *use* what an iPhone or Mac found out, as the boards do.

The model is about 70 MB and not in the repository.

**The singing.** `vocals.h` takes a song apart into voice and music with Apple's `AUSoundIsolation`, which Android lacks. Songs that a Mac or iPhone has taken apart play on Android, too. Doing it there needs another model, with its own licence, size and quality. That is a project of its own and not in this plan.

## 6. The iPhone's own features

| On the iPhone | On Android |
|---|---|
| Lock screen, Control Center | The media notification |
| Moving cassette cover (iOS 26) | None; the still cover |
| Live Activity: what is on in the room | A notification that stays while the app listens |
| Listening with the ear | The same. Android only lets it start while the app is open |
| Siri, the car | Android Auto, for which the app has to offer its library as a list. Voice requests to be looked into |
| Shortcuts, Spotlight | App shortcuts. Search from the home screen: later |
| Songs and links shared from other apps, sending a song | Android's Share menu, both ways |
| `tapedeck:` links | The same |
| Syncing in the background when a board is near | `WorkManager`; Android decides when |

## 7. Steps

Each ends with something to try on a phone. The one after it isn't started before that works.

| | Step | Done when |
|---|---|---|
| 0 | **Prepare:** §2's changes; Android's tools on the Mac. *Done* | All tests pass; boards and Apple apps behave as before |
| 1 | **It opens:** C code built with the NDK, screens, finger, keyboard, tablets. *Done:* `sh android/build.sh install` | You can go through all screens with the demo songs |
| 2 | **It plays:** sound, all formats, background, lock screen, calls and headphones | An album without gaps plays for an hour with the phone locked, on a cheap phone too |
| 3 | **Your songs:** import and taking in what is shared (done 2026-12-31, tried on the virtual phone only); sharing out, tags. Then the Music folder without copying | A library of 1,000 songs is in, and is found again after a restart |
| 4 | **Radio and the group:** https, stations, joining by QR code, sync, streaming from each other | A phone joins a group of an iPhone, a Mac and a board, and each plays the others' songs |
| 5 | **The AI:** export, comparison, then sections, filters by mood, "similar" | The comparison of §5 is passed, or it is decided that Android doesn't share |
| 6 | **The ear:** recognizing songs through the microphone | Songs in the room are recognized about as often as by an iPhone beside it |
| 7 | **The rest of §6:** Android Auto, boards over Bluetooth, shortcuts | Each by itself |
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

Not tried, only expected: that the model can be exported to either format, that songs join without gaps through Android's decoders, and that the App Store version accepts an Android device in its group.
