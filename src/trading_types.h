#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    POSITION_STATUS_CLOSED,
    POSITION_STATUS_PARTIALLY_CLOSED,
    POSITION_STATUS_OPEN,
};

enum {
    TYPE_MARKET,
    TYPE_LIMIT,
    TYPE_STOP,
    TYPE_STOP_LIMIT,
};

enum {
    SIDE_LONG,
    SIDE_SHORT,
};

enum {
    ORDER_STATUS_NEW,
    ORDER_STATUS_HELD,
    ORDER_STATUS_PENDING,
    ORDER_STATUS_PARTIALLY_FILLED,
    ORDER_STATUS_FILLED,
    ORDER_STATUS_CANCELED,
};

enum {
    CLOSE_REASON_NONE,
    CLOSE_REASON_ORDER,
    CLOSE_REASON_MARKET,
    CLOSE_REASON_MANUAL,
    CLOSE_REASON_STOP_LOSS,
    CLOSE_REASON_TAKE_PROFIT,
    CLOSE_REASON_LIQUIDATED,
};

typedef struct {
    uint64_t id;
    uint64_t order_id;
    double price;
    double starting_qty;
    double total_qty;
    double remaining_qty;
    uint8_t side;
    uint8_t status;
    uint8_t type;
    uint8_t close_reason;
    char symbol[16];
    uint32_t tag;
    double unrealized;
    uint64_t opened_at, updated_at, closed_at;
} position;

typedef struct {
    uint64_t id;
    double price;
    double stop_price;
    double fill_price;
    double qty;
    double qty_filled;
    uint8_t side;
    uint8_t status;
    uint8_t type;
    uint8_t close_reason;
    uint32_t tag;
    uint64_t parent_id;
    uint64_t position_id;
    uint64_t oco_id;
    bool reduce_only;
    uint64_t activated_at;
    double activated_price;
    char symbol[16];
    uint64_t placed_at, updated_at, filled_at, canceled_at;
} order;

typedef struct {
    uint64_t order_id, position_id;
    uint64_t time;
    double price, qty;
    uint8_t side;
    double pnl; //realized pnl, 0 if this fill opened/added
    double fee;
} fill;
