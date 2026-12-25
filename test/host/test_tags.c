/* audiofiles/tag_edit.c: names and places in files that are finished, for all five formats. The sound and every other tag stay, whatever
 * is typed; and the power may fail at any byte of the journal or of the file.   test_tags OUT_DIR AUS_FILE COVER_JPEG [4GB.wav] */
#include "../../components/audiofiles/src/tag_edit.c"                    /* its insides are cut off half way below */
#include "lib/labels.h"
#include "audiofiles/m4a_writer.h"
#include "audiofiles/mp3_writer.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

typedef struct { uint8_t *p; size_t n; } blob_t;
static blob_t slurp(const char *p)
{
    FILE *f = fopen(p, "rb"); CHECK(f);
    fseek(f, 0, SEEK_END); blob_t b = { .n = (size_t)ftell(f) }; rewind(f);
    b.p = malloc(b.n + 1); CHECK(fread(b.p, 1, b.n, f) == b.n); fclose(f);
    return b;
}
static void spill(const char *p, const uint8_t *b, size_t n) { FILE *f = fopen(p, "wb"); CHECK(f && fwrite(b, 1, n, f) == n && fclose(f) == 0); }

/* a sum over everything that is heard */
static uint64_t sound(const char *path)
{
    static uint8_t b[1 << 18];
    media_info_t mi; size_t len; uint32_t smp, n = 0; int rc;
    media_reader_t *r = mr_open(path, &mi); CHECK(r);
    uint64_t h = FNV64_INIT;
    while ((rc = mr_read(r, b, sizeof b, &len, &smp)) == 1) { h = fnv1a64(h, b, len); n += smp; }
    CHECK(rc == 0 && n);
    mr_close(r);
    return fnv1a64(h, &n, sizeof n);
}

static uint64_t cover_sum(const char *path) { uint8_t *b; size_t n; if (media_cover(path, &b, &n)) return 0; uint64_t h = fnv1a64(FNV64_INIT, b, n); free(b); return h; }

/* everything but title and place is as in `was` */
static void look(const char *path, const media_info_t *was, uint64_t snd, uint64_t cov, const char *title, const char *place)
{
    media_info_t m;
    CHECK(media_probe(path, &m) == 0);
    CHECK(!strcmp(m.title, title) && !strcmp(m.place, place));
    CHECK(m.ours && !strcmp(m.artist, was->artist) && !strcmp(m.album, was->album) && !strcmp(m.genre, was->genre) && !strcmp(m.source, was->source) && m.from == FROM_BLUETOOTH);
    CHECK(m.track_no == was->track_no && m.duration_ms == was->duration_ms && m.channels == was->channels && m.has_cover == was->has_cover && m.partial == was->partial);
    CHECK(sound(path) == snd && cover_sum(path) == cov);
}

