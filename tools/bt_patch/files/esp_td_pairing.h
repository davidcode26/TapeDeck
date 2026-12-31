#pragma once
/* Tape Deck patch: who may pair. Bluedroid says yes to anybody who asks ("just works"), and to a device that claims
 * a known address but has lost its key. With this patch nobody can, until esp_td_pairing() says so. */
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* any: whoever asks. Else only bda; NULL: nobody. Devices already paired aren't affected. From any task. */
void esp_td_pairing(bool any, const uint8_t *bda);
/* One device whose calls aren't taken: it is told no before a link to it exists. NULL: none. Calling it oneself still works.
 * For the speaker the deck plays to, while the deck is there for phones: it calls the deck as it would a phone, and on the
 * ESP32-S31 the controller stopped for half a minute when that link was closed as a phone's came up. From any task. */
void esp_td_refuse(const uint8_t *bda);
/* Links don't go to sleep (sniff mode). Bluedroid sends one there after 3 s without sound, and can't wake it before the controller has said
 * that it sleeps. Music that began in between came through a link awake twice a second for 16 s, and the iPad hung up. From any task. */
void esp_td_awake(bool on);
#ifdef __cplusplus
}
#endif
