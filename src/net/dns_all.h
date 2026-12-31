#pragma once
/* The names' server of a network that has nothing but this deck: every name is the deck. A phone that joins asks for a page it knows, gets
 * the deck's, and shows it as the network's sign-in page */
#include <stddef.h>
#include <stdint.h>

/* b: a question of n bytes, with room for cap; the answer takes its place. Returns its length, 0: none is due */
size_t dns_all(uint8_t *b, size_t n, size_t cap, const uint8_t ip[4]);
