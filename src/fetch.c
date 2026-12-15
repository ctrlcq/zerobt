#include "fetch.h"
#include "data.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdbool.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>

#define URL "https://data.binance.vision/data"

struct fetch {
    const char *market, *symbol, *interval;
    int from_y, from_m, to_y, to_m;
    bool funding;
};

typedef struct { double (*rows)[6]; size_t len, cap; } rows;

int fetch(struct fetch *f, const char *out);
int parse_args(struct fetch *f, const char *from, const char *to);
int get_month(struct fetch *f, int y, int m, char *zip, size_t n);
int read_zip(const char *zip, rows *r);
int write_rows(const char *path, rows *r);
int write_funding(const char *path, rows *r);
void default_out(struct fetch *f, char *path, size_t n);
int duka_args(const char *sym, const char *interval, const char *from, const char *to, const char *out, double point, char *path, size_t n, bool cached);

int fetch_main(int argc, char **argv){
    struct fetch f = { .market = "spot" };
    const char *pos[5] = {0}, *out = NULL;
    double point = 0;

    int n = 0;
    for(int i = 1; i < argc; i++){
        if(strcmp(argv[i], "--market") == 0 && i + 1 < argc) f.market = argv[++i];
        else if(strcmp(argv[i], "--out") == 0 && i + 1 < argc) out = argv[++i];
        else if(strcmp(argv[i], "--point") == 0 && i + 1 < argc) point = atof(argv[++i]);
        else if(n < 5) pos[n++] = argv[i];
    }
    char path[1024];
    if(n >= 4 && strcmp(pos[0], "dukascopy") == 0) return duka_args(pos[1], pos[2], pos[3], pos[4], out, point, path, sizeof path, false);
    if(n < 4 || strcmp(pos[0], "binance") != 0){
        fprintf(stderr, "usage: zbt fetch binance SYMBOL INTERVAL|funding FROM [TO] [--market spot|um] [--out file.bin|csv]\n"
                        "       zbt fetch dukascopy SYMBOL INTERVAL FROM [TO] [--point n] [--out file.bin]\n"
                        "  e.g. zbt fetch binance BTCUSDT 1h 2025-01 2025-06\n"
                        "       zbt fetch binance BTCUSDT funding 2020-01 2024-12 --market um\n"
                        "       zbt fetch dukascopy EURUSD 1h 2020-01 2024-12\n"
                        "       zbt fetch dukascopy USATECHIDXUSD 15m 2024-01\n");
        return 1;
    }

    f.symbol = pos[1];
    f.interval = pos[2];
    if(parse_args(&f, pos[3], pos[4])) return 1;

    if(!out){ default_out(&f, path, sizeof path); out = path; }
    return fetch(&f, out);
}

int fetch_spec(const char *spec, char *path, size_t n){
    char buf[256];
    snprintf(buf, sizeof buf, "%s", spec);
    char *part[5] = {0};

    int k = 0;
    for(char *s = strtok(buf, ":"); s && k < 5; s = strtok(NULL, ":")) part[k++] = s;
    if(k < 4){
        fprintf(stderr, "%s: expected binance:SYMBOL:INTERVAL:FROM[:TO] or dukascopy:SYMBOL:INTERVAL:FROM[:TO]\n", spec);
        return 1;
    }
    if(strcmp(part[0], "dukascopy") == 0) return duka_args(part[1], part[2], part[3], part[4], NULL, 0, path, n, true);

    struct fetch f = {
        .market = strcmp(part[0], "binance-um") == 0 ? "um" : "spot",
        .symbol = part[1],
        .interval = part[2],
    };
    if(parse_args(&f, part[3], part[4])) return 1;

    // since hist data never changes, a built.bin is final
    default_out(&f, path, n);
    if(access(path, F_OK) == 0) return 0;
    return fetch(&f, path);
}

