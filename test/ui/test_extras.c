/* Covers and lyrics between two Tape Decks, each a program of its own with real songs. The asker (deck-0002) meets the other again and
 * again; sometimes it breaks off, or a byte is changed:  test_extras DIR COVERS [SEED] */
#include "../lend.h"
#include "../host/shape.h"
#include "lib/device.h"
#include "lib/artwork.h"
#include "lib/cover.h"
#include "lib/extras.h"
#include "lib/library.h"
#include "lib/lyrics.h"
#include "net/share.h"
#include "audiofiles/media_read.h"
#include "audiofiles/flac_file.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
int sv_cover(const char *id, char *path, size_t cap) { (void)id; (void)path; (void)cap; return 0; }

#include "server/decks.h"
decks_song_t decks_song(uint32_t id, char path[DECKS_PATH]) { (void)id; (void)path; return DECKS_GONE; }
static char s_top[300], s_root[340], s_lib[360];
static const char *at(const char *rel) { static char p[4][700]; static int k; char *o = p[k++ & 3]; snprintf(o, 700, "%s/%s", s_lib, rel); return o; }
static bool there(const char *p) { struct stat st; return stat(p, &st) == 0; }
static uint8_t *file(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    uint8_t *b = malloc(4 << 20);
    *n = fread(b, 1, (4 << 20) - 1, f);
    b[*n] = 0;
    fclose(f);
    return b;
}
static void put_file(const char *p, const void *b, size_t n) { FILE *f = fopen(p, "wb"); CHECK(f && fwrite(b, 1, n, f) == n && !fclose(f)); }
static void put_text(const char *p, const char *t) { put_file(p, t, strlen(t)); }
static void song(const char *rel, const char *title, const char *album, uint32_t ms, const uint8_t *cover, size_t len)
{
    char cmd[1500];
    snprintf(cmd, sizeof cmd, "mkdir -p \"$(dirname '%s')\"", at(rel));
    CHECK(system(cmd) == 0);
    static const uint8_t z[16000];
    const rec_tags_t g = { .title = title, .artist = "Joni", .album = album, .encoder = "Another", .cover_jpeg = cover, .cover_len = len };
    flac_writer_t *w = flac_open(at(rel), &(wav_fmt_t){ .rate = 8000, .channels = 1, .bits = 16 }, &g);
    CHECK(w);
    for (size_t left = (size_t)ms * 16, k; left; left -= k) { k = left < sizeof z ? left : sizeof z; CHECK(flac_write(w, z, k) == 0); }
    CHECK(flac_close(w, &g) == 0);
}
static void begin(int who)
{
    static const char *const NAME[] = { "deck-0001", "deck-0002" };
    char p[400];
    snprintf(s_root, sizeof s_root, "%s/%d", s_top, who); mkdir(s_root, 0775);
    snprintf(s_lib, sizeof s_lib, "%s/Library", s_root); mkdir(s_lib, 0775);
    snprintf(p, sizeof p, "%s/device.txt", s_root); put_text(p, NAME[who]);
}
static void load(void) { char p[400]; snprintf(p, sizeof p, "%s/index.bin", s_root); CHECK(library_init_at(s_lib, p) == 0); extras_init(s_root); }
static const char *track(const char *rel) { static char t[SONG_ID_TEXT], f[FILE_ID_TEXT]; library_ids(at(rel), t, f); CHECK(strlen(t) == 36); return t; }
static const char *known(const char *t, const char *ext) { static char p[2][500]; static int k; char *o = p[k++ & 1]; snprintf(o, 500, "%s/Known/%.2s/%s%s", s_root, t, t, ext); return o; }

/* ---- a connection ---- */
typedef struct { int fd; long left, bend; } wire_t;
static bool get(void *arg, void *buf, size_t n) { for (uint8_t *b = buf; n;) { const ssize_t k = read(((wire_t *)arg)->fd, b, n); if (k <= 0) return false; b += k; n -= (size_t)k; } return true; }
static bool put(void *arg, const void *buf, size_t n)
{
    wire_t *w = arg;
    uint8_t *b = malloc(n);
    memcpy(b, buf, n);
    if (w->bend >= 0) { if ((size_t)w->bend < n) { b[w->bend] ^= 4; w->bend = -1; } else w->bend -= (long)n; }
    size_t m = n;
    if (w->left >= 0) { if ((size_t)w->left < n) m = (size_t)w->left; w->left -= (long)m; }
    const bool ok = (!m || write(w->fd, b, m) == (ssize_t)m) && m == n;
    free(b);
    if (!ok) shutdown(w->fd, SHUT_RDWR);
    return ok;
}
static void by_chance(void *b, size_t n) { arc4random_buf(b, n); }
static uint8_t s_key[SEAL_KEY] = "one group";

