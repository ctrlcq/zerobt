#pragma once
#include "data.h"
#include <stdint.h>

#define MAX_HORIZONS 8

struct study_row {
    int events, merged, past_end;
    double mean, base, excess, lo, hi, t, hit;
};

void study_start(void);
void study_mark(uint32_t bar, int side);
struct study_row study_row(struct data *d, int h);
void print_study(struct data *d, int *horizons, int count, double fee, double slip);
