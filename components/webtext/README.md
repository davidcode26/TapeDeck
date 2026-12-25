# WebText

What a small device needs to talk with web services in text: a JSON reader that takes an answer as it comes in, web addresses taken apart and put together, and text of unknown origin made proper UTF-8. One C file, no memory of its own, no network: the bytes come from you.

It is part of [Tape Deck](../../README.md), which reads radio station lists, lyrics, album covers and its music servers' answers with it, every day in its Mac and iPhone apps. **It hasn't run on a real board yet.**

## What it does

- **JSON as it comes in.** `web_json_feed` takes the answer in pieces of any size, as the network delivers them. It keeps nothing but the name and the value it is at, about 560 bytes, however long the answer is.
- **Made for lists of flat objects,** `[{"name":"a","n":1}, ...]`, which is what most web services answer. Your function is called for each name and value, and once more when an object ends.
- **Values are text,** whatever they were: `128`, `true` and `null` arrive as `"128"`, `"true"`, `"null"`.
- **Addresses.** `web_url_split` takes an `http` or `https` address apart into host, port and path, and refuses what one shouldn't open: other schemes, a name and password in it, spaces or line breaks, a port that is none. `web_url_add` adds text to an address as `%XX` where needed.
- **Text.** `web_utf8` takes UTF-8 or Latin-1 and gives UTF-8, without control characters, trimmed, cut at a whole character.

## What it isn't

- Not a JSON library. It builds no tree, writes no JSON, and tells numbers from text no more than by their looks.
- It reads one level of objects. What is deeper is skipped, unless a second reader is fed the same bytes for that level.
- A name is cut after 23 bytes and a value after 511, or after the size of the place you give it. Never in the middle of a character.
- It checks loosely: what plainly isn't JSON is refused, but a missing comma is not noticed.

## Put it into your project

**In an ESP-IDF or PlatformIO project,** copy the folder into `components/`. **Anywhere else,** compile `src/webtext.c` with `-Iinclude`.

```c
#include "webtext/webtext.h"

static void pair(void *ctx, const char *key, const char *value)
{
    if (key) printf("%s: %s\n", key, value);
    else printf("-- next\n");                   /* an object has ended */
}

web_json_t j;
web_json_begin(&j, pair, NULL);                 /* j.level = 1 for a single object in place of a list */
/* for each piece that arrives: */
if (!web_json_feed(&j, bytes, n)) { /* that is no JSON */ }
```

A long value, such as the lyrics of a song, can go to a place of your own, and then keeps its line breaks: set `j.to` and `j.to_cap` after `web_json_begin`.

```c
bool tls; char host[64]; uint16_t port; const char *path;
if (web_url_split("https://example.org/find?q=1", &tls, host, sizeof host, &port, &path)) { /* host "example.org", port 443, path "/find?q=1" */ }

char url[200] = "https://example.org/find?q="; size_t n = strlen(url);
web_url_add(url, sizeof url, &n, "Café & tea");           /* ...?q=Caf%C3%A9%20%26%20tea ; n >= sizeof url: it didn't fit */
```

[examples/stations.c](examples/stations.c) reads JSON from standard input in pieces of 64 bytes and prints it.

## Test

```bash
sh test/run.sh
```

It needs a C compiler. The reader is fed the same answer in pieces of every size from one byte up, and has to say the same each time. Tape Deck's own tests use it with answers that real services gave.

## License

Apache License 2.0, as [Tape Deck](../../LICENSE).