/* The other one, in a process of its own: it answers once, after doing what it is told */
typedef void (*first_t)(void);
static uint32_t s_came, s_meetings, s_sent;
static share_end_t meet(first_t first, long left, long bend)
{
    int fd[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, fd) == 0);
    /* a changed length has both waiting for the other: over after some silence, as on the network (net/group) */
    for (int i = 0; i < 2; i++) CHECK(!setsockopt(fd[i], SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){ .tv_sec = 2 }, sizeof(struct timeval)));
    fflush(NULL);
    const pid_t p = fork();
    if (!p) {
        close(fd[0]);
        begin(0); load();
        if (first) first();
        share_t *s = malloc(sizeof *s);
        bool news;
        wire_t w = { fd[1], left, bend };
        share_answer(s, &(share_io_t){ get, put, by_chance, &w, NULL, NULL, NULL }, s_key, s_root, "deck-0001", &news);
        fflush(NULL);
        _exit(0);
    }
    close(fd[1]);
    share_t *s = malloc(sizeof *s);
    share_got_t got;
    wire_t w = { fd[0], -1, -1 };
    const share_end_t e = share_ask(s, &(share_io_t){ get, put, by_chance, &w, NULL, NULL, NULL }, s_key, s_root, "deck-0002", false, &got);
    free(s);
    close(fd[0]);
    int st;
    CHECK(waitpid(p, &st, 0) == p && st == 0);
    s_came += got.extras;
    s_sent = got.extras;
    s_meetings++;
    CHECK(!got.more || e == SHARE_OK);
    return got.more ? SHARE_BROKE_OFF : e;                               /* i.e. not done yet */
}
static bool shows(const char *p, uint32_t most) { size_t n; uint8_t *b = file(p, &n); if (!b) return false; artwork_t *a = artwork_make(b, n); const bool ok = a && n <= most; artwork_free(a); free(b); return ok; }
static bool same(const char *p, const char *text) { size_t n; uint8_t *b = file(p, &n); const bool ok = b && n == strlen(text) && !memcmp(b, text, n); free(b); return ok; }

#define TIMED "[00:01.00]I have come\n[00:02.50]to the timed words\n"
#define PLAIN "Words without\nany times\n"
static uint8_t *s_big, *s_small;             /* a large cover (it gets made small) and a small one */
static size_t s_nbig, s_nsmall;

static void found_later(void)                /* as the controller does it: saved, and then told */
{
    put_file(at("Later/cover.jpg"), s_small, s_nsmall);
    extras_found(library_find(at("Later/1.flac")), false);
    put_text(at("Later/2.lrc"), TIMED);
    extras_found(library_find(at("Later/2.flac")), true);
}
static void nothing_found(void) { }

