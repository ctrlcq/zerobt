#include "zb.h"
#include "broker.h"
#include <stdio.h>
#include <math.h>
#include <string.h>

#define MAX_BARS 16

struct bars {
    double t[MAX_BARS], v[MAX_BARS], o[MAX_BARS], h[MAX_BARS], l[MAX_BARS], c[MAX_BARS];
    int n;
};

int failed = 0;
struct config cfg = { .balance = 10000 };

void bar(struct bars *b, double o, double h, double l, double c);
struct data as_data(struct bars *b);
void check(const char *name, double got, double want);

void gap_through_stop(void);
void sl_before_tp(void);
void limit_fills(void);
void flatten_next_open(void);
void sl_covers_whole_position(void);
void short_with_sl(void);
void limit_entry_tp_waits(void);
void maker_taker_fees(void);
void netting_add_total_qty(void);
void flip_splits_fill(void);
void reduce_only_oversized(void);

int main(void){
    gap_through_stop();
    sl_before_tp();
    limit_fills();
    flatten_next_open();
    sl_covers_whole_position();
    short_with_sl();
    limit_entry_tp_waits();
    maker_taker_fees();
    netting_add_total_qty();
    flip_splits_fill();
    reduce_only_oversized();

    printf(failed ? "\n%d FAILED\n" : "\nall passed\n", failed);
    return failed != 0;
}

void gap_through_stop(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 90, 92, 89, 91);
    bar(&b, 91, 92, 90, 91);

    struct data d = as_data(&b);
    struct account a = init_account(&cfg);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, 95, NAN, NAN, NAN);
    }
    check("gap: balance", a.balance, 10000 - 10);
    check("gap: fills", a.fills.len, 2);
    check("gap: sl price", a.fills.items[1].price, 90);
    check("gap: flat", a.open.len, 0);
    destroy_account(&a);
}

void sl_before_tp(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 106, 94, 100);
    bar(&b, 100, 101, 99, 100);

    struct data d = as_data(&b);
    struct account a = init_account(&cfg);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, 95, NAN, 105, NAN);
    }
    check("sl/tp: balance", a.balance, 10000 - 5);
    check("sl/tp: fills", a.fills.len, 2);
    check("sl/tp: no orders left", a.active.len == 0 || a.active.items[0].status == ORDER_STATUS_CANCELED, 1);
    destroy_account(&a);
}

void limit_fills(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 97, 98, 96, 97);
    bar(&b, 97, 103, 96, 102);
    bar(&b, 102, 103, 101, 102);

    struct data d = as_data(&b);
    struct account a = init_account(&cfg);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) a.buy_limit(&a, 98, 1);
        if(i == 2) a.sell_limit(&a, 101, 1);
    }
    check("limit: fills", a.fills.len, 2);
    check("limit: buy price", a.fills.items[0].price, 97);
    check("limit: sell price", a.fills.len > 1 ? a.fills.items[1].price : 0, 101);
    check("limit: balance", a.balance, 10000 + 4);
    destroy_account(&a);
}

void flatten_next_open(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 105);
    bar(&b, 107, 108, 106, 107);
    bar(&b, 110, 111, 109, 110);

    struct data d = as_data(&b);
    struct account a = init_account(&cfg);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, NAN, NAN, NAN, NAN);
        if(i == 1){
            zb_flatten();
            zb_flatten();
            check("flatten: still open until next bar", zb_position_count(), 1);
        }
    }
    check("flatten: fills", a.fills.len, 2);
    check("flatten: close price", a.fills.items[1].price, 107);
    check("flatten: balance", a.balance, 10000 + 7);
    check("flatten: flat", a.open.len, 0);
    destroy_account(&a);
}

void sl_covers_whole_position(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 96, 97, 94, 95);
    bar(&b, 95, 96, 94, 95);

    struct data d = as_data(&b);
    struct account a = init_account(&cfg);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, 95, NAN, NAN, NAN);
        if(i == 1){
            zb_buy_market(1, NAN, NAN, NAN, NAN);
            check("whole: 1 position", zb_position_count(), 1);
        }
        if(i == 2) check("whole: qty 2", zb_position(0).qty, 2);
    }
    check("whole: flat", a.open.len, 0);
    check("whole: balance", a.balance, 10000 - 10);
    destroy_account(&a);
}

void short_with_sl(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 102, 106, 101, 104);
    bar(&b, 104, 105, 103, 104);

    struct data d = as_data(&b);
    struct account a = init_account(&cfg);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_sell_market(1, 105, NAN, NAN, NAN);
        if(i == 1) check("short: side", zb_position(0).side, SIDE_SHORT);
    }
    check("short: fills", a.fills.len, 2);
    check("short: sl price", a.fills.items[1].price, 105);
    check("short: balance", a.balance, 10000 - 5);
    destroy_account(&a);
}

