#pragma once
#include "quickjs/quickjs.h"

void ta_register(JSContext *ctx, JSValue global);
int ta_count(void);
const char *ta_name(int i);
bool ta_bars(int i);
void ta_cleanup(JSContext *ctx);
bool ta_find(int indicator, const double *series, double *params, double *out);
double ta_value(int indicator, const double *series, size_t n, double *params, const char **err);
