#include "server/server.h"
#include "app/psram.h"
#include "webtext/webtext.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "board/board.h"
#include "audiofiles/bigfile.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "minimdns/mdns_ask.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "audiofiles/media_read.h"
#include "play/player.h"
#include "radio/fetch.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "server/dlna.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "server";

#define SEC       1000000ll
#define STACK     (14 * 1024)
#define WAIT_US   (25 * SEC)                 /* for the Wi-Fi, before a question is given up */
#ifndef PATIENT_US
#define PATIENT_US (120 * SEC)               /* … and before copying is */
#endif
#define FIND_MS   3000                       /* in each of the two languages */
#define FOUND     (MD_FOUND + DL_FOUND)
#define DL_PAGE   100                        /* a DLNA answer is wordier: 2 KB a song and more */
#define FOLDERS   3000
#define FIRST     200
#define HITS      "80"
#define TMP       TD_ROOT "/.get"
#define BUF       (32 * 1024)
#define ROOM_MIN  (32ull * 1024 * 1024)      /* a recording ends there too */
#define COVER_MAX (4 * 1024 * 1024)
#define COVERS    TD_ROOT "/.covers"
#define PAGE      200                        /* songs at a time: a larger answer may be too long for the fetcher */
#define TAPES     200
#define WANTS     24                         /* covers asked for: more than a screen has */
#ifndef AGAIN_MS
#define AGAIN_MS  20000                      /* connected, but it didn't work */
#endif
#define TRIES     5                          /* in a row, without getting any further */
#define TRIES_ALL 40
#ifndef LEAD_LOW                             /* the Mac and iPhone apps wait only when the sound is about to run out */
#define LEAD_LOW  60                         /* ms: playback is being held up, perhaps by us (as in work/jobs.c) */
#define LEAD_OK   95
#endif
#ifndef CALM_US
#define CALM_US   (3 * SEC)                  /* this long in good order before going on */
#endif

/* ---- shared, under the lock ---- */
static SemaphoreHandle_t s_lock;
static struct { char name[64]; sub_server_t s; } s_use, s_try;
static sv_found_t  *s_found;   static int s_n_found;   /* FOUND of them */
static sub_album_t *s_albums;  static int s_n_albums;
static sub_song_t  *s_songs;   static int s_n_songs;
static uint8_t     *s_here;
static sub_album_t  s_open;
static sv_list_t    s_list;    static char s_words[64];
static sv_state_t   s_state[SV_KINDS];
static bool         s_todo[SV_KINDS];

typedef struct { sub_album_t a; sub_song_t s; bool whole; uint8_t state; uint32_t no; } get_t;
static get_t       *s_get;                   /* SV_QUEUE of them, in any order; no: that is their order */
static uint32_t     s_get_no;
static get_info_t   s_info;

static atomic_uint  s_asked[SV_KINDS];       /* goes up with every question */
static atomic_uint  s_stops;                 /* … and with every sv_get_stop */
static net_hold_t  *s_hold;                  /* connected: the Wi-Fi stays */
static atomic_bool  s_on, s_can_start_at;
typedef struct { char name[96], id[SUB_ID]; uint32_t *ids, n; } tape_t;
static tape_t      *s_tapes;   static int s_n_tapes;
static char         s_want[WANTS][SUB_ID] IN_PSRAM;   static int s_n_want;       /* the last is got first */
typedef struct { char *line, *to, *text; uint16_t tapes; } stray_t;       /* to NULL: gone */
static stray_t     *s_strays;  static int s_n_strays;   /* the gone ones first */
static bool         s_looked;                /* … and they are of the library as it is */
static atomic_bool  s_tidy;                  /* it was said to do it */
static uint32_t     s_tag;                   /* the number of the server whose library is being read: the asker's */
static bool         s_listed;                /* albums have been asked for since it was connected */
static atomic_bool  s_no_download;           /* this server doesn't give files out */

typedef struct { TaskHandle_t task; atomic_bool net, no_net; } worker_t;
static worker_t s_asker, s_getter;

static void lock(void)   { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }
static void tell(void)   { const td_server_ev_t e = { 0 }; td_post(TD_EVT_SERVER, &e, sizeof e); }
/* Our tasks have their stacks in PSRAM, which is out of reach while the flash is written: another one has to do that. */
static void save(void)   { const td_server_ev_t e = { .save = true }; td_post(TD_EVT_SERVER, &e, sizeof e); }

static void on_net(bool available, void *arg)
{
    worker_t *w = arg;
    w->net = available;
    w->no_net = !available;
    xTaskNotifyGive(w->task);
}

static net_hold_t *hold_net(worker_t *w) { w->net = w->no_net = false; return net_acquire(on_net, w); }

/* ---- a question to the server ---- */
/* at: where it was reached, a number instead of a name; of: for which one that is. DLNA: at.url is its description, control whom to ask, type in which words */
typedef struct { sub_server_t at, of; char control[128], type[64]; } where_t;
typedef struct {                             /* a task's */
    air_t        air;
    sub_xml_t    xml;
    sub_answer_t ans;
    where_t      w;
    char         url[AIR_URL];
    /* DLNA */
    dl_about_t   about;
    dl_answer_t  dl;
    uint64_t    *same;                       /* lent for dl_ask, or NULL */
    char         post[1800], action[96];
} talk_t;

typedef bool (*go_t)(void *);
static void question(sv_ask_t what);

static void on_about(void *ctx, const uint8_t *d, size_t n) { sub_xml_feed(&((talk_t *)ctx)->about.xml, (const char *)d, n); }

/* a DLNA server's description, into t->about */
static bool describe(talk_t *t, const char *url, go_t go_on, void *arg)
{
    const air_to_t to = { .ctx = t, .body = on_about };
    dl_about_begin(&t->about);
    return fetch(&t->air, url, &to, true, go_on, arg) == FETCH_OK && t->about.udn[0] && t->about.control[0];
}

static bool settle_at(talk_t *t, const char *url)
{
    char base[128];
    if (!t->about.base[0] || !dl_join(base, sizeof base, url, t->about.base)) snprintf(base, sizeof base, "%s", url);
    if (!dl_join(t->w.control, sizeof t->w.control, base, t->about.control)) return false;
    memcpy(t->w.type, t->about.type, sizeof t->w.type);
    memset(t->w.at.url, 0, sizeof t->w.at.url);
    snprintf(t->w.at.url, sizeof t->w.at.url, "%s", url);
    return true;
}

/* Where it was, else wherever something answers to its name: address and port change. */
static bool look_up_dlna(talk_t *t, const sub_server_t *s, go_t go_on, void *arg)
{
    char (*urls)[128];
    if (describe(t, s->url, go_on, arg) && !strcmp(t->about.udn, s->udn) && settle_at(t, s->url)) return true;
    if (!go_on(arg) || !(urls = malloc(4 * sizeof *urls))) return false;
    const int n = dl_browse(s->udn, urls, 4, FIND_MS, go_on, arg);
    bool ok = false;
    for (int i = 0; i < n && !ok && go_on(arg); i++) ok = describe(t, urls[i], go_on, arg) && !strcmp(t->about.udn, s->udn) && settle_at(t, urls[i]);
    free(urls);
    if (!ok) { ESP_LOGW(TAG, "%s isn't there", s->udn); return false; }
    lock();
    const bool moved = !strcmp(s_use.s.udn, s->udn) && strcmp(s_use.s.url, t->w.at.url);
    if (moved) memcpy(s_use.s.url, t->w.at.url, sizeof s_use.s.url);
    unlock();
    if (moved) save();
    return true;
}

/* macbook.local is known to nobody but the house, so the house is asked. Kept until it no longer answers there. */
static bool reach(talk_t *t, const sub_server_t *s, go_t go_on, void *arg)
{
    where_t *w = &t->w;
    if (w->at.url[0] && !memcmp(&w->of, s, sizeof *s)) return true;
    bool tls;
    char host[128];
    uint16_t port;
    const char *path;
    uint8_t ip[4];
    w->of = w->at = *s;
    if (s->udn[0]) { if (look_up_dlna(t, s, go_on, arg)) return true; w->at.url[0] = 0; return false; }
    if (!web_url_split(s->url, &tls, host, sizeof host, &port, &path)) { w->at.url[0] = 0; return false; }
    if (!md_is_local(host) || tls) return true;               /* with a certificate it has to be the name */
    if (!md_find_host(host, ip, go_on, arg)) { ESP_LOGW(TAG, "%s isn't there", host); w->at.url[0] = 0; return false; }
    snprintf(w->at.url, sizeof w->at.url, "http://%u.%u.%u.%u:%u%.60s", ip[0], ip[1], ip[2], ip[3], port, path);
    return true;
}
static void unreach(talk_t *t) { t->w.at.url[0] = 0; }

