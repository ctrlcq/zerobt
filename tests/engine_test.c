#include "zb.h"
#include "broker.h"
#include "study.h"
#include "fetch.h"
#include <stdio.h>
#include <math.h>
#include <string.h>

#define MAX_BARS 16

struct bars {
    double t[MAX_BARS], v[MAX_BARS], o[MAX_BARS], h[MAX_BARS], l[MAX_BARS], c[MAX_BARS];
    int n;
};

int failed = 0;
struct config cfg;

void bar(struct bars *b, double o, double h, double l, double c);
struct data as_data(struct bars *b);
struct config fees(double maker, double taker);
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
void spot_needs_cash(void);
void spot_no_short(void);
void perp_leverage(void);
void pending_reserves_margin(void);
void future_fixed_margin(void);
void maintenance_liquidates(void);
void multiplier_pnl(void);
void volume_partial_fills(void);
void margin_at_fill(void);
void account_access(void);
void study_returns(void);
void ticks_bars(void);

int main(void){
    cfg = default_config();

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
    spot_needs_cash();
    spot_no_short();
    perp_leverage();
    pending_reserves_margin();
    future_fixed_margin();
    maintenance_liquidates();
    multiplier_pnl();
    volume_partial_fills();
    margin_at_fill();
    account_access();
    study_returns();
    ticks_bars();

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

    struct config c = fees(0.02, 0.1);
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

    struct config c = fees(0, 0.1);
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

    struct config c = fees(0, 0.1);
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

void spot_needs_cash(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);

    struct config c = default_config();
    c.balance = 50;
    c.symbol.market = MARKET_SPOT;
    c.symbol.initial = 100;
    c.symbol.shortable = false;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    double too_big = -1, fits = -1;
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) too_big = zb_buy_market(1, NAN, NAN, NAN, NAN);
        if(i == 1) fits = zb_buy_market(0.4, NAN, NAN, NAN, NAN);
    }
    check("spot: 100 notional on 50 rejected", too_big, 0);
    check("spot: 40 notional accepted", fits > 0, 1);
    check("spot: fills", a.fills.len, 1);
    destroy_account(&a);
}

void spot_no_short(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);

    struct config c = default_config();
    c.symbol.market = MARKET_SPOT;
    c.symbol.initial = 100;
    c.symbol.shortable = false;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    double naked = -1, flip = -1, reduce = -1;
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0){
            naked = zb_sell_market(1, NAN, NAN, NAN, NAN);
            zb_buy_market(1, NAN, NAN, NAN, NAN);
        }
        if(i == 1){
            flip = zb_sell_market(2, NAN, NAN, NAN, NAN);
            reduce = zb_sell_market(1, NAN, NAN, NAN, NAN);
        }
    }
    check("no short: naked sell rejected", naked, 0);
    check("no short: sell past long rejected", flip, 0);
    check("no short: selling the long ok", reduce > 0, 1);
    check("no short: flat", a.open.len, 0);
    destroy_account(&a);
}

void account_access(void){
    struct bars b = {0};
    bar(&b, 100, 100, 100, 100);
    bar(&b, 100, 110, 100, 110);
    bar(&b, 110, 110, 110, 110);

    struct config c = default_config();
    c.balance = 1000;
    c.symbol.market = MARKET_PERP;
    c.symbol.initial = 10;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    double before = -1, equity = -1, balance = -1, free = -1, reserved = -1;
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0){
            before = zb_free_margin();
            zb_buy_market(50, NAN, NAN, NAN, NAN);
        }
        if(i == 1){
            equity = zb_equity();
            balance = zb_balance();
            free = zb_free_margin();
            zb_buy_limit(90, 10, NAN, NAN, NAN, NAN);
            reserved = zb_free_margin();
        }
    }
    check("account: free margin = balance when flat", before, 1000);
    check("account: equity marked at close", equity, 1500);
    check("account: balance without unrealized", balance, 1000);
    check("account: free = equity - 50 * 110 * 10%", free, 950);
    check("account: pending limit reserves 10 * 90 * 10%", reserved, 860);
    destroy_account(&a);
}

void perp_leverage(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);

    struct config c = default_config();
    c.balance = 1000;
    c.symbol.market = MARKET_PERP;
    c.symbol.initial = 10;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    double first = -1, second = -1, rejected_brackets = -1;
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) first = zb_buy_market(90, NAN, NAN, NAN, NAN);
        if(i == 1){
            second = zb_buy_market(20, 50, NAN, NAN, NAN);
            rejected_brackets = a.active.len;
        }
    }
    check("perp: 9000 notional on 1000 at 10x", first > 0, 1);
    check("perp: 11000 notional rejected", second, 0);
    check("perp: no brackets on a rejected order", rejected_brackets, 0);
    destroy_account(&a);
}