void limit_entry_tp_waits(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 104, 97, 103);
    bar(&b, 102, 103.5, 101, 103);
    bar(&b, 103, 104, 102, 103);

    struct data d = as_data(&b);
    struct account a = init_account(&cfg);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_limit(98, 1, NAN, NAN, 103, NAN);
        if(i == 1) check("limit tp: still open after entry bar", zb_position_count(), 1);
    }
    check("limit tp: fills", a.fills.len, 2);
    check("limit tp: entry price", a.fills.items[0].price, 98);
    check("limit tp: tp price", a.fills.len > 1 ? a.fills.items[1].price : 0, 103);
    check("limit tp: balance", a.balance, 10000 + 5);
    destroy_account(&a);
}

void maker_taker_fees(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 104, 106, 103, 105);
    bar(&b, 105, 106, 104, 105);

    struct config c = { .balance = 10000, .symbol = { .maker = 0.02, .taker = 0.1 } };
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, NAN, NAN, 105, NAN);
    }
    check("fees: fills", a.fills.len, 2);
    check("fees: entry fee", a.fills.items[0].fee, 0.1);
    check("fees: tp fee", a.fills.len > 1 ? a.fills.items[1].fee : 0, 0.021);
    check("fees: balance", a.balance, 10000 + 5 - 0.1 - 0.021);
    destroy_account(&a);
}

void netting_add_total_qty(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 102, 103, 101, 102);
    bar(&b, 104, 105, 103, 104);
    bar(&b, 104, 105, 103, 104);

    struct data d = as_data(&b);
    struct account a = init_account(&cfg);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, NAN, NAN, NAN, NAN);
        if(i == 1) zb_buy_market(2, NAN, NAN, NAN, NAN);
        if(i == 2) zb_flatten();
    }
    check("add: closed", a.closed.len, 1);
    check("add: starting qty", a.closed.len ? a.closed.items[0].starting_qty : 0, 1);
    check("add: total qty", a.closed.len ? a.closed.items[0].total_qty : 0, 3);
    check("add: balance", a.balance, 10000 + 4 + 2 * 2);
    destroy_account(&a);
}

void flip_splits_fill(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 110, 112, 108, 110);
    bar(&b, 105, 106, 104, 105);
    bar(&b, 105, 106, 104, 105);

    struct config c = { .balance = 10000, .symbol = { .taker = 0.1 } };
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    double sl_position = 0;
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, NAN, NAN, NAN, NAN);
        if(i == 1) zb_sell_market(3, 120, NAN, NAN, NAN);
        if(i == 2){
            for(int k = 0; k < a.active.len; k++)
                if(a.active.items[k].type == TYPE_STOP) sl_position = a.active.items[k].position_id;
            zb_flatten();
        }
    }
    check("flip: fills", a.fills.len, 4);
    check("flip: close part qty", a.fills.items[1].qty, 1);
    check("flip: close part position", a.fills.items[1].position_id, 1);
    check("flip: close part fee", a.fills.items[1].fee, 0.11);
    check("flip: close part pnl", a.fills.items[1].pnl, 10);
    check("flip: open part qty", a.fills.items[2].qty, 2);
    check("flip: open part position", a.fills.items[2].position_id, 2);
    check("flip: open part fee", a.fills.items[2].fee, 0.22);
    check("flip: sl on the new position", sl_position, 2);
    check("flip: balance", a.balance, 10000 + 10 + 10 - 0.1 - 0.11 - 0.22 - 0.21);
    destroy_account(&a);
}

void reduce_only_oversized(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 110, 111, 109, 110);
    bar(&b, 110, 111, 109, 110);

    struct config c = { .balance = 10000, .symbol = { .taker = 0.1 } };
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, NAN, NAN, NAN, NAN);
        if(i == 1){
            zb_flatten();
            for(int k = 0; k < a.active.len; k++)
                if(a.active.items[k].reduce_only) a.active.items[k].qty = 3;
        }
    }
    check("reduce only: fills", a.fills.len, 2);
    check("reduce only: close qty", a.fills.len > 1 ? a.fills.items[1].qty : 0, 1);
    check("reduce only: close fee", a.fills.len > 1 ? a.fills.items[1].fee : 0, 0.11);
    check("reduce only: no flip", a.open.len, 0);
    check("reduce only: balance", a.balance, 10000 + 10 - 0.1 - 0.11);
    destroy_account(&a);
}

void bar(struct bars *b, double o, double h, double l, double c){
    int i = b->n++;
    b->t[i] = 1000 + i * 60;
    b->v[i] = 1;
    b->o[i] = o;
    b->h[i] = h;
    b->l[i] = l;
    b->c[i] = c;
}

struct data as_data(struct bars *b){
    return (struct data){
        .length = b->n,
        .level = LEVEL_OHLC,
        .t = b->t, .v = b->v, .o = b->o, .h = b->h, .l = b->l, .c = b->c,
    };
}

void check(const char *name, double got, double want){
    bool ok = fabs(got - want) < 1e-9;
    if(!ok) failed++;
    printf("%s %-36s got %g want %g\n", ok ? "  ok  " : "FAIL  ", name, got, want);
}