static const char *salt(char b[17]) { snprintf(b, 17, "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random()); return b; }

static void on_answer(void *ctx, const uint8_t *d, size_t n) { sub_xml_feed(&((talk_t *)ctx)->xml, (const char *)d, n); }

/* t->url has been made; the caller has set where in t->ans it goes */
static sv_state_t ask(talk_t *t, go_t go_on, void *arg)
{
    const air_to_t to = { .ctx = t, .body = on_answer };
    t->ans.ok = false;
    t->ans.error = SUB_E_NONE;
    sub_xml_begin(&t->xml, sub_tag, &t->ans);
    const fetch_t r = fetch(&t->air, t->url, &to, true, go_on, arg);
    if (r == FETCH_NO_MEMORY) return SV_NO_MEMORY;
    if (r == FETCH_STOPPED) return SV_STOPPED;
    if (r == FETCH_NO_ANSWER) { unreach(t); return SV_NO_ANSWER; }
    if (r != FETCH_OK) return t->air.status == 401 || t->air.status == 403 ? SV_WRONG_LOGIN : SV_NO_SERVER;
    if (t->ans.ok) return SV_FINE;
    ESP_LOGW(TAG, "it says no: %d", t->ans.error);
    return t->ans.error == SUB_E_LOGIN ? SV_WRONG_LOGIN : t->ans.error == SUB_E_NO_TOKEN ? SV_NO_TOKEN : SV_NO_SERVER;
}

/* ---- the same in DLNA: the server has been reached; the answer is in t->ans as well ---- */
static void on_dl(void *ctx, const uint8_t *d, size_t n) { sub_xml_feed(&((talk_t *)ctx)->dl.out, (const char *)d, n); }

static sv_state_t dl_ask(talk_t *t, dl_ask_t ask, const char *id, uint32_t from, uint32_t count, go_t go_on, void *arg)
{
    if (!dl_question(t->post, sizeof t->post, t->action, t->w.type, ask, id, from, count)) return SV_NO_SERVER;
    const air_to_t to = { .ctx = t, .body = on_dl, .post = t->post, .action = t->action };
    t->dl.songs = t->ans.songs;
    t->dl.max_songs = t->ans.max_songs;
    t->dl.boxes = t->ans.albums;
    t->dl.max_boxes = t->ans.max_albums;
    t->dl.same = t->same;
    dl_answer_begin(&t->dl);
    const fetch_t r = fetch(&t->air, t->w.control, &to, true, go_on, arg);
    t->ans.n_songs = t->dl.n_songs;
    t->ans.n_albums = t->dl.n_boxes;
    t->ans.seen = (int)t->dl.seen;
    t->ans.ok = t->dl.ok;
    if (r == FETCH_NO_MEMORY) return SV_NO_MEMORY;
    if (r == FETCH_STOPPED) return SV_STOPPED;
    if (r == FETCH_NO_ANSWER) { unreach(t); return SV_NO_ANSWER; }
    return r == FETCH_OK && t->dl.ok ? SV_FINE : SV_NO_SERVER;
}

/* one song: what it says about it in *s, and in t->dl where it is */
static sv_state_t dl_song(talk_t *t, const char *id, sub_song_t *s, go_t go_on, void *arg)
{
    t->ans.songs = s;
    t->ans.max_songs = 1;
    t->ans.max_albums = 0;
    const sv_state_t r = dl_ask(t, DL_ITSELF, id, 0, 0, go_on, arg);
    return r == SV_FINE && !t->ans.n_songs ? SV_NO_SERVER : r;
}

/* Only from the same computer: what a server says isn't a way to others in the house. */
static bool dl_address(talk_t *t, const char *url) { return dl_join(t->url, sizeof t->url, t->w.control, url); }

/* ---- where a song goes, and whether it is there ---- */
static bool on_card(const char *dir, const char *stem, char p[LIB_PATH_MAX])
{
    static const char *const e[] = { "mp3", "m4a", "opus", "ogg", "flac", "wav", "aiff", "wma" };       /* the workbench may have converted it */
    for (size_t i = 0; i < sizeof e / sizeof *e; i++) if ((size_t)snprintf(p, LIB_PATH_MAX, "%s/%s.%s", dir, stem, e[i]) < LIB_PATH_MAX && rf_exists(p)) return true;
    return false;
}

static bool have(const sub_album_t *a, const sub_song_t *s)
{
    char dir[200], stem[96], p[LIB_PATH_MAX];
    return sub_place(TD_COPY_DIR, a, s, dir, sizeof dir, stem, sizeof stem) && on_card(dir, stem, p);
}

/* ================ what the screen asks for ================ */
typedef struct { sv_ask_t what; uint32_t asked; } question_t;
static bool still(void *arg) { const question_t *q = arg; return s_asker.net && q->asked == s_asked[q->what]; }

/* ---- which there are ---- */
typedef struct { question_t *q; md_found_t md; sv_found_t f[FOUND]; int n; } finder_t;
static bool still_finding(void *arg) { return still(((finder_t *)arg)->q); }

static bool same_server(const sv_found_t *a, const sv_found_t *b) { return a->s.udn[0] || b->s.udn[0] ? !strcmp(a->s.udn, b->s.udn) : !strcmp(a->name, b->name); }

/* What is there so far joins those of the last time; at the end it takes their place, so the list doesn't flicker. */
static void publish(finder_t *f, bool over)
{
    lock();
    if (over) { memcpy(s_found, f->f, sizeof f->f); s_n_found = f->n; }
    for (int i = 0; i < f->n && !over; i++) {
        int k = 0;
        while (k < s_n_found && !same_server(&s_found[k], &f->f[i])) k++;
        if (k < FOUND) { s_found[k] = f->f[i]; if (k == s_n_found) s_n_found++; }
    }
    unlock();
    tell();
}

static void found_more(void *arg)
{
    finder_t *f = arg;
    f->n = 0;
    for (int i = 0; i < f->md.n; i++) {
        const md_service_t *m = &f->md.s[i];
        sv_found_t *o = &f->f[f->n++];
        memset(o, 0, sizeof *o);
        snprintf(o->name, sizeof o->name, "%s", m->name);
        if (!m->host[0] || strlen(m->host) > 80) continue;
        snprintf(o->where, sizeof o->where, "%.80s:%u%s", m->host, m->port, m->path);
        /* by name: the number may be another one tomorrow */
        const int n = md_is_local(m->host) ? snprintf(o->s.url, sizeof o->s.url, "http://%.80s:%u%s", m->host, m->port, m->path)
                                           : snprintf(o->s.url, sizeof o->s.url, "http://%u.%u.%u.%u:%u%s", m->ip[0], m->ip[1], m->ip[2], m->ip[3], m->port, m->path);
        if ((size_t)n >= sizeof o->s.url) o->s.url[0] = 0;
    }
    publish(f, false);
}

static sv_state_t do_find(talk_t *t, question_t *q)
{
    finder_t *f = heap_caps_calloc(1, sizeof *f, MALLOC_CAP_SPIRAM);
    char (*urls)[128] = heap_caps_calloc(DL_FOUND, sizeof *urls, MALLOC_CAP_SPIRAM);
    if (f && urls) {
        f->q = q;
        f->md.service = SV_SERVICE;
        md_browse(&f->md, FIND_MS, found_more, still_finding, f);
        const int n = still(q) ? dl_browse(DL_SERVER, urls, DL_FOUND, FIND_MS, still_finding, f) : 0;
        for (int i = 0; i < n && still(q); i++) {
            if (!describe(t, urls[i], still_finding, f)) continue;
            sv_found_t *o = &f->f[f->n];
            memset(o, 0, sizeof *o);
            snprintf(o->name, sizeof o->name, "%s", t->about.name[0] ? t->about.name : "DLNA server");
            const char *host = strstr(urls[i], "://") + 3;
            snprintf(o->where, sizeof o->where, "DLNA  \xE2\x80\xA2  %.*s", (int)strcspn(host, "/"), host);
            memcpy(o->s.url, urls[i], sizeof o->s.url);
            memcpy(o->s.udn, t->about.udn, sizeof o->s.udn);
            bool knew = false;
            for (int k = 0; k < f->n && !knew; k++) knew = same_server(&f->f[k], o);
            if (knew) continue;
            f->n++;
            publish(f, false);
        }
        if (still(q)) publish(f, true);
    }
    const sv_state_t r = f && urls ? SV_FINE : SV_NO_MEMORY;
    heap_caps_free(f);
    heap_caps_free(urls);
    return r;
}

static sv_state_t do_login(talk_t *t, question_t *q)
{
    lock();
    __typeof__(s_try) with = s_try;
    unlock();
    char b[17];
    if (!reach(t, &with.s, still, q)) return SV_NO_ANSWER;
    sv_state_t r;
    if (with.s.udn[0]) {
        memcpy(with.s.url, t->w.at.url, sizeof with.s.url);
        r = dl_ask(t, DL_CHILDREN, "0", 0, 1, still, q);
    } else {
        /* not "ping": some answer that to anybody */
        if (!sub_request(t->url, sizeof t->url, &t->w.at, salt(b), "getAlbumList2", "type", "newest", "size", "1", NULL)) return SV_NO_SERVER;
        r = ask(t, still, q);
    }
    if (r != SV_FINE || !still(q)) return r;
    sv_disconnect();                         /* from the one before */
    lock();
    s_use = with;
    s_n_albums = s_n_songs = 0;
    unlock();
    s_no_download = false;
    ESP_LOGI(TAG, "it is a \"%s\"", with.s.udn[0] ? "DLNA server" : t->ans.kind);
    save();
    sv_connect();
    return SV_FINE;
}

/* The list grows at its end while the screen shows what is there: only the number of them is under the lock. */
/* ---- a DLNA server's albums and lists: from what the library has of it ---- */
/* the parts of "sub:/<album>/<song>" */
static void path_parts(const char *path, char album[SUB_ID], char song[SUB_ID])
{
    const char *a = path + sizeof LIB_SERVED - 1, *slash = strrchr(a, '/');
    album[0] = song[0] = 0;
    if (!slash) return;
    snprintf(album, SUB_ID, "%.*s", (int)(slash - a), a);
    snprintf(song, SUB_ID, "%s", slash + 1);
}

static int cmp_album(const void *a, const void *b) { const int c = strcasecmp(((const sub_album_t *)a)->name, ((const sub_album_t *)b)->name); return c ? c : strcmp(((const sub_album_t *)a)->id, ((const sub_album_t *)b)->id); }

static bool has_words(const char *in, const char *words)       /* one after the other */
{
    const size_t n = strlen(words);
    for (; *in; in++) if (!strncasecmp(in, words, n)) return true;
    return !n;
}

static sv_state_t dl_albums(sv_list_t what, const char *words)
{
    int n = 0;
    if (what == SV_PLAYLISTS) {
        lock();
        for (; n < s_n_tapes; n++) {
            sub_album_t *a = &s_albums[n];
            memset(a, 0, sizeof *a);
            memcpy(a->id, s_tapes[n].id, sizeof a->id);
            memcpy(a->name, s_tapes[n].name, sizeof a->name);
            a->songs = (uint16_t)s_tapes[n].n;
            a->list = true;
        }
        s_n_albums = n;
        unlock();
        return SV_FINE;
    }
    uint32_t *ids;
    const uint32_t ns = library_served_ids(&ids);              /* sorted by artist */
    for (uint32_t i = 0; i < ns; i++) {
        char album[SUB_ID], song[SUB_ID];
        const char *title = library_title(ids[i], LIB_ROOM), *artist = library_text(ids[i], LIB_ARTIST), *name = library_text(ids[i], LIB_ALBUM);
        const bool hit = what == SV_SEARCH && has_words(title, words);
        if (what == SV_SEARCH && !hit && !has_words(artist, words) && !has_words(name, words)) continue;
        char at[LIB_PATH_MAX];
        path_parts(library_path(ids[i], at), album, song);
        int k = n - 1;                                         /* mostly the one before; the songs of a sampler are all over the place */
        while (k >= 0 && strcmp(s_albums[k].id, album)) k--;
        if (k < 0) {
            if (n == SUB_ALBUMS) continue;
            sub_album_t *a = &s_albums[k = n++];
            memset(a, 0, sizeof *a);
            snprintf(a->id, sizeof a->id, "%s", album);
            snprintf(a->name, sizeof a->name, "%s", name);
            snprintf(a->artist, sizeof a->artist, "%s", artist);
            if (hit) snprintf(a->song, sizeof a->song, "%s", title);
        } else if (strncmp(s_albums[k].artist, artist, sizeof s_albums[k].artist - 1)) snprintf(s_albums[k].artist, sizeof s_albums[k].artist, "Various artists");
        if (what != SV_SEARCH) s_albums[k].songs++;
    }
    free(ids);
    if (what == SV_BY_NAME) qsort(s_albums, (size_t)n, sizeof *s_albums, cmp_album);
    if (what == SV_RANDOM) for (int i = n - 1; i > 0; i--) { const int k = (int)(esp_random() % (uint32_t)(i + 1)); const sub_album_t x = s_albums[i]; s_albums[i] = s_albums[k]; s_albums[k] = x; }
    lock();
    s_n_albums = n;
    unlock();
    return SV_FINE;
}

/* The ids of an album's or a playlist's songs, as the library has them: in a list of the server's they have others. Nothing else
 * of them is filled in. */
static int dl_known(const sub_album_t *a, sub_song_t *out, int max)
{
    uint32_t *ids = NULL, ns = 0;
    if (a->list) {
        lock();
        for (int i = 0; i < s_n_tapes && !ids; i++) if (!strcmp(s_tapes[i].id, a->id) && (ids = malloc(s_tapes[i].n * sizeof *ids))) memcpy(ids, s_tapes[i].ids, (ns = s_tapes[i].n) * sizeof *ids);
        unlock();
    } else ns = library_served_ids(&ids);
    int n = 0;
    for (uint32_t i = 0; i < ns && n < max; i++) {
        memset(&out[n], 0, sizeof out[n]);
        char at[LIB_PATH_MAX];
        path_parts(library_path(ids[i], at), out[n].album_id, out[n].id);
        if (out[n].id[0] && (a->list || !strcmp(out[n].album_id, a->id))) n++;
    }
    free(ids);
    return n;
}

static sv_state_t do_albums(talk_t *t, question_t *q, const sub_server_t *s)
{
    char b[17], size[8], from[8], words[sizeof s_words];
    lock();
    const sv_list_t what = s_list;
    memcpy(words, s_words, sizeof words);
    unlock();
    if (s->udn[0]) return dl_albums(what, words);
    static const struct { const char *type; bool all; } k[SV_SORTS] = {       /* all: page after page, the others only the first ones */
        [SV_NEWEST] = { "newest", false }, [SV_BY_ARTIST] = { "alphabeticalByArtist", true }, [SV_BY_NAME] = { "alphabeticalByName", true }, [SV_FREQUENT] = { "frequent", false },
        [SV_RECENT] = { "recent", false }, [SV_STARRED] = { "starred", true }, [SV_RANDOM] = { "random", false } };
    const bool all = what < SV_SORTS && k[what].all;
    int n = 0;
    for (int off = 0; n < SUB_ALBUMS;) {
        if (!reach(t, s, still, q)) return SV_NO_ANSWER;
        const int most = all ? SUB_PAGE : FIRST;
        snprintf(size, sizeof size, "%d", most);
        snprintf(from, sizeof from, "%d", off);
        const int ok = what == SV_SEARCH ? sub_request(t->url, sizeof t->url, &t->w.at, salt(b), "search3", "query", words, "artistCount", "0", "albumCount", HITS, "songCount", HITS, NULL)
                     : what == SV_PLAYLISTS ? sub_request(t->url, sizeof t->url, &t->w.at, salt(b), "getPlaylists", NULL)
                     : sub_request(t->url, sizeof t->url, &t->w.at, salt(b), "getAlbumList2", "type", k[what].type, "size", size, "offset", from, NULL);
        if (!ok) return SV_NO_SERVER;
        t->ans.albums = s_albums;
        t->ans.n_albums = n;
        t->ans.max_albums = SUB_ALBUMS;
        const sv_state_t r = ask(t, still, q);
        if (r != SV_FINE || !still(q)) return r;
        n = t->ans.n_albums;
        lock();
        s_n_albums = n;
        unlock();
        if (!all || t->ans.seen < most) break;
        off += t->ans.seen;
        t->ans.seen = 0;
        tell();
    }
    return SV_FINE;
}

static sv_state_t do_songs(talk_t *t, question_t *q, const sub_server_t *s)
{
    char b[17];
    lock();
    sub_album_t a = s_open;
    unlock();
    if (!reach(t, s, still, q)) return SV_NO_ANSWER;
    sv_state_t r = SV_FINE;
    if (!s->udn[0]) {
        if (!sub_request(t->url, sizeof t->url, &t->w.at, salt(b), a.list ? "getPlaylist" : "getAlbum", "id", a.id, NULL)) return SV_NO_SERVER;
        t->ans.songs = s_songs;
        t->ans.max_songs = SUB_SONGS;
        r = ask(t, still, q);
    } else {                                 /* the library doesn't know everything about them */
        const int n = dl_known(&a, s_songs, SUB_SONGS);
        int k = 0;
        for (int i = 0; i < n && r == SV_FINE; i++) {
            char id[SUB_ID];
            memcpy(id, s_songs[i].id, sizeof id);
            r = dl_song(t, id, &s_songs[k], still, q);
            if (r == SV_FINE) k++; else if (r == SV_NO_SERVER) r = SV_FINE;       /* gone meanwhile */
        }
        t->ans.n_songs = k;
    }
    if (r != SV_FINE || !still(q)) return r;
    if (t->ans.a.artist[0]) memcpy(a.artist, t->ans.a.artist, sizeof a.artist);       /* a search gives the song's artist */
    if (t->ans.a.name[0]) memcpy(a.name, t->ans.a.name, sizeof a.name);
    sub_album_t in = a;
    in.list |= s->udn[0] != 0;               /* it doesn't say whose an album is, only its songs do */
    for (int i = 0; i < t->ans.n_songs; i++) s_here[i] = have(&in, &s_songs[i]);
    lock();
    s_open = a;
    s_n_songs = t->ans.n_songs;
    unlock();
    return SV_FINE;
}

/* ---- its songs, into the library ---- */
static lib_track_t *s_put;                   /* SERVE of them: the asker's */
#define SERVE 50

static uint8_t format_of(const char *suffix)
{
    static const struct { const char *s; uint8_t f; } k[] = { { "mp3", MF_MP3 }, { "m4a", MF_M4A }, { "mp4", MF_M4A }, { "opus", MF_OPUS }, { "ogg", MF_VORBIS }, { "flac", MF_FLAC }, { "wav", MF_WAV }, { "aif", MF_AIFF }, { "aiff", MF_AIFF }, { "aifc", MF_AIFF }, { "wma", MF_WMA } };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) if (!strcasecmp(suffix, k[i].s)) return k[i].f;
    return MF_UNKNOWN;
}

static bool song_path(char *out, size_t cap, const char *album, const sub_song_t *s)
{
    return !strchr(album, '/') && !strchr(s->id, '/') && (size_t)snprintf(out, cap, LIB_SERVED "%s/%s", album[0] ? album : "-", s->id) < cap;
}

/* album: where they are from, if they don't say. False: no room for more */
static bool serve(const sub_song_t *s, int n, const char *album)
{
    char cover_of[SUB_ID] = "", cover[SUB_ID] = "";
    for (int i = 0; i < n;) {
        uint32_t k = 0;
        for (; i < n && k < SERVE; i++) {
            lib_track_t *t = &s_put[k];
            const char *al = s[i].album_id[0] ? s[i].album_id : album;
            memset(t, 0, sizeof *t);
            if (!song_path(t->path, sizeof t->path, al, &s[i])) continue;
            snprintf(t->title, sizeof t->title, "%s", s[i].title[0] ? s[i].title : "Untitled");
            snprintf(t->artist, sizeof t->artist, "%s", s[i].artist[0] ? s[i].artist : "Unknown Artist");
            snprintf(t->album, sizeof t->album, "%s", s[i].album);
            snprintf(t->genre, sizeof t->genre, "%s", s[i].genre);
            t->track_no = s[i].disc > 1 && s[i].disc < 100 && s[i].track < 100 ? (uint16_t)(s[i].disc * 100 + s[i].track) : s[i].track;
            t->duration_ms = s[i].seconds < 86400 ? s[i].seconds * 1000 : 0;
            t->size = s[i].size;
            t->mtime = s_tag;
            t->format = format_of(s[i].suffix);
            /* some have a picture of its own for every song: one for the album is enough */
            if (!al[0] || strcmp(cover_of, al) || !cover[0]) { snprintf(cover_of, sizeof cover_of, "%s", al); snprintf(cover, sizeof cover, "%s", s[i].cover); }
            if (strlen(cover) < sizeof t->place) snprintf(t->place, sizeof t->place, "%.*s", (int)sizeof t->place - 1, cover);
            k++;
        }
        if (library_serve(s_put, k) < k) return false;
    }
    return true;
}

/* A number for the server, never 0. DLNA: it keeps that wherever it is. Else it is another one if its address is typed another way: then
 * a cleanup leaves the old songs alone */
static uint32_t tag_of(const sub_server_t *s)
{
    char both[sizeof s->url + sizeof s->user + 1], h[33];
    snprintf(both, sizeof both, "%s %s", s->udn[0] ? s->udn : s->url, s->user);
    sub_md5(both, strlen(both), h);
    h[8] = 0;
    const uint32_t n = (uint32_t)strtoul(h, NULL, 16);
    return n > LIB_DECKS ? n : LIB_DECKS + 1;
}

static void drop_strays(stray_t *t, int n)
{
    for (int i = 0; t && i < n; i++) { free(t[i].line); free(t[i].to); free(t[i].text); }
    free(t);
}

static void drop_tapes(tape_t *t, int n)
{
    for (int i = 0; t && i < n; i++) free(t[i].ids);
    heap_caps_free(t);
}

static bool next_question(question_t *q, sv_ask_t before);
static void answer(talk_t *t, question_t *q);

/* What the screen asks meanwhile: thousands of songs take a while. */
static void others_first(talk_t *t, const question_t *q)
{
    question_t other;
    while (still((void *)q) && next_question(&other, SV_LIBRARY)) answer(t, &other);
}

/* one part of it */
static sv_state_t part(talk_t *t, question_t *q, const sub_server_t *s, sub_song_t *songs, sub_album_t *albums, const char *method, const char *const a[10])
{
    others_first(t, q);
    sv_state_t r = SV_NO_ANSWER;
    for (int tries = 0; tries < 3 && r == SV_NO_ANSWER; tries++) {
        if (!still(q)) return SV_STOPPED;
        if (!reach(t, s, still, q)) continue;
        char b[17];
        if (!sub_request(t->url, sizeof t->url, &t->w.at, salt(b), method, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], NULL)) return SV_NO_SERVER;
        memset(&t->ans, 0, sizeof t->ans);
        t->ans.songs = songs;
        t->ans.max_songs = songs ? SUB_SONGS : 0;
        t->ans.albums = albums;
        t->ans.max_albums = albums ? PAGE : 0;
        r = ask(t, still, q);
    }
    return still(q) ? r : SV_STOPPED;
}
#define WITH(...) (const char *const[10]){ __VA_ARGS__ }      /* name, value, … */

