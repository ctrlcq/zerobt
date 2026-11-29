#pragma once
#include "broker.h"
#include "data.h"

void run_lua(struct data *d, struct account *account, const char *path);

int lua_load_strategy(struct data *d, const char *path);
void lua_run_strategy(struct account *account);
void lua_free_strategy(void);
