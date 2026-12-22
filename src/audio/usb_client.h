#pragma once
/*
 * What the USB microphone (usb_mic.c) and the USB speaker (usb_spk.c) have in common: the port, and one
 * client each on Espressif's USB host library. A headset or an audio interface is both, so each has a
 * task of its own, opens the device for itself and looks only at its own side of it.
 *
 * Everything that takes a uc_t is called from that client's task alone, never from a callback.
 */
#include "audio/usb_audio.h"
#include "esp_err.h"
#include "usb/usb_host.h"

#define UC_ALTS    24

typedef struct {
    usb_host_client_handle_t client;
    usb_device_handle_t dev;                    /* NULL: nothing open */
    usb_transfer_t *ctrl;
    _Atomic bool ctrl_done, gone;               /* gone: unplugged, still to be closed */
    _Atomic uint8_t new_addr;                   /* plugged in, still to be opened */
    uint32_t mps0;                              /* packet size for control requests; 0: still to be asked */
    uint32_t since, allow;                      /* uc_budget */
} uc_t;

esp_err_t uc_install(void);                     /* the port; more than once does no harm */
bool      uc_plugged(void);                     /* anything at all */
uint16_t  uc_out_mps(void);                     /* the largest packet that can be sent */
esp_err_t uc_register(uc_t *u);
esp_err_t uc_run(void);                         /* after every client has registered: devices are looked for from here on */

/* What the device says about itself; NULL if it is cut off or makes no sense. */
const usb_config_desc_t *uc_config(uc_t *u);
/* All control requests from here on take this long together, and a second more at worst: one that answers each just
 * in time could keep whoever waits for this task for minutes. After that they fail at once. */
void uc_budget(uc_t *u, uint32_t ms);
/* Bytes answered, or -1. Gives up after a second. */
int  uc_control(uc_t *u, uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *data, uint16_t len);
bool uc_set_rate(uc_t *u, const ua_alt_t *a, uint32_t rate);        /* false: it runs at another */
void uc_ask_ranges(uc_t *u, const usb_config_desc_t *cfg, ua_alt_t *a, int n);
/* A volume control of a feature unit, in 1/256 dB. ch 0: all together, 1: the first. lo/hi/step: what it can do. */
typedef struct { int16_t lo, hi, step; } uc_vol_t;
bool uc_volume_range(uc_t *u, const ua_alt_t *a, uint8_t unit, int ch, uc_vol_t *v);
bool uc_volume_get(uc_t *u, const ua_alt_t *a, uint8_t unit, int ch, int16_t *v);
bool uc_volume_set(uc_t *u, const ua_alt_t *a, uint8_t unit, int ch, int16_t v);
void uc_name(uc_t *u, char *out, size_t n, const char *fallback);
void uc_close(uc_t *u);                         /* no transfer but the control one may be running */
