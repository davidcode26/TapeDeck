/* The workbench: its jobs, converting, duplicates, effects and the equalizer. */
#include "pages.h"
#include "ui/ui_width.h"

/* the equalizer's page (ui_workbench.c) */
#define PIC   (UI_UP_H - 440)
#define MIDDLE (56 + PIC / 2)                            /* 0 dB */
#define BAND(i) tap(52 + (i) * 94, 48 + PIC + 38)
#define FADER(i) (48 + PIC + 97 + (i) * 56)

extern uint32_t s_printed, s_toprint;
static void jobs(void)
{
    static const struct { const char *file; job_kind_t kind; job_state_t state; } k[] = {
        { "Tape 12 - Rain on the roof.wav", JOB_CONVERT, JOB_DONE }, { "Interview.wav", JOB_CONVERT, JOB_RUNNING }, { "Choir.wav", JOB_CONVERT, JOB_WAITING },
        { "Song.opus", JOB_EFFECTS, JOB_WAITING }, { "Broken.wav", JOB_CONVERT, JOB_FAILED } };
    ui_show_workbench(); run(500); OK(!sees("Audio prints"));
    s_printed = 320; s_toprint = 1085; run(1200); OK(sees("Audio prints: 320 of 1085")); shot("work_empty");      /* by itself */
    for (int i = 0; i < 5; i++) {
        job_t j = { .kind = k[i].kind, .state = k[i].state, .kbps = 160, .delete_source = i < 2, .source_deleted = i == 0, .permille = i == 1 ? 420 : 0, .error = RN_ERR_READ, .fx = FX_DEFAULTS };
        snprintf(j.src, sizeof j.src, TD_LIB_DIR "/%s", k[i].file);
        jobs_add(&j);
    }
    ui_workbench_changed(); run(300); shot("work_jobs");
    OK(sees("Interview") && sees("RETRY"));
    s_printed = 1085; run(1200); OK(sees("Audio prints of all 1085 songs"));
}

/* WAV recordings, ticked */
static void convert(void)
{
    s_njobs = 0;
    tap_text("CONVERT"); run(400); shot("work_convert");
    tap_text("BACK"); run(200);
}

static void duplicates(void)
{
    tap_text("DUPLICATES"); run(400); shot("work_doubles");
    OK(sees("Slow Rewind"));
    tap_text("DELETE "); OK(!s_njobs && sees("REALLY DELETE")); shot("work_doubles_sure");
    tap_text("REALLY DELETE"); run(300);
    OK(s_njobs > 0);
    for (uint32_t i = 0; i < s_njobs; i++) OK(s_jobs[i].kind == JOB_DOUBLE && strcmp(s_jobs[i].src, s_jobs[i].dst) && library_find(s_jobs[i].src) != LIB_NONE && library_find(s_jobs[i].dst) != LIB_NONE);
    ui_show_workbench(); run(400);
    s_njobs = 0;
}

/* The song that plays is on another device: that is said at once, and only songs with a file here can be worked on */
static void elsewhere(void)
{
    static const lib_track_t far = { .path = LIB_LENT "3f5fc00f-76c8-5b15-b434-eab50058e178", .title = "Aardvark", .artist = "Somebody Else", .album = "Far", .duration_ms = 200000, .served = true, .mtime = 1, .format = MF_WAV };
    static const lib_track_t served = { .path = LIB_SERVED "7/42", .title = "Abacus", .artist = "The House Server", .album = "Shelf", .duration_ms = 200000, .served = true, .mtime = 77, .format = MF_WAV };
    library_lend_begin(); OK(library_serve(&far, 1) == 1); library_lend_end();
    library_serve_begin(); OK(library_serve(&served, 1) == 1); library_serve_end(); ui_library_changed(); run(200);
    s_njobs = 0;
    tap_text("CONVERT"); run(400); OK(!sees("Aardvark") && !sees("Abacus")); tap_text("BACK"); run(200);
    s_current = library_find(served.path); OK(s_current != LIB_NONE);
    tap_text("EFFECTS"); run(400); OK(sees("PICK A SONG") && sees("Abacus is on the music server")); tap_text("BACK"); run(200);
    s_current = library_find(far.path); OK(s_current != LIB_NONE);
    tap_text("EFFECTS"); run(400); shot("work_elsewhere");
    OK(sees("PICK A SONG") && sees("Aardvark is on another device") && sees("Pick a song that is on this device") && !sees("Somebody Else") && !sees("The House Server") && !sees("SPEECH FILTER"));
    tap_text("Analog Hearts"); run(300); OK(sees("SPEECH FILTER") && !sees("Aardvark"));
    tap_text("SPEECH FILTER"); run(300); OK(s_njobs == 1 && s_jobs[0].kind == JOB_SPEECH && strstr(s_jobs[0].src, "Analog Hearts"));
    /* picked by hand, nothing is said */
    tap_text("ANOTHER SONG"); run(300); OK(!sees("is on another")); tap_text("Analog Hearts"); run(300);
    tap_text("BACK"); run(200); s_njobs = 0; s_current = LIB_NONE;
    library_lend_begin(); library_lend_end(); library_unserve(); ui_library_changed(); run(200);
}

