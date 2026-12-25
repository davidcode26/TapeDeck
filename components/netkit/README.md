# NetKit

Four small network parts for a device that is on a network only when it has to be, and belongs to a group of devices that share a key. None of them touches a radio: they decide and they seal, and your code does the sending. That is why all of it can be tested on a computer.

It is part of [Tape Deck](../../README.md), whose Mac and iPhone apps seal what they say to each other with it, and hold the network with it, every day. **None of it has run on a real board yet.** The Wi-Fi's decisions are for boards only, so they have run in tests and nowhere else, and the waking over Bluetooth has not been tried between a board and an app.

| | What it does | Header |
|---|---|---|
| **Sealed messages** | ChaCha20-Poly1305 as in [RFC 8439](https://www.rfc-editor.org/rfc/rfc8439), and keys made from keys | [seal.h](include/netkit/seal.h) |
| **Waking a board** | What a board says in the air over Bluetooth LE, and the sealed request that makes it turn its Wi-Fi on | [wake.h](include/netkit/wake.h) |
| **Who needs the network** | Parts of a program hold the Wi-Fi while they need it; it goes off after the last | [net_hold.h](include/netkit/net_hold.h) |
| **What the Wi-Fi does next** | Which saved network to join, when to look again, when to be off | [net_brain.h](include/netkit/net_brain.h) |

## What it does

- **Sealing.** `seal` encrypts a message in place and adds 16 bytes; `seal_open` refuses anything that isn't from the group or was changed, and leaves the buffer as it was. Text that goes along unhidden can be protected from changes with it. `seal_derive` makes a key of its own for each purpose out of one group key. No memory of its own, and no table that depends on a secret.
- **Waking.** A board announces itself in eight bytes that mean something only to who has the group's key. An app reads the board's state, sealed under a number that is new each time, and writes what it wants, sealed under that same number. So a stranger can't wake the board, and what was written once can't be sent again.
- **Holding.** `net_acquire` gives a handle, of ten; `net_release` lets it go. A callback says when the network is there and when it is gone. Nothing is allocated, and after `net_release` has returned the callback isn't called again, whichever task it came from.
- **Deciding.** You tell `net_brain` what happened (a scan came in, the connection was lost, an address arrived), call `nb_next` and do what it says. It joins the strongest saved network in range, saves a new one once it has worked, keeps 16, tries again later with longer waits, and can have the device make a network of its own where there is none.

## What it isn't

- **Not reviewed by anybody else.** The sealing gives the values printed in RFC 8439 and in the XChaCha draft, and the tests change every bit of a message to see it refused. That shows it does what the standard says, not that it has no flaw. Where the platform's own library is at hand (mbedTLS on ESP-IDF, CryptoKit on Apple devices), there is a case for using that.
- **The number is yours to keep new.** `seal` takes a number that must never be used twice with one key. It doesn't count for you.
- **No key exchange, no certificates.** Everybody who has the group's key is in the group.
- **No radio.** Wi-Fi, Bluetooth and sockets are yours: in Tape Deck they are `net/net_wifi.c` and `bt/bt_near.c` on the boards, `mac/near.m` in the apps.

## Put it into your project

**In an ESP-IDF or PlatformIO project,** copy the folder into `components/`. **Anywhere else,** compile the files you need from `src/` with `-Iinclude`. They don't need each other, except `wake.c`, which needs `seal.c`. `net_hold.c` needs POSIX threads.

```c
#include "netkit/seal.h"

uint8_t buf[5 + SEAL_MORE] = "hello";
seal(key, no, NULL, 0, buf, 5);                       /* no: never the same twice with this key */
/* ... send the 21 bytes ... */
if (seal_open(key, no, NULL, 0, buf, 5 + SEAL_MORE)) { /* buf is "hello" again */ }
```

That, with a key made from a group's key and a message changed on the way, is [examples/sealed.c](examples/sealed.c).

## Test

```bash
sh test/run.sh
```

It checks the sealing against the standards' printed values and against tampering, plays a board and an app waking it, and runs the Wi-Fi's decisions against a pretended driver, with handles taken and let go from several tasks at once.

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
