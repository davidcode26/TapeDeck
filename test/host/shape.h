#pragma once
/* The files in Sync/ go from device to device byte by byte, so what a line of them looks like is part of the protocol, as protocol_v1.txt is
 * (docs/SYNC.md, "The protocol is fixed"). If one of these fails, don't change it: older devices read those files. Every line has to be like one of the
 * shapes, each a regular expression for a whole line. False, and says which one: a line that isn't, or there is no line */
#include <regex.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define SHAPE_DAY    "[0-9]{4}-[0-9]{2}-[0-9]{2}\t[0-9]{2}:[0-9]{2}:[0-9]{2}"
#define SHAPE_UUID   "[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"
#define SHAPE_ID     "[0-9a-f]{16}"
#define SHAPE_TEXT   "[^\t]*"

static inline bool shape_is(const char *path, const char *const *shapes)
{
    static char line[8192];
    FILE *f = fopen(path, "rb");
    int n = 0;
    bool good = f != NULL;
    while (good && fgets(line, sizeof line, f)) {
        bool like = false;
        line[strcspn(line, "\n")] = 0;
        for (const char *const *s = shapes; !like && *s; s++) {
            char whole[1200];
            regex_t r;
            snprintf(whole, sizeof whole, "^(%s)$", *s);
            if (regcomp(&r, whole, REG_EXTENDED | REG_NOSUB)) { printf("no shape: %s\n", *s); break; }
            like = !regexec(&r, line, 0, NULL, 0);
            regfree(&r);
        }
        if (!like) { printf("%s: a line isn't as other devices know it:\n%s\n", path, line); good = false; }
        n++;
    }
    if (f) fclose(f);
    return good && n;
}
#define SHAPE(path, ...) shape_is(path, (const char *const[]){ __VA_ARGS__, NULL })