static sv_state_t all_songs(talk_t *t, question_t *q, const sub_server_t *s, sub_song_t *so, sub_album_t *al, bool *full)
{
    char from[12];
    sv_state_t r;
    const td_server_ev_t some = { .library = true };
    /* a search for nothing finds everything, on most of them */
    for (int off = 0;; off += t->ans.n_songs) {
        snprintf(from, sizeof from, "%d", off);
        r = part(t, q, s, so, NULL, "search3", WITH("query", "", "songCount", "200", "songOffset", from, "artistCount", "0", "albumCount", "0"));
        if (r != SV_FINE) return r;
        if (!t->ans.n_songs) { if (off) return SV_FINE; break; }
        if (!serve(so, t->ans.n_songs, "")) { *full = true; return SV_FINE; }
        if (!off) td_post(TD_EVT_SERVER, &some, sizeof some); else tell();
    }
    /* else album by album */
    for (int off = 0, seen = 0;; off += seen) {
        snprintf(from, sizeof from, "%d", off);
        r = part(t, q, s, NULL, al, "getAlbumList2", WITH("type", "alphabeticalByName", "size", "200", "offset", from));
        if (r != SV_FINE) return r;
        const int n = t->ans.n_albums;
        if (!(seen = t->ans.seen)) return SV_FINE;
        for (int i = 0; i < n; i++) {
            r = part(t, q, s, so, NULL, "getAlbum", WITH("id", al[i].id));
            if (r == SV_NO_SERVER) continue;             /* gone meanwhile */
            if (r != SV_FINE) return r;
            for (int k = 0; k < t->ans.n_songs; k++) if (!so[k].album[0]) memcpy(so[k].album, al[i].name, sizeof so[k].album);
            if (!serve(so, t->ans.n_songs, al[i].id)) { *full = true; return SV_FINE; }
        }
        if (!off) td_post(TD_EVT_SERVER, &some, sizeof some); else tell();
    }
}

static void add_tape(tape_t *tapes, int *n_tapes, const sub_album_t *a, uint32_t *ids, uint32_t n)       /* takes ids */
{
    if (!n || *n_tapes == TAPES) { free(ids); return; }
    tape_t *w = &tapes[(*n_tapes)++];
    snprintf(w->name, sizeof w->name, "%s", a->name[0] ? a->name : "Playlist");
    memcpy(w->id, a->id, sizeof w->id);
    w->ids = ids;
    w->n = n;
}

static sv_state_t all_tapes(talk_t *t, question_t *q, const sub_server_t *s, sub_song_t *so, sub_album_t *al, tape_t *tapes, int *n_tapes)
{
    sv_state_t r = part(t, q, s, NULL, al, "getPlaylists", WITH(NULL));
    if (r != SV_FINE) return r == SV_NO_SERVER ? SV_FINE : r;
    const int n = t->ans.n_albums;
    for (int i = 0; i < n && *n_tapes < TAPES; i++) {
        r = part(t, q, s, so, NULL, "getPlaylist", WITH("id", al[i].id));
        if (r == SV_NO_SERVER) continue;
        if (r != SV_FINE) return r;
        uint32_t *ids = malloc((size_t)(t->ans.n_songs + 1) * sizeof *ids), k = 0;
        for (int c = 0; ids && c < t->ans.n_songs; c++) {
            char p[sizeof s_put->path];
            if (!song_path(p, sizeof p, so[c].album_id, &so[c])) continue;
            uint32_t id = library_serve_has(p);
            if (id == LIB_NONE && serve(&so[c], 1, "")) id = library_find(p);
            if (id != LIB_NONE) ids[k++] = id;
        }
        add_tape(tapes, n_tapes, &al[i], ids, k);
    }
    return SV_FINE;
}

/* ---- a DLNA server's: by asking for everything that is a song, or, if it can't search, folder by folder ---- */
/* A file stands in many lists, under another id in each. The first is the one it has here. */
typedef struct { uint64_t *key; uint32_t *id, cap, n; } known_t;

static uint32_t *known_at(known_t *k, uint64_t key)
{
    uint32_t i = (uint32_t)(key ^ key >> 32) & (k->cap - 1);
    while (k->id[i] != LIB_NONE && k->key[i] != key) i = (i + 1) & (k->cap - 1);
    k->key[i] = key;
    return &k->id[i];
}

static bool known_grow(known_t *k)
{
    if (k->cap && k->n + DL_PAGE < k->cap / 4 * 3) return true;
    known_t b = { .cap = k->cap ? k->cap * 2 : 4096 };
    b.key = heap_caps_calloc(b.cap, sizeof *b.key, MALLOC_CAP_SPIRAM);
    b.id = heap_caps_malloc(b.cap * sizeof *b.id, MALLOC_CAP_SPIRAM);
    if (!b.key || !b.id) { heap_caps_free(b.key); heap_caps_free(b.id); return false; }
    memset(b.id, 0xFF, b.cap * sizeof *b.id);                 /* LIB_NONE */
    for (uint32_t i = 0; i < k->cap; i++) if (k->id[i] != LIB_NONE) { *known_at(&b, k->key[i]) = k->id[i]; b.n++; }
    heap_caps_free(k->key);
    heap_caps_free(k->id);
    *k = b;
    return true;
}

