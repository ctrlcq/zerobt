#pragma once
#include <stdint.h>

enum {
    LEVEL_OHLC,
    LEVEL_TICK
};

struct data {
    uint32_t length;
    uint8_t level;
    double *buf;
    double *t, *o, *h, *l, *c, *v;
};

int read_data(char *path, struct data *out);
void free_data(struct data *d);
