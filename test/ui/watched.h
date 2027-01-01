#pragma once
/* test_board.c: fopen is this one in what the screen uses */
#include <stdio.h>
FILE *watched_open(const char *path, const char *how);
#include <stdbool.h>
#include <stdint.h>
bool watched_space(uint64_t *total, uint64_t *left);
#define board_sd_space watched_space