static void one(const char *path, const char *j)
{
    media_info_t was;
    CHECK(media_probe(path, &was) == 0 && was.ours);
    const uint64_t snd = sound(path), cov = cover_sum(path);

    /* put in, changed, taken away, and as long as they get */
    char lt[TE_NAME], lp[TE_PLACE];
    memset(lt, 'n', sizeof lt); lt[sizeof lt - 1] = 0; memset(lp, 'p', sizeof lp); lp[sizeof lp - 1] = 0;
    CHECK(tag_edit(path, j, "Rehearsal", "Kitchen") == TE_OK); look(path, &was, snd, cov, "Rehearsal", "Kitchen");
    CHECK(tag_edit(path, j, "Caf\xC3\xA9", "") == TE_OK);        look(path, &was, snd, cov, "Caf\xC3\xA9", "");
    CHECK(tag_edit(path, j, lt, lp) == TE_OK);                   look(path, &was, snd, cov, lt, lp);
    CHECK(tag_edit(path, j, "x", "y") == TE_OK);                 look(path, &was, snd, cov, "x", "y");
    CHECK(tag_edit(path, j, "", "y") == TE_NOT_OURS);            look(path, &was, snd, cov, "x", "y");
    for (int i = 0; i < 300; i++) {
        char t[TE_NAME], p[TE_PLACE]; int a = 1 + rand() % (TE_NAME - 1), b = rand() % TE_PLACE;
        for (int k = 0; k < a; k++) t[k] = (char)('a' + rand() % 26);
        for (int k = 0; k < b; k++) p[k] = (char)('A' + rand() % 26);
        t[a] = p[b] = 0;
        CHECK(tag_edit(path, j, t, p) == TE_OK);
        media_info_t m; CHECK(media_probe(path, &m) == 0 && !strcmp(m.title, t) && !strcmp(m.place, p));
    }
    CHECK(tag_edit(path, j, "x", "y") == TE_OK); look(path, &was, snd, cov, "x", "y");
    CHECK(!exists(j));
    /* a radio recording keeps the address of its station through all that */
    if (was.fmt == MF_MP3 || was.fmt == MF_M4A) {
        blob_t b = slurp(path); static const char url[] = "https://kexp.streamguys1.com/kexp160.aac?a=b"; bool there = false;
        for (size_t i = 0; i + sizeof url - 1 <= b.n && !there; i++) there = !memcmp(b.p + i, url, sizeof url - 1);
        CHECK(there); free(b.p);
    }

    /* the power fails. In the journal: nothing has happened to the file. In the file: it is finished at the next start. */
    int cuts = 0;
    for (int dir = 0; dir < 2; dir++) {                      /* longer, then shorter */
        const char *t = dir ? "Short" : lt, *p = dir ? "" : lp;
        CHECK(tag_edit(path, j, dir ? lt : "x", dir ? lp : "y") == TE_OK);
        blob_t old = slurp(path);
        bf_t *f = bf_open(path, BF_UPDATE); CHECK(f);
        plan_t pl = { .size = old.n };
        CHECK((was.fmt == MF_OPUS ? plan_opus(f, &pl, t, p) : was.fmt == MF_FLAC ? plan_flac(f, &pl, t, p) : was.fmt == MF_M4A ? plan_m4a(f, &pl, t, p) : was.fmt == MF_MP3 ? plan_mp3(f, &pl, t, p) : plan_wav(f, &pl, t, p)) == TE_OK);
        CHECK(journal_write(j, path, &pl) && bf_close(f) == 0);
        blob_t jr = slurp(j);
        tag_edit_resume(j); CHECK(!exists(j)); look(path, &was, snd, cov, t, p);
        blob_t new = slurp(path); CHECK(new.n == pl.size);
        const size_t js = jr.n > 4000 ? jr.n / 211 : 13;
        for (size_t k = 0; k < jr.n; k = k + js < jr.n || k == jr.n - 1 ? k + js : jr.n - 1) {
            spill(path, old.p, old.n); spill(j, jr.p, k);
            tag_edit_resume(j);
            blob_t is = slurp(path); CHECK(!exists(j) && is.n == old.n && !memcmp(is.p, old.p, old.n)); free(is.p); cuts++;
        }
        { uint8_t *bad = malloc(jr.n); memcpy(bad, jr.p, jr.n); bad[jr.n / 2] ^= 4; spill(path, old.p, old.n); spill(j, bad, jr.n); free(bad); tag_edit_resume(j); blob_t is = slurp(path); CHECK(is.n == old.n && !memcmp(is.p, old.p, old.n)); free(is.p); }
        size_t total = 0; for (int i = 0; i < pl.n; i++) total += pl.w[i].len;
        const size_t fs = total > 4000 ? total / 211 : 13;
        for (size_t k = 0; k <= total + fs; k += fs) {       /* k bytes made it, perhaps without the shortening */
            spill(path, old.p, old.n);
            f = bf_open(path, BF_UPDATE); size_t left = k;
            for (int i = 0; i < pl.n && left; i++) { size_t n = left < pl.w[i].len ? left : pl.w[i].len; CHECK(bf_seek(f, pl.w[i].at) == 0 && bf_write(f, pl.w[i].p, n) == n); left -= n; }
            CHECK(bf_close(f) == 0);
            spill(j, jr.p, jr.n); tag_edit_resume(j);
            blob_t is = slurp(path); CHECK(!exists(j) && is.n == new.n && !memcmp(is.p, new.p, new.n)); free(is.p); cuts++;
        }
        /* a recording that has gone since: the journal goes too */
        remove(path); spill(j, jr.p, jr.n); tag_edit_resume(j); CHECK(!exists(j) && !exists(path));
        spill(path, new.p, new.n);
        plan_free(&pl); free(old.p); free(new.p); free(jr.p);
    }
    printf("%s: %d power cuts\n", strrchr(path, '/') + 1, cuts);
}

