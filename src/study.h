#pragma once
#include "data.h"
#include "config.h"
#include <stdint.h>

#define MAX_HORIZONS 8

struct study_row {
    int events, merged, past_end, no_base;
    double mean, base, excess, lo, hi, t, hit;
};

void study_start(void);
void study_mark(uint32_t bar, int side);
void study_collect(struct data *d, int file, const int *horizons, int count, struct data *base);
void study_dedupe(void);
struct study_row study_row(int k);
void print_study(const int *horizons, int count, struct symbol_config *s, const char **files, const char *base);
void study_free(void);
