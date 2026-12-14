#pragma once
#include <stddef.h>
#include <stdbool.h>

struct tick { double t, bid, ask; };

int fetch_main(int argc, char **argv);
int fetch_spec(const char *spec, char *path, size_t n);
int duka_fetch(const char *sym, const char *interval, int from_y, int from_m, int to_y, int to_m, double point, const char *out);
size_t ticks_to_bars(const struct tick *t, size_t n, int secs, double (*out)[6]);
const char *cache_dir(void);
int mkdirs(const char *path);
int shell(const char *fmt, ...);
bool only(const char *s, const char *allowed);
bool parse_month(const char *s, int *y, int *m);
