#pragma once
#include "fake.h"
void *heap_caps_aligned_alloc(size_t to, size_t n, uint32_t caps);      /* only test/ui/test_turn.c has one */
