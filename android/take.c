/* Songs that come from elsewhere (java/tapedeck/Import.java fetches them): what the deck has to do with it. */
#include "android.h"
#include "chip.h"
#include "../ios/card.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "audiofiles/media_read.h"
#include "lib/library.h"
#include "rec/recorder.h"
#include "ui/ui.h"
#include "rec/rec_files.h"
#include <errno.h>
#include <strings.h>
#include <sys/stat.h>

static jclass s_import;
static jmethodID s_stop;
static _Atomic bool s_runs;

void and_take_load(JNIEnv *e)
{
    jclass c = (*e)->FindClass(e, "tapedeck/Import");
    s_stop = (*e)->GetStaticMethodID(e, c, "stop", "()V");
    s_import = (*e)->NewGlobalRef(e, c);
}
/* The settings' buttons (TD_IMPORT ...). While one goes on, either stops it */
void and_import_folder(void);
void and_import_files(void);
static void stop(void) { JNIEnv *e = and_java(); if (e) (*e)->CallStaticVoidMethod(e, s_import, s_stop); }
void and_import_folder(void) { if (s_runs) stop(); else and_call("pick", 0); }
void and_import_files(void)  { if (s_runs) stop(); else and_call("pick", 1); }
bool and_importing(void) { return s_runs; }

#define JAVA(ret, name) JNIEXPORT ret JNICALL Java_tapedeck_Import_##name
static char *text(JNIEnv *e, jbyteArray a, char *o, size_t room)       /* NULL stays NULL */
{
    if (!a) return NULL;
    jsize n = (*e)->GetArrayLength(e, a);
    if (n > (jsize)room - 1) n = (jsize)room - 1;
    (*e)->GetByteArrayRegion(e, a, 0, n, (jbyte *)o);
    o[n] = 0;
    return o;
}
JAVA(jint, kind)(JNIEnv *e, jclass c, jbyteArray name)
{
    (void)c;
    char n[1100];
    if (!text(e, name, n, sizeof n)) return 0;
    const char *base = strrchr(n, '/'), *dot = strrchr(n, '.');
    if ((base ? base[1] : n[0]) == '.' || !dot) return 0;
    if (media_fmt_from_path(n) != MF_UNKNOWN) return 1;
    static const char *const k[] = { ".lrc", ".jpg", ".jpeg", ".png" };
    for (int i = 0; i < 4; i++) if (!strcasecmp(dot, k[i])) return 2;
    return 0;
}
/* The settings' other button: Android asks the user, and Deck.java says what came of it */
void and_music_ask(bool on);
void and_music_ask(bool on) { and_call("music", on); }
JNIEXPORT void JNICALL Java_tapedeck_Deck_folder(JNIEnv *e, jclass c, jstring dir)
{
    (void)c;
    const char *d = dir ? (*e)->GetStringUTFChars(e, dir, NULL) : NULL;
    and_music(d);
    if (d) (*e)->ReleaseStringUTFChars(e, dir, d);
    if (mac_ready) td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0);
}
JAVA(void, runs)(JNIEnv *e, jclass c, jboolean on) { (void)e; (void)c; s_runs = on; }
JAVA(void, say)(JNIEnv *e, jclass c, jbyteArray line, jbyteArray brief)
{
    (void)c;
    char l[200], b[64];
    if (!mac_ready) return;
    if (line) ui_progress(text(e, line, l, sizeof l), text(e, brief, b, sizeof b), stop); else ui_progress(NULL, NULL, NULL);
}
JAVA(void, note)(JNIEnv *e, jclass c, jbyteArray line) { (void)c; char l[240]; if (mac_ready && text(e, line, l, sizeof l)) ui_flash(l); }
JAVA(void, look)(JNIEnv *e, jclass c) { (void)e; (void)c; if (mac_ready) td_post(TD_EVT_UI_REBUILD_LIBRARY, NULL, 0); }

/* ---- single songs ---- They come without the folders they lay in, so their tags say where they go: "Artist/Album". One without
 * an artist in its tags goes to "From Other Apps". Until then it is in Import.java's hidden folder, where the library doesn't look. The library takes songs of one folder for an album, so one with songs by many artists
 * mustn't be spread over theirs: what came together and has one album's name goes to "Various Artists", if the numbers of its songs say
 * that it is one album and not several of the same name. */
