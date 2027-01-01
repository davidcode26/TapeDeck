#pragma once
/*
 * How two devices of a group tell each other what they know (docs/SYNC.md, 4). One asks, the other answers; then the other way
 * round, on a connection of its own.
 *
 * Each device writes only to its folder Sync/<device>/, and its files there only grow. So syncing is "what do you have", and "give me
 * that file from here on". Copies of a third device's files are passed on as well. When a device starts its files anew (the
 * history was erased), its folder's edition goes up (edition.txt), and copies of an older one are thrown away.
 *
 * Then it asks for the covers and lyrics it lacks (lib/extras), one by one, and for so many at a time that plays never wait long. What the
 * songs sound like (lib/sounds.h) comes last: far more than all the rest, and it goes on where it broke off.
 *
 * Everything is sealed (net/seal.h) with a key made of the group's key and a random number from each side: nobody else can read it,
 * or play it again. Memory: a share_t, SHARE_PIECE and a bit. What the other has is kept in the share_t while it is gone through, on the card only if it is
 * longer than SHARE_LIST: devices that only look at each other write nothing.
 * Portable C; the connection comes from outside.
 */
#include "netkit/seal.h"

#define SHARE_PIECE 4096
#define SHARE_CODE  20                       /* "K7QM-2XFP-9DTR-HW4C" and the 0 */
#define SHARE_TAG   17

/* Where it goes what a meeting shows about who has what (net/knows.h) */
typedef struct {
    void (*begin)(void *arg, const char *who);                 /* its own list follows */
    void (*has)(void *arg, const char *who, const char *of, uint32_t edition, uint32_t size, bool sure);
    bool (*line)(void *arg, int i, char *out, size_t cap);     /* what is known here, for the other */
    void (*heard)(void *arg, const char *line, const char *from);
    void *arg;
} share_knows_t;
typedef struct {
    bool (*read)(void *arg, void *buf, size_t n);              /* all n, or false: it broke off, took too long, or is to stop */
    bool (*write)(void *arg, const void *buf, size_t n);
    void (*random)(void *buf, size_t n);
    void *arg;
    /* or NULL. What time it is, "<UTC in s>\t<zone>", "" if this device doesn't know; and that from the other, if this one wants to hear it */
    void (*now)(char *out, size_t cap);
    void (*told)(int64_t utc, const char *zone);
    const share_knows_t *knows;              /* or NULL */
} share_io_t;
#ifndef SHARE_LIST
#define SHARE_LIST 8192                                        /* some 200 files */
#endif
typedef struct {
    share_io_t io;
    uint8_t    key[SEAL_KEY];
    uint64_t   in, out;                                        /* the next piece's number, each way */
    size_t     n;
    uint8_t    buf[SHARE_PIECE + SEAL_MORE + 1];
    char       list[SHARE_LIST];                               /* only for asking: the other's list */
} share_t;
typedef enum { SHARE_OK, SHARE_BROKE_OFF, SHARE_STRANGER, SHARE_CARD } share_end_t;     /* STRANGER: another group, or none of ours */
typedef struct { uint32_t files, bytes, extras, sounds; bool more; } share_got_t;       /* what was new; extras: covers and lyrics. sounds: bytes of what songs sound like, not in bytes. more: there are more of those, ask again */

/* ---- the group: 16 letters and digits, 80 bits by chance ---- */
void share_code_new(char out[SHARE_CODE], void (*random)(void *buf, size_t n));
/* In small letters too, with anything between; 0 and 1 count as O and I. false: it isn't one */
bool share_code_read(const char *text, uint8_t key[SEAL_KEY], char tidy[SHARE_CODE]);
/* What the group is called on the network: says nothing about the key */
void share_tag(const uint8_t key[SEAL_KEY], char out[SHARE_TAG]);

/* The Wi-Fi that a board of the group makes where there is none: all of them know it by the key */
void share_wifi(const uint8_t key[SEAL_KEY], char ssid[33], char pass[65]);

/* What is here of one device's files, or of everybody's (only: NULL): which edition, and how many bytes in all */
void share_have(const char *root, const char *only, void (*each)(void *arg, const char *of, uint32_t edition, uint32_t size), void *arg);

/* root: the TapeDeck folder; me: this device's name in Sync/. news: whoever asks has something new itself, so it is worth asking back */
share_end_t share_answer(share_t *s, const share_io_t *io, const uint8_t key[SEAL_KEY], const char *root, const char *me, bool *news);
share_end_t share_ask(share_t *s, const share_io_t *io, const uint8_t key[SEAL_KEY], const char *root, const char *me, bool news, share_got_t *got);
