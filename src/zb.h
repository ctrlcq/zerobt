#pragma once
#include "broker.h"
#include "data.h"
#include <stdint.h>
#include <stdbool.h>

// c/c++ strategies include this
// c++ also needs extern "C" on init and update
#ifdef __cplusplus
extern "C" {
#endif

enum { ZB_TIME, ZB_OPEN, ZB_HIGH, ZB_LOW, ZB_CLOSE, ZB_VOLUME };
//atr reads hlc itself
enum { ZB_SMA, ZB_EMA, ZB_RSI, ZB_ATR, ZB_BB };

#define MAX_SWEEP_PARAMS 8

struct param {
    char name[32];
    double def, min, max, step;
};

struct sweep {
    struct param params[MAX_SWEEP_PARAMS];
    int count;
};
extern struct sweep sweep;

void zb_init(struct data *d, struct account *a);
void zb_set_data(struct data *d);
struct data *zb_data(void);
void zb_step(uint32_t i);

uint32_t zb_bars(void);
const double *zb_series(int col);
const double *zb_series_named(const char *name);
int zb_series_count(void);
const char *zb_series_name(int i);
const char *zb_error(void);

double zb_ta(int indicator, const double *series, double p0, double p1, double p2, double p3);
void zb_ta_all(int indicator, const double *series, double *out, double p0, double p1, double p2, double p3);
int zb_ta_count(void);
const char *zb_ta_name(int i);
bool zb_ta_bars(int i);
int zb_ta_outputs(int i);

static inline double zb_hour(double t){ return (double)((int64_t)t % 86400) / 3600; }
static inline int zb_weekday(double t){ return ((int64_t)t / 86400 + 3) % 7; }
static inline int64_t zb_day(double t){ return (int64_t)t / 86400; }

double zb_param(const char *name, double def, double min, double max, double step);
void zb_set_params(double *values);
int zb_param_override(const char *arg);
int zb_check_overrides(const char *path);
void zb_set_quiet(bool quiet);
bool zb_quiet(void);

typedef struct {
    double id, order_id;
    double price, qty, unrealized;
    double opened_at;
    int side; // 0 long, 1 short
} zb_pos;

typedef struct {
    const char *name, *market;
    double multiplier, tick;
    double maker, taker, commission, slippage, slippage_points;
    double initial, maintenance;               // % of notional
    double initial_margin, maintenance_margin; // per contract, 0 = the % ones
    int shortable;
} zb_sym;

void zb_set_symbol(const struct symbol_config *s);
zb_sym zb_symbol(void);

int zb_position_count(void);
zb_pos zb_position(int i);

double zb_equity(void);
double zb_balance(void);
double zb_free_margin(void);

double zb_buy_market(double qty, double sl, double sl_qty, double tp, double tp_qty);
double zb_sell_market(double qty, double sl, double sl_qty, double tp, double tp_qty);
double zb_buy_limit(double price, double qty, double sl, double sl_qty, double tp, double tp_qty);
double zb_sell_limit(double price, double qty, double sl, double sl_qty, double tp, double tp_qty);
void zb_tag(double order_id, const char *tag);
void zb_close(double id);
void zb_flatten(void);

void zb_mark(int side);

#ifdef __cplusplus
}
#endif
