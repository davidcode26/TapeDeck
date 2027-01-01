#include "ui/ui_workbench.h"
#include "app/psram.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/disk.h"
#include "lib/library.h"
#include "audiofiles/media_read.h"
#include "play/player.h"
#include "play/vocals.h"
#include "server/server.h"
#include "work/listener.h"
#include "work/twins.h"
#include "work/slicer.h"
#include "work/jobs.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define F14 &lv_font_montserrat_14
#define F20 &lv_font_montserrat_20
#define F28 &lv_font_montserrat_28

enum { V_JOBS, V_CONVERT, V_SONGS, V_FX, V_DOUBLES, V_EQ, V_TIDY, V_COUNT };
enum { S_THRESHOLD, S_RATIO, S_GAIN, S_SIZE, S_TONE, S_MIX, S_COUNT };
enum { E_HZ, E_GAIN, E_WIDTH, E_COUNT };
#define VH (UI_UP_H - 48)                   /* a view: all below the bar */
#define LOW1 (VH - 112)                     /* two rows of buttons at the bottom */
#define LOW2 (VH - 56)
#define EQ_PTS 94                           /* points of the big curve, 5 pixels apart */
#define EQ_PTS_SMALL 47
#define EQ_SW 276                           /* the small one */
#define EQ_SH 78

static struct {
    lv_obj_t *scr, *title, *view[V_COUNT], *note;
    int       v;
    uint32_t  note_until;
    /* jobs */
    up_list_t jl;
    struct { lv_obj_t *title, *sub, *bar, *btn, *btn_l; } jr[UL_ROWS];
    lv_obj_t *empty, *hold, *prints, *pause, *pause_l, *clear;
    job_t    *jobs;
    uint32_t  nj;
    /* convert */
    up_list_t cl;
    struct { lv_obj_t *title, *sub, *mark; } cr[UL_ROWS];
    uint32_t *wav, nwav;
    uint8_t  *picked;                        /* by place in wav */
    uint32_t  npicked;
    lv_obj_t *cempty, *kbps_l, *del, *del_l, *go, *go_l;
    uint16_t  kbps;
    bool      del_on;
    /* doubles */
    up_list_t dl;
    struct { lv_obj_t *title, *sub, *mark; } dr[UL_ROWS];
    lib_double_t *dbl;
    uint32_t  ndbl, nout;
    uint8_t  *out;                           /* ticked: may go */
    bool      sure;                          /* asked once */
    lv_obj_t *dempty, *dgo, *dgo_l;
    /* songs on tapes that the server no longer has */
    up_list_t tl;
    struct { lv_obj_t *title, *sub; } tr[UL_ROWS];
    lv_obj_t *tsay, *thint, *tgo, *tgo_l;
    bool      tsure;
    /* songs */
    up_list_t sl;
    struct { lv_obj_t *title, *sub; } sr[UL_ROWS];
    lib_shelf_t shelf;
    lv_obj_t *letters, *why;                 /* why: another song has to be picked */
    /* effects */
    uint32_t  song;
    fx_params_t fx;
    bool      hearing;
    uint8_t   to;                            /* rn_to_t of effects */
    lv_obj_t *fx_title, *comp, *comp_l, *rev, *rev_l, *eq[2], *eq_l[2], *hear2, *hear2_l, *hear, *hear_l, *fmt_l, *save;
    lv_obj_t *fader[S_COUNT], *val[S_COUNT];
    /* the equalizer: a small picture of it among the effects, and its own view */
    int       band;                          /* the one the faders move */
    lv_obj_t *curve[2], *band_b[FX_BANDS], *band_l[FX_BANDS], *dot[FX_BANDS], *eqf[E_COUNT], *eqv[E_COUNT];
    lv_point_precise_t pts[EQ_PTS], pts_small[EQ_PTS_SMALL];
} w IN_PSRAM;

/* ---- between the views ---------------------------------------------------------------------------- */
static void hear(bool on)
{
    if (w.hearing == on) return;
    w.hearing = on;
    player_set_fx(on ? &w.fx : NULL);
    up_lit(w.hear, w.hear_l, on);
    up_lit(w.hear2, w.hear2_l, on);
    ui_label(w.hear2_l, on ? LV_SYMBOL_VOLUME_MAX "  EFFECTS ON" : LV_SYMBOL_PLAY "  LISTEN");
    ui_label(w.hear_l, on ? LV_SYMBOL_VOLUME_MAX "  EFFECTS ON" : LV_SYMBOL_PLAY "  LISTEN");
}

static void show(int v)
{
    static const char *const t[] = { "WORKBENCH", "CONVERT RECORDINGS", "PICK A SONG", "EFFECTS", "DUPLICATES", "EQUALIZER", "GONE FROM THE SERVER" };
    if (v != V_FX && v != V_EQ) hear(false);
    w.v = v;
    if (v != V_SONGS) ui_label(w.why, "");
    for (int i = 0; i < V_COUNT; i++) lv_obj_set_hidden(w.view[i], i != v);
    ui_label(w.title, t[v]);
}

static void on_leave(lv_event_t *e) { (void)e; hear(false); }       /* also when a key on the deck changes the screen */

static void on_back(lv_event_t *e)
{
    (void)e;
    if (w.v == V_JOBS) td_post(TD_EVT_UI_DECK, NULL, 0);
    else if (w.v == V_EQ) show(V_FX);
    else { show(V_JOBS); ui_workbench_refresh(); }
}

void ui_workbench_note(const char *msg)
{
    ui_label(w.note, msg);
    lv_obj_set_hidden(w.note, false);
    lv_obj_move_foreground(w.note);
    w.note_until = lv_tick_get() + 4000;
    if (!w.note_until) w.note_until = 1;
}

static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (w.note_until && (int32_t)(lv_tick_get() - w.note_until) > 0) { w.note_until = 0; lv_obj_set_hidden(w.note, true); }
}

/* ---- jobs ------------------------------------------------------------------------------------------- */
static const char *file_name(const char *path) { const char *s = strrchr(path, '/'); return s ? s + 1 : path; }

