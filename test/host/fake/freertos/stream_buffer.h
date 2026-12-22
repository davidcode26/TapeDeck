#pragma once
#include "fake.h"
typedef struct fake_sb *StreamBufferHandle_t;
StreamBufferHandle_t xStreamBufferCreateWithCaps(size_t n, size_t trig, int caps);
size_t xStreamBufferSpacesAvailable(StreamBufferHandle_t s);
size_t xStreamBufferBytesAvailable(StreamBufferHandle_t s);
size_t xStreamBufferSend(StreamBufferHandle_t s, const void *p, size_t n, TickType_t w);
size_t xStreamBufferReceive(StreamBufferHandle_t s, void *p, size_t n, TickType_t w);
int    xStreamBufferReset(StreamBufferHandle_t s);
void   vStreamBufferDeleteWithCaps(StreamBufferHandle_t s);
