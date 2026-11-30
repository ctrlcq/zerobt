#pragma once
#include "broker.h"
#include "data.h"
#include "results.h"
#include <stdio.h>

extern struct report { const char *path, *strategy, *data; } report;

FILE *report_open(struct data *d, struct config *c);
void report_run(FILE *f, struct results *r, struct account *acc, struct data *d);
int report_close(FILE *f);
void json_str(FILE *f, const char *s);
