#pragma once
#include "matching_engine.h"
#include "trading_types.h"
#include "config.h"
#include <stdint.h>

typedef struct { position *items; int len, cap; } position_list;
typedef struct { order *items; int len, cap; } order_list;
typedef struct { fill *items; int len, cap; } fill_list;
typedef struct { char **items; int len, cap; } tag_list;

struct account {
    double start_balance, balance;
    double equity;
    struct symbol_config symbol;

    position_list open;
    position_list closed;
    order_list active;
    fill_list fills;
    tag_list tags;
    // order_list done; (todo future maybe...)

    int32_t equity_history_length;
    double *equity_history;
    int32_t bars_in_market;

    //lets just put it here for now (todo)
    struct matching_engine me;

    uint64_t (*buy_market)(struct account *, double qty);
    uint64_t (*sell_market)(struct account *, double qty);
    uint64_t (*buy_limit)(struct account *, double price, double qty);
    uint64_t (*sell_limit)(struct account *, double price, double qty);
    uint64_t (*attach_sl)(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side);
    uint64_t (*attach_tp)(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side);
    void (*close_position)(struct account *, uint64_t id);
    void (*calculate_equity)(struct account *a);
    void (*calculate_balance)(struct account *a);
};

struct account init_account(struct config *c);
void destroy_account(struct account *a);
void tag_order(struct account *a, uint64_t id, const char *tag);
const char *tag_text(struct account *a, uint32_t tag);