static void fill_job(int r, uint32_t i)
{
    const job_t *j = &w.jobs[i];
    char t[300], s[400], what[80];
    snprintf(t, sizeof t, "%s", file_name(j->kind != JOB_DOUBLE && j->state == JOB_DONE && j->dst[0] ? j->dst : j->src));
    if (j->kind == JOB_DELETE && j->dst[0]) snprintf(t, sizeof t, "%s", j->dst);
    if (j->kind == JOB_DELETE) snprintf(what, sizeof what, j->dst[0] ? "Delete the tape and its songs" : "Delete");
    else if (j->kind == JOB_DOUBLE) snprintf(what, sizeof what, "Duplicate");
    else if (j->kind == JOB_CONVERT) {
        char k[16] = "FLAC";
        if (j->to != RN_TO_FLAC) snprintf(k, sizeof k, "Opus %u", (unsigned)j->kbps);
        snprintf(what, sizeof what, "Convert to %s%s", k, j->delete_source ? ", then delete the original" : "");
    }
    else if (j->kind == JOB_LABEL) snprintf(what, sizeof what, "Write the name into the file");
    else if (j->kind == JOB_SPEECH) snprintf(what, sizeof what, "Speech filter");
    else if (j->kind == JOB_VOCALS) snprintf(what, sizeof what, "Karaoke copy");
    else snprintf(what, sizeof what, "Effects: %s%s%s%s%s", j->fx.eq ? "equalizer" : "", j->fx.eq && (j->fx.comp || j->fx.reverb) ? " + " : "", j->fx.comp ? "compressor" : "", j->fx.comp && j->fx.reverb ? " + " : "", j->fx.reverb ? "reverb" : "");
    static const char *const err[] = { [RN_ERR_READ] = "the file can't be read", [RN_ERR_WRITE] = "the card is full, or can't be written", [RN_ERR_CODEC] = "a codec error", [RN_ERR_MEM] = "not enough memory",
                                       [RN_ERR_KIND] = "FLAC holds up to 8 channels of 24 bit" };
    switch (j->state) {
    case JOB_RUNNING: snprintf(s, sizeof s, "%s  \xE2\x80\xA2  %u%%", what, j->permille / 10u); break;
    case JOB_DONE:    snprintf(s, sizeof s, "%s  \xE2\x80\xA2  Done%s", what, j->kind == JOB_DOUBLE ? ", deleted" : j->kind != JOB_CONVERT ? "" : j->source_deleted ? ", original deleted" : j->delete_source ? ", but the original couldn't be deleted" : ", original kept"); break;
    case JOB_FAILED:  snprintf(s, sizeof s, "Failed: %s", j->kind == JOB_DELETE ? "the card can't be written" : j->error >= RN_ERR_READ && j->error <= RN_ERR_KIND ? err[j->error] : "unknown error"); break;
    default:          snprintf(s, sizeof s, "%s  \xE2\x80\xA2  Waiting", what); break;
    }
    ui_label(w.jr[r].title, t);
    ui_label(w.jr[r].sub, s);
    lv_obj_set_style_text_color(w.jr[r].sub, j->state == JOB_FAILED ? C_RED : j->state == JOB_RUNNING ? C_AMBER : C_MUTED, 0);
    ui_label(w.jr[r].btn_l, j->state == JOB_FAILED ? LV_SYMBOL_REFRESH "  RETRY" : j->state == JOB_DONE ? LV_SYMBOL_OK "  CLEAR" : LV_SYMBOL_CLOSE "  CANCEL");
    lv_obj_set_width(w.jr[r].bar, j->state == JOB_RUNNING && j->permille ? 6 + j->permille * 452 / 1000 : 1);
    lv_obj_set_hidden(w.jr[r].bar, j->state != JOB_RUNNING);
}

static void on_job(lv_event_t *e)
{
    uint32_t i = w.jl.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i >= w.nj) return;
    if (w.jobs[i].state == JOB_FAILED) jobs_retry(w.jobs[i].id);
    else jobs_cancel(w.jobs[i].id);
}

static void on_pause(lv_event_t *e) { (void)e; jobs_pause(!jobs_paused()); }
static void on_clear(lv_event_t *e) { (void)e; jobs_clear_done(); }

/* The prints go on by themselves, without a word to the screen */
static void prints_text(lv_timer_t *t)
{
    (void)t;
    uint32_t n, all;
    char s[64] = "";
    if (!w.scr || w.v != V_JOBS || lv_screen_active() != w.scr) return;
#ifdef TD_NO_PRINTS                         /* none are made on the boards */
    if (listener_count(&n, &all)) {
        if (n < all) snprintf(s, sizeof s, "Listened to %u of %u songs", (unsigned)n, (unsigned)all);
    }
#else
    if (slicer_count(&n, &all)) {
        uint32_t heard, of, copies, among;
        if (n < all) snprintf(s, sizeof s, "Audio prints: %u of %u songs", (unsigned)n, (unsigned)all);
        else if (listener_count(&heard, &of) && heard < of) snprintf(s, sizeof s, "Listened to %u of %u songs", (unsigned)heard, (unsigned)of);
        else if (twins_count(&copies, &among) && copies < among) snprintf(s, sizeof s, "Looked for copies: %u of %u songs", (unsigned)copies, (unsigned)among);
        else snprintf(s, sizeof s, "Audio prints of all %u songs are made", (unsigned)all);
    }
#endif
    ui_label(w.prints, s);
}

static void tidy_text(void);
void ui_workbench_refresh(void)
{
    if (w.scr && w.v == V_TIDY) tidy_text();
    if (!w.scr || w.v != V_JOBS || !w.jobs) return;
    w.nj = jobs_list(w.jobs, JOBS_MAX);
    up_list_set(&w.jl, w.nj);
    lv_obj_set_hidden(w.empty, w.nj != 0);
    bool work = false, done = false;
    for (uint32_t i = 0; i < w.nj; i++) { if (w.jobs[i].state <= JOB_RUNNING) work = true; if (w.jobs[i].state == JOB_DONE) done = true; }
    static const char *const why[] = { "", "Paused", "Waiting until the song is over" };
    disk_use_now_t card;
    char use[64] = "";
    if (work && disk_now(&card)) snprintf(use, sizeof use, "Card %u%% in use, %u%% of it here", (unsigned)(card.front + card.back), (unsigned)card.back);
    ui_label(w.hold, jobs_paused() ? why[HOLD_PAUSED] : !work ? "" : jobs_hold() ? why[jobs_hold()] : use);
    ui_label(w.pause_l, jobs_paused() ? LV_SYMBOL_PLAY "  RESUME" : LV_SYMBOL_PAUSE "  PAUSE");
    up_lit(w.pause, w.pause_l, jobs_paused());
    lv_obj_set_hidden(w.pause, !work && !jobs_paused());
    lv_obj_set_hidden(w.clear, !done);
    prints_text(NULL);
}

/* ---- convert ------------------------------------------------------------------------------------------ */
static void go_text(void)
{
    char s[40];
    snprintf(s, sizeof s, w.npicked ? LV_SYMBOL_RIGHT "  CONVERT %u" : "PICK RECORDINGS", (unsigned)w.npicked);
    ui_label(w.go_l, s);
    lv_obj_set_state(w.go, LV_STATE_DISABLED, !w.npicked);
    if (w.kbps) snprintf(s, sizeof s, "OPUS %u", w.kbps); else snprintf(s, sizeof s, "FLAC");
    ui_label(w.kbps_l, s);
    ui_label(w.del_l, w.del_on ? LV_SYMBOL_TRASH "  DELETE ORIGINALS" : LV_SYMBOL_SAVE "  KEEP ORIGINALS");
    up_lit(w.del, w.del_l, w.del_on);
}

