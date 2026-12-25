# SoundKit

Small sound parts in plain C for a microcontroller: soundscapes made while they play, a resampler, effects, a voice filter, and a buffer between two clocks. Each stands alone; take the files you need.

It is part of [Tape Deck](../../README.md), whose Mac and iPhone apps use it every day. **It hasn't run on a real board yet.**

## What is in it

| | Files | |
|---|---|---|
| **Soundscapes** | `scape`, `surf`, `rain`, `brook`, `synth`, `scape_cover` | The sea, rain and a brook, made sample by sample from a few lines of text, never a loop, for hours or days. With a seed the same sound every time. `scape_cover` paints a JPEG cover of the scene |
| **Resampler** | `resample` | 16-bit sound with up to 32 channels from any rate to any other, 8 to 192 kHz. The ratio is exact, so nothing drifts; images and aliases are about 80 dB down |
| **Effects** | `effects` | A five-band equalizer, a compressor, a reverb and a limiter, in place, with memory taken once |
| **Voice filter** | `denoise` | Speech out of hiss, fans and hum: 48 kHz stereo in, 16 kHz mono out |
| **Clock drift** | `drift` | A buffer between a source and a speaker whose clocks differ a little: it is read up to 0.5 % faster or slower than it is filled, instead of dropping or repeating samples. Stereo |

Each header says what its functions expect.

## How to use it

A scene's text into sound:

```c
scape_t sc;
scape_parse(text, strlen(text), &sc);            /* "scene = rain\nlength = 20 min\n" */

scape_player_t *p = scape_open(&sc);             /* 48 kHz stereo */
int16_t pcm[2 * 4096];
size_t frames;
while ((frames = scape_read(p, pcm, 4096)) > 0) play(pcm, frames);
scape_close(p);
```

[examples/scene.c](examples/scene.c) writes that into a WAV file, brought down to 44.1 kHz by the resampler. The settings of each scene are listed at the top of [scape.h](include/soundkit/scape.h).

## What to expect

- **16-bit samples** everywhere. The soundscapes are always 48 kHz stereo.
- **The soundscapes use floating point,** so they want a chip with a floating point unit.
- **The resampler needs pthreads** for a lock around its tables, which several instances share.
- **The tide and wind of the surf** are those of one beach, Point Reyes in California.

## Build and test

As an ESP-IDF component: copy this folder into your project's `components/`. Anywhere else it needs a C11 compiler:

```bash
cc -std=c11 -O2 -Iinclude src/*.c examples/scene.c -o scene -lm -lpthread
```

The tests cover the resampler, the effects, the voice filter and the example. The voice filter is tested with macOS's own voice, so that part runs on a Mac only:

```bash
sh test/run.sh
```

The soundscapes are tested further as songs of a library, and the drift buffer with a speaker's clock, by [Tape Deck's tests](../../docs/DEVELOPING.md), which run this script as well.

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
