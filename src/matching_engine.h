#pragma once
#include "data.h"

struct account;

struct matching_engine {
    uint64_t (*buy_market)(struct account *a, double qty, char *symbol);
    uint64_t (*sell_market)(struct account *a, double qty, char *symbol);
    uint64_t (*buy_limit)(struct account *a, double price, double qty, char *symbol);
    uint64_t (*sell_limit)(struct account *a, double price, double qty, char *symbol);
    uint64_t (*attach_sl)(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side, char symbol[16]);
    uint64_t (*attach_tp)(struct account *a, uint64_t parent_id, uint64_t oco_id, double price, double qty, uint8_t side, char symbol[16]);
    void (*close_position)(struct account *a, uint64_t id);
};

struct matching_engine matching_engine_init(struct account *account);
void seek(struct account *a, uint64_t time, struct data *data, int idx);
double engine_free_margin(void);