static void about(uint32_t id, char *s, size_t n, bool artist)
{
    lib_track_t *t = malloc(sizeof *t);
    s[0] = 0;
    if (t && library_get(id, t)) {
        unsigned sec = t->duration_ms / 1000;
        if (artist) snprintf(s, n, "%s  \xE2\x80\xA2  %u:%02u", t->artist, sec / 60, sec % 60);
        else snprintf(s, n, "%s  \xE2\x80\xA2  %u:%02u  \xE2\x80\xA2  %.1f MB", t->album, sec / 60, sec % 60, (double)t->size / 1e6);
    }
    free(t);
}

static void fill_wav(int r, uint32_t i)
{
    char s[220];
    about(w.wav[i], s, sizeof s, false);
    ui_label(w.cr[r].title, library_title(w.wav[i], LIB_ROOM));
    ui_label(w.cr[r].sub, s);
    ui_label(w.cr[r].mark, w.picked[i] ? LV_SYMBOL_OK : "");
    lv_obj_set_style_border_color(w.cl.row[r], w.picked[i] ? C_AMBER : C_ROW, 0);
}

static void on_wav(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);
    uint32_t i = w.cl.at[r];
    if (i >= w.nwav) return;
    w.picked[i] = !w.picked[i];
    if (w.picked[i]) w.npicked++; else w.npicked--;
    fill_wav(r, i);
    go_text();
}

static void on_all(lv_event_t *e)
{
    (void)e;
    bool on = w.npicked < w.nwav;
    if (w.nwav) memset(w.picked, on, w.nwav);
    w.npicked = on ? w.nwav : 0;
    up_list_set(&w.cl, w.nwav);
    go_text();
}

/* what there is to convert: a FLAC file is one already */
static void find_files(void)
{
    uint32_t *flac = NULL, nf;
    free(w.wav);
    free(w.picked);
    w.nwav = library_of_format(MF_WAV, false, &w.wav);
    if (w.kbps && (nf = library_of_format(MF_FLAC, false, &flac))) {
        uint32_t *all = realloc(w.wav, (w.nwav + nf) * sizeof *all);
        if (all) { memcpy(all + w.nwav, flac, nf * sizeof *all); w.wav = all; w.nwav += nf; }
    }
    free(flac);
    w.picked = calloc(w.nwav ? w.nwav : 1, 1);
    if (!w.picked) w.nwav = 0;
    w.npicked = 0;
    up_list_set(&w.cl, w.nwav);
    up_list_to(&w.cl, 0);
    lv_obj_set_hidden(w.cempty, w.nwav != 0);
    go_text();
}

static void on_kbps(lv_event_t *e)
{
    (void)e;
    static const uint16_t k[] = { 0, 96, 128, 160, 192, 256 };         /* 0: FLAC */
    int i = 0;
    while (i < 5 && k[i] != w.kbps) i++;
    const uint16_t was = w.kbps;
    w.kbps = k[(i + 1) % 6];
    if (!was != !w.kbps) find_files(); else go_text();
}

static void on_del(lv_event_t *e) { (void)e; w.del_on = !w.del_on; go_text(); }

static void on_convert(lv_event_t *e)
{
    (void)e;
    static job_t j IN_PSRAM;
    uint32_t n = 0, no = 0;
    uint32_t room = JOBS_MAX;
    for (uint32_t i = 0; i < w.nj; i++) if (w.jobs[i].state != JOB_DONE) room--;
    for (uint32_t i = 0; i < w.nwav; i++) {
        if (!w.picked[i]) continue;
        if (n >= room) { no++; continue; }
        j = (job_t){ .kind = JOB_CONVERT, .to = w.kbps ? RN_TO_OPUS : RN_TO_FLAC, .kbps = w.kbps, .delete_source = w.del_on };
        library_path(w.wav[i], j.src);
        if (jobs_add(&j)) n++; else no++;
    }
    show(V_JOBS);
    ui_workbench_refresh();
    char s[100];
    if (no) snprintf(s, sizeof s, "%u added; no room for %u more until some are done", (unsigned)n, (unsigned)no);
    else snprintf(s, sizeof s, "%u added: they convert in the background", (unsigned)n);
    ui_workbench_note(s);
}

static void on_open_convert(lv_event_t *e)
{
    (void)e;
    find_files();
    show(V_CONVERT);
}

/* ---- duplicates ---------------------------------------------------------------------------------------- */
static void doubles_text(void)
{
    char s[40];
    snprintf(s, sizeof s, !w.nout ? "NOTHING TICKED" : w.sure ? "REALLY DELETE %u?" : LV_SYMBOL_TRASH "  DELETE %u", (unsigned)w.nout);
    ui_label(w.dgo_l, s);
    lv_obj_set_state(w.dgo, LV_STATE_DISABLED, !w.nout);
    lv_obj_set_style_bg_color(w.dgo, w.sure && w.nout ? lv_color_hex(0xB3231D) : C_ROW, 0);
}

static void copy_text(uint32_t id, char *s, size_t n)
{
    lib_track_t *t = malloc(sizeof *t);
    s[0] = 0;
    if (t && library_get(id, t)) {
        unsigned sec = t->duration_ms / 1000;
        snprintf(s, n, "%s%.24s, %u:%02u %s", t->partial ? "partial, " : "", t->album, sec / 60, sec % 60, t->format == MF_M4A ? "m4a" : "Opus");
    }
    free(t);
}

static void fill_double(int r, uint32_t i)
{
    const lib_double_t *d = &w.dbl[i];
    char a[80], b[80], s[200];
    copy_text(d->drop, a, sizeof a);
    copy_text(d->keep, b, sizeof b);
    snprintf(s, sizeof s, "%s - %s", library_text(d->drop, LIB_ARTIST), library_title(d->drop, LIB_ROOM));
    ui_label(w.dr[r].title, s);
    snprintf(s, sizeof s, "Delete: %s\nKeep: %s", a, b);
    ui_label(w.dr[r].sub, s);
    ui_label(w.dr[r].mark, w.out[i] ? LV_SYMBOL_TRASH : "");
    lv_obj_set_style_border_color(w.dl.row[r], w.out[i] ? C_AMBER : C_ROW, 0);
}

static void on_double(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);
    uint32_t i = w.dl.at[r];
    if (i >= w.ndbl) return;
    w.out[i] = !w.out[i];
    if (w.out[i]) w.nout++; else w.nout--;
    w.sure = false;
    fill_double(r, i);
    doubles_text();
}

static void on_all_doubles(lv_event_t *e)
{
    (void)e;
    const bool on = w.nout < w.ndbl;
    if (w.ndbl) memset(w.out, on, w.ndbl);
    w.nout = on ? w.ndbl : 0;
    w.sure = false;
    up_list_set(&w.dl, w.ndbl);
    doubles_text();
}