typedef struct {
    talk_t *t; question_t *q; const sub_server_t *s;
    sub_song_t *so; sub_album_t *al;         /* a page of them */
    uint64_t same[DL_PAGE];
    known_t known, folders;                  /* folders: those on the way, by their id. One can be in itself */
    sub_album_t *lists; int n_lists;         /* TAPES of them */
    char (*todo)[SUB_ID]; int n_todo, cap_todo;
    bool full;
} dl_all_t;

static sv_state_t dl_part(dl_all_t *d, dl_ask_t what, const char *id, uint32_t from)
{
    talk_t *t = d->t;
    others_first(t, d->q);
    sv_state_t r = SV_NO_ANSWER;
    for (int tries = 0; tries < 3 && r == SV_NO_ANSWER; tries++) {
        if (!still(d->q)) return SV_STOPPED;
        if (!reach(t, d->s, still, d->q)) continue;
        memset(&t->ans, 0, sizeof t->ans);
        t->ans.songs = d->so;
        t->ans.max_songs = DL_PAGE;
        t->ans.albums = d->al;
        t->ans.max_albums = DL_PAGE;
        t->same = d->same;
        r = dl_ask(t, what, id, from, DL_PAGE, still, d->q);
        t->same = NULL;
    }
    return still(d->q) ? r : SV_STOPPED;
}

/* the songs of this page into the library. ids, if there: which they are there */
static bool dl_serve(dl_all_t *d, uint32_t *ids, uint32_t *n_ids)
{
    if (!known_grow(&d->known)) return false;
    uint64_t key[DL_PAGE];
    char p[sizeof s_put->path];
    const int n = d->t->ans.n_songs;
    int k = 0;                               /* the new ones to the front: served together, that is much less work */
    for (int i = 0; i < n; i++) {
        bool knew = *known_at(&d->known, d->same[i]) != LIB_NONE;
        for (int j = 0; j < k && !knew; j++) knew = key[j] == d->same[i];
        if (knew) continue;
        key[k] = d->same[i];
        if (k != i) d->so[k] = d->so[i];
        k++;
    }
    const bool all = serve(d->so, k, "");
    for (int i = 0; i < k; i++) {
        const uint32_t id = song_path(p, sizeof p, d->so[i].album_id, &d->so[i]) ? library_serve_has(p) : LIB_NONE;
        if (id == LIB_NONE) continue;
        *known_at(&d->known, key[i]) = id;
        d->known.n++;
    }
    for (int i = 0; ids && i < n && *n_ids < SUB_SONGS; i++) {
        const uint32_t id = *known_at(&d->known, d->same[i]);
        if (id != LIB_NONE) ids[(*n_ids)++] = id;
    }
    return all;
}

static void dl_take_lists(dl_all_t *d)
{
    for (int i = 0; i < d->t->ans.n_albums; i++) {
        bool knew = !d->al[i].list || d->n_lists == TAPES;
        for (int k = 0; k < d->n_lists && !knew; k++) knew = !strcmp(d->lists[k].id, d->al[i].id);
        if (!knew) d->lists[d->n_lists++] = d->al[i];
    }
}

static void dl_take_folders(dl_all_t *d)
{
    for (int i = 0; i < d->t->ans.n_albums && d->n_todo < FOLDERS; i++) {
        if (d->al[i].list || !known_grow(&d->folders)) continue;
        uint64_t key = 14695981039346656037ull;
        for (const char *c = d->al[i].id; *c; c++) key = (key ^ (uint8_t)*c) * 1099511628211ull;
        uint32_t *at = known_at(&d->folders, key);
        if (*at != LIB_NONE) continue;
        *at = 0;
        d->folders.n++;
        if (d->n_todo == d->cap_todo) {
            void *b = heap_caps_realloc(d->todo, (size_t)(d->cap_todo + 200) * sizeof *d->todo, MALLOC_CAP_SPIRAM);
            if (!b) return;
            d->todo = b;
            d->cap_todo += 200;
        }
        memcpy(d->todo[d->n_todo++], d->al[i].id, SUB_ID);
    }
}

static sv_state_t dl_songs(dl_all_t *d)
{
    sv_state_t r;
    const td_server_ev_t some = { .library = true };
    for (uint32_t off = 0;;) {
        r = dl_part(d, DL_SEARCH, DL_SONGS, off);
        if (r != SV_FINE && r != SV_NO_SERVER) return r;
        if (r == SV_NO_SERVER || !d->t->dl.seen) { if (!d->known.n) break; return SV_FINE; }        /* it can't search */
        if (!dl_serve(d, NULL, NULL)) { d->full = true; return SV_FINE; }
        if (!off) td_post(TD_EVT_SERVER, &some, sizeof some); else tell();
        off += d->t->dl.seen;
        if (d->t->dl.total && off >= d->t->dl.total) { if (!d->known.n) break; return SV_FINE; }
    }
    char id[SUB_ID] = "0";
    for (int i = 0;; i++) {
        for (uint32_t off = 0;;) {
            r = dl_part(d, DL_CHILDREN, id, off);
            if (r == SV_NO_SERVER && i) break;           /* gone meanwhile */
            if (r != SV_FINE) return r;
            const uint32_t before = d->known.n;
            if (!dl_serve(d, NULL, NULL)) { d->full = true; return SV_FINE; }
            if (!before && d->known.n) td_post(TD_EVT_SERVER, &some, sizeof some); else if (d->known.n > before) tell();
            dl_take_lists(d);
            dl_take_folders(d);
            off += d->t->dl.seen;
            if (!d->t->dl.seen || (d->t->dl.total && off >= d->t->dl.total)) break;
        }
        if (i == d->n_todo) return SV_FINE;
        memcpy(id, d->todo[i], sizeof id);
    }
}

static sv_state_t dl_tapes(dl_all_t *d, tape_t *tapes, int *n_tapes)
{
    sv_state_t r;
    for (uint32_t off = 0; d->n_lists < TAPES;) {
        r = dl_part(d, DL_SEARCH, DL_TAPES, off);
        if (r == SV_NO_SERVER) break;
        if (r != SV_FINE) return r;
        dl_take_lists(d);
        off += d->t->dl.seen;
        if (!d->t->dl.seen || (d->t->dl.total && off >= d->t->dl.total)) break;
    }
    for (int i = 0; i < d->n_lists; i++) {
        uint32_t *ids = malloc(SUB_SONGS * sizeof *ids), n = 0;
        r = SV_FINE;
        for (uint32_t off = 0; ids && n < SUB_SONGS;) {
            r = dl_part(d, DL_CHILDREN, d->lists[i].id, off);
            if (r != SV_FINE || !dl_serve(d, ids, &n)) break;
            off += d->t->dl.seen;
            if (!d->t->dl.seen || (d->t->dl.total && off >= d->t->dl.total)) break;
        }
        if (r != SV_FINE && r != SV_NO_SERVER) { free(ids); return r; }
        add_tape(tapes, n_tapes, &d->lists[i], ids, n);
    }
    return SV_FINE;
}

static sv_state_t dl_everything(talk_t *t, question_t *q, const sub_server_t *s, sub_song_t *so, sub_album_t *al, tape_t *tapes, int *n_tapes, bool *full)
{
    dl_all_t *d = heap_caps_calloc(1, sizeof *d, MALLOC_CAP_SPIRAM);
    if (!d) return SV_NO_MEMORY;
    *d = (dl_all_t){ .t = t, .q = q, .s = s, .so = so, .al = al, .lists = heap_caps_calloc(TAPES, sizeof *d->lists, MALLOC_CAP_SPIRAM) };
    sv_state_t r = d->lists && known_grow(&d->known) ? dl_songs(d) : SV_NO_MEMORY;
    if (r == SV_FINE) r = dl_tapes(d, tapes, n_tapes);
    *full = d->full;
    heap_caps_free(d->lists);
    heap_caps_free(d->todo);
    heap_caps_free(d->known.key);
    heap_caps_free(d->known.id);
    heap_caps_free(d->folders.key);
    heap_caps_free(d->folders.id);
    heap_caps_free(d);
    return r;
}

static sv_state_t do_library(talk_t *t, question_t *q, const sub_server_t *s)
{
    sub_song_t *so = heap_caps_malloc(SUB_SONGS * sizeof *so, MALLOC_CAP_SPIRAM);
    sub_album_t *al = heap_caps_malloc(PAGE * sizeof *al, MALLOC_CAP_SPIRAM);
    tape_t *tapes = heap_caps_calloc(TAPES, sizeof *tapes, MALLOC_CAP_SPIRAM);
    s_put = heap_caps_malloc(SERVE * sizeof *s_put, MALLOC_CAP_SPIRAM);
    int n = 0;
    bool full = false;
    sv_state_t r = SV_NO_MEMORY;
    s_tag = tag_of(s);
    if (so && al && tapes && s_put && s->udn[0]) {
        s_can_start_at = false;
        library_serve_begin();
        r = dl_everything(t, q, s, so, al, tapes, &n, &full);
    } else if (so && al && tapes && s_put) {
        r = part(t, q, s, NULL, NULL, "getOpenSubsonicExtensions", WITH(NULL));
        s_can_start_at = r == SV_FINE && t->ans.can_start_at;
        library_serve_begin();
        if (r == SV_FINE || r == SV_NO_SERVER) r = all_songs(t, q, s, so, al, &full);
        if (r == SV_FINE) r = all_tapes(t, q, s, so, al, tapes, &n);
    }
    lock();
    const bool good = r == SV_FINE && still(q) && s_on;
    if (good) { tape_t *old = s_tapes; const int k = s_n_tapes; s_tapes = tapes; s_n_tapes = n; tapes = old; n = k; }
    if (good && s->udn[0] && s_listed) question(SV_ALBUMS);  /* they are made of these */
    unlock();
    if (good) library_serve_end();
    if (!s_on) library_unserve();            /* it may have come after sv_disconnect had taken them out */
    drop_tapes(tapes, n);
    heap_caps_free(so);
    heap_caps_free(al);
    heap_caps_free(s_put);
    ESP_LOGI(TAG, "%u songs served, %d playlists: %d", (unsigned)library_served_count(), s_n_tapes, r);
    const td_server_ev_t e = { .library = true };
    td_post(TD_EVT_SERVER, &e, sizeof e);
    return good && full ? SV_NO_MEMORY : r;
}

/* ---- covers ---- */
typedef struct { FILE *f; size_t n; bool bad; } pic_t;
static void on_pic(void *ctx, const uint8_t *d, size_t n)
{
    pic_t *p = ctx;
    if (!p->n && (n < 3 || memcmp(d, "\xFF\xD8\xFF", 3))) p->bad = true;
    p->n += n;
    if (p->n > COVER_MAX) p->bad = true;
    if (!p->bad && fwrite(d, 1, n, p->f) != n) p->bad = true;
}

static void cover_path(char *out, size_t cap, const char *cover)
{
    char both[sizeof s_use.s.url + SUB_ID + 2], h[33];
    lock();
    snprintf(both, sizeof both, "%s %s", s_use.s.udn[0] ? s_use.s.udn : s_use.s.url, cover);
    unlock();
    sub_md5(both, strlen(both), h);
    snprintf(out, cap, COVERS "/%.16s.jpg", h);
}

/* an empty file: there is none, don't ask again */
static void no_cover(const char *p) { FILE *f = fopen(p, "wb"); if (f) fclose(f); }

static sv_state_t do_cover(talk_t *t, question_t *q, const sub_server_t *s)
{
    char id[SUB_ID] = "", p[sizeof COVERS + 32], b[17];
    lock();
    if (s_n_want) memcpy(id, s_want[s_n_want - 1], sizeof id);
    unlock();
    if (!id[0]) return SV_FINE;
    cover_path(p, sizeof p, id);
    sv_state_t r = SV_NO_ANSWER;
    const deck_state_t st = app_state_get();
    const bool may = st != DECK_RECORDING && st != DECK_REC_PAUSED && !recorder_radio() && reach(t, s, still, q);         /* else the recorder has the card */
    bool there = may;
    if (may && s->udn[0]) {
        sub_song_t one;
        const sv_state_t is = dl_song(t, id, &one, still, q);
        there = is == SV_FINE && t->dl.art[0] && dl_address(t, t->dl.art);
        if (!there && (is == SV_FINE || is == SV_NO_SERVER)) { rf_mkdirs(COVERS); no_cover(p); r = SV_FINE; }
    }
    if (there && (s->udn[0] || sub_request(t->url, sizeof t->url, &t->w.at, salt(b), "getCoverArt", "id", id, "size", "600", NULL))) {
        rf_mkdirs(COVERS);
        pic_t pic = { .f = fopen(COVERS "/.new", "wb") };
        const air_to_t to = { .ctx = &pic, .body = on_pic, .file = true };
        const fetch_t f = pic.f ? fetch(&t->air, t->url, &to, true, still, q) : FETCH_STOPPED;
        const bool whole = pic.f && fclose(pic.f) == 0 && f == FETCH_OK && !pic.bad && pic.n;
        if (whole && rename(COVERS "/.new", p) == 0) r = SV_FINE;
        else remove(COVERS "/.new");
        if ((f == FETCH_REFUSED && t->air.status == 404) || (f == FETCH_OK && !whole)) { no_cover(p); r = SV_FINE; }
        if (f == FETCH_NO_ANSWER) unreach(t);
    }
    lock();
    for (int i = 0; i < s_n_want; i++) if (!strcmp(s_want[i], id)) { memmove(&s_want[i], &s_want[i + 1], (size_t)(--s_n_want - i) * sizeof s_want[0]); break; }
    if (s_n_want) s_todo[SV_COVER] = true;
    unlock();
    const td_server_ev_t e = { .cover = r == SV_FINE };
    if (e.cover) td_post(TD_EVT_SERVER, &e, sizeof e);
    return r;
}

