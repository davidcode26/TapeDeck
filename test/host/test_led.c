/* The board's LED: who has it when several want it (src/app/led.c) */
#include "app/led.h"
#include "board/board.h"
#include "esp_timer.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static uint32_t s_led, s_sent;
esp_err_t board_rec_led_init(void) { return ESP_OK; }
void board_rec_led(uint32_t rgb) { CHECK(rgb != s_led); s_led = rgb; s_sent++; }      /* only changes are sent */
static void (*s_cb)(void *);
static uint64_t s_every;
esp_err_t esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *h) { static int x; s_cb = a->callback; *h = (esp_timer_handle_t)&x; return ESP_OK; }
esp_err_t esp_timer_start_periodic(esp_timer_handle_t h, uint64_t us) { (void)h; s_every = us; return ESP_OK; }
esp_err_t esp_timer_stop(esp_timer_handle_t h) { (void)h; s_every = 0; return ESP_OK; }

int main(void)
{
    led_want(LED_DISK, LED_DIM_RED); CHECK(!s_sent);                       /* before there is one */
    led_init(); CHECK(!s_led && !s_sent);
    /* the disk alone, then no stick, then REC; each goes back to the one below it */
    led_want(LED_DISK, LED_DIM_GREEN); CHECK(s_led == LED_DIM_GREEN);
    led_want(LED_DISK, LED_DIM_RED); CHECK(s_led == LED_DIM_RED);
    led_want(LED_STICK, LED_DIM_GREEN); CHECK(s_led == LED_DIM_GREEN);
    led_want(LED_REC, LED_BLUE); CHECK(s_led == LED_BLUE);
    led_want(LED_STICK, LED_DARK); led_want(LED_DISK, LED_DIM_GREEN); CHECK(s_led == LED_BLUE && s_sent == 4);
    led_want(LED_REC, LED_DARK); CHECK(s_led == LED_DARK);                 /* the dark half of a blink is its own */
    led_want(LED_REC, LED_RED); led_want(LED_REC, LED_RED); CHECK(s_led == LED_RED && s_sent == 6);
    led_want(LED_REC, LED_FREE); CHECK(s_led == LED_DARK);                 /* the stick's blink, dark just now */
    led_want(LED_STICK, LED_FREE); CHECK(s_led == LED_DIM_GREEN);
    /* white, five times, over everything; what was wanted meanwhile is there afterwards */
    led_want(LED_REC, LED_RED);
    led_flash(150); CHECK(s_led == LED_DARK && s_every == 150000);
    int white = 0;
    for (int i = 0; s_every && i < 50; i++) { s_cb(NULL); white += s_led == LED_WHITE; led_want(LED_REC, LED_BLUE); CHECK(!s_every || s_led == LED_WHITE || s_led == LED_DARK); }
    CHECK(white == 5 && s_led == LED_BLUE);
    led_flash(150); s_cb(NULL); led_flash(400); white = 0;                 /* again while it still flashes: from the beginning */
    for (int i = 0; s_every && i < 50; i++) { s_cb(NULL); white += s_led == LED_WHITE; }
    CHECK(white == 5 && s_led == LED_BLUE);
    led_want(LED_REC, LED_FREE); led_want(LED_DISK, LED_FREE); CHECK(s_led == LED_DARK);
    puts("test_led OK");
    return 0;
}
