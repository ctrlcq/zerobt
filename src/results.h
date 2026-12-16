#pragma once
#include "broker.h"
#include "data.h"
#include <stddef.h>
#include <stdio.h>

// double so look up by name (--sort and export)
struct results {
    double equity, balance, profit, return_pct;
    double max_dd, max_dd_pct;
    double sharpe, bar_seconds, exposure_pct;
    double skew, kurt;
    double fills, fees;
    double breakeven_fee, breakeven_pts;
    double trades, wins, win_rate;
    double avg_win, avg_loss, avg_trade_pct, profit_factor;
    double best, worst;
    double open_positions, unrealized;
};

typedef struct { double pnl, entry_value, exit_qty, exit_value; uint8_t side; } trade_sum;

struct stat_field { const char *name; size_t offset; };
extern const struct stat_field stat_fields[];
extern const int stat_count;

struct results calculate_results(struct account *acc, struct data *d);
void print_results(struct results *r, struct account *acc);
void print_warnings(struct results *r, struct symbol_config *s, const char *who);
bool in_points(struct symbol_config *s);
int write_results(const char *path, struct results *r, struct account *acc);

int find_stat(const char *name);
double stat(struct results *r, int i);
void write_number(FILE *f, double x);
trade_sum *sum_trades(struct account *acc);
int by_value(const void *a, const void *b);
