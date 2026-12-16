#include "zb.h"
#include "api.h"
#include "ta.h"
#include "trading_types.h"
#include "study.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <math.h>


_Thread_local struct zb {
    struct data *data;
    struct account *account;
    const char *error;
    double *param_values;
    bool quiet;
} zb;

// filled by the first run and read only after that
struct sweep sweep;

struct { struct { char name[32]; double value; bool used; } items[MAX_SWEEP_PARAMS]; int count; } overrides;

int find_param(const char *name);
void attach_brackets(uint64_t id, uint8_t side, double sl, double sl_qty, double tp, double tp_qty);

void zb_init(struct data *d, struct account *a){
    zb.data = d;
    zb.account = a;
    zb.error = NULL;

    a->me = matching_engine_init(a);
    a->equity_history = malloc(sizeof(double) * d->length);
    a->equity_history_length = 0;
}

void zb_set_data(struct data *d){
    zb.data = d;
}

struct data *zb_data(void){
    return zb.data;
}

void zb_step(uint32_t i){
    struct account *a = zb.account;
    seek(a, (uint64_t)zb.data->t[i], zb.data, i);
    a->equity_history[i] = a->equity;
    a->equity_history_length++;
    if(a->open.len) a->bars_in_market++;
    api_bar = i;
}

uint32_t zb_bars(void){
    return zb.data->length;
}

const double *zb_series(int col){
    struct data *d = zb.data;
    switch(col){
        case ZB_TIME:   return d->t;
        case ZB_OPEN:   return d->o;
        case ZB_HIGH:   return d->h;
        case ZB_LOW:    return d->l;
        case ZB_CLOSE:  return d->c;
        case ZB_VOLUME: return d->v;
    }
    return NULL;
}

const double *zb_series_named(const char *name){
    return find_series(zb.data, name);
}

int zb_series_count(void){
    return zb.data->extra;
}

const char *zb_series_name(int i){
    return zb.data->names[i];
}

// returns  and clears last error (null = none)
const char *zb_error(void){
    const char *e = zb.error;
    zb.error = NULL;
    return e;
}

double zb_ta(int indicator, const double *series, double p0, double p1, double p2, double p3){
    double out[MAX_OUTPUTS];
    // cached -> skip checks
    double params[4] = {p0, p1, p2, p3};
    if(series && ta_find(indicator, series, params, out)) return out[0];
    zb_ta_all(indicator, series, out, p0, p1, p2, p3);
    return out[0];
}

void zb_ta_all(int indicator, const double *series, double *out, double p0, double p1, double p2, double p3){
    // bar indicators (atr) take NULL
    if(!series) series = zb.data->c;
    // cached -> skip checks
    double params[4] = {p0, p1, p2, p3};
    if(ta_find(indicator, series, params, out)) return;

    out[0] = NAN;
    if(indicator < 0 || indicator >= ta_count()){
        zb.error = "unknown indicator";
        return;
    }
    if(ta_bars(indicator)) series = zb.data->c;

    // any array of zb_bars() values, read on the first call
    const char *err = NULL;
    ta_value(indicator, series, zb.data->length, params, &err, out);
    if(err) zb.error = err;
}

int zb_ta_count(void){
    return ta_count();
}

const char *zb_ta_name(int i){
    return ta_name(i);
}

bool zb_ta_bars(int i){
    return ta_bars(i);
}

int zb_ta_outputs(int i){
    return ta_outputs(i);
}

double zb_param(const char *name, double def, double min, double max, double step){
    int i = find_param(name);
    if(zb.param_values) return i >= 0 ? zb.param_values[i] : def;

    for(int k = 0; k < overrides.count; k++){
        if(strcmp(overrides.items[k].name, name) != 0) continue;
        overrides.items[k].used = true;
        def = min = max = overrides.items[k].value;
    }
    if(i < 0 && sweep.count < MAX_SWEEP_PARAMS){
        struct param *p = &sweep.params[sweep.count++];
        snprintf(p->name, sizeof(p->name), "%s", name);
        p->def = def;
        p->min = min;
        p->max = max < min ? min : max;
        p->step = step > 0 ? step : 1;
    }
    return def;
}

// "name=value"
int zb_param_override(const char *arg){
    const char *eq = strchr(arg, '=');
    char *end = NULL;
    double v = eq ? strtod(eq + 1, &end) : 0;
    int len = eq ? (int)(eq - arg) : 0;
    if(!eq || len == 0 || len >= 32 || end == eq + 1 || *end || !isfinite(v)){
        fprintf(stderr, "bad --param %s (like --param len=20)\n", arg);
        return 1;
    }
    if(overrides.count == MAX_SWEEP_PARAMS){
        fprintf(stderr, "at most %d --param\n", MAX_SWEEP_PARAMS);
        return 1;
    }
    snprintf(overrides.items[overrides.count].name, 32, "%.*s", len, arg);
    overrides.items[overrides.count++].value = v;
    return 0;
}

