#pragma once
/*
 * The language of music servers: Subsonic, and OpenSubsonic, which many speak (Navidrome, Gonic, Airsonic, Ampache, …).
 * The addresses to ask, and the answers, read as they come in. In XML, which every one of them has: the default.
 * Portable C, no allocation, host-tested.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SUB_ID     72
#define SUB_ALBUMS 3000
#define SUB_SONGS  500
#define SUB_PAGE   500                       /* the most a server gives at once */

/* url: "http://mac.local:4533", no slash after it. udn set: it speaks DLNA (server/dlna.h), that is its name for ever, url is where its description was, and there is no login */
typedef struct { char url[128], user[64], pass[64], udn[64]; } sub_server_t;
typedef struct { char id[SUB_ID], name[96], artist[64], song[64]; uint16_t songs, year; bool list; } sub_album_t;   /* song: found because of that one; list: a playlist, artist: whose */
typedef struct {
    char     id[SUB_ID], title[96], artist[64], cover[SUB_ID], suffix[8];
    char     album[96], album_artist[64], album_id[SUB_ID], genre[32];      /* "": it doesn't say */
    uint16_t track, disc;
    uint32_t seconds, ms;                    /* ms and file: only a Tape Deck says those (server/own.h) */
    uint64_t size, file;
} sub_song_t;

/* What was typed: "192.168.1.5:4533", "music.example.com/rest/". false: no address */
bool sub_address(char *out, size_t cap, const char *typed);
/* salt: another one each time. The rest: name, value, …, NULL. 0: too long */
int  sub_request(char *out, size_t cap, const sub_server_t *s, const char *salt, const char *method, ...);
void sub_md5(const void *data, size_t n, char hex[33]);

/* ---- answers ---- */
typedef struct {                             /* tags and what is in them */
    void (*tag)(void *ctx, const char *name, const char *key, const char *value);      /* key NULL: that was all of this tag */
    void   (*text)(void *ctx, const char *name, const char *value);    /* may be NULL: at every end of a tag, the text since the last one, as far as it fits */
    void   (*chr)(void *ctx, const char *name, char c);                /* may be NULL: all of the text after a tag of that name began, as it comes */
    void    *ctx;
    char     name[32], key[24], val[600], ent[12];
    size_t   n;
    uint8_t  at, ent_n, bang;
    char     quote;
    bool     in_ent;
} sub_xml_t;
void sub_xml_begin(sub_xml_t *x, void (*tag)(void *, const char *, const char *, const char *), void *ctx);
void sub_xml_feed(sub_xml_t *x, const char *p, size_t len);

enum { SUB_E_NONE = -1, SUB_E_LOGIN = 40, SUB_E_NO_TOKEN = 41, SUB_E_MAY_NOT = 50, SUB_E_NOT_THERE = 70 };
typedef struct {
    bool         ok;                         /* it is such a server, and says so */
    int          error;                      /* SUB_E_NONE: none given */
    char         kind[32];                   /* "navidrome", if it says */
    sub_album_t *albums; int n_albums, max_albums; int seen;                /* seen: also those that weren't taken */
    sub_song_t  *songs;  int n_songs, max_songs;
    /* the one being read */
    sub_album_t  a;
    sub_song_t   s;
    bool         dir;
    bool         can_start_at;               /* a song it makes an MP3 of, from any second */
} sub_answer_t;
void sub_tag(void *ctx, const char *name, const char *key, const char *value);      /* for sub_xml_begin; ctx: a sub_answer_t */

/* ---- files ---- */
typedef enum { SUB_FILE_ODD, SUB_FILE_MP3, SUB_FILE_M4A, SUB_FILE_OPUS, SUB_FILE_VORBIS, SUB_FILE_FLAC, SUB_FILE_WAV, SUB_FILE_AIFF, SUB_FILE_WMA, SUB_FILE_JPEG, SUB_FILE_ANSWER } sub_file_t;
sub_file_t  sub_file_kind(const uint8_t *p, size_t n);     /* by its first bytes (64 are enough); ANSWER: XML or JSON, so there is no song */
const char *sub_file_ext(sub_file_t k);                    /* "" for the others */
bool        sub_playable(const char *suffix);              /* it might be: what is in an .m4a or .ogg shows when it is there */
/* "<lib>/<Artist>/<Album>" and "03 Title"; a playlist's songs go to the albums they are from. false: too long */
bool        sub_place(const char *lib, const sub_album_t *a, const sub_song_t *s, char *dir, size_t dir_cap, char *stem, size_t stem_cap);