void pending_reserves_margin(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);

    struct config c = default_config();
    c.balance = 1000;
    c.symbol.market = MARKET_PERP;
    c.symbol.initial = 10;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    double first = -1, second = -1;
    zb_step(0);
    first = zb_buy_limit(90, 60, NAN, NAN, NAN, NAN);
    second = zb_buy_limit(90, 60, NAN, NAN, NAN, NAN);
    check("pending: 1st limit (540 margin)", first > 0, 1);
    check("pending: 2nd limit rejected", second, 0);
    destroy_account(&a);
}

void future_fixed_margin(void){
    struct bars b = {0};
    bar(&b, 5000, 5010, 4990, 5000);
    bar(&b, 5000, 5010, 4990, 5000);

    struct config c = default_config();
    c.balance = 1000;
    c.symbol.market = MARKET_FUTURE;
    c.symbol.initial_margin = 400;
    c.symbol.multiplier = 50;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    zb_step(0);
    double two = zb_buy_market(2, NAN, NAN, NAN, NAN);
    double one_more = zb_buy_market(1, NAN, NAN, NAN, NAN);
    check("future: 2 contracts (800)", two > 0, 1);
    check("future: 3rd rejected", one_more, 0);
    destroy_account(&a);
}

void maintenance_liquidates(void){
    struct bars b = {0};
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 101, 99, 100);
    bar(&b, 100, 100, 94, 94);
    bar(&b, 94, 94, 93, 93);
    bar(&b, 93, 94, 92, 93);
    bar(&b, 93, 94, 92, 93);

    struct config c = default_config();
    c.balance = 1000;
    c.symbol.market = MARKET_PERP;
    c.symbol.initial = 10;
    c.symbol.maintenance = 5;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    double open_at_94 = -1;
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(90, NAN, NAN, NAN, NAN);
        if(i == 2) open_at_94 = a.open.len;
    }
    check("maintenance: still open at 94", open_at_94, 1);
    check("maintenance: closed", a.closed.len, 1);
    check("maintenance: reason", a.closed.len ? a.closed.items[0].close_reason : 0, CLOSE_REASON_LIQUIDATED);

    double liq = 8000 / 85.5;
    check("maintenance: closed at liq price", a.fills.len > 1 ? a.fills.items[1].price : 0, liq);
    check("maintenance: balance", a.balance, 1000 + 90 * (liq - 100));
    destroy_account(&a);
}

void multiplier_pnl(void){
    struct bars b = {0};
    bar(&b, 5000, 5000, 5000, 5000);
    bar(&b, 5000, 5000, 5000, 5000);
    bar(&b, 5010, 5010, 5010, 5010);
    bar(&b, 5010, 5010, 5010, 5010);

    struct config c = fees(0, 0.01);
    c.symbol.multiplier = 50;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, NAN, NAN, NAN, NAN);
        if(i == 1) zb_flatten();
    }

    check("multiplier: pnl", a.fills.len > 1 ? a.fills.items[1].pnl : 0, 500);
    check("multiplier: balance", a.balance, 10000 + 500 - 25 - 25.05);
    destroy_account(&a);
}

void volume_partial_fills(void){
    struct bars b = {0};
    bar(&b, 100, 100, 100, 100);
    bar(&b, 100, 100, 100, 100);
    bar(&b, 110, 110, 110, 110);
    bar(&b, 110, 110, 110, 110);

    struct config c = cfg;
    c.symbol.volume_pct = 50;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) zb_buy_market(1, NAN, NAN, NAN, NAN);
    }

    check("volume: fills", a.fills.len, 2);
    check("volume: 2nd fill", a.fills.len > 1 ? a.fills.items[1].price : 0, 110);
    check("volume: qty", a.open.len ? a.open.items[0].remaining_qty : 0, 1);
    check("volume: entry", a.open.len ? a.open.items[0].price : 0, 105);
    destroy_account(&a);
}

