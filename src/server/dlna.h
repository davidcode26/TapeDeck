#pragma once
/*
 * The language of DLNA (UPnP) media servers: MiniDLNA, Jellyfin, Plex, Synology, routers with a disk, … How they are found (SSDP),
 * where in their description it says whom to ask, the questions (SOAP) and the answers: a list in XML, wrapped up as text in
 * other XML. The answers are read as they come in, and nothing in them is believed. Portable C, no allocation, host-tested.
 */
#include "musicweb/air.h"
#include "server/subsonic.h"

/* TD_NO_DLNA (the boards, src/CMakeLists.txt): none of it is there. No such server is ever found, and every question
 * about one has no answer, so the music server's code needs no changes. */
#include <string.h>
#define DL_SERVER  "urn:schemas-upnp-org:device:MediaServer:1"
#define DL_SONGS   "upnp:class derivedfrom \"object.item.audioItem\""
#define DL_TAPES   "upnp:class derivedfrom \"object.container.playlistContainer\""
#define DL_FOUND   12

/* ---- finding ---- */
typedef struct { char url[128], udn[64], name[64]; } dl_server_t;            /* url: of its description */
#ifndef TD_NO_DLNA
size_t dl_search(char *out, size_t cap, const char *what);
#else
static inline size_t dl_search(char *out, size_t cap, const char *what) { (void)out; (void)cap; (void)what; return 0; }
#endif                   /* what: DL_SERVER, or the udn of one */
#ifndef TD_NO_DLNA
bool   dl_reply(const char *p, size_t len, const uint8_t from[4], char *url, size_t cap);
#else
static inline bool dl_reply(const char *p, size_t len, const uint8_t from[4], char *url, size_t cap) { (void)p; (void)len; (void)from; (void)url; (void)cap; return false; }
#endif      /* the description has to be where the reply came from */

/* ---- its description ---- */
typedef struct { sub_xml_t xml; char name[64], udn[64], base[128], type[64], control[128], t_type[64], t_control[128]; } dl_about_t;
#ifndef TD_NO_DLNA
void dl_about_begin(dl_about_t *a);
#else
static inline void dl_about_begin(dl_about_t *a) { memset(a, 0, sizeof *a); }
#endif          /* then sub_xml_feed(&a->xml) */
#ifndef TD_NO_DLNA
bool dl_join(char *out, size_t cap, const char *base, const char *rel);
#else
static inline bool dl_join(char *out, size_t cap, const char *base, const char *rel) { (void)out; (void)cap; (void)base; (void)rel; return false; }
#endif      /* a whole address; false: it is on another computer, or too long */

/* ---- questions ---- */
/* The body of a POST to the control address; action gets its SOAPACTION. id: as in sub_song_t. 0: too long */
typedef enum { DL_CHILDREN, DL_ITSELF, DL_SEARCH } dl_ask_t;                 /* SEARCH: id is what for */
#ifndef TD_NO_DLNA
size_t dl_question(char *out, size_t cap, char action[96], const char *type, dl_ask_t ask, const char *id, uint32_t from, uint32_t count);
#else
static inline size_t dl_question(char *out, size_t cap, char action[96], const char *type, dl_ask_t ask, const char *id, uint32_t from, uint32_t count) { (void)out; (void)cap; (void)action; (void)type; (void)ask; (void)id; (void)from; (void)count; return 0; }
#endif

/* ---- answers ---- */
typedef struct {
    sub_xml_t    out, in;
    sub_song_t  *songs; int n_songs, max_songs;
    uint64_t    *same;                       /* max_songs of them, or NULL: a number for the file, which can stand in many lists under other ids */
    sub_album_t *boxes; int n_boxes, max_boxes;      /* list: a playlist */
    uint32_t     seen, total;                /* of songs, boxes and others; total 0: it doesn't say */
    bool         ok;
    /* the song read last: for DL_ITSELF. "": there is none */
    char         file[AIR_URL], mp3[AIR_URL], art[AIR_URL];
    /* the one being read */
    sub_song_t   s;
    sub_album_t  a;
    char         cls[48], role[16], proto[96], creator[64];
    uint64_t     size;
    uint32_t     seconds;
    bool         item, box, made;            /* made: `file` is one the server converts */
} dl_answer_t;
#ifndef TD_NO_DLNA
void dl_answer_begin(dl_answer_t *a);
#else
static inline void dl_answer_begin(dl_answer_t *a) { (void)a; }
#endif        /* songs, same and boxes have been set; then sub_xml_feed(&a->out) */

/* Their ids can have anything in them. In ours "/" and "%" are coded, so one can be the end of a path. */
#ifndef TD_NO_DLNA
bool dl_id_in(char out[SUB_ID], const char *theirs);
#else
static inline bool dl_id_in(char out[SUB_ID], const char *theirs) { (void)theirs; out[0] = 0; return false; }
#endif          /* false: too long */
#ifndef TD_NO_DLNA
void dl_id_out(char out[SUB_ID], const char *ours);
#else
static inline void dl_id_out(char out[SUB_ID], const char *ours) { (void)ours; out[0] = 0; }
#endif

/* ---- on the network; it waits. ---- */
/* Where the descriptions of all that answer are, each once. what: as for dl_search */
#ifndef TD_NO_DLNA
int dl_browse(const char *what, char (*urls)[128], int max, uint32_t ms, bool (*go_on)(void *), void *arg);
#else
static inline int dl_browse(const char *what, char (*urls)[128], int max, uint32_t ms, bool (*go_on)(void *), void *arg) { (void)what; (void)urls; (void)max; (void)ms; (void)go_on; (void)arg; return 0; }
#endif