/* ---- songs on tapes that it doesn't have any more ---- */
typedef struct { stray_t *t; int n, cap, tape; bool bad; } strays_t;

static void stray(void *ctx, const char *line, const char *path, const char *text)
{
    strays_t *s = ctx;
    if (s->bad || library_find(path) != LIB_NONE) return;
    if (s->n == s->cap) {
        stray_t *t = realloc(s->t, (size_t)(s->cap + 100) * sizeof *t);
        if (!t) { s->bad = true; return; }
        s->t = t;
        s->cap += 100;
    }
    stray_t *o = &s->t[s->n++];
    *o = (stray_t){ .line = strdup(line), .text = strdup(text), .tapes = (uint16_t)s->tape };
    if (!o->line || !o->text) s->bad = true;
}

static int cmp_stray(const void *a, const void *b) { const stray_t *x = a, *y = b; const int c = strcmp(x->line, y->line); return c ? c : (int)x->tapes - (int)y->tapes; }
static int cmp_gone(const void *a, const void *b)
{
    const stray_t *x = a, *y = b;
    if (!x->to != !y->to) return x->to ? 1 : -1;
    const int c = strcasecmp(x->text, y->text);
    return c ? c : strcmp(x->line, y->line);
}
static int cmp_line(const void *a, const void *b) { return strcmp(((const playlist_edit_t *)a)->line, ((const playlist_edit_t *)b)->line); }

/* where it is now: "Artist - Title" can have more than one " - " */
static char *moved_to(const char *text)
{
    char artist[128], p[LIB_BESIDE], at[LIB_PATH_MAX];
    for (const char *d = strstr(text, " - "); d; d = strstr(d + 1, " - ")) {
        snprintf(artist, sizeof artist, "%.*s", (int)(d - text), text);
        const uint32_t id = library_find_song(artist, d + 3);
        if (id == LIB_NONE) continue;
        if (library_served(id) && !library_lent(id)) snprintf(p, sizeof p, "%s#%08lx", library_path(id, at), (unsigned long)library_served_by(id));
        else { if (!*library_path(id, at)) return NULL; snprintf(p, sizeof p, "%s", at); }
        return strdup(p);
    }
    return NULL;
}

/* the library is as the server just said, whole */
static sv_state_t tidy_look(question_t *q, uint32_t tag)
{
    strays_t s = { 0 };
    playlist_t *l;
    const uint32_t nl = playlist_list(TD_TAPE_DIR, &l);
    for (uint32_t i = 0; i < nl && !s.bad; i++) { s.tape = (int)i; playlist_of_server(TD_TAPE_DIR, l[i].name, tag, stray, &s); }
    free(l);
    if (s.bad) { drop_strays(s.t, s.n); return SV_NO_MEMORY; }
    if (s.n) qsort(s.t, (size_t)s.n, sizeof *s.t, cmp_stray);
    int k = 0;                               /* each once; tapes: first which one, then how many */
    for (int i = 0, last = -1; i < s.n; i++) {
        const int tape = s.t[i].tapes;
        if (k && !strcmp(s.t[k - 1].line, s.t[i].line)) { s.t[k - 1].tapes += tape != last; free(s.t[i].line); free(s.t[i].text); }
        else { s.t[k] = s.t[i]; s.t[k].tapes = 1; s.t[k].to = moved_to(s.t[k].text); k++; }
        last = tape;
    }
    if (k) qsort(s.t, (size_t)k, sizeof *s.t, cmp_gone);
    lock();
    stray_t *old = s_strays;
    const int n = s_n_strays;
    s_strays = s.t;
    s_n_strays = k;
    s_looked = still(q);
    unlock();
    drop_strays(old, n);
    return SV_FINE;
}

static sv_state_t do_tidy(question_t *q, uint32_t tag)
{
    const bool go = atomic_exchange(&s_tidy, false);
    lock();
    const bool whole = s_on && s_state[SV_LIBRARY] == SV_FINE;            /* else what hasn't come yet would look as if it were gone */
    const sv_state_t why = s_state[SV_LIBRARY];
    unlock();
    if (!whole) return why == SV_FINE || why == SV_BUSY ? SV_STOPPED : why;
    if (!go) return tidy_look(q, tag);
    /* only this task changes the list */
    playlist_edit_t *e = malloc((size_t)(s_n_strays + 1) * sizeof *e);
    if (!e) return SV_NO_MEMORY;
    for (int i = 0; i < s_n_strays; i++) e[i] = (playlist_edit_t){ s_strays[i].line, s_strays[i].to };
    qsort(e, (size_t)s_n_strays, sizeof *e, cmp_line);
    const int r = still(q) ? playlist_edit(TD_TAPE_DIR, e, (uint32_t)s_n_strays) : 0;
    free(e);
    if (r < 0) ESP_LOGE(TAG, "a tape can't be written");
    const td_server_ev_t ev = { .library = true };
    td_post(TD_EVT_SERVER, &ev, sizeof ev);
    return tidy_look(q, tag);                 /* what is left: nothing, unless the card fails */
}

static bool next_question(question_t *q, sv_ask_t before)     /* only those before that one */
{
    bool any = false;
    lock();
    for (int i = 0; i < (int)before && !any; i++) if (s_todo[i]) {
        any = true;
        *q = (question_t){ .what = (sv_ask_t)i, .asked = s_asked[i] };
        s_todo[i] = false;
        if (i == SV_ALBUMS) s_n_albums = 0;
        if (i == SV_SONGS) s_n_songs = 0;
    }
    unlock();
    return any;
}

static void answer(talk_t *t, question_t *q)          /* t NULL: there is no Wi-Fi, or no memory */
{
    sv_state_t r = !s_asker.net ? SV_NO_WIFI : SV_NO_MEMORY;
    lock();
    const sub_server_t s = s_use.s;
    unlock();
    if (t) {
        memset(&t->ans, 0, sizeof t->ans);
        if (q->what == SV_FIND) r = do_find(t, q);
        else if (q->what == SV_LOGIN) r = do_login(t, q);
        else if (!s.url[0]) r = SV_NO_SERVER;
        else r = q->what == SV_ALBUMS ? do_albums(t, q, &s) : q->what == SV_SONGS ? do_songs(t, q, &s) : q->what == SV_COVER ? do_cover(t, q, &s) : q->what == SV_TIDY ? do_tidy(q, tag_of(&s)) : do_library(t, q, &s);
        if (!s_asker.net) r = SV_NO_WIFI;
    }
    lock();
    if (q->asked == s_asked[q->what] && !s_todo[q->what]) s_state[q->what] = r;
    if (q->what == SV_COVER && !t) s_n_want = 0;
    unlock();
    if (q->what != SV_COVER) tell();
}

/* connected, and it hasn't worked yet: again after a while */
static bool try_again(void)
{
    lock();
    const sv_state_t r = s_state[SV_LIBRARY];
    const bool yes = s_on && (r == SV_NO_WIFI || r == SV_NO_ANSWER || r == SV_STOPPED);
    unlock();
    return yes;
}

static void ask_task(void *arg)
{
    (void)arg;
    for (;;) {
        question_t q;
        if (!next_question(&q, SV_KINDS)) {
            const bool again = try_again();
            if (ulTaskNotifyTake(pdTRUE, again ? pdMS_TO_TICKS(AGAIN_MS) : portMAX_DELAY) || !again) continue;
            lock();
            if (s_on && !s_todo[SV_LIBRARY]) { s_todo[SV_LIBRARY] = true; s_asked[SV_LIBRARY]++; }     /* the state stays what it was: this may go on for hours */
            unlock();
            continue;
        }
        net_hold_t *net = hold_net(&s_asker);
        for (const int64_t t0 = esp_timer_get_time(); net && !s_asker.net && !s_asker.no_net && net_on() && esp_timer_get_time() - t0 < WAIT_US;) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
        talk_t *t = s_asker.net ? heap_caps_calloc(1, sizeof *t, MALLOC_CAP_SPIRAM) : NULL;
        do answer(t, &q); while (next_question(&q, SV_KINDS));
        heap_caps_free(t);
        net_release(net);
    }
}

/* ================ copying ================ */
typedef enum { GOT, CANT_SO, ODD, STOPPED, LOGIN, NO_ANSWER, NO_WIFI, CARD, FULL, NO_SONG } got_t;    /* CANT_SO: perhaps another way; ODD: it isn't anything we play */
typedef struct {
    talk_t       talk;
    sub_server_t s;
    uint32_t     stops;                      /* as it was when this one began */
    bf_t        *f;
    uint8_t     *buf;
    size_t       n;                          /* in buf */
    uint64_t     at;                         /* bytes, also those in buf */
    uint64_t     size;                       /* as the server's list has it */
    uint64_t     most;                       /* a picture may not be endless */
    uint64_t     room, room_at;              /* free on the card, when `at` was so much */
    uint8_t      head[64];
    bool         fresh;                      /* nothing of this answer has come yet */
    bool         song, card, full, odd;
    int64_t      told;
    char         cover_of[200];              /* the album whose picture was asked for last */
    sub_song_t   songs[SUB_SONGS];
    uint32_t     ids[SUB_SONGS];             /* in the library: for a tape */
} getter_t;

static bool wanted(const getter_t *g) { return g->stops == s_stops; }

static get_hold_t in_the_way(get_hold_t now)
{
    const deck_state_t st = app_state_get();
    if (st == DECK_RECORDING || st == DECK_REC_PAUSED || recorder_radio()) return GET_HOLD_REC;
    if (player_lead_ms() < (now == GET_HOLD_PLAY ? LEAD_OK : LEAD_LOW)) return GET_HOLD_PLAY;
    return s_getter.net ? GET_GOES : GET_HOLD_WIFI;
}

static void set_hold(get_hold_t h)
{
    lock();
    const bool other = s_info.hold != h;
    s_info.hold = h;
    unlock();
    if (other) tell();
}

/* until nothing is in the way */
static got_t gate(getter_t *g)
{
    get_hold_t h = GET_GOES;
    for (int64_t gone = 0, held = 0; wanted(g);) {
        const int64_t now = esp_timer_get_time();
        h = in_the_way(h);
        if (h == GET_HOLD_PLAY) held = now;
        else if (h == GET_GOES && held && now - held < CALM_US) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200)); continue; }
        set_hold(h);
        if (h == GET_GOES) return GOT;
        if (h != GET_HOLD_WIFI) gone = 0;
        else if (!gone) gone = now;
        else if (!net_on() || now - gone > PATIENT_US) return NO_WIFI;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
    }
    return STOPPED;
}

static bool get_on(void *arg)
{
    const getter_t *g = arg;
    return wanted(g) && !g->card && !g->full && !g->odd && in_the_way(GET_GOES) == GET_GOES;
}

static bool flush(getter_t *g)
{
    if (g->n && !g->card && bf_write(g->f, g->buf, g->n) != g->n) g->card = true;
    g->n = 0;
    return !g->card;
}

static void look_at_room(getter_t *g)
{
    uint64_t all;
    if (!board_sd_space(&all, &g->room)) g->card = true;
    g->room_at = g->at;
}

