/* The same as test_find.c, but as on a board: what is on the card is fetched by a task of its own (lib/lines.c with LINES_TASK), and a read takes a
 * moment. The screen's task must not open a file, nor take a lock of the library that others hold while they read: it stops with who did. */
#include "lvgl.h"
#include <execinfo.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
static __thread bool s_screen;                          /* in LVGL's timers and while it draws */
void lib_watch(const char *what)
{
    if (!s_screen) { if (pthread_main_np() == 0 && what[2] == 'r') usleep(200); return; }       /* s_read */
    void *at[24];
    printf("board: FAILED, the screen's task is at the card: %s\n", what);
    fflush(stdout);
    backtrace_symbols_fd(at, backtrace(at, 24), 1);
    _exit(1);
}
FILE *watched_open(const char *path, const char *how);
#undef fopen
FILE *watched_open(const char *path, const char *how) { lib_watch(path); return fopen(path, how); }
bool board_sd_space(uint64_t *total, uint64_t *left);
bool watched_space(uint64_t *total, uint64_t *left) { lib_watch("the room on the card"); return board_sd_space(total, left); }
static uint32_t watched_timers(void) { s_screen = true; const uint32_t ms = lv_timer_handler(); s_screen = false; usleep(500); return ms; }        /* the clock here is LVGL's, which is faster than the task */
#define lv_timer_handler watched_timers
#define AS_ON_A_BOARD 1
#define COME() do { usleep(30000); run(50); usleep(10000); run(20); } while (0)
#include "test_find.c"
