#pragma once
/*
 * Who a track's title names: "Song (feat. A)", "Song (B Remix)", "Song (C's Late Night Mix)", "Song (D vs E Dub)". What only says which version it is,
 * "(Extended Club Mix)", "(Live)", names nobody. A guess where a mix has a name of its own, "(Summer Mix)". And whose song it is, where a compilation's
 * files have that in the title: "E _ Song"; "E - Song", "E / Song" and "Song - E" if E is known here. Portable C.
 */
#include "lib/joint.h"

#include <stddef.h>

#define CREDIT 200
/* Those named, the way the library spells them if it has them; returns how many. j: who is in the library */
int  credits_of(const joint_t *j, const char *title, char out[][CREDIT], int most);
/* Is this one named there? 0: no. 1: perhaps, it doesn't say that it is a mix: "(B Paper Express)". 2: yes */
int  credits_name(const char *title, const char *name);
#define CREDIT_WHOLE 4                                       /* with sure: it is only one of just this name, not one that it begins with */
/* The same for many titles and names: whoever a title may name, as text_plain has them and without The; sure: as above. A name in that form, false
 * if it is nobody's; and whether one of those is this name */
void credits_each(const char *title, void (*on)(void *arg, const char *known, int sure), void *arg);
bool credits_known(const char *name, char v[CREDIT]);
bool credits_begins(const char *known, const char *v, size_t n);
/* Another track of the album begins as this name does, with two words or more: "Lamp 69 Future" and "(Lamp 69 Paper Express)". Makes it "Lamp 69" */
void credits_shorten(char name[CREDIT], const char *other);