static void labels(const char *dir)
{
    char p[500]; label_t l[LABEL_PICKS];
    snprintf(p, sizeof p, "%s/labels.txt", dir); remove(p);
    labels_init(p);
    CHECK(labels_list(LABEL_NAME, l) == 6 && !strcmp(l[0].text, "Rehearsal") && labels_list(LABEL_PLACE, l) == 3);
    labels_used(LABEL_NAME, "Choir"); labels_used(LABEL_NAME, "lecture"); labels_used(LABEL_NAME, ""); labels_used(LABEL_PLACE, "St. Mary's");
    labels_init(p);                                          /* the next start */
    CHECK(labels_list(LABEL_NAME, l) == 7 && !strcmp(l[0].text, "lecture") && !strcmp(l[1].text, "Choir") && !strcmp(l[2].text, "Rehearsal"));
    CHECK(labels_list(LABEL_PLACE, l) == 4 && !strcmp(l[0].text, "St. Mary's"));
    for (int i = 0; i < 20; i++) { char t[20]; snprintf(t, sizeof t, "No %d", i); labels_used(LABEL_NAME, t); }
    CHECK(labels_list(LABEL_NAME, l) == LABEL_PICKS && !strcmp(l[0].text, "No 19") && !strcmp(l[7].text, "No 12"));
    spill(p, (const uint8_t *)"rubbish\nname \nname One\r\nname One\nplace\n", 40);
    labels_init(p); CHECK(labels_list(LABEL_NAME, l) == 7 && !strcmp(l[0].text, "One"));
}