static void on_delete(lv_event_t *e)
{
    (void)e;
    if (!w.sure) { w.sure = true; doubles_text(); return; }
    static job_t j IN_PSRAM;
    uint32_t n = 0, no = 0;
    for (uint32_t i = 0; i < w.ndbl; i++) {
        if (!w.out[i]) continue;
        j = (job_t){ .kind = JOB_DOUBLE };
        library_path(w.dbl[i].drop, j.src);
        library_path(w.dbl[i].keep, j.dst);
        if (n < JOBS_MAX - w.nj && jobs_add(&j)) n++; else no++;
    }
    show(V_JOBS);
    ui_workbench_refresh();
    char s[100];
    if (no) snprintf(s, sizeof s, "Deleting %u; %u more have to wait: clear the list and come back", (unsigned)n, (unsigned)no);
    else snprintf(s, sizeof s, "Deleting %u", (unsigned)n);
    ui_workbench_note(s);
}

static void on_open_doubles(lv_event_t *e)
{
    (void)e;
    free(w.dbl);
    free(w.out);
    w.ndbl = library_doubles(&w.dbl);
    w.out = calloc(w.ndbl ? w.ndbl : 1, 1);
    if (!w.out) w.ndbl = 0;
    w.nout = 0;
    w.sure = false;
    /* from another album it may be there for a reason: those are left to the user */
    for (uint32_t i = 0; i < w.ndbl; i++) w.nout += w.out[i] = !strcasecmp(library_text(w.dbl[i].drop, LIB_ALBUM), library_text(w.dbl[i].keep, LIB_ALBUM));
    up_list_set(&w.dl, w.ndbl);
    up_list_to(&w.dl, 0);
    lv_obj_set_hidden(w.dempty, w.ndbl != 0);
    doubles_text();
    show(V_DOUBLES);
}

/* ---- songs --------------------------------------------------------------------------------------------- */
static void fill_song(int r, uint32_t i)
{
    char s[220];
    about(w.shelf.ids[i], s, sizeof s, true);
    ui_label(w.sr[r].title, library_title(w.shelf.ids[i], LIB_ROOM));
    ui_label(w.sr[r].sub, s);
}

static void fx_show(void);
static void on_song(lv_event_t *e)
{
    uint32_t i = w.sl.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i >= w.shelf.n) return;
    w.song = w.shelf.ids[i];
    fx_show();
}

static void on_letters(lv_event_t *e)
{
    (void)e;
    lv_point_t p;
    lv_area_t a;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(w.letters, &a);
    int k = (p.y - a.y1) * 27 / (a.y2 - a.y1 + 1);
    if (w.shelf.n) up_list_to(&w.sl, library_shelf_letter(&w.shelf, k <= 0 ? '#' : (char)('A' + (k > 26 ? 26 : k) - 1)));
}

/* Only songs with a file here: the others can't be worked on. why: what is wrong with the one there was, or "" */
static void let_pick(const char *why)
{
    library_shelf_free(&w.shelf);
    memset(&w.shelf, 0, sizeof w.shelf);
    if (!library_shelf(LIB_BY_SONG, NULL, 0, &w.shelf)) w.shelf.n = 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < w.shelf.n; i++) if (!library_served(w.shelf.ids[i])) w.shelf.ids[n++] = w.shelf.ids[i];
    w.shelf.n = w.shelf.ng = n;
    up_list_set(&w.sl, w.shelf.n);
    up_list_to(&w.sl, 0);
    show(V_SONGS);
    ui_label(w.why, *why ? why : "Tap the song to work on");
    if (!w.shelf.n) ui_workbench_note("No songs on this device yet");
    else if (*why) ui_workbench_note("Pick a song that is on this device");
}
static void on_pick_song(lv_event_t *e) { (void)e; let_pick(""); }

/* Whether there is a song to work on, for all that is done with one. If not, it says why and lets another be picked */
static bool song_here(void)
{
    if (w.song != LIB_NONE && library_served(w.song)) {      /* the same song may be here, too */
        const uint32_t id = library_elsewhere(w.song);
        if (id != LIB_NONE) w.song = id;
    }
    if (w.song != LIB_NONE && library_in(w.song) && !library_served(w.song)) return true;
    char title[LIB_TITLE_MAX], s[LIB_TITLE_MAX + 60] = "";
    if (w.song != LIB_NONE && library_has(w.song) && library_served(w.song))
        snprintf(s, sizeof s, "%s is on %s", library_title(w.song, title), library_lent(w.song) ? "another device" : "the music server");
    else if (w.song != LIB_NONE) snprintf(s, sizeof s, "The song isn't here any more");
    w.song = LIB_NONE;
    let_pick(s);
    return false;
}

/* ---- the equalizer ------------------------------------------------------------------------------------- */
#define EQ_W    464
#define EQ_H    (UI_UP_H - 440)
#define EQ_SPAN 15                           /* dB from the middle to the edge */
static float x_to_hz(float x) { return 20 * powf(1000, x); }                  /* 0..1 across */
static float hz_to_x(float hz) { return log10f(hz / 20) / 3; }
static int   db_to_y(float db, int h) { return (int)lrintf((float)h / 2 - (db > EQ_SPAN ? EQ_SPAN : db < -EQ_SPAN ? -EQ_SPAN : db) * (float)(h / 2 - 3) / EQ_SPAN); }
static int   width_to_step(int width) { return (int)lrintf(20 * logf((float)width / 3) / logf(100.0f / 3)); }
static int   step_to_width(int step) { return (int)lrintf(3 * powf(100.0f / 3, (float)step / 20)); }

static void hz_text(char *s, size_t n, unsigned hz)
{
    if (hz < 1000) snprintf(s, n, "%u Hz", hz); else snprintf(s, n, "%.1f kHz", hz / 1000.0);
}

static void eq_line(lv_obj_t *line, lv_point_precise_t *pt, int n, int width, int h)
{
    for (int i = 0; i < n; i++) {
        const float x = (float)i / (float)(n - 1);
        pt[i].x = (lv_value_precise_t)lrintf(x * (float)(width - 1));
        pt[i].y = (lv_value_precise_t)db_to_y(fx_eq_db(&w.fx, 48000, x_to_hz(x)), h);
    }
    lv_line_set_points(line, pt, (uint32_t)n);
    lv_obj_set_style_line_color(line, w.fx.eq ? C_AMBER : C_MUTED, 0);
}

