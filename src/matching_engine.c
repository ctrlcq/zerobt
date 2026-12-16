#include "matching_engine.h"
#include "broker.h"
#include "data.h"
#include "trading_types.h"
#include <stdlib.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#define PUSH(list, val) do {                                              \
    if ((list).len == (list).cap) {                                       \
        (list).cap = (list).cap ? (list).cap * 2 : 16;                    \
        (list).items = realloc((list).items, sizeof *(list).items * (list).cap); \
    }                                                                     \
    (list).items[(list).len++] = (val);                                   \
} while (0)

typedef struct { uint64_t id; double pnl, qty; uint64_t flip_id; double flip_qty; } trade;

void promote_orders(uint64_t time);
void exec_fill(order *order, double qty, double price);
bool reject_at_fill(order *o, double qty, double price);
trade close_position(position *pos, double qty, double price, uint8_t reason);
trade net(order *order, double qty, double price);
trade hedge(order *order, double qty, double price);
uint64_t open_position(order *order, double qty, double price);
trade close_linked(order *order, double qty, double price);
void check_market_fills(void);
void check_limit_fills(double open, double low, double high);
void check_stop_fills(double open, double low, double high);
void check_brackets(double open, double low, double high);
double update_unrealized(void);
double maintenance(double qty);
void check_liquidation(double open, double low, double high);
double position_qty(uint64_t id);
double slipped(order *o, double price);
double fee_of(double price, double qty, double rate);
bool can_fill(order *o);
double take(order *o);
bool limit_hit(order *o, double ref, double low, double high, double *price);
bool stop_hit(order *o, double ref, double low, double high, double *price);

uint64_t buy_market(struct account *a, double qty, char *symbol);
uint64_t sell_market(struct account *a, double qty, char *symbol);
uint64_t buy_limit(struct account *a, double price, double qty, char *symbol);
uint64_t sell_limit(struct account *a, double price, double qty, char *symbol);
uint64_t attach_sl(struct account *, uint64_t order_id, uint64_t position_id, double price, double qty, uint8_t side, char symbol[16]);
uint64_t attach_tp(struct account *, uint64_t order_id, uint64_t position_id, double price, double qty, uint8_t side, char symbol[16]);
void close_position_request(struct account *a, uint64_t id);
void request_close(struct account *a, uint64_t id, uint8_t reason);
bool margin_ok(uint8_t side, double qty, double price, order *self);
static inline double free_margin(order *self);
double margin(double qty, double price);

void remove_at(position_list *l, int i);

enum { MODE_NETTING, MODE_HEDGING };

_Thread_local struct state {
    double price;
    uint64_t time;
    int id_count;
    uint64_t position_ids;
    uint8_t mode;
    double slip, slip_pts;
    double maker, taker;
    // $ per contract per fill
    double commission;
    double mult;
    double liquidity;
    double liq;
    bool liq_dirty;

    struct account *account;
} state;

struct matching_engine matching_engine_init(struct account *account){
    state.price = 0;
    state.id_count = 0;
    state.position_ids = 0;
    state.account = account;
    state.mode = MODE_NETTING;
    state.slip = account->symbol.slippage;
    state.slip_pts = account->symbol.slippage_points;
    state.commission = account->symbol.commission;
    state.mult = account->symbol.multiplier;
    state.maker = account->symbol.maker * state.mult;
    state.taker = account->symbol.taker * state.mult;
    state.liq = 0;
    state.liq_dirty = false;

    return (struct matching_engine){
        .buy_market = buy_market,
        .sell_market = sell_market,
        .buy_limit = buy_limit,
        .sell_limit = sell_limit,
        .attach_sl = attach_sl,
        .attach_tp = attach_tp,
        .close_position = close_position_request
    };
}

void seek_ohlc(struct account *a, uint64_t time, struct data *data, int idx);
void seek(struct account *a, uint64_t time, struct data *data, int idx){
    if(data->level == LEVEL_OHLC) seek_ohlc(a, time, data, idx);
}

