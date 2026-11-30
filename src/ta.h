#pragma once
#include "quickjs/quickjs.h"

#define MAX_OUTPUTS 4

void ta_register(JSContext *ctx, JSValue global);
int ta_count(void);
const char *ta_name(int i);
bool ta_bars(int i);
int ta_outputs(int i);
void ta_cleanup(JSContext *ctx);
bool ta_find(int indicator, const double *series, double *params, double *out);
void ta_value(int indicator, const double *series, size_t n, double *params, const char **err, double *out);