static void on_file(void *ctx, const uint8_t *d, size_t len)
{
    getter_t *g = ctx;
    const air_t *a = &g->talk.air;
    if (g->fresh) {
        g->fresh = false;
        if (!a->partial && g->at) {          /* it begins at the beginning again */
            g->n = 0;
            g->at = 0;
            if (bf_seek(g->f, 0) != 0) g->card = true;
        }
        look_at_room(g);
        if (a->length != UINT64_MAX && a->length + ROOM_MIN > g->room) g->full = true;
    }
    while (len && !g->card && !g->full && !g->odd) {
        const size_t k = len < BUF - g->n ? len : BUF - g->n;
        memcpy(g->buf + g->n, d, k);
        if (g->at < sizeof g->head) memcpy(g->head + g->at, d, k < sizeof g->head - g->at ? k : sizeof g->head - (size_t)g->at);
        const bool knew = g->at >= sizeof g->head;
        g->n += k;
        g->at += k;
        d += k;
        len -= k;
        if (g->song && !knew && g->at >= sizeof g->head && sub_file_kind(g->head, sizeof g->head) == SUB_FILE_ODD) g->odd = true;    /* why get all of it */
        if (g->at > g->most) g->odd = true;
        if (g->n == BUF) flush(g);
        if (g->at - g->room_at > 16 * 1024 * 1024) look_at_room(g);
        if (g->at - g->room_at + ROOM_MIN > g->room) g->full = true;
    }
    const int64_t now = esp_timer_get_time();
    if (!g->song || now - g->told < SEC) return;
    g->told = now;
    const uint64_t all = a->length != UINT64_MAX ? a->length + (a->partial ? a->to.from : 0) : g->size;
    lock();
    s_info.permille = (uint16_t)(all && g->at < all ? g->at * 1000 / all : all ? 1000 : 0);
    unlock();
    tell();
}

/* What is at `method` into the file at path. args: name and value, …, up to two. */
static got_t transfer(getter_t *g, const char *path, const char *method, const char *id, const char *k1, const char *v1, const char *k2, const char *v2)
{
    got_t r = GOT;
    g->f = bf_open(path, BF_CREATE);
    if (!g->f) return CARD;
    g->n = 0;
    g->at = 0;
    g->card = g->full = g->odd = false;
    memset(g->head, 0, sizeof g->head);
    uint64_t best = 0;
    for (int tries = 0, all = 0;;) {
        if ((r = gate(g)) != GOT) break;
        char b[17];
        fetch_t f = FETCH_NO_ANSWER;
        if (reach(&g->talk, &g->s, get_on, g)) {
            bool there = true;
            if (g->s.udn[0]) {
                sub_song_t one;
                const sv_state_t is = dl_song(&g->talk, id, &one, get_on, g);
                if (is == SV_NO_SERVER) { r = NO_SONG; break; }
                there = is == SV_FINE;
                if (there && !dl_address(&g->talk, method[0] == 'd' ? g->talk.dl.file : method[0] == 'g' ? g->talk.dl.art : g->talk.dl.mp3)) { r = CANT_SO; break; }
            } else if (!sub_request(g->talk.url, sizeof g->talk.url, &g->talk.w.at, salt(b), method, "id", id, k1, v1, k2, v2, NULL)) { r = CANT_SO; break; }
            const air_to_t to = { .ctx = g, .body = on_file, .file = true, .from = g->at };
            g->fresh = true;
            if (there) f = fetch(&g->talk.air, g->talk.url, &to, true, get_on, g);
            else if (!get_on(g)) f = FETCH_STOPPED;
        }
        if (g->card) { r = CARD; break; }
        if (g->full) { r = FULL; break; }
        if (g->odd) { r = ODD; break; }
        if (!wanted(g)) { r = STOPPED; break; }
        if (f == FETCH_OK) break;
        if (f == FETCH_NO_MEMORY) { r = NO_ANSWER; break; }
        if (f == FETCH_REFUSED || f == FETCH_CANT_PLAY) {
            if (g->talk.air.status == 416 && g->at) { g->at = 0; g->n = 0; if (bf_seek(g->f, 0) != 0) { r = CARD; break; } if (++all < TRIES_ALL) continue; }
            r = CANT_SO;
            break;
        }
        if (f == FETCH_STOPPED) continue;    /* something is in the way: the gate waits, and then it goes on */
        if (g->at > best + 256 * 1024) tries = 0;
        if (g->at > best) best = g->at;
        if (++tries >= TRIES || ++all >= TRIES_ALL) { r = NO_ANSWER; break; }
        unreach(&g->talk);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000u * (unsigned)tries));
    }
    if (r == GOT && (!flush(g) || bf_truncate(g->f, g->at) != 0)) r = CARD;
    if (bf_close(g->f) != 0 && r == GOT) r = CARD;
    g->f = NULL;
    return r;
}

/* Not a song but words: why not? */
static got_t read_no(getter_t *g, const char *path)
{
    bf_t *f = bf_open(path, BF_READ);
    if (!f) return CARD;
    memset(&g->talk.ans, 0, sizeof g->talk.ans);
    g->talk.ans.error = SUB_E_NONE;
    sub_xml_begin(&g->talk.xml, sub_tag, &g->talk.ans);
    const size_t n = bf_read(f, g->buf, 4096);
    bf_close(f);
    sub_xml_feed(&g->talk.xml, (const char *)g->buf, n);
    ESP_LOGW(TAG, "no song: %d", g->talk.ans.error);
    switch (g->talk.ans.error) {
    case SUB_E_LOGIN: case SUB_E_NO_TOKEN: return LOGIN;
    case SUB_E_NOT_THERE: return NO_SONG;
    default: return CANT_SO;
    }
}

/* cover.jpg, unless there is one. It doesn't matter if it can't be had. */
static void get_cover(getter_t *g, const char *dir, const char *id)
{
    char p[256];
    if (!id[0] || !strcmp(g->cover_of, dir)) return;
    snprintf(g->cover_of, sizeof g->cover_of, "%s", dir);
    snprintf(p, sizeof p, "%s/folder.jpg", dir);
    if (rf_exists(p)) return;
    snprintf(p, sizeof p, "%s/cover.jpg", dir);
    if (rf_exists(p)) return;
    g->song = false;
    g->most = COVER_MAX;
    if (transfer(g, TMP "/cover", "getCoverArt", id, "size", "1000", NULL, NULL) == GOT && sub_file_kind(g->head, sizeof g->head) == SUB_FILE_JPEG) rename(TMP "/cover", p);
    remove(TMP "/cover");
}

static bool plays(const char *path)
{
    media_info_t *mi = malloc(sizeof *mi);
    const bool ok = mi && media_probe(path, mi) == 0 && media_playable(mi);
    free(mi);
    return ok;
}

/* One song. The file itself; if the server doesn't give it out, the same by streaming it as it is; and if that is nothing we
 * can play, as the MP3 it makes of it. */
static got_t get_song(getter_t *g, const sub_album_t *a, const sub_song_t *s, bool *had, uint32_t *id)
{
    char dir[200], stem[96], path[LIB_PATH_MAX], tmp[sizeof TMP + 16];
    if (!sub_place(TD_COPY_DIR, a, s, dir, sizeof dir, stem, sizeof stem)) return CARD;
    if ((*had = on_card(dir, stem, path))) {
        *id = library_find(path);
        if (*id == LIB_NONE) *id = library_add_copied(path);
        return GOT;
    }
    got_t r = CANT_SO;
    enum { FILE_ITSELF, AS_IT_IS, AS_MP3, WAYS };
    for (int way = !sub_playable(s->suffix) ? AS_MP3 : s_no_download && !g->s.udn[0] ? AS_IT_IS : FILE_ITSELF; way < WAYS; way++) {
        if (way == AS_IT_IS && g->s.udn[0]) continue;          /* it has one address for a file */
        g->song = true;
        g->most = UINT64_MAX;
        g->size = way == AS_MP3 ? (uint64_t)s->seconds * 40000 : s->size;
        r = way == FILE_ITSELF ? transfer(g, TMP "/part", "download", s->id, NULL, NULL, NULL, NULL)
          : way == AS_IT_IS    ? transfer(g, TMP "/part", "stream", s->id, "format", "raw", NULL, NULL)
                               : transfer(g, TMP "/part", "stream", s->id, "format", "mp3", "maxBitRate", "320");
        const sub_file_t k = sub_file_kind(g->head, sizeof g->head);
        if (r == GOT && k == SUB_FILE_ANSWER) r = read_no(g, TMP "/part");
        if (r == GOT) {
            const char *ext = sub_file_ext(k);
            snprintf(tmp, sizeof tmp, TMP "/song.%s", ext);
            snprintf(path, sizeof path, "%s/%s.%s", dir, stem, ext);
            remove(tmp);
            if (!ext[0]) r = ODD;
            else if (rename(TMP "/part", tmp) != 0) r = CARD;
            else if (!plays(tmp)) { remove(tmp); r = ODD; }
        }
        ESP_LOGI(TAG, "%s: way %d, %d", stem, way, r);
        if (r == GOT) {
            if (way == AS_IT_IS) s_no_download = true;         /* don't ask for every song */
            if (rf_mkdirs(dir) != 0) return CARD;
            get_cover(g, dir, s->cover);
            if (!wanted(g)) { remove(tmp); return STOPPED; }
            return rename(tmp, path) == 0 && (*id = library_add_copied(path)) != LIB_NONE ? GOT : CARD;
        }
        if (r != CANT_SO && r != ODD) break;
        if (r == ODD) way = way < AS_MP3 ? AS_MP3 - 1 : way;   /* the same bytes another way won't help */
    }
    remove(TMP "/part");
    return r;
}

static get_trouble_t trouble(got_t r)
{
    switch (r) {
    case NO_WIFI: return GET_NO_WIFI;
    case NO_ANSWER: return GET_NO_ANSWER;
    case LOGIN: return GET_LOGIN;
    case CARD: return GET_CARD;
    case FULL: return GET_FULL;
    default: return GET_NOT_GIVEN;
    }
}

/* A playlist that has been copied, as a tape of that name. One that is there already stays as it is; if it has other songs now, this
 * makes a second one: somebody may have changed the first. */
static bool make_tape(const char *name, const uint32_t *ids, uint32_t n)
{
    char label[sizeof((playlist_t *)0)->name - 6];           /* as playlist_rename makes them */
    playlist_t *l, made;
    rf_sanitize(label, sizeof label, name + strspn(name, " ."), "Playlist");
    const uint32_t nl = playlist_list(TD_TAPE_DIR, &l);
    bool there = false;
    for (uint32_t i = 0; i < nl && !there; i++) {
        const size_t k = strlen(label);
        if (strncasecmp(l[i].name, label, k) || (l[i].name[k] && strncmp(l[i].name + k, " (", 2))) continue;
        uint32_t *has;
        there = playlist_load(TD_TAPE_DIR, l[i].name, &has) == n && !memcmp(has, ids, n * sizeof *ids);
        free(has);
    }
    free(l);
    if (there) return true;
    if (rf_mkdirs(TD_TAPE_DIR) != 0 || playlist_save_mix(TD_TAPE_DIR, ids, n, &made) != 0) return false;
    playlist_t named;
    if (playlist_rename(TD_TAPE_DIR, made.name, label, &named) != 0) ESP_LOGW(TAG, "it stays \"%s\"", made.name);      /* "Tape 07" is the recorder's */
    return true;
}

/* A question about what to copy. what: "getAlbum", "getPlaylist", "getSong" (of a DLNA server only that); its songs in `songs`, how many in g->talk.ans.n_songs */
static got_t find_out(getter_t *g, const char *what, const char *id, sub_song_t *songs, int max)
{
    talk_t *t = &g->talk;
    char b[17];
    got_t r = GOT;
    g->card = g->full = g->odd = false;      /* of the file before */
    for (int tries = 0; tries < 3;) {
        if ((r = gate(g)) != GOT) break;
        memset(&t->ans, 0, sizeof t->ans);
        t->ans.songs = songs;
        t->ans.max_songs = max;
        sv_state_t st = SV_NO_ANSWER;
        if (!reach(t, &g->s, get_on, g)) { if (!get_on(g)) st = SV_STOPPED; }
        else if (g->s.udn[0]) st = dl_song(t, id, songs, get_on, g);
        else st = sub_request(t->url, sizeof t->url, &t->w.at, salt(b), what, "id", id, NULL) ? ask(t, get_on, g) : SV_NO_SERVER;
        r = st == SV_FINE ? GOT : st == SV_WRONG_LOGIN || st == SV_NO_TOKEN ? LOGIN : st == SV_NO_SERVER ? NO_SONG : NO_ANSWER;
        if (st == SV_STOPPED) continue;      /* something is in the way: the gate waits */
        if (r != NO_ANSWER) break;
        tries++;
    }
    return r;
}