void seek_ohlc(struct account *a, uint64_t time, struct data *data, int idx){
    double open = data->o[idx], low = data->l[idx], high = data->h[idx];

    state.price = open;
    state.time = (uint64_t)data->t[idx];
    double pct = a->symbol.volume_pct;
    state.liquidity = pct ? data->v[idx] * pct / 100 : INFINITY;

    promote_orders(time);

    check_market_fills();
    check_limit_fills(open, low, high);
    check_stop_fills(open, low, high);
    check_brackets(open, low, high);
    if(a->symbol.market != MARKET_NONE) check_liquidation(open, low, high);

    state.price = data->c[idx];
    double open_qty = update_unrealized();
    a->calculate_equity(a);

    // below maintenance or liquidated -> close everything
    if(open_qty > 0 && state.account->equity <= maintenance(open_qty)){
        for(int i = 0; i < state.account->active.len; i++){
            order *o = &state.account->active.items[i];
            o->status = ORDER_STATUS_CANCELED;
        }
        for(int i = 0; i < state.account->open.len; i++){
            position *pos = &state.account->open.items[i];
            request_close(state.account, pos->id, CLOSE_REASON_LIQUIDATED);
        }
    }
}

// 1 symbol so all positions share the same liquidation price (todo symbol-aware)
void check_liquidation(double open, double low, double high){
    struct account *a = state.account;
    struct symbol_config *s = &a->symbol;
    if(state.liq_dirty){
        state.liq_dirty = false;
        double k = a->balance, net = 0, gross = 0;
        for(int i = 0; i < a->open.len; i++){
            position *p = &a->open.items[i];
            int dir = p->side == SIDE_LONG ? 1 : -1;
            k -= dir * p->remaining_qty * p->price * state.mult;
            net += dir * p->remaining_qty * state.mult;
            gross += p->remaining_qty;
        }

        double liq = s->maintenance_margin ? (gross * s->maintenance_margin - k) / net
                                           : k / (gross * s->multiplier * s->maintenance / 100 - net);
        state.liq = net == 0 || !isfinite(liq) || liq <= 0 ? 0 : net > 0 ? liq : -liq;
    }
    if(state.liq == 0) return;

    bool is_long = state.liq > 0;
    double liq = fabs(state.liq);
    if(is_long ? low > liq : high < liq) return;

    // gapped past it = use the open
    double price = is_long ? fmin(open, liq) : fmax(open, liq);
    for(int i = 0; i < a->active.len; i++) a->active.items[i].status = ORDER_STATUS_CANCELED;
    while(a->open.len){
        request_close(a, a->open.items[0].id, CLOSE_REASON_LIQUIDATED);
        order *o = &a->active.items[a->active.len - 1];
        exec_fill(o, o->qty, price);
    }
}

bool can_fill(order *o){
    return o->status == ORDER_STATUS_PENDING || o->status == ORDER_STATUS_PARTIALLY_FILLED;
}

double take(order *o){
    double q = o->qty - o->qty_filled;
    if(q > state.liquidity) q = state.liquidity;
    state.liquidity -= q;
    return q;
}

bool limit_hit(order *o, double ref, double low, double high, double *price){
    if(o->side == SIDE_LONG){
        if(low > o->price) return false;
        *price = ref < o->price ? ref : o->price;
    }else{
        if(high < o->price) return false;
        *price = ref > o->price ? ref : o->price;
    }
    return true;
}

bool stop_hit(order *o, double ref, double low, double high, double *price){
    if(o->side == SIDE_LONG){
        if(high < o->stop_price) return false;
        *price = ref > o->stop_price ? ref : o->stop_price;
    }else{
        if(low > o->stop_price) return false;
        *price = ref < o->stop_price ? ref : o->stop_price;
    }
    return true;
}

