/* Tape Deck patch: see esp_td_pairing.h. btm_sec.c asks td_may_pair() where it asked pairing_disabled. */
#include "esp_td_pairing.h"
#include "freertos/FreeRTOS.h"
#include <string.h>

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool    s_any, s_one;
static uint8_t s_bda[6];

void esp_td_pairing(bool any, const uint8_t *bda)
{
    taskENTER_CRITICAL(&s_mux);
    s_any = any;
    s_one = !any && bda;
    if (s_one) memcpy(s_bda, bda, 6);
    taskEXIT_CRITICAL(&s_mux);
}

static bool    s_no;
static uint8_t s_no_bda[6];

void esp_td_refuse(const uint8_t *bda)
{
    taskENTER_CRITICAL(&s_mux);
    s_no = bda != NULL;
    if (bda) memcpy(s_no_bda, bda, 6);
    taskEXIT_CRITICAL(&s_mux);
}

int td_refused(const uint8_t *bda)
{
    taskENTER_CRITICAL(&s_mux);
    const int no = s_no && !memcmp(s_no_bda, bda, 6);
    taskEXIT_CRITICAL(&s_mux);
    return no;
}

static volatile bool s_awake;
void esp_td_awake(bool on) { s_awake = on; }
int td_stays_awake(void) { return s_awake; }

int td_may_pair(const uint8_t *bda)
{
    taskENTER_CRITICAL(&s_mux);
    const int ok = s_any || (s_one && !memcmp(s_bda, bda, 6));
    taskEXIT_CRITICAL(&s_mux);
    return ok;
}