int zb_check_overrides(const char *path){
    int err = 0;
    for(int k = 0; k < overrides.count; k++){
        if(overrides.items[k].used) continue;
        fprintf(stderr, "--param %s: %s has no param(\"%s\")", overrides.items[k].name, path, overrides.items[k].name);
        err = 1;
    }
    if(!err) return 0;
    fprintf(stderr, ", it has:");
    for(int i = 0; i < sweep.count; i++) fprintf(stderr, " %s", sweep.params[i].name);
    fprintf(stderr, sweep.count ? "\n" : " none\n");
    return 1;
}

void zb_set_params(double *values){
    zb.param_values = values;
}

void zb_set_quiet(bool quiet){
    zb.quiet = quiet;
}

bool zb_quiet(void){
    return zb.quiet;
}

int find_param(const char *name){
    for(int i = 0; i < sweep.count; i++){
        if(strcmp(sweep.params[i].name, name) == 0) return i;
    }
    return -1;
}

static struct symbol_config symbol;

void zb_set_symbol(const struct symbol_config *s){
    symbol = *s;
}

zb_sym zb_symbol(void){
    return (zb_sym){
        .name = symbol.name,
        .market = market_names[symbol.market],
        .multiplier = symbol.multiplier,
        .tick = symbol.tick,
        .maker = symbol.maker,
        .taker = symbol.taker,
        .slippage = symbol.slippage,
        .slippage_points = symbol.slippage_points,
        .commission = symbol.commission,
        .initial = symbol.initial,
        .maintenance = symbol.maintenance,
        .initial_margin = symbol.initial_margin,
        .maintenance_margin = symbol.maintenance_margin,
        .shortable = symbol.shortable,
    };
}

int zb_position_count(void){
    return zb.account->open.len;
}

double zb_equity(void){
    return zb.account->equity;
}

double zb_balance(void){
    return zb.account->balance;
}

double zb_free_margin(void){
    return engine_free_margin();
}

double zb_buy_market(double qty, double sl, double sl_qty, double tp, double tp_qty){
    uint64_t id = zb.account->buy_market(zb.account, qty);
    attach_brackets(id, SIDE_SHORT, sl, sl_qty, tp, tp_qty);
    return (double)id;
}

double zb_sell_market(double qty, double sl, double sl_qty, double tp, double tp_qty){
    uint64_t id = zb.account->sell_market(zb.account, qty);
    attach_brackets(id, SIDE_LONG, sl, sl_qty, tp, tp_qty);
    return (double)id;
}

double zb_buy_limit(double price, double qty, double sl, double sl_qty, double tp, double tp_qty){
    uint64_t id = zb.account->buy_limit(zb.account, price, qty);
    attach_brackets(id, SIDE_SHORT, sl, sl_qty, tp, tp_qty);
    return (double)id;
}

double zb_sell_limit(double price, double qty, double sl, double sl_qty, double tp, double tp_qty){
    uint64_t id = zb.account->sell_limit(zb.account, price, qty);
    attach_brackets(id, SIDE_LONG, sl, sl_qty, tp, tp_qty);
    return (double)id;
}

void attach_brackets(uint64_t id, uint8_t side, double sl, double sl_qty, double tp, double tp_qty){
    struct account *a = zb.account;
    if(!id) return;
    uint64_t sl_id = 0;
    if(!isnan(sl)) sl_id = a->attach_sl(a, id, 0, sl, isnan(sl_qty) ? -1 : sl_qty, side);
    if(!isnan(tp)) a->attach_tp(a, id, sl_id, tp, isnan(tp_qty) ? -1 : tp_qty, side);
}

zb_pos zb_position(int i){
    if(i < 0 || i >= zb.account->open.len) return (zb_pos){0};

    position *p = &zb.account->open.items[i];
    return (zb_pos){
        .id = p->id,
        .order_id = p->order_id,
        .price = p->price,
        .qty = p->remaining_qty,
        .unrealized = p->unrealized,
        .opened_at = p->opened_at,
        .side = p->side,
    };
}

void zb_tag(double order_id, const char *tag){
    tag_order(zb.account, (uint64_t)order_id, tag);
}

void zb_close(double id){
    zb.account->close_position(zb.account, (uint64_t)id);
}

void zb_flatten(void){
    struct account *a = zb.account;
    // backwards for swap removes
    for(int i = a->open.len - 1; i >= 0; i--)
        a->close_position(a, a->open.items[i].id);
}

void zb_mark(int side){
    study_mark(api_bar, side);
}
