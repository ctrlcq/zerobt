#include "config.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

double number(cJSON *o, const char *key, double def);
int check_keys(const char *path, cJSON *o, const char **keys);

const char *config_keys[] = { "balance", "symbols", NULL };
const char *symbol_keys[] = { "maker", "taker", "slippage", NULL };

struct config default_config(void){
    return (struct config){
        .balance = 10000,
        .symbol = { .name = "symbol" },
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
        c->symbol.slippage = number(s, "slippage", c->symbol.slippage);
    }

    cJSON_Delete(root);
    return err;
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
