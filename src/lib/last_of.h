#pragma once
#include <stdio.h>
/* The last character of a file, EOF if there is none; the file then stands at its end. To see whether a power cut has torn off its last line.
 * Never fseek(f, -1, SEEK_END) without knowing that there is something: in an empty file that may be written, FatFs goes to where -1 is as a
 * number without a sign, and makes the file as large as that, or as the card has room for (4 GB on a board, January 2027) */
static inline int last_of(FILE *f)
{
    int c = EOF;
    if (fseek(f, 0, SEEK_END) == 0 && ftell(f) > 0 && fseek(f, -1, SEEK_END) == 0) {
        c = fgetc(f);
        fseek(f, 0, SEEK_END);
    }
    return c;
}
