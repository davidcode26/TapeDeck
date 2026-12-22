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
#ifdef __cplusplus
}
#endif