#define NEW ".new/"
typedef struct { char rel[1000], artist[128], album[128]; unsigned no; bool sort; } came_t;
static void main_artist(char *a)                        /* without "feat. ..." */
{
    static const char *const with[] = { " feat. ", " feat ", " ft. ", " featuring ", " (feat", " (ft.", " [feat", " [ft." };
    for (int i = 0; i < (int)(sizeof with / sizeof *with); i++) { char *w = strcasestr(a, with[i]); if (w && w > a) *w = 0; }
}
static void tags(came_t *c)
{
    char p[1100];
    snprintf(p, sizeof p, TD_LIB_DIR "/%s", c->rel);
    if (strncmp(c->rel, NEW, sizeof NEW - 1)) return;     /* it was here already */
    c->sort = true;
    media_info_t *m = calloc(1, sizeof *m);
    if (m && !media_probe(p, m) && m->artist[0]) {
        main_artist(m->artist);
        rf_sanitize(c->artist, sizeof c->artist, m->artist, "Unknown Artist");
        if (m->album[0]) rf_sanitize(c->album, sizeof c->album, m->album, "Unknown Album");
        c->no = m->track_no;
    }
    free(m);
}
static bool many(const came_t *c, int n, const came_t *of)
{
    bool others = false;
    for (int i = 0; i < n; i++) {
        if (!c[i].sort || !of->album[0] || strcasecmp(c[i].album, of->album)) continue;
        if (!c[i].no) return false;
        others |= strcasecmp(c[i].artist, of->artist) != 0;
        for (int k = 0; k < i; k++) if (c[k].sort && !strcasecmp(c[k].album, of->album) && c[k].no == c[i].no) return false;
    }
    return others;
}
static void sort(const came_t *all, int n, int i, char rel[1000])       /* rel: where it is then */
{
    const came_t *c = &all[i];
    snprintf(rel, 1000, "%s", c->rel);
    if (!c->sort) return;
    char dir[600], to[1400], from[1100];
    snprintf(from, sizeof from, TD_LIB_DIR "/%s", c->rel);
    int d = snprintf(dir, sizeof dir, "%s", many(all, n, c) ? "Various Artists" : c->artist[0] ? c->artist : "From Other Apps");
    snprintf(to, sizeof to, TD_LIB_DIR "/%s", dir);
    mkdir(to, 0755);
    if (c->album[0]) { snprintf(dir + d, sizeof dir - (size_t)d, "/%s", c->album); snprintf(to, sizeof to, TD_LIB_DIR "/%s", dir); mkdir(to, 0755); }
    const char *name = c->rel + sizeof NEW - 1, *dot = strrchr(name, '.');
    for (int k = 1; k < 100; k++) {
        char as[1000];
        if (k == 1) snprintf(as, sizeof as, "%s/%s", dir, name); else snprintf(as, sizeof as, "%s/%.*s %d%s", dir, (int)(dot - name), name, k, dot);
        snprintf(to, sizeof to, TD_LIB_DIR "/%s", as);
        if (strlen(to) >= LIB_PATH_MAX) { remove(from); return; }
        if (!rename(from, to)) { snprintf(rel, 1000, "%s", as); return; }
        if (errno != EEXIST) { ESP_LOGW("take", "%s: %s", to, strerror(errno)); remove(from); return; }
    }
}

/* As ios/share.m: in the library at once, and one that was opened plays */
JAVA(void, took)(JNIEnv *e, jclass c, jobjectArray paths, jint asked, jboolean play)
{
    (void)c;
    for (int i = 0; !mac_ready; i++) { if (i > 200) return; usleep(100000); }
    const jsize all = (*e)->GetArrayLength(e, paths);
    uint32_t *ids = calloc((size_t)all + 1, sizeof *ids), n = 0;
    came_t *came = calloc((size_t)all + 1, sizeof *came);
    if (!ids || !came) { free(ids); free(came); return; }
    for (jsize i = 0; i < all; i++) {
        jbyteArray a = (*e)->GetObjectArrayElement(e, paths, i);
        text(e, a, came[i].rel, sizeof came[i].rel);
        (*e)->DeleteLocalRef(e, a);
        tags(&came[i]);
    }
    for (jsize i = 0; i < all; i++) {
        char rel[1000], p[1100];
        sort(came, all, i, rel);
        snprintf(p, sizeof p, TD_LIB_DIR "/%s", rel);
        const uint32_t known = library_find(p), id = known != LIB_NONE ? known : library_add(p);
        if (id != LIB_NONE) ids[n++] = id;
        else if (came[i].sort) remove(p);                /* only a copy, and no song */
    }
    free(came);
    char m[96];
    if (!n) { free(ids); ui_flash(asked == 1 ? "Tape Deck can't play that file" : "Tape Deck can't play those files"); return; }
    ui_library_changed();
    if (!play) {
        snprintf(m, sizeof m, n == 1 ? "1 song is in the library" : "%u songs are in the library", (unsigned)n);
        ui_flash(m);
        free(ids);
        return;
    }
    const td_list_req_t r = { .ids = ids, .n = n, .first = ids[0] };
    if (td_post(TD_EVT_UI_PLAY_LIST, &r, sizeof r) != ESP_OK) free(ids);
}
