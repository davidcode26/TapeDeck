#pragma once
/*
 * Listens to the songs, one after another, and writes down what each sounds like (lib/sounds.h): where there is a model (work/hearing.h), when it may
 * work, and with nothing else to do on the workbench, not even prints (work/printer.h). Then it brings the tables up to date that are made of it
 * (lib/fits.h); that happens on every device, also with what others heard.
 * For the workbench's task only, but for listener_count.
 */
#include <stdbool.h>
#include <stdint.h>

/* One song, or a part of the way to the next; as printer_work */
bool listener_work(bool (*on)(void *ctx), void *ctx);
/* Any task. How many of the songs are listened to. false: that isn't known, or nothing here listens */
bool listener_count(uint32_t *done, uint32_t *all);