/* the served songs of a tape */
static int tape_songs(const char *name, sub_song_t *out, int max)
{
    char **p;
    const uint32_t all = playlist_served(TD_TAPE_DIR, name, &p);
    int n = 0;
    for (uint32_t i = 0; i < all && n < max; i++) {
        memset(&out[n], 0, sizeof out[n]);
        path_parts(p[i], out[n].album_id, out[n].id);
        if (out[n].id[0]) n++;
    }
    playlist_paths_free(p, all);
    return n;
}

static bool on_tapes(void)                   /* does any tape have songs of a server */
{
    playlist_t *l;
    const uint32_t n = playlist_list(TD_TAPE_DIR, &l);
    bool any = false;
    for (uint32_t i = 0; i < n && !any; i++) {
        char **p;
        const uint32_t k = playlist_served(TD_TAPE_DIR, l[i].name, &p);
        any = k > 0;
        playlist_paths_free(p, k);
    }
    free(l);
    return any;
}

/* An album, a playlist, a tape, or one song. A song that is on the card now takes the place of the server's on every tape.
 * false: it is no use going on with anything */
static bool get_one(getter_t *g, get_t *w)
{
    const bool tape = w->whole && w->a.list && !w->a.id[0], dlna = g->s.udn[0];
    int n = 1;
    got_t r = GOT;
    if (tape) n = tape_songs(w->a.name, g->songs, SUB_SONGS);
    else if (w->whole && dlna) n = dl_known(&w->a, g->songs, SUB_SONGS);
    else if (w->whole) {
        r = find_out(g, w->a.list ? "getPlaylist" : "getAlbum", w->a.id, g->songs, SUB_SONGS);
        n = r == GOT ? g->talk.ans.n_songs : 0;
        if (r == GOT && g->talk.ans.a.artist[0]) memcpy(w->a.artist, g->talk.ans.a.artist, sizeof w->a.artist);
        if (r == GOT && g->talk.ans.a.name[0]) memcpy(w->a.name, g->talk.ans.a.name, sizeof w->a.name);
    } else g->songs[0] = w->s;
    sub_album_t in = w->a;                   /* where they go */
    in.list |= dlna;                         /* whose it is, its songs say */
    const bool listed = tape || on_tapes();
    bool failed = r != GOT;
    uint32_t nids = 0;
    for (int i = 0; i < n && !failed; i++) {
        sub_song_t *s = &g->songs[i];
        char path[LIB_PATH_MAX] = "";
        if (!song_path(path, sizeof path, s->album_id[0] ? s->album_id : w->a.list ? "" : w->a.id, s)) path[0] = 0;
        r = GOT;
        if (!s->title[0]) {                  /* only its id is known */
            char id[SUB_ID];
            memcpy(id, s->id, sizeof id);
            r = find_out(g, "getSong", id, s, 1);
            if (r == GOT && !g->talk.ans.n_songs) r = NO_SONG;
        }
        lock();
        if (r == GOT) memcpy(s_info.title, s->title, sizeof s_info.title);
        s_info.no = (uint16_t)(i + 1);
        s_info.of = (uint16_t)n;
        s_info.permille = 0;
        unlock();
        tell();
        bool had = false;
        uint32_t id = LIB_NONE;
        if (r == GOT) r = get_song(g, &in, s, &had, &id);
        if (r == STOPPED) return false;
        char at[LIB_PATH_MAX];
        if (r == GOT && id != LIB_NONE && listed && path[0] && (!*library_path(id, at) || playlist_replace(TD_TAPE_DIR, path, at) < 0)) r = CARD;
        if (r != GOT && path[0]) id = library_find(path);      /* a tape made of these has it as the server's */
        if (id != LIB_NONE) g->ids[nids++] = id;
        lock();
        if (r != GOT) { s_info.failed++; s_info.trouble = trouble(r); w->state = GET_FAILED; }
        else if (had) s_info.had++;
        else s_info.got++;
        for (int k = 0; r == GOT && k < s_n_songs; k++) if (!strcmp(s_songs[k].id, s->id)) s_here[k] = true;
        unlock();
        if (r == GOT && !had && id != LIB_NONE) {
            td_added_t a = { .id = id };
            if (w->whole) snprintf(a.of, sizeof a.of, "%s", w->a.name);
            td_post(TD_EVT_ADDED, &a, sizeof a);
        }
        const td_server_ev_t e = { .library = r == GOT && (!had || listed) };
        td_post(TD_EVT_SERVER, &e, sizeof e);
        failed = r != GOT && r != CANT_SO && r != ODD && r != NO_SONG;       /* the next one would fail as well */
    }
    if (r == STOPPED) return false;
    if (w->whole && w->a.list && !tape && nids && !make_tape(w->a.name, g->ids, nids)) { failed = true; r = CARD; }
    lock();
    if (failed && !s_info.failed) s_info.failed = 1;
    if (failed) { s_info.trouble = trouble(r); w->state = GET_FAILED; }
    unlock();
    return !failed || r == NO_SONG;
}

/* stops: as it is now. Read under the same lock, else one that was asked for just after a stop would go with it */
static bool next_get(get_t *out, int *at, uint32_t *stops)
{
    *at = -1;
    int waiting = 0;
    lock();
    *stops = s_stops;
    for (int i = 0; i < SV_QUEUE; i++) if (s_get[i].state == GET_WAITING) { waiting++; if (*at < 0 || s_get[i].no < s_get[*at].no) *at = i; }
    if (*at >= 0) { s_get[*at].state = GET_RUNNING; *out = s_get[*at]; s_info.waiting = (uint16_t)(waiting - 1); s_info.busy = true; }
    unlock();
    return *at >= 0;
}

static void get_task(void *arg)
{
    (void)arg;
    for (;;) {
        static get_t w IN_PSRAM;                      /* this task's */
        int at;
        uint32_t stops;
        if (!next_get(&w, &at, &stops)) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); continue; }
        lock();
        s_info.got = s_info.had = s_info.failed = 0;
        s_info.trouble = GET_FINE;
        unlock();
        net_hold_t *net = hold_net(&s_getter);
        getter_t *g = heap_caps_calloc(1, sizeof *g, MALLOC_CAP_SPIRAM);
        if (g) g->buf = heap_caps_malloc(BUF, MALLOC_CAP_SPIRAM);
        if (g) g->stops = stops;
        rf_mkdirs(TMP);
        bool more = true;
        do {
            lock();
            if (g) g->s = s_use.s;
            unlock();
            w.state = GET_DONE;
            const bool ok = net && g && g->buf && get_one(g, &w);
            if (!net || !g || !g->buf) { w.state = GET_FAILED; lock(); s_info.failed++; s_info.trouble = GET_NO_ANSWER; unlock(); }
            lock();
            if (g && wanted(g)) {            /* else the list isn't what it was */
                s_get[at].state = w.state;
                if (!ok) for (int i = 0; i < SV_QUEUE; i++) if (s_get[i].state == GET_WAITING) { s_get[i].state = GET_FAILED; s_info.failed++; }
            }
            unlock();
            more = next_get(&w, &at, &stops);
            if (g) g->stops = stops;
        } while (more);
        lock();
        s_info.busy = false;
        s_info.waiting = 0;
        s_info.hold = GET_GOES;
        const td_server_ev_t e = { .over = true, .got = s_info.got, .failed = s_info.failed, .trouble = s_info.trouble };
        unlock();
        if (g) heap_caps_free(g->buf);
        heap_caps_free(g);
        net_release(net);
        td_post(TD_EVT_SERVER, &e, sizeof e);
    }
}

/* ================ from the outside ================ */
static bool start(worker_t *w, void (*task)(void *), const char *name, int prio)
{
    return w->task || xTaskCreatePinnedToCoreWithCaps(task, name, STACK, NULL, prio, &w->task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
}

static bool ready(void)
{
    if (!s_lock) return false;
    if (!s_albums) s_albums = heap_caps_calloc(SUB_ALBUMS, sizeof *s_albums, MALLOC_CAP_SPIRAM);
    if (!s_songs) s_songs = heap_caps_calloc(SUB_SONGS, sizeof *s_songs, MALLOC_CAP_SPIRAM);
    if (!s_found) s_found = heap_caps_calloc(FOUND, sizeof *s_found, MALLOC_CAP_SPIRAM);
    if (!s_here) s_here = heap_caps_calloc(SUB_SONGS, 1, MALLOC_CAP_SPIRAM);
    return s_albums && s_songs && s_here && s_found && start(&s_asker, ask_task, "server", 3);
}

void sv_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    nvs_handle_t h;
    size_t n = sizeof s_use;
#ifdef TD_STORE                             /* no music server there, whatever another version saved: only the group */
    return;
#endif
    if (!s_lock || nvs_open("server", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "use", &s_use, &n) != ESP_OK || n != sizeof s_use) memset(&s_use, 0, sizeof s_use);
    s_use.name[sizeof s_use.name - 1] = s_use.s.url[sizeof s_use.s.url - 1] = s_use.s.user[sizeof s_use.s.user - 1] = s_use.s.pass[sizeof s_use.s.pass - 1] = s_use.s.udn[sizeof s_use.s.udn - 1] = 0;
    nvs_close(h);
}

static void question(sv_ask_t what)          /* under the lock; what it is about has been set */
{
    s_todo[what] = true;
    s_asked[what]++;
    s_state[what] = SV_BUSY;
}

static void asked(sv_ask_t what, bool ok)
{
    if (ok) xTaskNotifyGive(s_asker.task);
    else s_state[what] = SV_NO_MEMORY;
    tell();
}

sv_state_t sv_state(sv_ask_t what)
{
    if (!s_lock) return SV_NO_MEMORY;
    lock();
    const sv_state_t r = s_state[what];
    unlock();
    return r;
}

void sv_find(void)
{
    const bool ok = ready();
    if (!s_lock) return;
    lock();
    question(SV_FIND);
    unlock();
    asked(SV_FIND, ok);
}

int sv_found_count(void) { if (!s_lock) return 0; lock(); const int n = s_n_found; unlock(); return n; }

bool sv_found(int i, sv_found_t *out)
{
    if (!s_lock) return false;
    lock();
    const bool ok = i >= 0 && i < s_n_found;
    if (ok) *out = s_found[i];
    unlock();
    return ok;
}

bool sv_server(char *name, size_t cap, sub_server_t *out)
{
    if (!s_lock) return false;
    lock();
    const bool ok = s_use.s.url[0];
    if (name) snprintf(name, cap, "%s", s_use.name);
    if (out) *out = s_use.s;
    unlock();
    return ok;
}

void sv_tried(char *name, size_t cap, sub_server_t *out)
{
    if (!s_lock) return;
    lock();
    if (name) snprintf(name, cap, "%s", s_try.name);
    if (out) *out = s_try.s;
    unlock();
}

void sv_login(const char *name, const sub_server_t *s)
{
    const bool ok = ready();
    if (!s_lock) return;
    lock();
    memset(&s_try, 0, sizeof s_try);         /* it is compared, and saved, as a whole */
    snprintf(s_try.name, sizeof s_try.name, "%s", name);
    snprintf(s_try.s.url, sizeof s_try.s.url, "%s", s->url);
    snprintf(s_try.s.user, sizeof s_try.s.user, "%s", s->user);
    snprintf(s_try.s.pass, sizeof s_try.s.pass, "%s", s->pass);
    snprintf(s_try.s.udn, sizeof s_try.s.udn, "%s", s->udn);
    question(SV_LOGIN);
    unlock();
    asked(SV_LOGIN, ok);
}

void sv_forget(void)
{
    if (!s_lock) return;
    sv_get_stop();
    sv_disconnect();
    lock();
    memset(&s_use, 0, sizeof s_use);
    memset(&s_try, 0, sizeof s_try);
    s_n_albums = s_n_songs = 0;
    for (int i = SV_LOGIN; i < SV_KINDS; i++) { s_asked[i]++; s_todo[i] = false; s_state[i] = SV_FINE; }
    unlock();
    save();
}

/* ---- connected or not ---- */
void sv_connect(void)
{
    const bool ok = ready();
    if (!s_lock || !sv_server(NULL, 0, NULL)) return;
    net_hold_t *h = net_acquire(NULL, NULL);
    lock();
    if (!s_hold) { s_hold = h; h = NULL; }
    s_on = true;
    s_looked = false;
    question(SV_LIBRARY);
    unlock();
    net_release(h);                          /* there was one already */
    asked(SV_LIBRARY, ok);
}

