# SoundKit

Small sound parts in plain C for a microcontroller: a resampler, effects, a voice filter, and a buffer between two clocks. Each stands alone; take the files you need.

It is part of [Tape Deck](../../README.md), whose Mac and iPhone apps use it every day. **It hasn't run on a real board yet.**

## What is in it

| | Files | |
|---|---|---|
| **Resampler** | `resample` | 16-bit sound with up to 32 channels from any rate to any other, 8 to 192 kHz. The ratio is exact, so nothing drifts; images and aliases are about 80 dB down |
| **Effects** | `effects` | A five-band equalizer, a compressor, a reverb and a limiter, in place, with memory taken once |
| **Voice filter** | `denoise` | Speech out of hiss, fans and hum: 48 kHz stereo in, 16 kHz mono out |
| **Clock drift** | `drift` | A buffer between a source and a speaker whose clocks differ a little: it is read up to 0.5 % faster or slower than it is filled, instead of dropping or repeating samples. Stereo |

Each header says what its functions expect.

## How to use it

Sound from one rate to another:

```c
rs_t *rs = rs_create_rate(2, 48000, 44100);      /* stereo */
int16_t out[2 * 4096];
size_t made = rs_process(rs, in, frames, out, 4096);
rs_destroy(rs);
```

The soundscapes that used to be here (the sea, rain and a brook, made while they play) have a repository of their own: [Soundscapes](https://github.com/davidcode26/Soundscapes).

## What to expect

- **16-bit samples** everywhere.
- **The resampler needs pthreads** for a lock around its tables, which several instances share.

## Build and test

As an ESP-IDF component: copy this folder into your project's `components/`. Anywhere else it needs a C11 compiler:

```bash
cc -std=c11 -O2 -Iinclude -c src/*.c
```

The tests cover the resampler, the effects and the voice filter. The voice filter is tested with macOS's own voice, so that part runs on a Mac only:

```bash
sh test/run.sh
```

The drift buffer is tested with a speaker's clock by [Tape Deck's tests](../../docs/DEVELOPING.md), which run this script as well.

## License

[Apache License 2.0](../../LICENSE), like Tape Deck.