void promote_orders(uint64_t time){
    for(int i = state.account->active.len - 1; i >= 0; i--){
        order *o = &state.account->active.items[i];

        if(o->status == ORDER_STATUS_CANCELED){
            state.account->active.items[i] = state.account->active.items[--state.account->active.len];
            continue;
        }
        // todo add tif here
        // and maybe latency too? (todo l3/l2/tick)

        if(o->status == ORDER_STATUS_NEW){
            o->status = ORDER_STATUS_PENDING;
        }
    }
}

void check_market_fills(void){
    for(int i = state.account->active.len - 1; i >= 0; i--){
        order *o = &state.account->active.items[i];
        if(!can_fill(o) || o->type != TYPE_MARKET) continue;

        double qty = take(o);
        if(qty <= 0) continue;
        exec_fill(o, qty, slipped(o, state.price));
    }
}

void check_limit_fills(double open, double low, double high){
    for(int i = state.account->active.len - 1; i >= 0; i--){
        order *o = &state.account->active.items[i];
        // sl/tp in check_brackets
        if(!can_fill(o) || o->type != TYPE_LIMIT || o->parent_id) continue;

        double price;
        if(!limit_hit(o, open, low, high, &price)) continue;

        double qty = take(o);
        if(qty <= 0) continue;
        exec_fill(o, qty, price);
    }
}

void check_stop_fills(double open, double low, double high){
    for(int i = state.account->active.len - 1; i >= 0; i--){
        order *o = &state.account->active.items[i];
        //todo stop limit 
        if(!can_fill(o) || o->type != TYPE_STOP || o->parent_id) continue;

        double price;
        if(!stop_hit(o, open, low, high, &price)) continue;

        double qty = take(o);
        if(qty <= 0) continue;
        exec_fill(o, qty, slipped(o, price));
    }
}

void check_brackets(double open, double low, double high){
    //pessimistic by default (todo make dynamic)
    for(int pass = 0; pass < 2; pass++){
        uint8_t type = pass == 0 ? TYPE_STOP : TYPE_LIMIT;
        for(int i = state.account->active.len - 1; i >= 0; i--){
            order *c = &state.account->active.items[i];
            if(!can_fill(c) || !c->parent_id || c->type != type) continue;

            // if activated this bar by fill in the middle then start price path at entry and not theopen
            double ref = c->activated_at == state.time ? c->activated_price : open;

            double price;
            bool hit = type == TYPE_STOP ? stop_hit(c, ref, low, high, &price)
                                         : limit_hit(c, ref, low, high, &price);
            if(!hit) continue;

            if(c->qty < 0) c->qty = position_qty(c->position_id);

            double qty = take(c);
            if(qty <= 0) continue;
            //tps dont slip
            exec_fill(c, qty, type == TYPE_LIMIT ? price : slipped(c, price));
        }
    }
}

// % of the value + a fixed commission per contract
double fee_of(double price, double qty, double rate){
    return price * qty * rate / 100 + qty * state.commission;
}

double slipped(order *o, double price){
    int dir = o->side == SIDE_LONG ? 1 : -1;
    return price * (1 + dir * state.slip / 100) + dir * state.slip_pts;
}

double position_qty(uint64_t id){
    for(int i = 0; i < state.account->open.len; i++){
        if(state.account->open.items[i].id == id) return state.account->open.items[i].remaining_qty;
    }
    return 0;
}

// return open qty over all positions
double update_unrealized(void){
    double qty = 0;
    for(int i = 0; i < state.account->open.len; i++){
        position *p = &state.account->open.items[i];
        qty += p->remaining_qty;

        // update excursions (todo)
        int dir = p->side == SIDE_LONG ? 1 : -1;
        double gross_pnl = dir * (state.price - p->price) * p->remaining_qty;
        p->unrealized = gross_pnl;
        p->unrealized *= state.mult;
    }
    return qty;
}