void sv_disconnect(void)
{
    if (!s_lock) return;
    sv_get_stop();
    lock();
    const bool was = s_on;
    net_hold_t *h = s_hold;
    tape_t *t = s_tapes;
    const int n = s_n_tapes;
    s_on = s_listed = s_looked = false;
    s_hold = NULL;
    s_tapes = NULL;
    s_n_tapes = s_n_want = s_n_albums = s_n_songs = 0;
    for (int i = SV_ALBUMS; i < SV_KINDS; i++) { s_asked[i]++; s_todo[i] = false; s_state[i] = SV_FINE; }
    unlock();
    net_release(h);
    drop_tapes(t, n);
    library_unserve();
    const td_server_ev_t e = { .library = was, .off = was };
    if (was) td_post(TD_EVT_SERVER, &e, sizeof e);
}

/* ---- songs it doesn't have any more ---- */
void sv_tidy_look(void)
{
    if (!s_lock || !s_on) return;
    sv_connect();                            /* its songs, as they are now */
    lock();
    s_tidy = false;
    question(SV_TIDY);
    unlock();
    asked(SV_TIDY, true);
}

bool sv_tidy(void)
{
    if (!s_lock) return false;
    lock();
    const bool ok = s_looked && s_n_strays && s_state[SV_TIDY] == SV_FINE && s_state[SV_LIBRARY] == SV_FINE;
    if (ok) { s_tidy = true; question(SV_TIDY); }
    unlock();
    if (ok) asked(SV_TIDY, true);
    return ok;
}

int sv_tidy_count(int *moved)
{
    int n = 0, all = 0;
    if (s_lock) { lock(); all = s_looked ? s_n_strays : 0; while (n < all && !s_strays[n].to) n++; unlock(); }
    if (moved) *moved = all - n;
    return n;
}

bool sv_tidy_gone(int i, char *text, size_t cap, int *tapes)
{
    if (!s_lock) return false;
    lock();
    const bool ok = s_looked && i >= 0 && i < s_n_strays && !s_strays[i].to;
    if (ok) { snprintf(text, cap, "%s", s_strays[i].text[0] ? s_strays[i].text : s_strays[i].line); *tapes = s_strays[i].tapes; }
    unlock();
    return ok;
}

bool sv_connected(void) { return s_on; }

int sv_tape_count(void) { if (!s_lock) return 0; lock(); const int n = s_n_tapes; unlock(); return n; }

bool sv_tape(int i, char *name, size_t cap)
{
    if (!s_lock) return false;
    lock();
    const bool ok = i >= 0 && i < s_n_tapes;
    if (ok) snprintf(name, cap, "%s", s_tapes[i].name);
    unlock();
    return ok;
}

uint32_t sv_tape_named(const char *name, uint32_t **ids)
{
    *ids = NULL;
    if (!s_lock) return 0;
    uint32_t n = 0;
    lock();
    for (int i = 0; i < s_n_tapes && !*ids; i++)
        if (!strcmp(s_tapes[i].name, name) && (*ids = malloc((s_tapes[i].n + 1) * sizeof **ids))) memcpy(*ids, s_tapes[i].ids, (n = s_tapes[i].n) * sizeof **ids);
    unlock();
    return n;
}

uint32_t sv_tape_songs(int i, uint32_t **ids)
{
    *ids = NULL;
    if (!s_lock) return 0;
    uint32_t n = 0;
    lock();
    if (i >= 0 && i < s_n_tapes && (*ids = malloc(s_tapes[i].n * sizeof **ids))) memcpy(*ids, s_tapes[i].ids, (n = s_tapes[i].n) * sizeof **ids);
    unlock();
    return n;
}

bool sv_tape_get(int i, sub_album_t *out)
{
    if (!s_lock) return false;
    memset(out, 0, sizeof *out);
    out->list = true;
    lock();
    const bool ok = i >= 0 && i < s_n_tapes;
    if (ok) { memcpy(out->id, s_tapes[i].id, sizeof out->id); memcpy(out->name, s_tapes[i].name, sizeof out->name); out->songs = (uint16_t)s_tapes[i].n; }
    unlock();
    return ok;
}

bool sv_has(sv_list_t what)
{
    if (!s_lock) return false;
    lock();
    const bool dlna = s_use.s.udn[0];
    unlock();
    return !dlna || what == SV_BY_ARTIST || what == SV_BY_NAME || what == SV_RANDOM || what >= SV_SORTS;
}

/* ---- for the tuner ---- */
static where_t s_tuner_at IN_PSRAM;                   /* its task's, this and the next */
static atomic_bool s_tuner_lost;

fetch_t sv_song_url(char *out, size_t cap, const char *song, bool raw, uint32_t from_s, bool (*go_on)(void *), void *arg)
{
    if (!s_lock || !s_on) return FETCH_NO_ANSWER;
    lock();
    const sub_server_t s = s_use.s;
    unlock();
    talk_t *t = heap_caps_calloc(1, sizeof *t, MALLOC_CAP_SPIRAM);
    if (!t) return FETCH_NO_MEMORY;
    t->w = s_tuner_at;
    if (atomic_exchange(&s_tuner_lost, false)) unreach(t);
    fetch_t r = FETCH_NO_ANSWER;
    if (!reach(t, &s, go_on, arg)) { }
    else if (s.udn[0]) {
        sub_song_t one;
        const sv_state_t is = dl_song(t, song, &one, go_on, arg);
        const char *u = raw ? (t->dl.made ? "" : t->dl.file) : t->dl.mp3[0] ? t->dl.mp3 : !one.suffix[0] || sub_playable(one.suffix) ? "" : t->dl.file;      /* a kind we don't know may be AAC in frames, as a radio station sends it */
        r = is == SV_FINE ? (u[0] && dl_address(t, u) && strlen(t->url) < cap ? FETCH_OK : FETCH_CANT_PLAY) : is == SV_NO_SERVER ? FETCH_REFUSED : is == SV_STOPPED ? FETCH_STOPPED : FETCH_NO_ANSWER;
        if (r == FETCH_OK) snprintf(out, cap, "%s", t->url);
    } else {
        char b[17], from[12];
        snprintf(from, sizeof from, "%lu", (unsigned long)from_s);
        const int n = raw ? sub_request(out, cap, &t->w.at, salt(b), "stream", "id", song, "format", "raw", NULL)
                          : sub_request(out, cap, &t->w.at, salt(b), "stream", "id", song, "format", "mp3", "maxBitRate", "320", from_s ? "timeOffset" : NULL, from, NULL);
        r = n ? FETCH_OK : FETCH_REFUSED;
    }
    s_tuner_at = t->w;
    heap_caps_free(t);
    return r;
}
void sv_song_lost(void)    { s_tuner_lost = true; }
bool sv_can_start_at(void) { return s_can_start_at; }

/* ---- covers ---- */
int sv_cover(const char *cover, char *path, size_t cap)
{
    if (!s_lock || !cover[0]) return -1;
    cover_path(path, cap, cover);
    FILE *f = fopen(path, "rb");
    if (f) {
        const bool some = fgetc(f) != EOF;
        fclose(f);
        return some ? 1 : -1;
    }
    if (!s_on || strlen(cover) >= SUB_ID) return -1;
    lock();
    bool there = false;
    for (int i = 0; i < s_n_want && !there; i++) there = !strcmp(s_want[i], cover);
    if (!there) {
        if (s_n_want == WANTS) memmove(&s_want[0], &s_want[1], (size_t)--s_n_want * sizeof s_want[0]);
        snprintf(s_want[s_n_want++], SUB_ID, "%s", cover);
        s_todo[SV_COVER] = true;
    }
    unlock();
    if (!there) xTaskNotifyGive(s_asker.task);
    return 0;
}

void sv_save(void)
{
    if (!s_lock) return;
    lock();
    const __typeof__(s_use) use = s_use;
    unlock();
    nvs_handle_t h;
    if (nvs_open("server", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_blob(h, "use", &use, sizeof use) != ESP_OK || nvs_commit(h) != ESP_OK) ESP_LOGW(TAG, "the login isn't saved");
    nvs_close(h);
}

void sv_ask_albums(sv_list_t what, const char *words)
{
    const bool ok = ready();
    if (!s_lock) return;
    lock();
    s_list = what;
    s_listed = true;
    snprintf(s_words, sizeof s_words, "%s", words ? words : "");
    question(SV_ALBUMS);
    unlock();
    asked(SV_ALBUMS, ok);
}

int sv_album_count(void) { if (!s_lock) return 0; lock(); const int n = s_todo[SV_ALBUMS] ? 0 : s_n_albums; unlock(); return n; }

bool sv_album(int i, sub_album_t *out)
{
    if (!s_lock) return false;
    lock();
    const bool ok = i >= 0 && i < s_n_albums;
    if (ok) *out = s_albums[i];
    unlock();
    return ok;
}

void sv_open(const sub_album_t *a)
{
    const bool ok = ready();
    if (!s_lock) return;
    lock();
    s_open = *a;
    question(SV_SONGS);
    unlock();
    asked(SV_SONGS, ok);
}

int sv_song_count(void) { if (!s_lock) return 0; lock(); const int n = s_todo[SV_SONGS] ? 0 : s_n_songs; unlock(); return n; }

bool sv_song(int i, sub_song_t *out, bool *here)
{
    if (!s_lock) return false;
    lock();
    const bool ok = i >= 0 && i < s_n_songs;
    if (ok) { *out = s_songs[i]; *here = s_here[i]; }
    unlock();
    return ok;
}

static bool same(const get_t *g, const sub_album_t *a, const char *song) { return g->state && g->a.list == a->list && !strcmp(g->a.id, a->id) && (a->id[0] || !strcmp(g->a.name, a->name)) && (song ? !g->whole && !strcmp(g->s.id, song) : g->whole); }

bool sv_get(const sub_album_t *a, const sub_song_t *s)
{
    if (!s_lock) return false;
    lock();
    if (!s_get) s_get = heap_caps_calloc(SV_QUEUE, sizeof *s_get, MALLOC_CAP_SPIRAM);
    const bool room = s_get;
    unlock();
    if (!room || !start(&s_getter, get_task, "copy", 2)) return false;
    lock();
    int at = -1;
    for (int i = 0; i < SV_QUEUE && at < 0; i++) if (same(&s_get[i], a, s ? s->id : NULL)) at = i;
    const bool there = at >= 0 && (s_get[at].state == GET_WAITING || s_get[at].state == GET_RUNNING);
    for (int i = 0; i < SV_QUEUE && at < 0; i++) if (!s_get[i].state) at = i;
    if (at < 0) for (int i = 0; i < SV_QUEUE; i++) if (s_get[i].state >= GET_DONE && (at < 0 || s_get[i].no < s_get[at].no)) at = i;    /* the one finished longest ago */
    if (at >= 0 && !there) {
        get_t *g = &s_get[at];
        memset(g, 0, sizeof *g);
        g->a = *a;
        if (s) g->s = *s;
        g->whole = !s;
        g->state = GET_WAITING;
        g->no = ++s_get_no;
        if (s_info.busy) s_info.waiting++;
    }
    unlock();
    if (at < 0) return false;
    xTaskNotifyGive(s_getter.task);
    tell();
    return true;
}

bool sv_keep(uint32_t id)
{
    if (!s_on || !library_served(id) || library_lent(id)) return false;
    sub_album_t a = { .list = true };        /* so its own words say whose it is; they are asked for */
    sub_song_t s = { 0 };
    char at[LIB_PATH_MAX];
    path_parts(library_path(id, at), s.album_id, s.id);
    return s.id[0] && sv_get(&a, &s);
}

void sv_get_stop(void)
{
    if (!s_lock) return;
    lock();
    s_stops++;
    for (int i = 0; s_get && i < SV_QUEUE; i++) if (s_get[i].state == GET_WAITING || s_get[i].state == GET_RUNNING) s_get[i].state = GET_NO;
    s_info.waiting = 0;
    unlock();
    if (s_getter.task) xTaskNotifyGive(s_getter.task);
    tell();
}

get_state_t sv_get_state(const sub_album_t *a, const char *song)
{
    if (!s_lock) return GET_NO;
    get_state_t r = GET_NO;
    lock();
    for (int i = 0; s_get && i < SV_QUEUE && !r; i++) if (same(&s_get[i], a, song)) r = (get_state_t)s_get[i].state;
    unlock();
    return r;
}

void sv_get_info(get_info_t *out)
{
    if (!s_lock) { memset(out, 0, sizeof *out); return; }
    lock();
    *out = s_info;
    unlock();
}