void margin_at_fill(void){
    struct bars b = {0};
    bar(&b, 100, 100, 100, 100);
    bar(&b, 120, 120, 120, 120);
    bar(&b, 120, 120, 120, 120);

    struct config c = default_config();
    c.balance = 1000;
    c.symbol.market = MARKET_SPOT;
    c.symbol.initial = 100;
    c.symbol.shortable = false;
    struct data d = as_data(&b);
    struct account a = init_account(&c);
    zb_init(&d, &a);
    double id = -1;
    for(int i = 0; i < b.n; i++){
        zb_step(i);
        if(i == 0) id = zb_buy_market(10, 90, NAN, NAN, NAN);
    }
    check("fill margin: accepted when placed", id > 0, 1);
    check("fill margin: rejected at fill", a.fills.len, 0);
    check("fill margin: sl canceled too", a.active.len, 0);
    destroy_account(&a);
}

struct config fees(double maker, double taker){
    struct config c = default_config();
    c.symbol.maker = maker;
    c.symbol.taker = taker;
    return c;
}

void study_returns(void){
    struct bars b = {0};
    bar(&b, 100, 100, 100, 100);
    bar(&b, 110, 110, 110, 110);
    bar(&b, 121, 121, 121, 121);
    bar(&b, 100, 100, 100, 100);
    bar(&b, 100, 100, 100, 100);
    struct data d = as_data(&b);

    study_start();
    study_mark(0, 1);
    study_mark(0, -1); // same bar (ignored)
    study_mark(1, -1);
    study_mark(2, 1);

    int hz[2] = {1, 2};
    study_collect(&d, 0, hz, 2, NULL);
    study_dedupe();

    double r0 = 121.0 / 110 - 1;
    double r1 = 100.0 / 121 - 1;
    double r2 = 0, all = (r0 + r1 + r2) / 3;
    struct study_row r = study_row(0);

    check("study: 1 bar events", r.events, 3);
    check("study: 1 bar mean (signed)", r.mean, (r0 - r1 + r2) / 3 * 100);
    check("study: 1 bar base (signed)", r.base, all / 3 * 100);
    check("study: 1 bar excess", r.excess, ((r0 - all) - (r1 - all) + (r2 - all)) / 3 * 100);

    r = study_row(1);
    check("study: 2 bars events", r.events, 1);
    check("study: 2 bars merged", r.merged, 1);
    check("study: 2 bars past the end", r.past_end, 1);
    check("study: 2 bars mean", r.mean, (100.0 / 110 - 1) * 100);
    study_free();

    struct bars x = {0}, y = {0}, z = {0};
    double xo[5] = {100, 110, 121, 100, 100}, yo[5] = {50, 50, 60, 30, 30}, zo[5] = {10, 10, 11, 11, 22};
    for(int i = 0; i < 5; i++){
        bar(&x, xo[i], xo[i], xo[i], xo[i]);
        bar(&y, yo[i], yo[i], yo[i], yo[i]);
        bar(&z, zo[i], zo[i], zo[i], zo[i]);
    }
    struct data dx = as_data(&x), dy = as_data(&y), dz = as_data(&z);
    int h1[1] = {1};

    study_start();
    study_mark(1, 1);
    study_collect(&dx, 0, h1, 1, &dz);
    study_start();
    study_mark(1, -1); // same time as file 0 (dropped)
    study_mark(2, -1);
    study_collect(&dy, 1, h1, 1, &dz);
    study_dedupe();

    double ra = 100.0 / 121 - 1, ba = 11.0 / 11 - 1;
    double rb = -(30.0 / 30 - 1), bb = -(22.0 / 11 - 1);
    r = study_row(0);
    check("pooled: same bar dropped", r.events, 2);
    check("pooled: mean", r.mean, (ra + rb) / 2 * 100);
    check("pooled: base = base file, same bars", r.base, (ba + bb) / 2 * 100);
    check("pooled: excess", r.excess, ((ra - ba) + (rb - bb)) / 2 * 100);
    study_free();
}

// test dukascopy ticks
void ticks_bars(void){
    struct tick t[] = {
        { 60.0, 1.0000, 1.0002 },
        { 75.5, 1.0004, 1.0006 },
        { 119.9, 0.9998, 1.0000 },
        { 240.0, 1.0010, 1.0012 },
    };
    double out[4][6];
    size_t n = ticks_to_bars(t, 4, 60, out);
    check("ticks: bars", (double)n, 2);
    check("ticks: first bar time", out[0][0], 60);
    check("ticks: open = mid", out[0][1], 1.0001);
    check("ticks: high", out[0][2], 1.0005);
    check("ticks: low", out[0][3], 0.9999);
    check("ticks: close", out[0][4], 0.9999);
    check("ticks: volume = ticks", out[0][5], 3);
    check("ticks: gap skipped", out[1][0], 240);
    n = ticks_to_bars(t, 4, 3600, out);
    check("ticks: one 1h bar", (double)n, 1);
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
