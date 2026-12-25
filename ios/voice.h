#pragma once
/* For Voice.swift: playing without the app on the screen. */
#include <stdbool.h>
#include <stddef.h>
/* Starts the deck if it isn't running and plays: words: an artist, an album, a tape or a song; "": on with what was heard last.
 * Waits until it plays. false: why not, in `why`. Not on the main thread */
bool ios_play(const char *words, char *why, size_t n);