static void effects(void)
{
    tap_text("EFFECTS"); run(400); tap_text("ANOTHER SONG"); run(400); shot("work_songs");
    tap_text("Analog Hearts"); run(300); shot("work_effects");
    OK(!s_fx_on);
    s_last = -1;
    tap_text("LISTEN"); run(300); OK(s_fx_on && posted(TD_EVT_UI_FX));    /* LISTEN */
    shot("work_hearing"); OK(sees("EFFECTS ON"));
    tap_text("SAVE AS A NEW SONG"); run(300);
    OK(s_njobs == 1 && s_jobs[0].kind == JOB_EFFECTS && strstr(s_jobs[0].src, "Analog Hearts"));

    /* the equalizer: the point goes where the finger takes it */
    tap_text("ADJUST"); run(400); shot("eq_flat");
    OK(s_fx_on && !s_fx.eq);
    BAND(2); run(300); OK(!s_fx.eq);                           /* picks a band, and changes nothing */
    down(270, MIDDLE); drag(311, MIDDLE - 10 * (PIC / 2 - 3) / 15, 400); run(100); up(); run(200); shot("eq_dragged");
    OK(s_fx.eq && s_fx.band[2].gain == 10 && s_fx.band[2].hz > 1700 && s_fx.band[2].hz < 2000);
    BAND(0); down(241, FADER(0)); drag(300, FADER(0), 400); run(100); up(); run(200);         /* the first one's frequency */
    OK(s_fx.band[0].hz > 700);
    BAND(1); down(288, FADER(1)); drag(245, FADER(1), 400); run(100); up(); run(200);        /* the second's gain */
    OK(s_fx.band[1].gain < 0);
    BAND(4); down(294, FADER(2)); drag(366, FADER(2), 400); run(100); up(); run(200);        /* the last one's width */
    OK(s_fx.band[4].width == 14);
    shot("eq_all");
    tap_text("EQUALIZER ON"); run(200); OK(!s_fx.eq);
    tap_text("EQUALIZER OFF"); run(200); OK(s_fx.eq);
    tap_text("BACK"); run(300); shot("work_effects_eq"); OK(s_fx_on);
    tap_text("ADJUST"); run(300);
    tap_text("ALL FLAT"); run(200); OK(!s_fx.band[2].gain && s_fx.band[0].hz == 100);
    tap_text("BACK"); run(300);
    s_njobs = 0;
    tap_text("SPEECH FILTER"); run(300); OK(s_njobs == 1 && s_jobs[0].kind == JOB_SPEECH); shot("work_speech");
#ifdef TD_VOCALS
    s_njobs = 0;
    tap_text("KARAOKE"); run(300); OK(s_njobs == 1 && s_jobs[0].kind == JOB_VOCALS && strstr(s_jobs[0].src, "Analog Hearts")); shot("work_karaoke");
#endif

    ui_show_deck(); run(400); OK(!s_fx_on);                          /* not heard once one has left */
    ui_show_workbench(); run(500);
    s_last = -1;
    tap_text("BACK"); OK(posted(TD_EVT_UI_DECK));
}

int main(void)
{
    start();
    put("Juniper Heights/Radio", "Paper Lanterns", "Juniper Heights", "Kitchen Radio", "Folk", 214, false, NULL);
    put("Juniper Heights/Radio", "Paper Lanterns", "Juniper Heights", "Kitchen Radio", "Folk", 97, true, NULL);
    put("Juniper Heights/Radio", "Slow Rewind", "Juniper Heights", "Kitchen Radio", "Folk", 187, false, NULL);
    put("Juniper Heights/Radio", "Slow Rewind", "Juniper Heights", "Kitchen Radio", "Folk", 188, false, NULL);
    ui_library_changed();
    jobs();
    convert();
    duplicates();
    elsewhere();
    effects();
    return done("workbench");
}
