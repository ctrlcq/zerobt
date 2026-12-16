#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { MARKET_NONE, MARKET_SPOT, MARKET_PERP, MARKET_STOCK, MARKET_FOREX, MARKET_FUTURE };

struct symbol_config {
    char name[16];
    uint8_t market;
    double maker, taker;
    double commission;
    double slippage, slippage_points;
    // max % of bar volume filled per bar, 0 = unlimited
    double volume_pct;
    double multiplier;
    double tick;
    // % of notional, 0 = none
    double initial, maintenance;
    // fixed per contract (futures), 0 = use the % ones
    double initial_margin, maintenance_margin;
    bool shortable;
};

struct config {
    double balance;
    struct symbol_config symbol;
};

extern const char *market_names[];

struct config default_config(void);
int read_config(const char *path, struct config *c);