int main(int argc, char **argv)
{
    CHECK(argc >= 4);
    char p[500], j[500];
    snprintf(j, sizeof j, "%s/label.bin", argv[1]);
    blob_t aus = slurp(argv[2]), cov = slurp(argv[3]);
    static int16_t pcm[48000 * 2];
    for (int i = 0; i < 96000; i++) pcm[i] = (int16_t)(rand() % 2000 - 1000);
    const wav_fmt_t cd = { 48000, 2, 16, false };
    for (int c = 0; c < 2; c++) {                            /* without and with a cover */
        const rec_tags_t g = { .title = "2026-12-22 19.30.05", .artist = "Microphones", .album = "Tape 07", .genre = "Field Recording", .source = "Zoom H4n", .from = "bluetooth", .url = "https://kexp.streamguys1.com/kexp160.aac?a=b", .encoder = "Tape Deck 0.1",
                               .recorded = "2026-12-22T19:30:05", .track_no = 4, .partial = c, .cover_jpeg = c ? cov.p : NULL, .cover_len = c ? cov.n : 0 };
        snprintf(p, sizeof p, "%s/n%d.opus", argv[1], c);
        oo_writer_t *o = oo_open(p, 2, 48000, 312, &g, 0); CHECK(o);
        for (int i = 0; i < 500; i++) { uint8_t k[90]; for (int b = 0; b < 90; b++) k[b] = (uint8_t)rand(); k[0] = 0xfc; CHECK(oo_write_packet(o, k, sizeof k, 960) == 0); }
        CHECK(oo_close(o, &g, 499 * 960, NULL) == 0); one(p, j);
        snprintf(p, sizeof p, "%s/n%d.flac", argv[1], c);
        flac_writer_t *fl = flac_open(p, &cd, c ? &g : NULL); CHECK(fl && flac_write(fl, pcm, sizeof pcm) == 0 && flac_close(fl, &g) == 0); one(p, j);
        snprintf(p, sizeof p, "%s/n%d.wav", argv[1], c);
        wav_writer_t *w = wav_open(p, &cd); CHECK(w && wav_write(w, pcm, sizeof pcm - 4u * (unsigned)c) == 0 && wav_close(w, &g) == 0); one(p, j);
        if (!c) {
            snprintf(p, sizeof p, "%s/n0.mp3", argv[1]);
            mp3_writer_t *mw = mp3w_open(p); CHECK(mw);
            static uint8_t fr[418] = { 0xFF, 0xFB, 0x90, 0x64 };       /* 128 kbit/s, 44.1 kHz */
            for (int i = 0; i < 300; i++) { for (int b = 4; b < 417; b++) fr[b] = (uint8_t)(rand() % 200); CHECK(mp3w_frame(mw, fr, 417) == 0); }
            CHECK(mp3w_close(mw, &g) == 0); one(p, j);
        }
        snprintf(p, sizeof p, "%s/n%d.m4a", argv[1], c);
        uint8_t asc[2]; m4a_aac_lc_asc(44100, 2, asc);
        m4a_writer_t *m = m4a_open(p, 44100, 2, asc, 2); CHECK(m);
        for (size_t at = 0; at + 2 <= aus.n;) { uint16_t l = (uint16_t)(aus.p[at] | aus.p[at + 1] << 8); CHECK(m4a_write_au(m, aus.p + at + 2, l) == 0); at += 2u + l; }
        CHECK(m4a_close(m, &g) == 0); one(p, j);
    }

    /* not from this deck, or nothing at all: hands off, to the byte */
    { const rec_tags_t g = { .title = "a", .artist = "b", .encoder = "Another Recorder" };
      snprintf(p, sizeof p, "%s/other.wav", argv[1]); wav_writer_t *w = wav_open(p, &cd); CHECK(w && wav_write(w, pcm, 4000) == 0 && wav_close(w, &g) == 0);
      blob_t a = slurp(p); CHECK(tag_edit(p, j, "x", "y") == TE_NOT_OURS); blob_t b = slurp(p); CHECK(a.n == b.n && !memcmp(a.p, b.p, a.n)); free(a.p); free(b.p);
      snprintf(p, sizeof p, "%s/none.opus", argv[1]); CHECK(tag_edit(p, j, "x", "y") == TE_NOT_OURS); }

    /* damaged in any way: no crash, and the sound of what is still readable stays */
    static const char *const ends[] = { "opus", "flac", "wav", "m4a" };
    for (int e = 0; e < 4; e++) {
        snprintf(p, sizeof p, "%s/n0.%s", argv[1], ends[e]); blob_t a = slurp(p);
        snprintf(p, sizeof p, "%s/dmg.%s", argv[1], ends[e]);
        for (int i = 0; i < 400; i++) {
            size_t n = i % 3 ? a.n : (size_t)rand() % a.n; uint8_t *b = malloc(a.n); memcpy(b, a.p, a.n);
            for (int k = 0; k < 1 + i % 5; k++) { size_t at = (size_t)rand() % (i % 2 ? 1500 : 6000); b[i % 4 < 2 ? at : a.n - 1 - at] = (uint8_t)rand(); }
            spill(p, b, n); free(b); tag_edit(p, j, "Damaged", "Somewhere"); remove(j);
        }
        free(a.p);
    }

    if (argc > 4) {                                          /* over 4 GB: the size is in another place */
        bf_t *f = bf_open(argv[4], BF_READ); wav_info_t a, b; CHECK(f && wav_parse(f, &a) == 0); const uint64_t size = bf_size(f); bf_close(f);
        CHECK(size > 0xFFFFFFFFu && tag_edit(argv[4], j, "A very long evening", "Festival") == TE_OK);
        f = bf_open(argv[4], BF_READ); CHECK(f && wav_parse(f, &b) == 0 && a.frames == b.frames); uint8_t h[28]; bf_seek(f, 0); bf_read(f, h, 28);
        CHECK(!memcmp(h, "RF64", 4) && (rl(h + 20) | (uint64_t)rl(h + 24) << 32) == bf_size(f) - 8); bf_close(f);
        media_info_t m; CHECK(media_probe(argv[4], &m) == 0 && !strcmp(m.title, "A very long evening") && !strcmp(m.place, "Festival"));
        puts("over 4 GB: OK");
    }
    labels(argv[1]);
    free(aus.p); free(cov.p);
    puts("test_tags OK");
    return 0;
}
