# WMA

Plays Windows Media Audio, versions 1 and 2: up to two channels and 48 kHz, to 16 bits. Not WMA Pro, Lossless or Voice, and nothing that is copy protected.

It is **FFmpeg's WMA decoder**, made into one file of portable C that needs nothing else of FFmpeg, small enough for an ESP32-S31. [Tape Deck](../../README.md) plays `.wma` files with it, on its boards and in its apps.

## License

Unlike the rest of Tape Deck, this folder is under the **GNU Lesser General Public License, version 2.1 or later**: [COPYING.LGPLv2.1](COPYING.LGPLv2.1). Copyright (c) 2002 The FFmpeg Project; the changes are by David Donley, December 2026.

The original is in [FFmpeg 8.1.4](https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz): `libavcodec/wmadec.c`, `wma.c`, `wma.h`, `wma_common.c`, `wma_common.h`, `wma_freqs.c`, `wma_freqs.h` and `wmadata.h`.

Tape Deck contains the decoder, in the apps as well as in the firmware. Whoever has one of them can change this folder and build it anew: all of the source is in this repository.

## What is changed

| | |
|---|---|
| `src/wma_dec.c` | The decoder. The steps from the bits to the spectrum are FFmpeg's. New: the bit reader, the tables for its codes, the inverse MDCT, 16-bit samples as a result, and a call for each frame instead of one buffer for all. What a file says is checked before it is used; where it is damaged there is silence, so that the time stays right |
| `src/wmadata.h` | FFmpeg's tables; two of them are `static` now |
| `src/pow_tab.h` | A table out of `wmadec.c` |
| `src/wma_tables.h` | What `wmadata.h` needs of `wma.h` |
| `include/wma/wma.h` | New |

## How to use it

`wma_open` gets the `WAVEFORMATEX` that is in the file, with the bytes behind it. Then `wma_run` gets block after block, each of `nBlockAlign` bytes, and calls back with samples. A block may hold most of a second; `wma_begin` and `wma_next` give it one frame at a time instead, 2048 samples at most. After a jump: `wma_reset`. Taking the blocks out of a file is somebody else's work, in Tape Deck that of [AudioFiles](../audiofiles/README.md).

On an ESP32 its memory, about 200 KB, comes from PSRAM. In ESP-IDF it is a component; anywhere else compile `src/wma_dec.c` with `-Iinclude`.

## Test

`sh test/run.sh`: a small encoder makes WMA of known tones, and they have to come back. Then damaged ones, with the address sanitizer.
