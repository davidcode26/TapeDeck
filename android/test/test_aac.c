/* A song through the AAC decoder (codecs.c) packet by packet and in a rush: the same sound, and how long it takes. On a phone or the virtual one:
 * sh android/test/aac.sh SERIAL */
#include "decoder/impl/esp_aac_dec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <time.h>
#include <stdarg.h>
void chip_log(char l, const char *t, const char *f, ...) { va_list a; va_start(a,f); printf("%c %s: ",l,t); vprintf(f,a); puts(""); va_end(a);}
void and_aac_rush(void); bool and_aac_rest(void *h, esp_audio_dec_out_frame_t *out);
static uint8_t *f; static size_t n;
typedef struct { bool rush; uint64_t sum; size_t bytes; int bad; } r_t;
static uint64_t mix(uint64_t h,const uint8_t*p,size_t k){for(size_t i=0;i<k;i++)h=(h^p[i])*1099511628211u;return h;}
static void *one(void *v){ r_t *r=v; static const int R[]={96000,88200,64000,48000,44100,32000,24000,22050,16000,12000,11025,8000};
  esp_aac_dec_cfg_t c=ESP_AAC_DEC_CONFIG_DEFAULT(); c.sample_rate=R[f[2]>>2&15]; c.channel=(f[2]&1)<<2|f[3]>>6; c.no_adts_header=true; void*h; uint8_t*pcm=malloc(24576);
  if(r->rush)and_aac_rush(); if(esp_aac_dec_open(&c,sizeof c,&h)){r->bad=-1;return 0;} r->sum=14695981039346656037u;
  for(size_t p=0;p+7<n;){ size_t l=(f[p+3]&3)<<11|f[p+4]<<3|f[p+5]>>5; esp_audio_dec_in_raw_t in={.buffer=f+p+7,.len=l-7}; esp_audio_dec_out_frame_t o={.buffer=pcm,.len=24576}; esp_audio_dec_info_t i={0};
    if(esp_aac_dec_decode(h,&in,&o,&i))r->bad++; r->sum=mix(r->sum,pcm,o.decoded_size); r->bytes+=o.decoded_size; p+=l; }
  esp_audio_dec_out_frame_t o={.buffer=pcm,.len=24576}; while(and_aac_rest(h,&o)){r->sum=mix(r->sum,pcm,o.decoded_size);r->bytes+=o.decoded_size;} esp_aac_dec_close(h); free(pcm); return 0; }
int main(int c,char**v){ FILE*q=fopen(v[1],"rb"); fseek(q,0,2); n=ftell(q); rewind(q); f=malloc(n); fread(f,1,n,q);
  for(int k=1;k<=8;k*=8)for(int w=0;w<2;w++){ r_t r[8]={0}; pthread_t t[8]; struct timespec a,b; clock_gettime(CLOCK_MONOTONIC,&a); for(int i=0;i<k;i++){r[i].rush=w&1;pthread_create(&t[i],0,one,&r[i]);} for(int i=0;i<k;i++)pthread_join(t[i],0); clock_gettime(CLOCK_MONOTONIC,&b);
   static uint64_t first; static size_t size; if(!first){first=r[0].sum;size=r[0].bytes;} for(int i=0;i<k;i++)if(r[i].bad||!r[i].bytes||r[i].bytes!=size||r[i].sum!=first){puts("FAIL: not the same sound");return 1;} double s=b.tv_sec-a.tv_sec+(b.tv_nsec-a.tv_nsec)/1e9; printf("%d at once, %s: %.2f s, %zu bytes, sum %016llx, bad %d\n",k,w&1?"rush":"one by one",s,r[0].bytes,(unsigned long long)r[0].sum,r[0].bad); fflush(stdout);} puts("AAC: OK"); return 0; }