static void eq_values(void)
{
    char s[24];
    const fx_band_t *b = &w.fx.band[w.band];
    eq_line(w.curve[0], w.pts_small, EQ_PTS_SMALL, EQ_SW, EQ_SH);
    eq_line(w.curve[1], w.pts, EQ_PTS, EQ_W, EQ_H);
    for (int i = 0; i < 2; i++) { ui_label(w.eq_l[i], i ? (w.fx.eq ? "EQUALIZER ON" : "EQUALIZER OFF") : w.fx.eq ? "ON" : "OFF"); up_lit(w.eq[i], w.eq_l[i], w.fx.eq); }
    for (int i = 0; i < FX_BANDS; i++) {
        const fx_band_t *k = &w.fx.band[i];
        hz_text(s, sizeof s, k->hz);
        ui_label(w.band_l[i], s);
        up_lit(w.band_b[i], w.band_l[i], i == w.band);
        lv_obj_set_pos(w.dot[i], (int)(hz_to_x(k->hz) * (EQ_W - 1)) - 9, db_to_y(k->gain, EQ_H) - 9);
        lv_obj_set_style_bg_color(w.dot[i], i == w.band ? C_AMBER : C_KEY, 0);
    }
    hz_text(s, sizeof s, b->hz); ui_label(w.eqv[E_HZ], s);
    snprintf(s, sizeof s, b->gain ? "%+d dB" : "%d dB", b->gain); ui_label(w.eqv[E_GAIN], s);
    snprintf(s, sizeof s, "Q %.1f", b->width / 10.0); ui_label(w.eqv[E_WIDTH], s);
    /* a fader stays under its finger */
    const int at[E_COUNT] = { (int)lrintf(hz_to_x(b->hz) * 120), b->gain, width_to_step(b->width) };
    for (int i = 0; i < E_COUNT; i++) if (!lv_obj_has_state(w.eqf[i], LV_STATE_PRESSED)) lv_slider_set_value(w.eqf[i], at[i], LV_ANIM_OFF);
}

static void fx_values(void);
static void eq_moved(void)
{
    w.fx.eq = true;                                          /* why else would it be moved */
    fx_values();
    if (w.hearing) player_set_fx(&w.fx);
}

static void on_eq_fader(lv_event_t *e)
{
    const int k = (int)(intptr_t)lv_event_get_user_data(e), v = (int)lv_slider_get_value(w.eqf[k]);
    fx_band_t *b = &w.fx.band[w.band];
    if (k == E_HZ) b->hz = (uint16_t)lrintf(x_to_hz((float)v / 120));
    else if (k == E_GAIN) b->gain = (int8_t)v;
    else {
        const int q = step_to_width(v), most = w.band == 0 || w.band == FX_BANDS - 1 ? 14 : 100;
        b->width = (uint8_t)(q > most ? most : q);
    }
    eq_moved();
}

static void on_band(lv_event_t *e) { w.band = (int)(intptr_t)lv_event_get_user_data(e); eq_values(); }

/* a finger on the picture takes the nearest band along */
static void on_curve(lv_event_t *e)
{
    lv_point_t p;
    lv_area_t a;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    float x = (float)(p.x - a.x1) / (EQ_W - 1), y = (float)(EQ_H / 2 - (p.y - a.y1)) * EQ_SPAN / (EQ_H / 2 - 3);
    x = x < 0 ? 0 : x > 1 ? 1 : x;
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        float best = 9;
        for (int i = 0; i < FX_BANDS; i++) { const float d = fabsf(hz_to_x(w.fx.band[i].hz) - x); if (d < best) { best = d; w.band = i; } }
        eq_values();
        return;                                              /* a tap only picks it */
    }
    fx_band_t *b = &w.fx.band[w.band];
    const uint16_t hz = (uint16_t)lrintf(x_to_hz(x));
    const int8_t db = (int8_t)lrintf(y < -12 ? -12 : y > 12 ? 12 : y);
    if (hz == b->hz && db == b->gain) return;
    lv_point_t v;
    static bool dragging;
    lv_indev_get_vect(lv_indev_active(), &v);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) { dragging = false; return; }
    if (!dragging && abs(v.x) + abs(v.y) < 3) return;
    dragging = true;
    b->hz = hz;
    b->gain = db;
    eq_moved();
}

static void on_flat(lv_event_t *e)
{
    (void)e;
    static const fx_band_t flat[FX_BANDS] = FX_FLAT;
    memcpy(w.fx.band, flat, sizeof flat);
    eq_moved();
}

static void on_open_eq(lv_event_t *e) { (void)e; fx_values(); show(V_EQ); }

/* ---- effects --------------------------------------------------------------------------------------------- */
static void fx_values(void)
{
    char s[16];
    snprintf(s, sizeof s, "%d dB", w.fx.threshold); ui_label(w.val[S_THRESHOLD], s);
    snprintf(s, sizeof s, "%u : 1", w.fx.ratio); ui_label(w.val[S_RATIO], s);
    snprintf(s, sizeof s, "+%u dB", w.fx.gain); ui_label(w.val[S_GAIN], s);
    snprintf(s, sizeof s, "%u", w.fx.size); ui_label(w.val[S_SIZE], s);
    snprintf(s, sizeof s, "%u", w.fx.tone); ui_label(w.val[S_TONE], s);
    snprintf(s, sizeof s, "%u%%", w.fx.mix); ui_label(w.val[S_MIX], s);
    eq_values();
    ui_label(w.comp_l, w.fx.comp ? "ON" : "OFF");
    ui_label(w.rev_l, w.fx.reverb ? "ON" : "OFF");
    up_lit(w.comp, w.comp_l, w.fx.comp);
    up_lit(w.rev, w.rev_l, w.fx.reverb);
    ui_label(w.fmt_l, w.to == RN_TO_WAV ? "SAVE AS WAV" : w.to == RN_TO_FLAC ? "SAVE AS FLAC" : "SAVE AS OPUS");
    lv_obj_set_state(w.save, LV_STATE_DISABLED, !w.fx.eq && !w.fx.comp && !w.fx.reverb);
}

static void fx_show(void)
{
    char s[300];
    snprintf(s, sizeof s, "%s  \xE2\x80\xA2  %s", library_title(w.song, LIB_ROOM), library_text(w.song, LIB_ARTIST));
    ui_label(w.fx_title, s);
    fx_values();
    show(V_FX);
}

static void on_open_fx(lv_event_t *e)
{
    (void)e;
    uint32_t id = player_current_id();                       /* what's playing, or the last one worked on */
    if (id != LIB_NONE) w.song = id;
    if (song_here()) fx_show();
}

static void on_fader(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    int v = (int)lv_slider_get_value(w.fader[k]);
    switch (k) {
    case S_THRESHOLD: w.fx.threshold = (int8_t)v; break;
    case S_RATIO:     w.fx.ratio = (uint8_t)v; break;
    case S_GAIN:      w.fx.gain = (uint8_t)v; break;
    case S_SIZE:      w.fx.size = (uint8_t)v; break;
    case S_TONE:      w.fx.tone = (uint8_t)v; break;
    default:          w.fx.mix = (uint8_t)v; break;
    }
    fx_values();
    if (w.hearing) player_set_fx(&w.fx);
}

static void on_switch(lv_event_t *e)
{
    bool *const on = (bool *[]){ &w.fx.eq, &w.fx.comp, &w.fx.reverb }[(intptr_t)lv_event_get_user_data(e)];
    *on = !*on;
    fx_values();
    if (w.hearing) player_set_fx(&w.fx);
}

