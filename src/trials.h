#pragma once
#include "data.h"
#include <stdbool.h>

void trial_setting(const char *fmt, ...);
void trial_result(const char *fmt, ...);
void trial_count(int n);
int trial_log(const char *kind, const char *strategy, const char *data_arg, const char *config, struct data *d);

bool holdout_check(struct data *d);
