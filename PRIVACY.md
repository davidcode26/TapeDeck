# Privacy policy

*For Tape Deck on the Mac, on the iPhone, and as firmware for a board you put together yourself. December 27, 2026.*

*The version for the App Store has only the library: it can't record, has no radio, no music servers, and it doesn't look for covers or lyrics. Its policy, which is this one without those parts, is at [davidcode26.github.io/TapeDeck/privacy.html](https://davidcode26.github.io/TapeDeck/privacy.html).*

**Tape Deck collects nothing about you.** It has no accounts, no ads, no analytics and no tracking, and its developer runs no server that it could report to. Your music, recordings, history and settings stay on your own devices.

## The microphone

- **Recording:** the microphone is recorded only after you press REC. The recording is a file on your device and goes nowhere by itself.
- **Recognizing music in the room:** after you tap the ear, Tape Deck listens and compares what it hears with the songs in your own library. That is done on the device. The sound isn't kept and isn't sent to anybody. What was recognized is told to nobody either, except that the lyrics of a song that has no timed ones are looked for on LRCLIB, as in the table below. The song's name goes into the history on your device.

## Siri and the phone's search

So that you can ask Siri for your music or find it in the iPhone's search, the iPhone app tells iOS the names of the artists, albums, tapes, radio stations and songs you have, and what begins to play. This goes to iOS on the device and nowhere else; Tape Deck sends none of it to Apple or to anybody. What you say to Siri is handled by Apple under its own privacy policy.

## The camera

On the iPhone and the Mac it is used only while you scan the QR code of your Tape Deck group or of a board that joins it. No picture is kept.

## When Tape Deck uses the internet

Only for what you ask it to do. As with every connection, the service at the other end sees your IP address, and its own privacy policy applies.

| What you do | Who is contacted | What is sent |
|---|---|---|
| Search for a cover | [MusicBrainz](https://musicbrainz.org) and the [Cover Art Archive](https://coverartarchive.org), whose pictures are kept by the [Internet Archive](https://archive.org) | The artist and the album or song you search for |
| Search for lyrics, or tap the ear and it recognizes a song that has no timed lyrics | [LRCLIB](https://lrclib.net) | The song's title, artist and length |
| Look for a radio station, or listen to one | [Radio Browser](https://www.radio-browser.info), a public directory, and the station itself | Your search words and the country you pick; which station from the directory you listen to, so that it can count listeners |
| Share a link to a song with the iPhone app | The website that the link leads to | Only the request for that link |
| Use a music server | The server you enter | The login you gave for it, and which songs you play or copy |

## Between your own devices

If you put several Tape Decks into a group, they share tapes, history, play counts, covers and lyrics directly with each other over your local network. This is encrypted with the group's code. They can also play each other's songs; the songs themselves, the list of them and the sound prints they are recognized by cross your local network without encryption, protected by a login. Only the devices of the group can fetch them, unless you turn that off in the settings; callers from the internet are always refused. Nothing goes through a server on the internet.

If you add a Tape Deck board to the group, the app uses Bluetooth to find it, to give it the group's code encrypted, and later to have it turn its Wi-Fi on. The app asks for Bluetooth only when you tap *ADD A BOARD*. After that, the iPhone also looks for your boards while the app is in the background, to sync with them.

## On a board you assembled yourself

The firmware for boards makes two more connections, which the Mac and iPhone apps don't:

- It asks **GitHub** for new firmware when you tell it to. GitHub then sees your IP address.
- It gets the time from the public time servers at **pool.ntp.org** while it is on Wi-Fi.

## Deleting everything

Everything Tape Deck knows is in its folder, on its memory card or in the app. Delete the app and its files, or erase the card, and it is gone. Backups you make of your devices, for example with iCloud, are made by Apple or by your backup program, not by Tape Deck.

## Children

Tape Deck collects nothing from anybody, children included.

## Changes and questions

If this policy changes, the new version will be here, and [its history](https://github.com/davidcode26/TapeDeck/commits/main/PRIVACY.md) shows what changed. Questions are welcome as an [issue on GitHub](https://github.com/davidcode26/TapeDeck/issues).