static void on_hear(lv_event_t *e)
{
    (void)e;
    if (!w.hearing && !song_here()) return;
    hear(!w.hearing);                                        /* off: the same song without, to compare */
    td_fx_req_t r = { .id = w.song };
    if (w.hearing) td_post(TD_EVT_UI_FX, &r, sizeof r);
}

static void on_fmt(lv_event_t *e) { (void)e; w.to = (uint8_t)((w.to + 1) % 3); fx_values(); }

static void on_save(lv_event_t *e)
{
    const bool speech = lv_event_get_user_data(e);           /* the other button: without the effects */
    if (!song_here()) return;
    static job_t j IN_PSRAM;
    j = (job_t){ .kind = speech ? JOB_SPEECH : JOB_EFFECTS, .kbps = app_settings()->opus_bitrate_kbps, .to = w.to, .fx = w.fx };
    library_path(w.song, j.src);
    ui_workbench_note(jobs_add(&j) ? speech ? "Added: the voice without the noise, as a new song" : "Added: it is saved as a new song, the original stays" : "The workbench is full: clear some jobs first");
}

static void on_vocals(lv_event_t *e)
{
    (void)e;
    if (!song_here()) return;
    static job_t j;
    if (library_karaoke(w.song) != LIB_NONE) { ui_workbench_note("There is a karaoke copy of it already"); return; }
    j = (job_t){ .kind = JOB_VOCALS };
    library_path(w.song, j.src);
    ui_workbench_note(jobs_add(&j) ? "Added: a karaoke copy, with a fader for the voice" : "The workbench is full: clear some jobs first");
}

/* ---- build ------------------------------------------------------------------------------------------------- */
static void row_texts(lv_obj_t *row, int width, lv_obj_t **title, lv_obj_t **sub)
{
    *title = up_text(row, 14, 5, width, F20, C_TEXT, "");
    *sub = up_text(row, 14, 31, width, F14, C_MUTED, "");
}

/* ---- songs that tapes have from the connected server, and which are gone there ------------------------------ */
static void fill_gone(int r, uint32_t i)
{
    char t[260], s[60];
    int tapes = 0;
    if (!sv_tidy_gone((int)i, t, sizeof t, &tapes)) t[0] = 0;
    ui_label(w.tr[r].title, t);
    snprintf(s, sizeof s, "On %d %s", tapes, tapes == 1 ? "tape" : "tapes");
    ui_label(w.tr[r].sub, s);
}

static void tidy_text(void)
{
    char name[64] = "", s[220] = "";
    int moved = 0;
    sv_server(name, sizeof name, NULL);
    const bool on = sv_connected();
    const sv_state_t st = sv_state(SV_TIDY);
    const int gone = on && st == SV_FINE ? sv_tidy_count(&moved) : 0;
    if (!on) snprintf(s, sizeof s, "Connect to the music server first:\nRADIO, MUSIC SERVERS.");
    else if (st == SV_BUSY) snprintf(s, sizeof s, "Asking \"%s\" for all of its songs...", name);
    else if (st == SV_NO_MEMORY) snprintf(s, sizeof s, "The server has more songs than the deck can hold, so it can't tell which are gone.");
    else if (st != SV_FINE) snprintf(s, sizeof s, "The server didn't give its whole list, so nothing is changed. Go back and try again.");
    else if (!gone && moved) snprintf(s, sizeof s, "Nothing is gone, but %d %s moved on the server. UPDATE makes the tapes find %s again.", moved, moved == 1 ? "song has" : "songs have", moved == 1 ? "it" : "them");
    else if (!gone) snprintf(s, sizeof s, "The tapes are tidy.\n\nEvery song they have from \"%s\" is still there.", name);
    ui_label(w.tsay, s);
    lv_obj_set_hidden(w.tsay, !s[0]);
    lv_obj_set_hidden(w.tl.box, !gone);
    up_list_set(&w.tl, (uint32_t)gone);
    s[0] = 0;
    if (gone) snprintf(s, sizeof s, moved ? "No longer on the server. %d more only moved and will be found again." : "On your tapes, but no longer on the server.", moved);
    ui_label(w.thint, s);
    if (!gone) w.tsure = false;
    lv_obj_set_hidden(w.tgo, !gone && !moved);
    snprintf(s, sizeof s, !gone ? LV_SYMBOL_REFRESH "  UPDATE %d" : w.tsure ? "REALLY TAKE OFF %d?" : LV_SYMBOL_TRASH "  TAKE OFF %d", gone ? gone : moved);
    ui_label(w.tgo_l, s);
    lv_obj_set_style_bg_color(w.tgo, w.tsure ? lv_color_hex(0xB3231D) : C_ROW, 0);
}

static void on_tidy(lv_event_t *e)
{
    (void)e;
    if (sv_tidy_count(NULL) && !w.tsure) w.tsure = true;
    else { w.tsure = false; if (!sv_tidy()) ui_workbench_note("The server's list has changed: go back and look again"); }
    tidy_text();
}

static void on_open_tidy(lv_event_t *e)
{
    (void)e;
    w.tsure = false;
    sv_tidy_look();
    show(V_TIDY);
    tidy_text();
    up_list_to(&w.tl, 0);
}

static lv_obj_t *mk_view(int i)
{
    return w.view[i] = up_box(w.scr, 0, 48, UI_UP_W, VH, C_FACE, 0);
}

#define GROUP_H ((VH - 338) / 2)
static void group(lv_obj_t *p, int y0, const char *name, const char *hint, lv_obj_t **sw, lv_obj_t **sw_l, void *which, int first, const char *const names[3])
{
    static const int16_t lo[S_COUNT] = { -50, 1, 0, 0, 0, 0 }, hi[S_COUNT] = { 0, 20, 24, 100, 100, 100 };
    lv_obj_t *g = up_box(p, 8, y0, 464, GROUP_H, C_ROW, 8);
    up_text(g, 16, 12, 0, F20, C_TEXT, name);
    up_text(g, 16, 38, 0, F14, C_MUTED, hint);
    *sw = up_button(g, 386, 8, 66, 28, "", sw_l, on_switch, which);
    for (int i = 0; i < 3; i++) {
        int k = first + i, y = 74 + i * ((GROUP_H - 66) / 3);
        up_text(g, 16, y, 0, F14, C_TEXT, names[i]);
        w.val[k] = up_text(g, 378, y, 74, F14, C_AMBER, "");
        lv_obj_set_style_text_align(w.val[k], LV_TEXT_ALIGN_RIGHT, 0);
        w.fader[k] = up_fader(g, 200, y + 6, 170, lo[k], hi[k], on_fader, (void *)(intptr_t)k);
    }
}

