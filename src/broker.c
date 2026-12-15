#include "broker.h"
#include "trading_types.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t buy_market(struct account *a, double qty);
static uint64_t sell_market(struct account *a, double qty);
static uint64_t buy_limit(struct account *, double price, double qty);
static uint64_t sell_limit(struct account *, double price, double qty);
static uint64_t attach_sl(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side);
static uint64_t attach_tp(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side);
static void close_position(struct account *a, uint64_t id);
void equity(struct account *a);
char *as_json(const char *tag);

struct account init_account(struct config *c){
    return (struct account){
        .start_balance     = c->balance,
        .balance           = c->balance,
        .equity            = c->balance,
        .symbol            = c->symbol,
        .open              = (position_list){ .items = malloc(sizeof(position) * 16), .cap = 16, .len = 0 },
        .closed            = (position_list){ .items = malloc(sizeof(position) * 16), .cap = 16, .len = 0 },
        .active            = (order_list){ .items = malloc(sizeof(order) * 16), .cap = 16, .len = 0 },
        .fills             = (fill_list){ .items = malloc(sizeof(fill) * 16), .cap = 16, .len = 0 },
        .buy_market        = buy_market,
        .sell_market       = sell_market,
        .buy_limit         = buy_limit,
        .sell_limit        = sell_limit,
        .attach_sl         = attach_sl,
        .attach_tp         = attach_tp,
        .close_position    = close_position,
        .calculate_equity  = equity,
    };
}

void equity(struct account *a){
    double equity = a->balance;
    for(int i = 0; i < a->open.len; i++) equity += a->open.items[i].unrealized;
    a->equity = equity;
}

static uint64_t buy_market(struct account *a, double qty){
    return a->me.buy_market(a, qty, a->symbol.name);
}
static uint64_t sell_market(struct account *a,double qty){
    return a->me.sell_market(a, qty, a->symbol.name);
}
static uint64_t buy_limit(struct account *a, double price, double qty){
    return a->me.buy_limit(a, price, qty, a->symbol.name);
}
static uint64_t sell_limit(struct account *a, double price, double qty){
    return a->me.sell_limit(a, price, qty, a->symbol.name);
}

static uint64_t attach_sl(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side){
    return a->me.attach_sl(a, parent_id, oco_id, price, qty, side, a->symbol.name);
}
static uint64_t attach_tp(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side){
    return a->me.attach_tp(a, parent_id, oco_id, price, qty, side, a->symbol.name);
}

static void close_position(struct account *a, uint64_t id){
    a->me.close_position(a, id);
}

void destroy_account(struct account *a){
    free(a->open.items);
    free(a->closed.items);
    free(a->active.items);
    free(a->fills.items);
    free(a->equity_history);
    for(int i = 0; i < a->tags.len; i++) free(a->tags.items[i]);
    free(a->tags.items);
}

void tag_order(struct account *a, uint64_t id, const char *tag){
    if(!id || !tag) return;
    for(int i = a->active.len - 1; i >= 0; i--){
        if(a->active.items[i].id != id) continue;
        if(a->tags.len == a->tags.cap){
            a->tags.cap = a->tags.cap ? a->tags.cap * 2 : 16;
            a->tags.items = realloc(a->tags.items, sizeof *a->tags.items * a->tags.cap);
        }
        a->tags.items[a->tags.len++] = as_json(tag);
        a->active.items[i].tag = a->tags.len;
        return;
    }
}

// json from js/lua or text from c to json string
char *as_json(const char *tag){
    if(tag[0] && strchr("{[\"-0123456789", tag[0])) return strdup(tag);
    char *out = malloc(strlen(tag) * 6 + 3), *o = out;
    *o++ = '"';
    for(; *tag; tag++){
        unsigned char ch = *tag;
        if(ch == '"' || ch == '\\'){ *o++ = '\\'; *o++ = ch; }
        else if(ch < 0x20) o += sprintf(o, "\\u%04x", ch);
        else *o++ = ch;
    }
    *o++ = '"';
    *o = 0;
    return out;
}

const char *tag_text(struct account *a, uint32_t tag){
    return tag ? a->tags.items[tag - 1] : NULL;
}
