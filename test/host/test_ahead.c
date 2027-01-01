/* play/ahead: what comes from the file that is read ahead is what is in the file, wherever a reader jumps, on a card that takes its time */
#include "play/ahead.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { printf("CHECK failed: %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static uint8_t of(uint64_t i) { return (uint8_t)((i * 2654435761u) >> 13 ^ i); }

_Atomic int slow_us;                                     /* each read of the card: __wrap of pread below */
ssize_t slow_pread(int fd, void *b, size_t n, off_t at) { if (slow_us) usleep((useconds_t)slow_us); return pread(fd, b, n, at); }

static void *reads(void *arg)
{
    const char *path = arg;
    unsigned seed = (unsigned)(uintptr_t)&path;
    for (int round = 0; round < 3; round++) {
        bf_t *f = ahead_open(path);
        CHECK(f);
        const uint64_t size = bf_size(f);
        static _Thread_local uint8_t b[70000];
        uint64_t at = 0;
        for (int i = 0; i < 1500; i++) {
            const int r = rand_r(&seed) % 40;
            if (r == 0) at = (uint64_t)rand_r(&seed) % (size + 5000);
            else if (r == 1) at = at > 9000 ? at - (uint64_t)rand_r(&seed) % 9000 : 0;
            else if (r == 2) at = size > 128 ? size - 128 : 0;
            else if (r == 3) at = 0;
            const size_t n = (size_t)rand_r(&seed) % (r < 30 ? 900 : sizeof b);
            bf_seek(f, at);
            const size_t got = bf_read(f, b, n);
            CHECK(got == (at >= size ? 0 : size - at < n ? size - at : n));
            for (size_t k = 0; k < got; k++) CHECK(b[k] == of(at + k));
            CHECK(bf_tell(f) == at + got);
            at += got;
        }
        CHECK(!bf_far(f));
        bf_close(f);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2 && !chdir(argv[1]));
    const char *paths[] = { "a.mp3", "b.mp3", "c.mp3", "empty.mp3" };
    const size_t sizes[] = { 1500000, 262144, 4097, 0 };
    for (int i = 0; i < 4; i++) { FILE *f = fopen(paths[i], "wb"); CHECK(f); for (size_t k = 0; k < sizes[i]; k++) putc(of(k), f); fclose(f); }
    CHECK(!ahead_open("none.mp3"));
    pthread_t t[4];
    for (int i = 0; i < 4; i++) CHECK(!pthread_create(&t[i], NULL, reads, (void *)paths[i]));
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    /* played: after the beginning, a card that says nothing for a second isn't heard */
    bf_t *f = ahead_open("a.mp3");
    uint8_t b[400];
    CHECK(f && bf_read(f, b, sizeof b) == sizeof b);
    usleep(300000);
    slow_us = 1000000;
    double most = 0;
    for (int i = 0; i < 300; i++) { const double at = now(); CHECK(bf_read(f, b, sizeof b) == sizeof b); if (now() - at > most) most = now() - at; }
    printf("120 KB with a card that says nothing: the longest wait %.0f ms\n", most * 1000);
    CHECK(most < 0.2);
    slow_us = 0;
    bf_close(f);
    printf("ahead: OK\n");
    return 0;
}
