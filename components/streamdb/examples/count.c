/*
 * Counts lines, and goes on counting where it left off:    count TABLE < lines.txt
 *
 * Each line read is a row. They are sorted, in little memory however many there are, merged with the table of the last time,
 * and rows with the same text are added up. What comes out is printed, and written as the new table at the same time. That
 * one takes the old one's place only if all went well.
 *
 *     cc -std=c11 -O2 -Iinclude src/flow.c examples/count.c -o count
 */
#include <stdio.h>
#include <string.h>

#include "streamdb/flow.h"

/* rows that come from elsewhere: here a line of text each. n = 1: it was there once. at = 0: no moment is known */
static bool line(void *arg, flow_row_t *r)
{
    static char text[FLOW_TEXT];
    size_t n = 0;
    while (!n) {
        if (!fgets(text, sizeof text, arg)) return false;
        n = strcspn(text, "\n");
    }
    text[n] = 0;
    *r = (flow_row_t){ flow_key(text, n), 1, 0, (uint16_t)n, text };
    return true;
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: %s TABLE < lines\n", argv[0]); return 2; }
    char tmp[400];
    snprintf(tmp, sizeof tmp, "%s.sort", argv[1]);

    flow_t *f = flow_sort(flow_calls(line, stdin), 64 * 1024, tmp);         /* the new lines, in order */
    flow_t *old = flow_table(argv[1], NULL, 0);                              /* NULL: there is no table yet */
    if (old) f = flow_merge(old, f);
    f = flow_sum(f);                                                         /* the same text: one row, counts added */
    flow_out_t *out = flow_out(argv[1], NULL, 0);
    f = flow_tee(f, flow_put, out);                                          /* every row also goes into the new table */
    if (!f || !out) { fprintf(stderr, "no memory, or the table can't be written\n"); return 1; }

    flow_row_t r;
    while (flow_next(f, &r)) printf("%u\t%.*s\n", r.n, (int)r.len, r.text);  /* drawing the rows is what makes them flow */
    const bool ok = flow_ok(f);                                              /* false: the old table was damaged, or the card full */
    flow_free(f);                                                            /* closes the old table before the new one replaces it */
    if (!flow_done(out, ok)) { fprintf(stderr, "the table stays as it was\n"); return 1; }
    return 0;
}
