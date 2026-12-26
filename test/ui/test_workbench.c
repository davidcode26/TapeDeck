/* The workbench: its jobs, converting, duplicates, effects and the equalizer. */
#include "pages.h"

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

static void effects(void)
{
    tap_text("EFFECTS"); run(400); shot("work_songs");
    tap_text("Analog Hearts"); run(300); shot("work_effects");
    OK(!s_fx_on);
    s_last = -1;
    tap(MID(118), 440); run(300); OK(s_fx_on && posted(TD_EVT_UI_FX));    /* LISTEN */
    shot("work_hearing"); OK(sees("EFFECTS ON"));
    tap_text("SAVE AS A NEW SONG"); run(300);
    OK(s_njobs == 1 && s_jobs[0].kind == JOB_EFFECTS && strstr(s_jobs[0].src, "Analog Hearts"));

    /* the equalizer: the point goes where the finger takes it */
    tap_text("ADJUST"); run(400); shot("eq_flat");
    OK(s_fx_on && !s_fx.eq);
    tap(MID(402), 276); run(300); OK(!s_fx.eq);                           /* picks a band, and changes nothing */
    down(MID(400), 152); drag(MID(520), 90, 400); run(100); up(); run(200); shot("eq_dragged");
    OK(s_fx.eq && s_fx.band[2].gain == 10 && s_fx.band[2].hz > 1700 && s_fx.band[2].hz < 2000);
    tap(MID(84), 276); down(MID(136), 357); drag(MID(200), 357, 400); run(100); up(); run(200);         /* the first one's frequency */
    OK(s_fx.band[0].hz > 700);
    tap(MID(240), 276); down(MID(400), 357); drag(MID(340), 357, 400); run(100); up(); run(200);        /* the second's gain */
    OK(s_fx.band[1].gain < 0);
    tap(MID(720), 276); down(MID(672), 357); drag(MID(760), 357, 400); run(100); up(); run(200);        /* the last one's width */
    OK(s_fx.band[4].width == 14);
    shot("eq_all");
    tap(MID(712), 440); run(200); OK(!s_fx.eq);
    tap(MID(712), 440); run(200); OK(s_fx.eq);
    tap_text("BACK"); run(300); shot("work_effects_eq"); OK(s_fx_on);
    tap_text("ADJUST"); run(300);
    tap_text("ALL FLAT"); run(200); OK(!s_fx.band[2].gain && s_fx.band[0].hz == 100);
    tap_text("BACK"); run(300);
    s_njobs = 0;
    tap(MID(270), 440); run(300); OK(s_njobs == 1 && s_jobs[0].kind == JOB_SPEECH); shot("work_speech");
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
    effects();
    return done("workbench");
}
