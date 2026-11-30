#pragma once
#include <stdint.h>

enum {
    LEVEL_OHLC,
    LEVEL_TICK
};

struct data {
    uint32_t length;
    uint32_t warmup;
    uint8_t level;
    double *buf;
    double *t, *o, *h, *l, *c, *v;
};

int read_data(char *path, struct data *out);
void free_data(struct data *d);
int alloc_data(struct data *d, uint32_t count);
int write_bin(const char *path, const struct data *d);
struct data data_slice(const struct data *d, uint32_t from, uint32_t to);