int main(int argc, char **argv)
{
    CHECK(argc >= 3);
    signal(SIGPIPE, SIG_IGN);
    snprintf(s_top, sizeof s_top, "%s", argv[1]);
    char p[600];
    snprintf(p, sizeof p, "%s/ocean.jpg", argv[2]); CHECK((s_big = file(p, &s_nbig)));
    snprintf(p, sizeof p, "%s/small_200.jpg", argv[2]); CHECK((s_small = file(p, &s_nsmall)));
    /* larger than what goes as it is: the same picture with something behind it */
    s_big = realloc(s_big, s_nbig + 60000); memset(s_big + s_nbig, 7, 60000); s_nbig += 60000;

    /* ---- what the first one has ---- */
    begin(0);
    song("In/a.flac", "In the file", "In", 9000, s_big, s_nbig);         /* cover in the file, words beside it */
    put_text(at("In/a.lrc"), TIMED);
    song("Folder/1.flac", "First", "Folder", 9100, NULL, 0);             /* cover.jpg for both */
    song("Folder/2.flac", "Second", "Folder", 9200, NULL, 0);
    put_file(at("Folder/cover.jpg"), s_small, s_nsmall);
    put_text(at("Folder/2.lrc"), PLAIN);
    song("Own/x.flac", "Its own", "Own", 9300, NULL, 0);                 /* Song.jpg */
    put_file(at("Own/x.jpg"), s_small, s_nsmall);
    song("Broken/b.flac", "Not a picture", "Broken", 9400, NULL, 0);
    put_text(at("Broken/cover.jpg"), "this is no picture");
    song("Later/1.flac", "Later 1", "Later", 9500, NULL, 0);
    song("Later/2.flac", "Later 2", "Later", 9600, NULL, 0);
    for (int i = 0; i < 130; i++) { char r[60], t[40]; snprintf(r, sizeof r, "Many/%03d.flac", i); snprintf(t, sizeof t, "Number %d", i); song(r, t, "Many", 10000 + 100 * (uint32_t)i, NULL, 0); }
    put_file(at("Many/cover.jpg"), s_small, s_nsmall);
    load();
    char in[40], one[40], two[40], own[40], broken[40], later1[40], later2[40], many[40];
    strcpy(in, track("In/a.flac")); strcpy(one, track("Folder/1.flac")); strcpy(two, track("Folder/2.flac")); strcpy(own, track("Own/x.flac"));
    strcpy(broken, track("Broken/b.flac")); strcpy(later1, track("Later/1.flac")); strcpy(later2, track("Later/2.flac")); strcpy(many, track("Many/129.flac"));

    /* ---- the second one has some of the songs, without covers; one with a cover and words of its own ---- */
    begin(1);
    song("Folder/1.flac", "First", "Folder", 9100, NULL, 0);
    song("Folder/2.flac", "Second", "Folder", 9200, NULL, 0);
    song("Mine/x.flac", "Its own", "Own", 9300, NULL, 0);
    put_file(at("Mine/x.jpg"), s_big, s_nbig);
    put_text(at("Mine/x.lrc"), "mine\n");
    song("Later/2.flac", "Later 2", "Later", 9600, NULL, 0);
    load();
    CHECK(!strcmp(track("Folder/1.flac"), one));

    /* It breaks off everywhere, and bytes are changed: whatever is there is whole. Then undisturbed until nothing is left */
    srand(argc > 3 ? (unsigned)atoi(argv[3]) : 5);
    int off = 0;
    for (int i = 0; i < 60; i++) { const long k = 16 + rand() % (i % 10 ? 9000 : 40000); if (meet(nothing_found, i & 1 ? k : -1, i & 1 ? -1 : k) != SHARE_OK) off++; }
    for (int i = 0; meet(nothing_found, -1, -1) != SHARE_OK; i++) CHECK(i < 8);

    CHECK(shows(known(in, ".jpg"), 40 * 1024) && same(known(in, ".lrc"), "[length:0:09.00]\n" TIMED));       /* made small; the length goes along */
    CHECK(shows(at("Folder/cover.jpg"), 40 * 1024) && !there(at("Folder/1.jpg")) && !there(known(one, ".jpg")));     /* the album is here: beside it, once */
    CHECK(same(at("Folder/2.lrc"), PLAIN) && !there(known(two, ".lrc")));
    CHECK(same(at("Mine/x.lrc"), "mine\n") && !there(known(own, ".jpg")) && !there(at("Mine/cover.jpg")));                /* its own stay */
    CHECK(!there(known(broken, ".jpg")) && !there(known(later1, ".jpg")) && shows(known(many, ".jpg"), 40 * 1024));
    int n = 0;
    snprintf(p, sizeof p, "find '%s/Known' -name '*.jpg' | wc -l", s_root); FILE *f = popen(p, "r"); CHECK(f && fscanf(f, "%d", &n) == 1); pclose(f);
    CHECK(n == 131 && !there(known("", ".part")));
    snprintf(p, sizeof p, "find '%s' -name '*.tmp' -o -name '.part' | grep -c . || true", s_root); f = popen(p, "r"); CHECK(f && fscanf(f, "%d", &n) == 1); pclose(f); CHECK(n == 0);

    /* nothing new: not a single question */
    CHECK(meet(nothing_found, -1, -1) == SHARE_OK && s_sent == 0);
    /* its place in the other's list is lost: it goes through all of it, and lacks nothing */
    snprintf(p, sizeof p, "%s/Known/.deck-0001.at", s_root); CHECK(remove(p) == 0);
    int rounds = 1; s_came = 0;
    while (meet(nothing_found, -1, -1) != SHARE_OK) CHECK(++rounds < 4);
    CHECK(s_came == 0);
    /* found there later: it is here after the next meeting */
    CHECK(meet(found_later, -1, -1) == SHARE_OK && s_sent == 3);
    CHECK(shows(at("Later/cover.jpg"), 40 * 1024) && shows(known(later1, ".jpg"), 40 * 1024) && same(at("Later/2.lrc"), TIMED));
    CHECK(meet(nothing_found, -1, -1) == SHARE_OK && s_sent == 0);

    /* a song that comes after its cover and words finds them; words with times only if it is as long */
    song("New/a.flac", "In the file", "In", 9000, NULL, 0);
    load(); library_scan(NULL);
    lib_track_t t;
    CHECK(library_get(library_find(at("New/a.flac")), &t) && !strcmp(track("New/a.flac"), in));
    uint8_t *img; size_t len; lyrics_t l;
    CHECK(cover_load(&t, &img, &len)); free(img);
    CHECK(lyrics_load(t.path, &l) && l.timed && l.n == 2 && l.line[0].ms == 1000); lyrics_free(&l);
    put_text(known(in, ".lrc"), "[length:0:14.00]\n" TIMED);
    CHECK(!lyrics_load(t.path, &l));

    /* a song that only another device has: what is found for it here is kept without a file, with its length, and goes on to the others */
    {
        lib_track_t *k = calloc(1, sizeof *k);
        snprintf(k->path, sizeof k->path, LIB_LENT "3f5fc00f-76c8-5b15-b434-eab50058e178"); strcpy(k->title, "Far"); strcpy(k->artist, "Away"); k->duration_ms = 61000; k->mtime = 1; k->served = true; k->format = MF_FLAC;
        lend_begin(); CHECK(lend_put(k, 1) == 1); lend_end();
        const uint32_t far = library_find(k->path); char to[LIB_BESIDE];
        CHECK(library_lent(far) && !lyrics_load(k->path, &l) && extras_keep_words(far, TIMED) && lyrics_load(k->path, &l) && l.timed); lyrics_free(&l);
        CHECK(same(known("3f5fc00f-76c8-5b15-b434-eab50058e178", ".lrc"), "[length:1:01.00]\n" TIMED));
        put_text(known("3f5fc00f-76c8-5b15-b434-eab50058e178", ".lrc"), "[length:0:14.00]\n" TIMED);          /* for another length: replaced */
        CHECK(!lyrics_load(k->path, &l) && extras_keep_words(far, TIMED) && lyrics_load(k->path, &l)); lyrics_free(&l);
        CHECK(extras_place(far, false, to) && !strcmp(to, known("3f5fc00f-76c8-5b15-b434-eab50058e178", ".jpg")));
        put_file(to, s_big, s_nbig); CHECK(library_get(far, k) && cover_load(k, &img, &len)); free(img);
        const uint32_t was = extras_own(); extras_found(far, true); CHECK(extras_own() != was);
        char d[300], mine[320]; CHECK(device_dir(s_root, d, sizeof d)); snprintf(mine, sizeof mine, "%s/extras.tsv", d); CHECK(SHAPE(mine, SHAPE_UUID "\t(words|cover)"));
        extras_want_t w = { .track = "3f5fc00f-76c8-5b15-b434-eab50058e178", .words = true, .timed = true };
        uint8_t *b = extras_give(&w, &len); CHECK(b && lyrics_stamped((char *)b)); free(b);
        CHECK(!extras_keep_words(LIB_NONE, TIMED));
        free(k);
    }

    /* ---- whose the pictures in a folder are ---- */
    {
        static const struct { const char *file, *album; } S[] = { { "Mixed/a.flac", "One" }, { "Mixed/b.flac", "Two" }, { "Mixed/b2.flac", "two" }, { "Mixed/c.flac", "" }, { "Discs/1.flac", "Live (Disc 1)" }, { "Discs/2.flac", "Live [CD2]" },
            { "Discs/3.flac", "Live - cd 3" }, { "Discs/4.flac", "" }, { "Parts/1.flac", "Volume 1" }, { "Parts/2.flac", "Volume 2" } };
        for (int i = 0; i < 10; i++) { char n[20]; snprintf(n, sizeof n, "Whose %d", i); song(S[i].file, n, S[i].album, 5000 + 100 * (uint32_t)i, NULL, 0); }
        for (int i = 0; i < 3; i++) { static const char *const D[] = { "Mixed", "Discs", "Parts" }; char r[40]; snprintf(r, sizeof r, "%s/folder.jpg", D[i]); put_file(at(r), s_small, s_nsmall); }
        /* an MP3 with Windows Media Player's number, and the cover it keeps by it */
        FILE *m = fopen(at("Mixed/wm.mp3"), "wb");
        static const uint8_t tag[] = "ID3\3\0\0\0\0\0\74TALB\0\0\0\6\0\0\0Three" "PRIV\0\0\0\42\0\0WM/WMCollectionID\0\1\2\3\4\5\6\7\10\11\12\13\14\15\16\17\20" ;
        CHECK(m && fwrite(tag, 1, 70, m) == 70);
        for (int i = 0; i < 100; i++) { uint8_t fr[417] = { 0xFF, 0xFB, 0x90, 0 }; fwrite(fr, 1, sizeof fr, m); }
        fclose(m);
        put_file(at("Mixed/AlbumArt_{04030201-0605-0807-090A-0B0C0D0E0F10}_Large.jpg"), s_big, s_nbig);
        library_scan(NULL);
        static const bool has[] = { false, false, false, false, true, true, true, true, false, false };
        for (int i = 0; i < 10; i++) {
            CHECK(library_get(library_find(at(S[i].file)), &t));
            if (cover_load(&t, &img, &len) != has[i]) { fprintf(stderr, "FAIL whose %s\n", S[i].file); exit(1); }
            free(img);
        }
        CHECK(library_get(library_find(at("Mixed/wm.mp3")), &t) && !strcmp(t.album, "Three") && cover_load(&t, &img, &len) && len == s_nbig); free(img);
        const uint32_t b1 = library_find(at("Mixed/b.flac")), b2 = library_find(at("Mixed/b2.flac")), lo = b1 < b2 ? b1 : b2, hi = b1 < b2 ? b2 : b1;
        CHECK(library_album_next(b1, 0) == lo && library_album_next(b1, lo + 1) == hi && library_album_next(b1, hi + 1) == LIB_NONE);
        put_file(at("Mixed/a.jpg"), s_small, s_nsmall);                  /* one of its own counts everywhere */
        CHECK(library_get(library_find(at("Mixed/a.flac")), &t) && cover_load(&t, &img, &len)); free(img);
    }
    /* covers that came from others before that was so go once; what was found here, and all words, stay */
    {
        char keep[500], go[500], mark[500];
        snprintf(keep, sizeof keep, "%s", known("3f5fc00f-76c8-5b15-b434-eab50058e178", ".jpg")); snprintf(go, sizeof go, "%s", known(many, ".jpg")); snprintf(mark, sizeof mark, "%s/Known/.renewed2", s_root);
        CHECK(there(mark) && there(keep) && there(go) && there(known(in, ".lrc")));
        extras_init(s_root); CHECK(there(go));                           /* once */
        extras_found(library_find(LIB_LENT "3f5fc00f-76c8-5b15-b434-eab50058e178"), false); remove(mark); extras_init(s_root);
        CHECK(there(mark) && there(keep) && !there(go) && there(known(in, ".lrc")));
        snprintf(p, sizeof p, "%s/Known/.deck-0001.at", s_root); CHECK(!there(p));
        int again = 0; while (meet(nothing_found, -1, -1) != SHARE_OK) CHECK(++again < 6);
        CHECK(there(go));
    }

    /* names from outside can't lead anywhere */
    extras_want_t bad = { .track = "../../../device.txt" };
    CHECK(!extras_give(&bad, &len));
    printf("extras: %u meetings, %d of them disturbed: ok\n", (unsigned)s_meetings, off);
    return 0;
}