int parse_args(struct fetch *f, const char *from, const char *to){
    if(strcmp(f->market, "spot") != 0 && strcmp(f->market, "um") != 0){
        fprintf(stderr, "unknown market %s (spot, um)\n", f->market);
        return 1;
    }
    f->funding = strcmp(f->interval, "funding") == 0;
    if(f->funding && strcmp(f->market, "um") != 0){
        fprintf(stderr, "funding is only on perps (--market um / binance-um:)\n");
        return 1;
    }
    // they end up in shell commands
    if(!*f->symbol || !only(f->symbol, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") || strlen(f->symbol) > 20){
        fprintf(stderr, "bad symbol %s (like BTCUSDT)\n", f->symbol);
        return 1;
    }
    if(!f->funding && (!*f->interval || !only(f->interval, "0123456789smhdwM") || strlen(f->interval) > 4)){
        fprintf(stderr, "bad interval %s (like 1m, 1h, 1d)\n", f->interval);
        return 1;
    }
    if(!parse_month(from, &f->from_y, &f->from_m) || !parse_month(to ? to : from, &f->to_y, &f->to_m)){
        fprintf(stderr, "bad month (YYYY-MM)\n");
        return 1;
    }
    if(f->to_y * 12 + f->to_m < f->from_y * 12 + f->from_m){
        fprintf(stderr, "end month is before the start\n");
        return 1;
    }
    return 0;
}

int fetch(struct fetch *f, const char *out){
    rows r = {0};
    int err = 0;
    // months since year 0
    int from = f->from_y * 12 + f->from_m - 1, to = f->to_y * 12 + f->to_m - 1;
    for(int k = from; k <= to; k++){
        char zip[1024];
        if((err = get_month(f, k / 12, k % 12 + 1, zip, sizeof zip))) break;
        if((err = read_zip(zip, &r))) break;
    }
    if(!err) err = f->funding ? write_funding(out, &r) : write_rows(out, &r);
    if(!err) printf("wrote %s: %zu %s\n", out, r.len, f->funding ? "rates" : "bars");
    free(r.rows);
    return err;
}

int get_month(struct fetch *f, int y, int m, char *zip, size_t n){
    char dir[1024], name[128];

    snprintf(dir, sizeof dir, "%s/binance/%s/%s/%s", cache_dir(), f->market, f->symbol, f->interval);
    snprintf(name, sizeof name, "%s-%s-%04d-%02d.zip", f->symbol, f->funding ? "fundingRate" : f->interval, y, m);
    snprintf(zip, n, "%s/%s", dir, name);
    if(strchr(dir, '\'')){
        fprintf(stderr, "%s: cache path can't contain '\n", dir);
        return 1;
    }
    if(mkdirs(dir)) return 1;

    const char *check = "cd '%s' && sha256sum --quiet --status -c '%s.CHECKSUM'";
    if(access(zip, F_OK) == 0 && shell(check, dir, name) == 0) return 0;

    // spot = spot/monthly/klines/SYM/1h, um = futures/um/monthly/klines/SYM/1h
    // funding = futures/um/monthly/fundingRate/SYM
    char url[512];
    const char *path = strcmp(f->market, "um") == 0 ? "futures/um" : "spot";
    if(f->funding) snprintf(url, sizeof url, URL "/%s/monthly/fundingRate/%s/%s", path, f->symbol, name);
    else snprintf(url, sizeof url, URL "/%s/monthly/klines/%s/%s/%s", path, f->symbol, f->interval, name);
    printf("downloading %s\n", name);
    fflush(stdout);
    // retry timeouts and 5xx except 404
    const char *curl = "curl -fsSL --retry 5 --connect-timeout 20 --speed-limit 1024 --speed-time 30";
    if(shell("%s -o '%s/%s' %s", curl, dir, name, url) ||
       shell("%s -o '%s/%s.CHECKSUM' %s.CHECKSUM", curl, dir, name, url)){
        fprintf(stderr, "no data for %s %s %04d-%02d on binance %s\n", f->symbol, f->interval, y, m, f->market);
        return 1;
    }
    if(shell(check, dir, name)){
        fprintf(stderr, "%s: checksum mismatch\n", zip);
        remove(zip);
        return 1;
    }
    return 0;
}

int read_zip(const char *zip, rows *r){
    char cmd[1100];
    snprintf(cmd, sizeof cmd, "unzip -p '%s'", zip);
    FILE *p = popen(cmd, "r");
    if(!p){ perror("unzip"); return 1; }

    char line[512];
    while(fgets(line, sizeof line, p)){
        // futures csvs have a header
        if(line[0] < '0' || line[0] > '9') continue;
        double row[6];
        char *s = line;
        for(int i = 0; i < 6; i++){
            row[i] = strtod(s, &s);
            if(*s == ',') s++;
        }
        // binance switched from ms to us timestamps in 2025
        row[0] = row[0] > 1e14 ? row[0] / 1e6 : row[0] / 1e3;

        if(r->len == r->cap){
            r->cap = r->cap ? r->cap * 2 : 1 << 16;
            r->rows = realloc(r->rows, sizeof *r->rows * r->cap);
        }
        memcpy(r->rows[r->len++], row, sizeof row);
    }
    if(pclose(p) != 0){
        fprintf(stderr, "%s: unzip failed\n", zip);
        return 1;
    }
    return 0;
}

int write_rows(const char *path, rows *r){
    struct data d = {0};
    if(alloc_data(&d, r->len)) return 1;
    for(size_t i = 0; i < r->len; i++){
        d.t[i] = r->rows[i][0];
        d.o[i] = r->rows[i][1];
        d.h[i] = r->rows[i][2];
        d.l[i] = r->rows[i][3];
        d.c[i] = r->rows[i][4];
        d.v[i] = r->rows[i][5];
    }
    int err = write_bin(path, &d);
    free_data(&d);
    return err;
}

int write_funding(const char *path, rows *r){
    FILE *f = fopen(path, "w");
    if(!f){ perror(path); return 1; }
    fprintf(f, "time,funding\n");
    for(size_t i = 0; i < r->len; i++) fprintf(f, "%.0f,%.10g\n", r->rows[i][0], r->rows[i][2]);
    if(fclose(f) != 0){
        fprintf(stderr, "%s: short write\n", path);
        return 1;
    }
    return 0;
}

// dukascopy
int duka_args(const char *sym, const char *interval, const char *from, const char *to, const char *out, double point, char *path, size_t n, bool cached){
    int fy, fm, ty, tm;
    if(!parse_month(from, &fy, &fm) || !parse_month(to ? to : from, &ty, &tm)){
        fprintf(stderr, "bad month (YYYY-MM)\n");
        return 1;
    }
    if(ty * 12 + tm < fy * 12 + fm){
        fprintf(stderr, "end month is before the start\n");
        return 1;
    }
    if(out) snprintf(path, n, "%s", out);
    else snprintf(path, n, "%s/dukascopy/%s-%s-%04d-%02d-%04d-%02d.bin", cache_dir(), sym, interval, fy, fm, ty, tm);
    if(cached && access(path, F_OK) == 0) return 0;
    return duka_fetch(sym, interval, fy, fm, ty, tm, point, path);
}

void default_out(struct fetch *f, char *path, size_t n){
    snprintf(path, n, "%s/binance/%s/%s-%s-%04d-%02d-%04d-%02d.%s", cache_dir(), f->market,
             f->symbol, f->interval, f->from_y, f->from_m, f->to_y, f->to_m, f->funding ? "csv" : "bin");
}

// $XDG_CACHE_HOME/zerobt / ~/.cache/zerobt
const char *cache_dir(void){
    static char dir[512];
    const char *xdg = getenv("XDG_CACHE_HOME");
    const char *home = getenv("HOME");
    if(xdg && *xdg) snprintf(dir, sizeof dir, "%s/zerobt", xdg);
    else snprintf(dir, sizeof dir, "%s/.cache/zerobt", home ? home : ".");
    return dir;
}

int mkdirs(const char *path){
    char p[1024];
    snprintf(p, sizeof p, "%s", path);
    for(char *s = p + 1; ; s++){
        if(*s != '/' && *s) continue;
        char c = *s;
        *s = 0;
        if(mkdir(p, 0755) != 0 && errno != EEXIST){ perror(p); return 1; }
        if(!c) return 0;
        *s = c;
    }
}

int shell(const char *fmt, ...){
    char cmd[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    return system(cmd);
}

bool only(const char *s, const char *allowed){
    return s[strspn(s, allowed)] == 0;
}

bool parse_month(const char *s, int *y, int *m){
    char end;
    return s && sscanf(s, "%4d-%2d%c", y, m, &end) == 2 && *y >= 2003 && *m >= 1 && *m <= 12;
}
