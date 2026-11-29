#pragma once

#include "broker.h"
#include "quickjs/quickjs.h"

void run(struct data *d, struct account *account, const char *path);

int js_load_strategy(struct data *d, const char *path);
void js_run_strategy(struct account *account);
void js_free_strategy(void);

void expose_fns(JSContext *ctx);
void evaluate();
