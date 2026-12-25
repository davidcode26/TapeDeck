/* comes before lib/flow.c in test_flow: memory and files are counted there */
#include <stdio.h>
#include <stdlib.h>
void *t_malloc(size_t n);
void *t_calloc(size_t n, size_t k);
void t_free(void *p);
FILE *t_fopen(const char *p, const char *m);
int t_fclose(FILE *f);
#define malloc t_malloc
#define calloc t_calloc
#define free   t_free
#define fopen  t_fopen
#define fclose t_fclose
