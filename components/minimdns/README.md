# MiniMDNS

Finding a service in the house, and being found, the way Bonjour and Avahi do it: multicast DNS and DNS-SD ([RFC 6762](https://www.rfc-editor.org/rfc/rfc6762), [RFC 6763](https://www.rfc-editor.org/rfc/rfc6763)). Two C files, plain BSD sockets, a fixed amount of memory, and no task of its own: you call it from yours and it returns when you say so.

It is part of [Tape Deck](../../README.md), whose Mac and iPhone apps find music servers and each other's boards with the asking half every day. The announcing half is for the boards, and has been tried on a Mac against Apple's own Bonjour, both ways. **Neither has run on a real board yet.**

| | What it does | Header |
|---|---|---|
| **Asking** | Who offers `_something._tcp.local`? Names, hosts, ports, addresses and TXT entries of up to 12 that answer | [mdns_ask.h](include/minimdns/mdns_ask.h) |
| **Announcing** | Says that this device offers a service, answers those who look for it, and says goodbye | [mdns_say.h](include/minimdns/mdns_say.h) |

## What it does

- **Asks from a port of its own,** so the answers come back to it alone and nothing has to keep listening on the mDNS port. `md_browse` asks again every little while for as long as you give it; `md_find_host` turns a `name.local` into an address.
- **Hears who comes and goes:** while `ms_serve` runs, it passes on what other devices say about the same service, goodbyes too, if you set `others`.
- **Believes nothing.** Answers come from anybody on the network. The reader takes them apart without trusting a length or a pointer in them, and the tests feed it damaged ones.
- **Announces one service,** with its TXT entries, and goes on while your `go_on` says yes. It looks once a second whether the device still has an address, and tells the network when it leaves.
- **Making and reading packets is separate from sending them:** `md_question`, `md_answer`, `ms_answer` and `ms_news` work on bytes and can be used with a network stack of your own.

## What it isn't

- **IPv4 only.**
- **One service at a time** on the announcing side, and its name isn't probed for first. In Tape Deck a board's name has a random part; if yours can clash, this isn't enough.
- **No cache.** Each question starts from nothing, which is fine for looking a few times and wrong for watching the network all day.
- Not a replacement for the platform's own. On Apple devices and on Linux with Avahi, use those to announce: they know about sleep, several interfaces and name clashes. ESP-IDF has a fuller [mdns component](https://components.espressif.com/components/espressif/mdns) too; this one is for when you want it small and yours to schedule.

## Put it into your project

**In an ESP-IDF or PlatformIO project,** copy the folder into `components/`. **Anywhere else,** compile `src/*.c` with `-Iinclude`. With `-DMD_NO_NET` only the packet makers and readers are built, without sockets.

```c
#include "minimdns/mdns_ask.h"

static bool go_on(void *arg) { return true; }

static md_found_t f;                                  /* about 9 KB: not on a small stack */
f.service = "_http._tcp.local";
md_browse(&f, 3000, NULL, go_on, NULL);               /* three seconds */
for (int i = 0; i < f.n; i++) printf("%s at %s, port %u\n", f.s[i].name, f.s[i].host, f.s[i].port);
```

That as a program is [examples/browse.c](examples/browse.c).

## Test

```bash
sh test/run.sh
```

The tests make and read packets and send nothing. On macOS, your program needs the user's leave to look around the local network.

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
