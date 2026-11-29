#pragma once
#include "broker.h"
#include "data.h"
#include <stdbool.h>

bool is_native(const char *path);
void run_native(struct data *d, struct account *account, const char *path);

int native_load_strategy(struct data *d, const char *path);
void native_run_strategy(struct account *account);
void native_free_strategy(void);