/* the grid and the line on it */
static lv_obj_t *eq_picture(lv_obj_t *p, int width, int h)
{
    lv_obj_t *b = up_box(p, 0, 0, width, h, C_FACE, 4);
    static const uint16_t at[] = { 100, 1000, 10000 };
    for (int i = 0; i < 3; i++) up_box(b, (int)(hz_to_x(at[i]) * (float)(width - 1)), 0, 1, h, C_LINE, 0);
    up_box(b, 0, h / 2, width, 1, C_LINE, 0);
    lv_obj_t *l = lv_line_create(b);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_style_line_width(l, 3, 0);
    lv_obj_set_clickable(l, false);
    return l;
}

lv_obj_t *ui_workbench_create(void)
{
    w.fx = (fx_params_t)FX_DEFAULTS;
    w.song = LIB_NONE;
    w.kbps = 160;
    w.jobs = heap_caps_malloc(JOBS_MAX * sizeof *w.jobs, MALLOC_CAP_SPIRAM);
    w.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(w.scr, C_FACE, 0);
    lv_obj_set_scrollable(w.scr, false);
    lv_obj_add_event_cb(w.scr, on_leave, LV_EVENT_SCREEN_UNLOAD_START, NULL);
    lv_obj_t *bar = up_box(w.scr, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    w.title = up_text(bar, 132, 12, 304, F20, C_TEXT, "WORKBENCH");

    /* jobs */
    lv_obj_t *v = mk_view(V_JOBS);
    up_button(v, 8, 64, 228, 48, LV_SYMBOL_COPY "  DUPLICATES", NULL, on_open_doubles, NULL);
    up_button(v, 8, 8, 228, 48, LV_SYMBOL_AUDIO "  CONVERT", NULL, on_open_convert, NULL);
    up_button(v, 244, 8, 228, 48, LV_SYMBOL_EDIT "  EFFECTS", NULL, on_open_fx, NULL);
    up_button(v, 244, 64, 228, 48, LV_SYMBOL_WIFI "  CLEAN UP", NULL, on_open_tidy, NULL);
    w.pause = up_button(v, 8, LOW2, 228, 48, "", &w.pause_l, on_pause, NULL);
    w.clear = up_button(v, 244, LOW2, 228, 48, LV_SYMBOL_OK "  CLEAR DONE", NULL, on_clear, NULL);
    w.hold = up_text(v, 16, 122, 448, F14, C_AMBER, "");
    w.prints = up_text(v, 16, 142, 448, F14, C_MUTED, "");
    lv_timer_create(prints_text, 1000, NULL);
    up_list_init(&w.jl, v, 8, 170, 464, LOW2 - 178, 84, fill_job);
    for (int i = 0; i < UL_ROWS; i++) {
        row_texts(w.jl.row[i], 314, &w.jr[i].title, &w.jr[i].sub);
        lv_obj_set_height(w.jr[i].sub, 2 * lv_font_get_line_height(F14));
        w.jr[i].btn = up_button(w.jl.row[i], 342, 20, 112, 38, "", &w.jr[i].btn_l, on_job, (void *)(intptr_t)i);
        w.jr[i].bar = up_box(w.jl.row[i], 3, 73, 1, 3, C_AMBER, 1);
    }
    w.empty = up_text(v, 24, VH / 3, 0, F20, C_MUTED, "Nothing on the bench.\n\nJobs run in the background while you listen and record.");
    lv_obj_set_width(w.empty, 432);
    lv_obj_set_style_text_align(w.empty, LV_TEXT_ALIGN_CENTER, 0);

    /* convert */
    v = mk_view(V_CONVERT);
    up_list_init(&w.cl, v, 8, 8, 464, LOW1 - 16, 62, fill_wav);
    for (int i = 0; i < UL_ROWS; i++) {
        lv_obj_t *r = w.cl.row[i];
        row_texts(r, 396, &w.cr[i].title, &w.cr[i].sub);
        w.cr[i].mark = up_text(r, 422, 16, 0, F20, C_AMBER, "");
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, on_wav, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    w.cempty = up_text(v, 24, VH / 3, 0, F20, C_MUTED, "Nothing to convert.\n\nThis is for microphone recordings in WAV or FLAC: see Settings.");
    lv_obj_set_width(w.cempty, 432);
    lv_obj_set_style_text_align(w.cempty, LV_TEXT_ALIGN_CENTER, 0);
    up_button(v, 8, LOW1, 110, 48, "ALL / NONE", NULL, on_all, NULL);
    up_button(v, 126, LOW1, 110, 48, "", &w.kbps_l, on_kbps, NULL);
    w.del = up_button(v, 244, LOW1, 228, 48, "", &w.del_l, on_del, NULL);
    w.go = up_button(v, 8, LOW2, 464, 48, "", &w.go_l, on_convert, NULL);

    /* duplicates */
    v = mk_view(V_DOUBLES);
    up_list_init(&w.dl, v, 8, 8, 464, LOW2 - 16, 80, fill_double);
    for (int i = 0; i < UL_ROWS; i++) {
        lv_obj_t *r = w.dl.row[i];
        row_texts(r, 396, &w.dr[i].title, &w.dr[i].sub);
        lv_obj_set_height(w.dr[i].sub, 2 * lv_font_get_line_height(F14));
        w.dr[i].mark = up_text(r, 424, 26, 0, F20, C_AMBER, "");
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, on_double, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    w.dempty = up_text(v, 24, VH / 3, 0, F20, C_MUTED, "No duplicates.\n\nThis looks for songs recorded from a phone more than once.");
    lv_obj_set_width(w.dempty, 432);
    lv_obj_set_style_text_align(w.dempty, LV_TEXT_ALIGN_CENTER, 0);
    up_button(v, 8, LOW2, 150, 48, "ALL / NONE", NULL, on_all_doubles, NULL);
    w.dgo = up_button(v, 166, LOW2, 306, 48, "", &w.dgo_l, on_delete, NULL);

    /* gone from the server */
    v = mk_view(V_TIDY);
    up_list_init(&w.tl, v, 8, 8, 464, LOW2 - 60, 62, fill_gone);
    for (int i = 0; i < UL_ROWS; i++) row_texts(w.tl.row[i], 436, &w.tr[i].title, &w.tr[i].sub);
    w.tsay = up_text(v, 24, VH / 3, 0, F20, C_MUTED, "");
    lv_obj_set_width(w.tsay, 432);
    lv_obj_set_style_text_align(w.tsay, LV_TEXT_ALIGN_CENTER, 0);
    w.thint = up_text(v, 16, LOW2 - 42, 448, F14, C_MUTED, "");
    lv_obj_set_height(w.thint, 2 * lv_font_get_line_height(F14));
    w.tgo = up_button(v, 8, LOW2, 464, 48, "", &w.tgo_l, on_tidy, NULL);

    /* songs */
    v = mk_view(V_SONGS);
    w.why = up_text(v, 16, 12, 410, F14, C_AMBER, "");
    up_list_init(&w.sl, v, 8, 40, 424, VH - 40, 62, fill_song);
    for (int i = 0; i < UL_ROWS; i++) {
        row_texts(w.sl.row[i], 396, &w.sr[i].title, &w.sr[i].sub);
        lv_obj_set_clickable(w.sl.row[i], true);
        lv_obj_set_style_bg_color(w.sl.row[i], C_LINE, LV_STATE_PRESSED);
        lv_obj_add_event_cb(w.sl.row[i], on_song, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    w.letters = up_box(v, 440, 0, 40, VH, C_BAR, 0);
    lv_obj_set_clickable(w.letters, true);
    lv_obj_add_event_cb(w.letters, on_letters, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(w.letters, on_letters, LV_EVENT_PRESSING, NULL);
    for (int i = 0; i < 27; i++) {
        const char t[2] = { i ? (char)('A' + i - 1) : '#', 0 };
        lv_obj_t *l = up_text(w.letters, 0, i * VH / 27 + (VH / 27 - 16) / 2, 40, F14, C_AMBER, t);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }

    /* effects */
    static const char *const cn[3] = { "Hold back sound above", "How firmly", "Then turn up by" }, *const rn[3] = { "Room size", "Tone, dark to bright", "How much" }, *const en[E_COUNT] = { "Frequency", "Gain", "Width, wide to narrow" };
    v = mk_view(V_FX);
    w.fx_title = up_text(v, 16, 14, 288, F20, C_AMBER, "");
    up_button(v, 312, 8, 160, 36, "ANOTHER SONG", NULL, on_pick_song, NULL);
    lv_obj_t *g = up_box(v, 8, 52, 464, 150, C_ROW, 8);
    up_text(g, 16, 12, 0, F20, C_TEXT, "EQUALIZER");
    up_text(g, 16, 38, 0, F14, C_MUTED, "Tone, in five bands");
    w.eq[0] = up_button(g, 386, 8, 66, 28, "", &w.eq_l[0], on_switch, (void *)0);
    g = up_box(g, 16, 62, 436, EQ_SH, C_ROW, 0);
    w.curve[0] = eq_picture(g, EQ_SW, EQ_SH);
    up_button(g, EQ_SW + 12, 14, 148, 50, LV_SYMBOL_EDIT "  ADJUST", NULL, on_open_eq, NULL);
    group(v, 210, "COMPRESSOR", "Evens out loud and quiet", &w.comp, &w.comp_l, (void *)1, S_THRESHOLD, cn);
    group(v, 218 + GROUP_H, "REVERB", "Puts it in a room", &w.rev, &w.rev_l, (void *)2, S_SIZE, rn);
    const bool vox = vocals_here();                         /* one more button: the others make room */
    if (vox) up_button(v, 164, LOW1, 148, 48, "KARAOKE", NULL, on_vocals, NULL);
    up_button(v, vox ? 320 : 244, LOW1, vox ? 152 : 228, 48, "SPEECH FILTER", NULL, on_save, (void *)1);
    w.hear = up_button(v, 8, LOW1, vox ? 148 : 228, 48, LV_SYMBOL_PLAY "  LISTEN", &w.hear_l, on_hear, NULL);
    up_button(v, 8, LOW2, 150, 48, "", &w.fmt_l, on_fmt, NULL);
    w.save = up_button(v, 166, LOW2, 306, 48, LV_SYMBOL_SAVE "  SAVE AS A NEW SONG", NULL, on_save, NULL);
    const int32_t init[S_COUNT] = { w.fx.threshold, w.fx.ratio, w.fx.gain, w.fx.size, w.fx.tone, w.fx.mix };
    for (int i = 0; i < S_COUNT; i++) lv_slider_set_value(w.fader[i], init[i], LV_ANIM_OFF);

    /* equalizer */
    v = mk_view(V_EQ);
    g = up_box(v, 8, 8, EQ_W, EQ_H, C_FACE, 0);
    w.curve[1] = eq_picture(g, EQ_W, EQ_H);
    up_text(g, 114, EQ_H - 20, 0, F14, C_MUTED, "100");
    up_text(g, 268, EQ_H - 20, 0, F14, C_MUTED, "1k");
    up_text(g, 422, EQ_H - 20, 0, F14, C_MUTED, "10k");
    for (int i = 0; i < FX_BANDS; i++) {
        w.dot[i] = up_box(g, 0, 0, 18, 18, C_KEY, 9);
        lv_obj_set_clickable(w.dot[i], false);
        w.band_b[i] = up_button(v, 8 + i * 94, EQ_H + 16, 88, 44, "", &w.band_l[i], on_band, (void *)(intptr_t)i);
    }
    lv_obj_t *touch = up_box(g, 0, 0, EQ_W, EQ_H, C_FACE, 0);
    lv_obj_set_style_bg_opa(touch, LV_OPA_TRANSP, 0);
    lv_obj_set_clickable(touch, true);
    lv_obj_add_event_cb(touch, on_curve, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(touch, on_curve, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(touch, on_curve, LV_EVENT_RELEASED, NULL);
    static const int16_t elo[E_COUNT] = { 0, -12, 0 }, ehi[E_COUNT] = { 120, 12, 20 };
    for (int i = 0; i < E_COUNT; i++) {
        const int y = EQ_H + 88 + i * 56;
        up_text(v, 16, y, 0, F14, C_TEXT, en[i]);
        w.eqv[i] = up_text(v, 384, y, 80, F14, C_AMBER, "");
        lv_obj_set_style_text_align(w.eqv[i], LV_TEXT_ALIGN_RIGHT, 0);
        w.eqf[i] = up_fader(v, 200, y + 6, 176, elo[i], ehi[i], on_eq_fader, (void *)(intptr_t)i);
    }
    w.hear2 = up_button(v, 8, LOW2, 464, 48, LV_SYMBOL_PLAY "  LISTEN", &w.hear2_l, on_hear, NULL);
    up_button(v, 8, LOW1, 228, 48, "ALL FLAT", NULL, on_flat, NULL);
    w.eq[1] = up_button(v, 244, LOW1, 228, 48, "", &w.eq_l[1], on_switch, (void *)0);
    fx_values();

    w.note = up_text(w.scr, 0, 0, 440, F20, C_FACE, "");
    lv_label_set_long_mode(w.note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(w.note, LV_SIZE_CONTENT);
    lv_obj_align(w.note, LV_ALIGN_BOTTOM_MID, 0, -124);
    lv_obj_set_style_pad_bottom(w.note, 8, 0);
    lv_obj_set_style_pad_hor(w.note, 8, 0);
    lv_obj_set_style_bg_color(w.note, C_AMBER, 0);
    lv_obj_set_style_bg_opa(w.note, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(w.note, 6, 0);
    lv_obj_set_style_pad_top(w.note, 8, 0);
    lv_obj_set_style_text_align(w.note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_hidden(w.note, true);
    show(V_JOBS);
    lv_timer_create(on_timer, 250, NULL);
    return w.scr;
}

void ui_workbench_open(void)
{
    show(V_JOBS);
    ui_workbench_refresh();
}