double maintenance(double qty){
    struct symbol_config *s = &state.account->symbol;
    return s->maintenance_margin ? qty * s->maintenance_margin : qty * state.price * s->multiplier * s->maintenance / 100;
}

// check margin again at the fill price
bool reject_at_fill(order *o, double qty, double price){
    if(o->parent_id || o->position_id || o->reduce_only) return false;
    if(margin_ok(o->side, qty, price, o)) return false;

    state.liquidity += qty;
    o->status = ORDER_STATUS_CANCELED;
    for(int i = 0; i < state.account->active.len; i++){
        order *c = &state.account->active.items[i];
        if(c->parent_id == o->id) c->status = ORDER_STATUS_CANCELED;
    }
    return true;
}

void exec_fill(order *o, double qty, double price){
    if(state.account->symbol.market != MARKET_NONE && reject_at_fill(o, qty, price)) return;

    double remaining_qty = o->qty - o->qty_filled;
    double current_price = o->fill_price;
    double fill_qty = qty > remaining_qty ? remaining_qty : qty;
    double fill_price = o->qty_filled == 0 ? price : ((current_price * o->qty_filled) + (fill_qty * price)) / (o->qty_filled + fill_qty);

    o->fill_price = fill_price;
    o->qty_filled += fill_qty;
    o->status = ORDER_STATUS_PARTIALLY_FILLED;

    bool done = o->qty_filled >= o->qty;
    if(done){
        o->status = ORDER_STATUS_FILLED;
        o->filled_at = state.time;

        if(o->oco_id)
            for(int i = 0; i < state.account->active.len; i++){
                if(state.account->active.items[i].id != o->oco_id) continue;
                state.account->active.items[i].status = ORDER_STATUS_CANCELED;
            }
    }

    // orders attached to position should only ever close that position
    trade t = o->position_id
            ? close_linked(o, fill_qty, price)
            : state.mode == MODE_NETTING ? net(o, fill_qty, price)
                                         : hedge(o, fill_qty, price);

    for(int i = 0; i < state.account->active.len; i++){
        order *c = &state.account->active.items[i];
        if(c->parent_id != o->id || c->status != ORDER_STATUS_HELD) continue;
        // if it flips then protect the new pos
        c->position_id = t.flip_id ? t.flip_id : t.id;
        c->activated_at = state.time;
        c->activated_price = price;

        // entry filled mid bar -> dk if tp got hit after it so tp waits a bar
        // sl can still hit this bar (pessimistic) (todo)
        bool mid_bar = o->type != TYPE_MARKET;
        c->status = mid_bar && c->type == TYPE_LIMIT ? ORDER_STATUS_NEW : ORDER_STATUS_PENDING;
    }

    double rate = o->type == TYPE_LIMIT ? state.maker : state.taker;
    state.account->balance -= fee_of(price, t.qty + t.flip_qty, rate);
    state.liq_dirty = true;

    fill fill = {
        .order_id = o->id,
        .position_id = t.id,
        .side = o->side,
        .time = state.time,
        .price = price,
        .qty = t.qty,
        .pnl = t.pnl,
        .fee = fee_of(price, t.qty, rate),
    };

    if(done){
        uint64_t id = o->id;
        for(int i = 0; i < state.account->active.len; i++){
            if(state.account->active.items[i].id == id)
                { state.account->active.items[i] = state.account->active.items[--state.account->active.len]; break; }
        }
    }

    // reduce only with nothing left to reduce -> nothing traded
    if(t.qty > 0) PUSH(state.account->fills, fill);

    // a flip is 2 fills (close old and open new. each with its own fee)
    if(t.flip_id){
        fill.position_id = t.flip_id;
        fill.qty = t.flip_qty;
        fill.pnl = 0;
        fill.fee = fee_of(price, t.flip_qty, rate);
        PUSH(state.account->fills, fill);
    }
}

