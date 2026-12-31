#pragma once
/*
 * What this deck is called on the Wi-Fi and over Bluetooth: "Tape Deck 3f2a", so that two of them in one place can be told apart. The four
 * digits are the end of the chip's own address: they are the same whatever stick or card is in it, and there without one, too. An app is
 * called Tape Deck: the phone or the computer has a name of its own.
 */
#include <stdint.h>
#include <stdio.h>

#if defined ESP_PLATFORM && !defined __APPLE__
#if __has_include("esp_mac.h")
#include "esp_mac.h"
#define TD_HAS_DIGITS 1
#endif
#endif

static inline const char *deck_digits(void)                  /* "3f2a"; "": an app */
{
    static char d[5];
#ifdef TD_HAS_DIGITS
    uint8_t m[6];
    if (!d[0] && esp_efuse_mac_get_default(m) == ESP_OK) snprintf(d, sizeof d, "%02x%02x", m[4], m[5]);
#endif
    return d;
}
static inline const char *deck_called(void)
{
    static char n[20];
    if (!n[0]) snprintf(n, sizeof n, "Tape Deck%s%s", *deck_digits() ? " " : "", deck_digits());
    return n;
}
