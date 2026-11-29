#pragma once

struct symbol_config {
    char name[16];
    double maker, taker;
    double slippage;
};

struct config {
    double balance;
    struct symbol_config symbol;
};

struct config default_config(void);
int read_config(const char *path, struct config *c);
