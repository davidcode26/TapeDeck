#pragma once
/*
 * The devices the user has said yes to: phones that may be recorded, and speakers the deck was told to play to. Being
 * paired isn't enough. A device that isn't in here is turned away. Kept in the flash; any task may call.
 */
#include <stdbool.h>
#include <stdint.h>

#define KNOWN_EACH 8                         /* of each kind; the one not seen for longest makes room */
#define KNOWN_MAX  (2 * KNOWN_EACH)
typedef enum { KNOWN_PHONE = 1, KNOWN_SPEAKER } known_kind_t;
typedef struct { uint8_t bda[6], kind; char name[41]; } known_t;

bool known_is(const uint8_t bda[6], known_kind_t k);
bool known_any(known_kind_t k);
/* seen just now: to the top. name NULL or "": keeps the one it has. true: `gone` had to make room, and its pairing can go */
bool known_add(const uint8_t bda[6], known_kind_t k, const char *name, uint8_t gone[6]);
void known_forget(const uint8_t bda[6]);
int  known_list(known_t out[KNOWN_MAX]);     /* the latest first */
