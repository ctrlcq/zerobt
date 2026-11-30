#pragma once
#include "broker.h"
#include "data.h"

void run_strategy(struct data *d, struct account *account, const char *path);
int run_sweep(struct data *d, const char *path, struct config *config, int threads, const char *sort, const char *out, double split, int pbo);
int run_walk(struct data *d, const char *path, struct config *config, int threads, const char *sort, int steps);
int run_split(struct data *d, const char *path, struct config *config, double split);
