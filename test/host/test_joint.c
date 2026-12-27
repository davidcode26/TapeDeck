/* One artist line, several artists: what is always parted, what only if somebody is known, and what stays one */
#include "lib/credits.h"
#include "lib/joint.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const struct { const char *line; uint32_t songs; const char *are; } T[] = {
    { "Ada Quill", 12, "Ada Quill" }, { "Marlow", 9, "Marlow" }, { "The Paper Lanterns", 5, "The Paper Lanterns" }, { "Q.R.S", 3, "Q.R.S" }, { "Volt Garden", 4, "Volt Garden" },
    { "Ada Quill feat. Nobody Known", 1, "Ada Quill|Nobody Known" }, { "Ada Quill (ft. Marlow)", 1, "Ada Quill|Marlow" }, { "QRS VS Ferrodyne", 1, "Q.R.S|Ferrodyne" },
    { "Ada Quill & Someone Else", 1, "Ada Quill|Someone Else" }, { "Volt Garden, Marlow and Paper Lanterns", 1, "Volt Garden|Marlow|The Paper Lanterns" }, { "ada quill; volt garden", 1, "Ada Quill|Volt Garden" },
    { "Finch & Thrush", 8, "Finch & Thrush" }, { "Derek & The Dominos", 3, "Derek & The Dominos" }, { "Earth, Wind & Fire", 6, "Earth, Wind & Fire" }, { "AC/DC", 7, "AC/DC" },
    { "Ada Quill & Friends", 1, "Ada Quill" }, { "Craft Fair", 2, "Craft Fair" }, { "Left Vsevolod", 1, "Left Vsevolod" }, { "", 2, "" }, { "!!!", 3, "!!!" }, { "Halogen (Coast & Co)", 1, "Halogen (Coast & Co)" },
    { "\xe5\xa4\xa9\xe6\xb0\x97", 2, "\xe5\xa4\xa9\xe6\xb0\x97" }, { "feat. Marlow", 1, "feat. Marlow" }, { "Paper Lanterns, The", 1, "The Paper Lanterns" }, { "Volt Garden vs Paper Lanterns, The", 1, "Volt Garden|The Paper Lanterns" },
};
enum { N = sizeof T / sizeof *T };
/* who a title names */
static const struct { const char *title, *are; } C[] = {
    { "Coming Home (Album Version)", "" }, { "Coming Home (Lamp 69 Future Mix)", "Lamp 69 Future" }, { "Coming Home (Lamp 69 Paper Express)", "" }, { "Coming Home (Moth BC's Second Try Remix Short Version)", "Moth BC" },
    { "Coming Home (The Lark's Late Night Mix)", "The Lark" }, { "Coming Home (Tonwright Mix)", "Tonwright" }, { "Coming Home (Extended Club Mix)", "" }, { "Coming Home (Live)", "" }, { "Coming Home (2004 Remaster)", "" },
    { "Coming Home (Volt Garden Late Mix)", "Volt Garden" }, { "Coming Home (QRS vs Ferrodyne Remix)", "Q.R.S|Ferrodyne" }, { "Coming Home (Remixed by Marlow)", "Marlow" }, { "Coming Home (feat. ada quill) [Live]", "Ada Quill" },
    { "Coming Home feat. Marlow & New One", "Marlow|New One" }, { "I (Marlow Had Nothing)", "" }, { "Coming Home [New One Remix]", "New One" }, { "Coming Home (Piano Version)", "" }, { "Coming Home", "" }, { "Coming Home (", "" }, { "", "" },
    { "Lost Kite _ Coming Home (Tonwright Mix)", "Lost Kite|Tonwright" }, { "Volt Garden / Coming Home", "Volt Garden" }, { "Lost Kite / Coming Home", "" }, { "Marlow - Coming Home", "Marlow" },
    { "Coming Home - Paper Lanterns (Extended Mix)", "The Paper Lanterns" }, { "Coming Home - Original Mix", "" }, { "04 - Coming Home", "" }, { "Marlow Had Nothing - Coming Home", "" }, { " _ ", "" },
};
static const char *line(void *c, uint32_t i) { (void)c; return T[i].line; }
int main(void)
{
    uint32_t songs[N], n;
    int bad = 0;
    for (int i = 0; i < N; i++) songs[i] = T[i].songs;
    joint_t *j = joint_split(line, songs, NULL, N);
    if (!j) return 1;
    for (uint32_t i = 0; i < N; i++) {
        char is[400] = "";
        const uint32_t *a = joint_of(j, i, &n);
        for (uint32_t k = 0; k < n; k++) { if (k) strcat(is, "|"); strcat(is, joint_name(j, a[k])); }
        if (strcmp(is, T[i].are)) { printf("FAIL \"%s\": \"%s\", not \"%s\"\n", T[i].line, is, T[i].are); bad = 1; }
    }
    const uint32_t a = joint_find(j, "ada quill");
    if (a == UINT32_MAX || (joint_lines(j, a, &n), n) != 6 || joint_find(j, "Paper Lanterns, The") != joint_find(j, "paper lanterns") || joint_find(j, "paper lanterns") != joint_find(j, "The Paper Lanterns") || joint_find(j, "Nobody") != UINT32_MAX) { puts("FAIL find"); bad = 1; }
    for (size_t i = 0; i < sizeof C / sizeof *C; i++) {
        char who[8][CREDIT], is[900] = "";
        const int m = credits_of(j, C[i].title, who, 8);
        for (int k = 0; k < m; k++) { if (k) strcat(is, "|"); strcat(is, who[k]); if (credits_name(C[i].title, who[k]) != 2) { printf("FAIL %s isn't found in \"%s\"\n", who[k], C[i].title); bad = 1; } }
        if (strcmp(is, C[i].are)) { printf("FAIL \"%s\" names \"%s\", not \"%s\"\n", C[i].title, is, C[i].are); bad = 1; }
    }
    char two[CREDIT] = "Lamp 69 Future";
    credits_shorten(two, C[0].title); credits_shorten(two, C[2].title); credits_shorten(two, C[3].title);
    if (strcmp(two, "Lamp 69") || credits_name(C[2].title, two) != 1 || credits_name(C[1].title, two) != 2 || credits_name(C[7].title, "Live") || credits_name(C[14].title, "Marlow") != 1 || credits_name(C[5].title, "Ton")) { printf("FAIL shorter: %s\n", two); bad = 1; }
    joint_free(j);
    j = joint_split(line, songs, NULL, 0);
    if (!j || joint_artists(j) || joint_find(j, "x") != UINT32_MAX) { puts("FAIL none"); bad = 1; }
    joint_free(j);
    if (!bad) puts("ok");
    return bad;
}