trade close_linked(order *order, double qty, double price){
    for(int i = 0; i < state.account->open.len; i++){
        position *p = &state.account->open.items[i];
        if(p->id != order->position_id) continue;

        uint8_t reason = order->close_reason       ? order->close_reason
                       : order->type == TYPE_STOP  ? CLOSE_REASON_STOP_LOSS
                       : order->type == TYPE_LIMIT ? CLOSE_REASON_TAKE_PROFIT
                                                   : CLOSE_REASON_MANUAL;
        return close_position(p, qty, price, reason);
    }
    return (trade){0};
}

trade net(order *order, double qty, double price){
    for(int i = 0; i < state.account->open.len; i++){
        position *p = &state.account->open.items[i];

        if(p->side == order->side) {
            //add on to existing postion
            if(order->reduce_only) return (trade){0};
            p->price = ((p->price * p->remaining_qty) + (price * qty)) / (p->remaining_qty + qty);
            p->remaining_qty += qty;
            p->total_qty += qty;
            p->updated_at = state.time;
            return (trade){.id = p->id, .qty = qty};
        }else{
            //cancel out existing position, flip with left overs
            double leftover = qty - p->remaining_qty;
            uint8_t reason = order->type == TYPE_MARKET ? CLOSE_REASON_MARKET : CLOSE_REASON_ORDER;
            trade t = close_position(p, qty, price, reason);

            if(leftover > 0 && !order->reduce_only){
                t.flip_id = open_position(order, leftover, price);
                t.flip_qty = leftover;
            }
            return t;
        }
    }
    if(order->reduce_only) return (trade){0};
    return (trade){.id = open_position(order, qty, price), .qty = qty};
}

trade hedge(order *order, double qty, double price){
    for(int i = 0; i < state.account->open.len; i++){
        position *p = &state.account->open.items[i];
        if(p->order_id != order->id) continue;

        p->price = ((p->price * p->remaining_qty) + (price * qty)) / (p->remaining_qty + qty);
        p->remaining_qty += qty;
        p->total_qty += qty;
        p->updated_at = state.time;
        return (trade){.id = p->id, .qty = qty};
    }
    return (trade){.id = open_position(order, qty, price), .qty = qty};
}

trade close_position(position *pos, double qty, double price, uint8_t reason){
    double remove_qty = qty > pos->remaining_qty ? pos->remaining_qty : qty;

    int dir = pos->side == SIDE_LONG ? 1 : -1;
    double gross_pnl = dir * (price - pos->price) * remove_qty;

    gross_pnl *= state.mult;

    double net_pnl = gross_pnl;

    pos->remaining_qty -= remove_qty;
    pos->status = POSITION_STATUS_PARTIALLY_CLOSED;
    state.account->balance += net_pnl;

    uint64_t id = pos->id;
    if(pos->remaining_qty <= 0){
        pos->status = POSITION_STATUS_CLOSED;
        pos->close_reason = reason;
        pos->closed_at = state.time;
        pos->unrealized = 0;

        // cancel its sl/tp, removed next bar in promote orders
        for(int i = 0; i < state.account->active.len; i++){
            order *c = &state.account->active.items[i];
            if(c->position_id != id || c->status == ORDER_STATUS_FILLED) continue;
            c->status = ORDER_STATUS_CANCELED;
            c->canceled_at = state.time;
        }

        PUSH(state.account->closed, *pos);
        // pos point into open.items so idx is just pointer diff
        remove_at(&state.account->open, (int)(pos - state.account->open.items));
    }

    return (trade){.id = id, .pnl = net_pnl, .qty = remove_qty};
}

uint64_t open_position(order *order, double qty, double price){
    position new_position = {
        .id = ++state.position_ids,
        .order_id = order->id,
        .price = price,
        .starting_qty = qty,
        .total_qty = qty,
        .remaining_qty = qty,
        .side = order->side,
        .status = POSITION_STATUS_OPEN,
        .type = order->type,
        .tag = order->tag,
        .opened_at = state.time,
        .updated_at = state.time,
        .closed_at = 0,
    };
    memcpy(new_position.symbol, order->symbol, sizeof(new_position.symbol));

    PUSH(state.account->open, new_position);
    return new_position.id;
}

