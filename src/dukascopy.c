#include "fetch.h"
#include "data.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>

#define BUCKET "https://cfg-public-proper-wallaby.s3.eu-west-1.amazonaws.com"
#define DAY 86400

enum { GOT, FAILED, NO_DATA };

typedef struct { double (*rows)[6]; size_t len, cap; } bars;
typedef struct { struct tick *t; size_t len, cap; } ticks;

struct scale { const char *sym; double point; };
const struct scale scales[] = {
    { "XAUUSD", 1e3 }, { "XAGUSD", 1e3 }, { "XAUEUR", 1e3 }, { "XAGEUR", 1e3 },
    { "USATECHIDXUSD", 1e3 }, { "USATECHFIDXUSD", 1e3 }, { "USA500IDXUSD", 1e3 }, { "USA500FIDXUSD", 1e3 },
    { "USA500IDXEUR", 1e3 }, { "USA30IDXUSD", 1e3 }, { "USA30IDXEUR", 1e3 }, { "USSC2000IDXUSD", 1e3 },
    { "DOLLARIDXUSD", 1e3 }, { "DEUIDXEUR", 1e3 }, { "DEUIDXUSD", 1e3 }, { "GBRIDXGBP", 1e3 }, { "GBRIDXUSD", 1e3 },
    { "FRAIDXEUR", 1e3 }, { "FRAIDXUSD", 1e3 }, { "EUSIDXEUR", 1e3 }, { "ESPIDXEUR", 1e3 }, { "ITAIDXEUR", 1e3 },
    { "NLDIDXEUR", 1e3 }, { "CHEIDXCHF", 1e3 }, { "CHEIDXUSD", 1e3 }, { "PLNIDXPLN", 1e3 }, { "JPNIDXJPY", 1e3 },
    { "JPNIDXUSD", 1e3 }, { "HKGIDXHKD", 1e3 }, { "CHIIDXUSD", 1e3 }, { "AUSIDXAUD", 1e3 }, { "SGDIDXSGD", 1e3 },
    { "SOAIDXZAR", 1e2 }, { "VOLIDXUSD", 1e2 },
    { "BRENTCMDUSD", 1e3 }, { "BRENTFCMDUSD", 1e3 }, { "BRENTCMDEUR", 1e3 }, { "LIGHTCMDUSD", 1e3 }, { "LIGHTFCMDUSD", 1e3 },
    { "LIGHTCMDEUR", 1e3 }, { "DIESELCMDUSD", 1e3 }, { "DIESELFCMDUSD", 1e3 }, { "GASCMDUSD", 1e4 }, { "GASFCMDUSD", 1e4 },
    { "GASCMDEUR", 1e4 }, { "COPPERCMDUSD", 1e4 }, { "COPPERFCMDUSD", 1e4 }, { "XPTCMDUSD", 1e3 }, { "XPTFCMDUSD", 1e3 },
    { "XPDCMDUSD", 1e3 }, { "XPDFCMDUSD", 1e3 }, { "COCOACMDUSD", 1e3 }, { "SUGARCMDUSD", 1e3 }, { "CORNCMDUSX", 1e3 },
    { "WHEATCMDUSX", 1e3 }, { "SOYBEANCMDUSX", 1e3 }, { "COTTONCMDUSX", 1e3 }, { "OJUICECMDUSX", 1e3 },
    { "BTCUSD", 10 }, { "ETHUSD", 10 },
};

int get_day(const char *sym, int y, int m, int d, char *file, size_t n);
int read_ticks(const char *file, double day, double point, ticks *out);
int interval_secs(const char *s);
double point_of(const char *sym);
bool credentials(void);
uint32_t be32(const unsigned char *p);

