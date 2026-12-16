#include "config.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

double number(cJSON *o, const char *key, double def);
int check_keys(const char *path, cJSON *o, const char **keys);
int read_market(const char *path, cJSON *s, struct symbol_config *c);

const char *config_keys[] = { "balance", "symbols", NULL };
const char *symbol_keys[] = {
    "market", "maker", "taker", "commission", "slippage", "slippage_points", "volume_pct", "multiplier", "tick", "leverage", "initial", "maintenance",
    "initial_margin", "maintenance_margin", "shortable", NULL
};
const char *market_names[] = { "none", "spot", "perp", "stock", "forex", "future", NULL };

struct config default_config(void){
    return (struct config){
        .balance = 10000,
        .symbol = { .name = "symbol", .market = MARKET_NONE, .multiplier = 1, .shortable = true },
    };
}

int read_config(const char *path, struct config *c){
    FILE *f = fopen(path, "rb");
    if(!f){ perror(path); return 1; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    char *buf = malloc(len + 1);
    size_t got = fread(buf, 1, len, f);
    buf[got] = 0;
    fclose(f);

    cJSON *root = cJSON_Parse(buf);
    if(!root){
        fprintf(stderr, "%s: bad json near \"%.20s\"\n", path, cJSON_GetErrorPtr());
        free(buf);
        return 1;
    }
    free(buf);

    int err = check_keys(path, root, config_keys);
    c->balance = number(root, "balance", c->balance);

    // 1 symbol per run for now
    cJSON *symbols = cJSON_GetObjectItem(root, "symbols");
    cJSON *s = symbols ? symbols->child : NULL;
    if(s){
        err |= check_keys(path, s, symbol_keys);
        snprintf(c->symbol.name, sizeof c->symbol.name, "%s", s->string);
        c->symbol.maker = number(s, "maker", c->symbol.maker);
        c->symbol.taker = number(s, "taker", c->symbol.taker);
        c->symbol.commission = number(s, "commission", c->symbol.commission);
        if(c->symbol.commission < 0){
            fprintf(stderr, "%s: commission must be >= 0\n", path);
            err = 1;
        }
        c->symbol.slippage = number(s, "slippage", c->symbol.slippage);
        c->symbol.slippage_points = number(s, "slippage_points", c->symbol.slippage_points);
        c->symbol.volume_pct = number(s, "volume_pct", c->symbol.volume_pct);
        if(c->symbol.volume_pct < 0 || c->symbol.volume_pct > 100){
            fprintf(stderr, "%s: volume_pct must be 0..100\n", path);
            err = 1;
        }
        err |= read_market(path, s, &c->symbol);
    }

    cJSON_Delete(root);
    return err;
}

int read_market(const char *path, cJSON *s, struct symbol_config *c){
    cJSON *m = cJSON_GetObjectItem(s, "market");
    if(m){
        const char *name = cJSON_GetStringValue(m);
        int found = -1;
        for(int i = 0; name && market_names[i]; i++) if(strcmp(name, market_names[i]) == 0) found = i;
        if(found < 0){
            fprintf(stderr, "%s: unknown market (none, spot, perp, stock, forex, future)\n", path);
            return 1;
        }
        c->market = found;
    }

    // use preset from "market" by default
    switch(c->market){
        case MARKET_SPOT:   c->initial = 100;      c->maintenance = 0;   c->shortable = false; break;
        case MARKET_PERP:   c->initial = 10;       c->maintenance = 0.4; c->shortable = true;  break;
        case MARKET_STOCK:  c->initial = 50;       c->maintenance = 25;  c->shortable = true;  break;
        case MARKET_FOREX:  c->initial = 100 / 30.0; c->maintenance = 100 / 60.0; c->shortable = true; break;
        case MARKET_FUTURE: c->shortable = true; break;
    }

    double leverage = number(s, "leverage", 0);
    if(cJSON_GetObjectItem(s, "leverage") && leverage < 1){
        fprintf(stderr, "%s: leverage must be >= 1\n", path);
        return 1;
    }
    if(leverage) c->initial = 100 / leverage;

    // and explicit keys override it
    c->initial = number(s, "initial", c->initial);
    c->maintenance = number(s, "maintenance", c->maintenance);
    c->initial_margin = number(s, "initial_margin", c->initial_margin);
    c->maintenance_margin = number(s, "maintenance_margin", c->initial_margin ? c->initial_margin : c->maintenance_margin);
    c->multiplier = number(s, "multiplier", c->multiplier);
    c->tick = number(s, "tick", c->tick);

    cJSON *sh = cJSON_GetObjectItem(s, "shortable");
    if(sh) c->shortable = cJSON_IsTrue(sh);

    if(c->market == MARKET_FUTURE && !c->initial_margin){
        fprintf(stderr, "%s: future needs \"initial_margin\" (per contract)\n", path);
        return 1;
    }
    if(c->tick < 0){
        fprintf(stderr, "%s: tick must be >= 0\n", path);
        return 1;
    }
    if(c->multiplier <= 0 || c->initial < 0 || c->maintenance < 0 || (c->initial && c->maintenance > c->initial)){
        fprintf(stderr, "%s: needs multiplier > 0, and 0 <= maintenance <= initial\n", path);
        return 1;
    }
    return 0;
}

double number(cJSON *o, const char *key, double def){
    cJSON *v = cJSON_GetObjectItem(o, key);
    return cJSON_IsNumber(v) ? v->valuedouble : def;
}

// typos
int check_keys(const char *path, cJSON *o, const char **keys){
    int err = 0;
    for(cJSON *k = o->child; k; k = k->next){
        int known = 0;
        for(int i = 0; keys[i]; i++) if(strcmp(k->string, keys[i]) == 0) known = 1;
        if(!known){
            fprintf(stderr, "%s: unknown key \"%s\"\n", path, k->string);
            err = 1;
        }
    }
    return err;
}