double margin(double qty, double price){
    struct symbol_config *s = &state.account->symbol;
    return s->initial_margin ? qty * s->initial_margin : qty * price * s->multiplier * s->initial / 100;
}

bool margin_ok(uint8_t side, double qty, double price, order *self){
    struct account *a = state.account;
    struct symbol_config *s = &a->symbol;
    if(a->equity <= 0) return false;

    bool unlimited = !s->initial && !s->initial_margin;
    if(unlimited && s->shortable) return true;

    // 1.only the part past the opposite direction will add exposure
    double add = qty;
    if(state.mode == MODE_NETTING){
        for(int i = 0; i < a->open.len; i++){
            position *p = &a->open.items[i];
            if(p->side != side) add = qty > p->remaining_qty ? qty - p->remaining_qty : 0;
        }
    }
    if(add <= 0) return true;
    if(side == SIDE_SHORT && !s->shortable) return false;
    if(unlimited) return true;

    // 2. check room for this one + its fee
    double fee = fee_of(price, qty, state.taker);
    return free_margin(self) - margin(add, price) - fee >= 0;
}

// equity - margin used by open positions + pending entries (self skipped)
static inline double free_margin(order *self){
    struct account *a = state.account;
    double used = 0;
    for(int i = 0; i < a->open.len; i++) used += margin(a->open.items[i].remaining_qty, state.price);
    for(int i = 0; i < a->active.len; i++){
        order *o = &a->active.items[i];
        if(o == self || o->parent_id || o->position_id || o->reduce_only) continue;
        if(o->status != ORDER_STATUS_NEW && !can_fill(o)) continue;
        used += margin(o->qty - o->qty_filled, o->price);
    }
    return a->equity - used;
}

double engine_free_margin(void){
    return free_margin(NULL);
}

uint64_t buy_market(struct account *a, double qty, char *symbol){
    if(!margin_ok(SIDE_LONG, qty, state.price, NULL)) return 0;
    order new_order = {
        .id = ++state.id_count,
        .status = ORDER_STATUS_NEW,
        .price = state.price,
        .stop_price = state.price,
        .fill_price = state.price,
        .qty = qty,
        .qty_filled = 0,
        .side = SIDE_LONG,
        .type = TYPE_MARKET,
        .placed_at = state.time,
    };

    snprintf(new_order.symbol, sizeof new_order.symbol, "%s", symbol);
    PUSH(state.account->active, new_order);

    return new_order.id;
}

uint64_t sell_market(struct account *a, double qty, char *symbol){
    if(!margin_ok(SIDE_SHORT, qty, state.price, NULL)) return 0;
    order new_order = {
        .id = ++state.id_count,
        .status = ORDER_STATUS_NEW,
        .price = state.price,
        .stop_price = state.price,
        .fill_price = state.price,
        .qty = qty,
        .qty_filled = 0,
        .side = SIDE_SHORT,
        .type = TYPE_MARKET,
        .placed_at = state.time,
    };

    snprintf(new_order.symbol, sizeof new_order.symbol, "%s", symbol);
    PUSH(state.account->active, new_order);
    return new_order.id;
}

uint64_t buy_limit(struct account *a, double price, double qty, char *symbol){
    if(!margin_ok(SIDE_LONG, qty, price, NULL)) return 0;
    order new_order = {
        .id = ++state.id_count,
        .status = ORDER_STATUS_NEW,
        .price = price,
        .stop_price = price,
        .fill_price = price,
        .qty = qty,
        .qty_filled = 0,
        .side = SIDE_LONG,
        .type = TYPE_LIMIT,
        .placed_at = state.time,
    };

    snprintf(new_order.symbol, sizeof new_order.symbol, "%s", symbol);
    PUSH(state.account->active, new_order);
    return new_order.id;
}