int duka_fetch(const char *sym, const char *interval, int from_y, int from_m, int to_y, int to_m, double point, const char *out){
    // they end up in shell commands
    if(!*sym || strlen(sym) > 20 || !only(sym, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")){
        fprintf(stderr, "bad symbol %s (like EURUSD, XAUUSD, USATECHIDXUSD)\n", sym);
        return 1;
    }
    int secs = interval_secs(interval);
    if(secs <= 0 || DAY % secs != 0){
        fprintf(stderr, "bad interval %s (1m 5m 15m 1h 4h 1d, must fit a day evenly)\n", interval);
        return 1;
    }
    if(point <= 0) point = point_of(sym);
    if(point <= 0){
        fprintf(stderr, "no checked price scale for %s. fetch it once with --point N (price = stored integer / N,\n"
                        "  usually 1000 or 100000) and check the first price it prints against a chart\n", sym);
        return 1;
    }
    if(!credentials()) return 1;

    bars b = {0};
    ticks t = {0};
    double spread = 0, spread_pct = 0;
    size_t count = 0;
    int err = 0;

    // from the 1st of the first month to the 1st after the last month
    struct tm first = { .tm_year = from_y - 1900, .tm_mon = from_m - 1, .tm_mday = 1 };
    struct tm last = { .tm_year = to_y - 1900, .tm_mon = to_m, .tm_mday = 1 };
    time_t end = timegm(&last);
    int month = -1;
    for(time_t day = timegm(&first); day < end && !err; day += DAY){
        struct tm *g = gmtime(&day);
        int y = g->tm_year + 1900, m = g->tm_mon + 1, d = g->tm_mday;
        if(m != month){
            printf("dukascopy %s %04d-%02d\n", sym, y, m);
            fflush(stdout);
            month = m;
        }

        char file[1024];
        int got = get_day(sym, y, m, d, file, sizeof file);
        if(got == NO_DATA) continue;
        if(got == FAILED){ err = 1; break; }

        t.len = 0;
        if((err = read_ticks(file, (double)day, point, &t))) break;
        for(size_t i = 0; i < t.len; i++){
            double mid = (t.t[i].bid + t.t[i].ask) / 2;
            spread += t.t[i].ask - t.t[i].bid;
            spread_pct += (t.t[i].ask - t.t[i].bid) / mid;
        }
        count += t.len;

        // a bar never spans two days, so each day is turned into bars alone
        if(b.len + t.len > b.cap){
            b.cap = (b.len + t.len) * 2;
            b.rows = realloc(b.rows, sizeof *b.rows * b.cap);
        }
        b.len += ticks_to_bars(t.t, t.len, secs, b.rows + b.len);
    }

    if(!err && b.len == 0){
        fprintf(stderr, "no ticks for %s in %04d-%02d..%04d-%02d\n", sym, from_y, from_m, to_y, to_m);
        err = 1;
    }
    if(!err){
        struct data dd = {0};
        err = alloc_data(&dd, b.len);
        for(size_t i = 0; !err && i < b.len; i++){
            dd.t[i] = b.rows[i][0];
            dd.o[i] = b.rows[i][1];
            dd.h[i] = b.rows[i][2];
            dd.l[i] = b.rows[i][3];
            dd.c[i] = b.rows[i][4];
            dd.v[i] = b.rows[i][5];
        }
        if(!err) err = write_bin(out, &dd);
        free_data(&dd);
    }
    if(!err){
        time_t at = (time_t)b.rows[0][0];
        char when[32];
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", gmtime(&at));
        printf("wrote %s: %zu bars (mid price, volume = ticks), first open %.6g at %s\n", out, b.len, b.rows[0][1], when);
        // costs are the spread, half is paid on each fill
        int digits = (int)log10(point) + 1;
        printf("avg spread %.*f (%.4f%%), about --slip %.*fpt or --slip %.4f\n", digits, spread / count, spread_pct / count * 100,
               digits, spread / count / 2, spread_pct / count * 50);
    }
    free(b.rows);
    free(t.t);
    return err;
}

size_t ticks_to_bars(const struct tick *t, size_t n, int secs, double (*out)[6]){
    size_t len = 0;
    double slot = -1;
    for(size_t i = 0; i < n; i++){
        double mid = (t[i].bid + t[i].ask) / 2;
        double s = floor(t[i].t / secs) * secs;
        if(s != slot){
            slot = s;
            double *r = out[len++];
            r[0] = s;
            r[1] = r[2] = r[3] = r[4] = mid;
            r[5] = 1;
            continue;
        }
        double *r = out[len - 1];
        if(mid > r[2]) r[2] = mid;
        if(mid < r[3]) r[3] = mid;
        r[4] = mid;
        r[5]++;
    }
    return len;
}

// cached as is. no ticks = .none
int get_day(const char *sym, int y, int m, int d, char *file, size_t n){
    char dir[1024], none[1100], part[1100], code[1100];
    snprintf(dir, sizeof dir, "%s/dukascopy/%s/%04d/%02d", cache_dir(), sym, y, m - 1);
    snprintf(file, n, "%s/%02d_ticks.bi5", dir, d);
    snprintf(none, sizeof none, "%s/%02d_ticks.none", dir, d);
    if(strchr(dir, '\'')){
        fprintf(stderr, "%s: cache path can't contain '\n", dir);
        return FAILED;
    }
    if(access(file, F_OK) == 0) return GOT;
    if(access(none, F_OK) == 0) return NO_DATA;
    if(mkdirs(dir)) return FAILED;

    // month is 0-based
    snprintf(part, sizeof part, "%s.part", file);
    snprintf(code, sizeof code, "%s/.code", dir);
    char cmd[4096];
    snprintf(cmd, sizeof cmd, "curl -sS -o '%s' -w '%%{http_code}' -K - '" BUCKET "/%s/%04d/%02d/%02d_ticks.bi5' > '%s'",
             part, sym, y, m - 1, d, code);

    // key goes in through stdin
    FILE *p = popen(cmd, "w");
    if(!p){ perror("curl"); return FAILED; }
    fprintf(p, "user = \"%s:%s\"\naws-sigv4 = \"aws:amz:eu-west-1:s3\"\nheader = \"x-amz-request-payer: requester\"\n",
            getenv("AWS_ACCESS_KEY_ID"), getenv("AWS_SECRET_ACCESS_KEY"));
    // retry stalled or dropped downloads. except 404/403
    fprintf(p, "retry = 5\nretry-all-errors\nconnect-timeout = 20\nspeed-limit = 1024\nspeed-time = 30\n");
    const char *token = getenv("AWS_SESSION_TOKEN");
    if(token && *token) fprintf(p, "header = \"x-amz-security-token: %s\"\n", token);
    int failed = pclose(p) != 0;

    int http = 0;
    FILE *c = fopen(code, "r");
    if(c){
        if(fscanf(c, "%d", &http) != 1) http = 0;
        fclose(c);
    }
    remove(code);

    if(!failed && http == 200){
        if(rename(part, file) != 0){ perror(file); return FAILED; }
        return GOT;
    }
    remove(part);
    if(http == 404){
        // today or later may still get data
        time_t when = timegm(&(struct tm){ .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d });
        if(when < time(NULL) - 2 * DAY){
            FILE *f = fopen(none, "w");
            if(f) fclose(f);
        }
        return NO_DATA;
    }
    if(http == 403) fprintf(stderr, "dukascopy: access denied (403). check the AWS key and that it may read cfg-public-proper-wallaby (s3:GetObject + s3:ListBucket)\n");
    else fprintf(stderr, "dukascopy: %s %04d-%02d-%02d failed (http %d)\n", sym, y, m, d, http);
    return FAILED;
}

// tick = 20 bytes (big endian) (relative ms, ask, bid, ask vol, bid vol)
int read_ticks(const char *file, double day, double point, ticks *out){
    char cmd[1100];
    snprintf(cmd, sizeof cmd, "xz --format=lzma -dc '%s'", file);
    FILE *p = popen(cmd, "r");
    if(!p){ perror("xz"); return 1; }

    unsigned char rec[20];
    while(fread(rec, sizeof rec, 1, p) == 1){
        if(out->len == out->cap){
            out->cap = out->cap ? out->cap * 2 : 1 << 16;
            out->t = realloc(out->t, sizeof *out->t * out->cap);
        }
        out->t[out->len++] = (struct tick){
            .t = day + be32(rec) / 1000.0,
            .ask = be32(rec + 4) / point,
            .bid = be32(rec + 8) / point,
        };
    }
    if(pclose(p) != 0){
        fprintf(stderr, "%s: not a valid tick file, delete it and fetch again\n", file);
        return 1;
    }
    return 0;
}

// the table, or forex by the quote currency: yen and forint 3 decimals, koruna and baht 4, the rest 5. 0 = unknown
double point_of(const char *sym){
    for(size_t i = 0; i < sizeof scales / sizeof *scales; i++)
        if(strcmp(scales[i].sym, sym) == 0) return scales[i].point;

    const char *fx = "USD EUR GBP JPY CHF AUD NZD CAD SEK NOK DKK PLN SGD HKD ZAR MXN TRY CNH ILS HUF CZK THB RON";
    char base[4] = {0}, quote[4] = {0};
    if(strlen(sym) != 6) return 0;
    memcpy(base, sym, 3);
    memcpy(quote, sym + 3, 3);
    if(!strstr(fx, base) || !strstr(fx, quote)) return 0;
    if(!strcmp(quote, "JPY") || !strcmp(quote, "HUF")) return 1e3;
    if(!strcmp(quote, "CZK") || !strcmp(quote, "THB")) return 1e4;
    return 1e5;
}

// 1m 15m 1h 4h 1d -> seconds, 0 if not understood
int interval_secs(const char *s){
    char unit;
    int k;
    if(sscanf(s, "%d%c", &k, &unit) != 2 || k <= 0 || strlen(s) > 4) return 0;
    if(unit == 's') return k;
    if(unit == 'm') return k * 60;
    if(unit == 'h') return k * 3600;
    if(unit == 'd') return k * DAY;
    return 0;
}

bool credentials(void){
    const char *id = getenv("AWS_ACCESS_KEY_ID"), *key = getenv("AWS_SECRET_ACCESS_KEY");
    if(id && *id && key && *key && !strpbrk(id, "\"\\\n") && !strpbrk(key, "\"\\\n")) return true;
    fprintf(stderr, "dukascopy data is in a requester-pays aws bucket (a few cents per pair). to use it:\n"
                    "  1. make an aws account, then an iam user with s3:GetObject + s3:ListBucket on cfg-public-proper-wallaby\n"
                    "  2. create an access key for that user\n"
                    "  3. export AWS_ACCESS_KEY_ID and AWS_SECRET_ACCESS_KEY (fish: set -gx ...)\n");
    return false;
}

uint32_t be32(const unsigned char *p){
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