uint64_t sell_limit(struct account *a, double price, double qty, char *symbol){
    if(!margin_ok(SIDE_SHORT, qty, price, NULL)) return 0;
    order new_order = {
        .id = ++state.id_count,
        .status = ORDER_STATUS_NEW,
        .price = price,
        .stop_price = price,
        .fill_price = price,
        .qty = qty,
        .qty_filled = 0,
        .side = SIDE_SHORT,
        .type = TYPE_LIMIT,
        .placed_at = state.time,
    };

    snprintf(new_order.symbol, sizeof new_order.symbol, "%s", symbol);
    PUSH(state.account->active, new_order);
    return new_order.id;
}

//consolidate these 2 into 1? (todo)
uint64_t attach_sl(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side, char symbol[16]){
    uint64_t id = ++state.id_count;
    if(oco_id > 0) for(int i = 0; i < a->active.len; i++) if(a->active.items[i].id == oco_id) { a->active.items[i].oco_id = id; break; }

    order new_order = {
        .id = id,
        .parent_id = parent_id,
        .oco_id = oco_id,
        .reduce_only = true,
        .status = ORDER_STATUS_HELD,
        .price = price,
        .stop_price = price,
        .fill_price = price,
        .qty = qty,
        .qty_filled = 0,
        .side = side,
        .type = TYPE_STOP,
        .placed_at = state.time,
    };

    snprintf(new_order.symbol, sizeof new_order.symbol, "%s", symbol);
    PUSH(state.account->active, new_order);

    return id;
}

uint64_t attach_tp(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side, char symbol[16]){
    uint64_t id = ++state.id_count;
    if(oco_id > 0) for(int i = 0; i < a->active.len; i++) if(a->active.items[i].id == oco_id) { a->active.items[i].oco_id = id; break; }

    order new_order = {
        .id = id,
        .parent_id = parent_id,
        .oco_id = oco_id,
        .reduce_only = true,
        .status = ORDER_STATUS_HELD,
        .price = price,
        .stop_price = price,
        .fill_price = price,
        .qty = qty,
        .qty_filled = 0,
        .side = side,
        .type = TYPE_LIMIT,
        .placed_at = state.time,
    };

    snprintf(new_order.symbol, sizeof new_order.symbol, "%s", symbol);
    PUSH(state.account->active, new_order);
    return id;
}

void close_position_request(struct account *a, uint64_t id){
    request_close(a, id, CLOSE_REASON_NONE);
}

void request_close(struct account *a, uint64_t id, uint8_t reason){
    position *pos = NULL;
    for(int i = 0; i < a->open.len; i++) if(a->open.items[i].id == id) { pos = &a->open.items[i]; break;}
    if(!pos) { return; }

    // already closing it
    for(int i = 0; i < a->active.len; i++){
        order *o = &a->active.items[i];
        if(o->position_id == id && o->type == TYPE_MARKET && o->status != ORDER_STATUS_CANCELED) return;
    }

    // reduce only market order for this position. closes at next open
    order new_order = {
        .id = ++state.id_count,
        .position_id = id,
        .reduce_only = true,
        .status = ORDER_STATUS_NEW,
        .price = state.price,
        .stop_price = state.price,
        .fill_price = state.price,
        .qty = pos->remaining_qty,
        .qty_filled = 0,
        .side = pos->side == SIDE_LONG ? SIDE_SHORT : SIDE_LONG,
        .type = TYPE_MARKET,
        .close_reason = reason,
        .placed_at = state.time,
    };
    memcpy(new_order.symbol, pos->symbol, sizeof(new_order.symbol));

    PUSH(a->active, new_order);
}

void remove_at(position_list *l, int i){
    l->items[i] = l->items[--l->len];
}
