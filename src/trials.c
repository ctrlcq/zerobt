#include "trials.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <limits.h>
#include <libgen.h>
#include <time.h>

#define HEADER "date\tkind\tstrategy\thash\tdata\tfrom\tto\tbars\tsettings\ttrials\tresult\n"

struct trial {
    char settings[512];
    char result[1024];
    int count;
    bool holdout;
    double from, to;
    uint32_t bars;
} trial = { .count = 1 };

typedef struct { uint64_t hash; int count; } seen;

void append(char *buf, size_t size, const char *fmt, va_list ap);
uint64_t fnv(uint64_t h, const void *p, size_t n);
uint64_t fnv_file(uint64_t h, const char *path);
void shown_path(const char *ledger, const char *strategy, char *out, size_t n);
void date(double t, char *out, size_t n);
int count_trials(const char *ledger, uint64_t hash, int *before);
int holdout_runs(const char *ledger, const char *name);
int by_hash(const void *a, const void *b);
void no_tabs(char *s);

void trial_setting(const char *fmt, ...){
    va_list ap;
    va_start(ap, fmt);
    append(trial.settings, sizeof trial.settings, fmt, ap);
    va_end(ap);
}

void trial_result(const char *fmt, ...){
    va_list ap;
    va_start(ap, fmt);
    append(trial.result, sizeof trial.result, fmt, ap);
    va_end(ap);
}

void trial_count(int n){
    trial.count = n > 0 ? n : 1;
}

void trial_span(double from, double to, uint32_t bars){
    trial.from = from;
    trial.to = to;
    trial.bars = bars;
}

// space separated
void append(char *buf, size_t size, const char *fmt, va_list ap){
    size_t len = strlen(buf);
    if(len && len + 1 < size) buf[len++] = ' ', buf[len] = 0;
    if(len < size) vsnprintf(buf + len, size - len, fmt, ap);
}

int trial_log(const char *kind, const char *strategy, const char *data_arg, const char *config, struct data *d){
    const char *env = getenv("ZBT_TRIALS");
    if(!trial.bars && d){
        trial.from = d->length ? d->t[0] : 0;
        trial.to = d->length ? d->t[d->length - 1] : 0;
        trial.bars = d->length;
    }
    if(!env || !*env || !trial.bars) return 0;

    char ledger[PATH_MAX];
    const char *home = getenv("HOME");
    if(env[0] == '~' && env[1] == '/' && home) snprintf(ledger, sizeof ledger, "%s%s", home, env + 1);
    else snprintf(ledger, sizeof ledger, "%s", env);

    char from[16], to[16], name[PATH_MAX], kind_s[32];
    date(trial.from, from, sizeof from);
    date(trial.to, to, sizeof to);
    shown_path(ledger, strategy, name, sizeof name);
    snprintf(kind_s, sizeof kind_s, "%s%s", trial.holdout ? "holdout-" : "", kind);
    no_tabs(trial.settings);
    no_tabs(trial.result);

    // same code + data + settings is the same trial
    uint64_t h = 0xcbf29ce484222325;
    h = fnv_file(h, strategy);
    if(config) h = fnv_file(h, config);
    h = fnv(h, kind, strlen(kind));
    h = fnv(h, data_arg, strlen(data_arg));

    if(data_arg[0] == '@') h = fnv_file(h, data_arg + 1);
    h = fnv(h, &trial.from, sizeof(double));
    h = fnv(h, &trial.to, sizeof(double));
    h = fnv(h, &trial.bars, sizeof trial.bars);
    h = fnv(h, trial.settings, strlen(trial.settings));

    // the holdout is spent after one run of a strategy, changed code or not
    int used = trial.holdout ? holdout_runs(ledger, name) : 0;
    fflush(stdout);
    if(used) fprintf(stderr, "\033[1;31mwarning: %s already ran on the holdout %d time%s. this run isn't out of sample anymore\033[0m\n",
                     name, used, used == 1 ? "" : "s");

    FILE *f = fopen(ledger, "a");
    if(!f){ perror(ledger); return 1; }
    if(ftell(f) == 0) fputs(HEADER, f);

    time_t now = time(NULL);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M", localtime(&now));
    fprintf(f, "%s\t%s\t%s\t%016llx\t%s\t%s\t%s\t%u\t%s\t%d\t%s\n", stamp, kind_s, name, (unsigned long long)h,
            data_arg, from, to, trial.bars, trial.settings, trial.count, trial.result);
    if(fclose(f) != 0){ perror(ledger); return 1; }

    int before;
    int total = count_trials(ledger, h, &before);
    int added = total - before;
    if(added) printf("\ntrial %d  (+%d new, %s)\n", total, added, ledger);
    else printf("\ntrial %d  (same setup as before, no new trials, %s)\n", total, ledger);
    return 0;
}

int count_trials(const char *ledger, uint64_t hash, int *before){
    FILE *f = fopen(ledger, "r");
    if(!f) return *before = 0;

    seen *s = NULL;
    int n = 0, cap = 0;
    char line[4096];
    while(fgets(line, sizeof line, f)){
        // hash is column 4 and trials column 10
        char *col[11] = {0};
        int k = 0;
        for(char *p = line; k < 11 && p; k++){
            col[k] = p;
            p = strchr(p, '\t');
            if(p) *p++ = 0;
        }
        if(k < 11 || strlen(col[3]) != 16) continue;

        char *end;
        uint64_t h = strtoull(col[3], &end, 16);
        if(*end) continue;

        if(n == cap){
            cap = cap ? cap * 2 : 256;
            s = realloc(s, sizeof *s * cap);
        }
        s[n++] = (seen){ h, atoi(col[9]) };
    }
    fclose(f);

    qsort(s, n, sizeof *s, by_hash);

    int total = 0, mine = 0;
    for(int i = 0; i < n; ){
        int j = i, most = 0;
        for(; j < n && s[j].hash == s[i].hash; j++) if(s[j].count > most) most = s[j].count;
        total += most;
        // new if hasnt been logged before
        if(s[i].hash == hash && j - i == 1) mine = most;
        i = j;
    }
    free(s);
    *before = total - mine;
    return total;
}

int holdout_runs(const char *ledger, const char *name){
    FILE *f = fopen(ledger, "r");
    if(!f) return 0;
    int n = 0;
    char line[4096];
    while(fgets(line, sizeof line, f)){
        // kind is column 2, strategy column 3
        char *kind = strchr(line, '\t');
        if(!kind) continue;
        char *strat = strchr(++kind, '\t');
        if(!strat) continue;
        *strat++ = 0;
        char *end = strchr(strat, '\t');
        if(!end) continue;
        *end = 0;
        n += strncmp(kind, "holdout-", 8) == 0 && strcmp(strat, name) == 0;
    }
    fclose(f);
    return n;
}

int by_hash(const void *a, const void *b){
    uint64_t x = ((const seen *)a)->hash, y = ((const seen *)b)->hash;
    return (x > y) - (x < y);
}

bool holdout_check(struct data *d){
    const char *s = getenv("ZBT_HOLDOUT");
    if(!s || !*s || !d->length) return false;

    struct tm tm = {0};
    if(sscanf(s, "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3){
        fprintf(stderr, "ZBT_HOLDOUT=%s: want a date like 2026-01-01\n", s);
        return false;
    }
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    double cut = (double)timegm(&tm);
    if(d->t[d->length - 1] < cut) return false;

    if(trial.holdout) return true;
    trial.holdout = true;
    fflush(stdout);
    fprintf(stderr, "\033[1;31mwarning: data reaches the holdout (%s and later). only run it once, at the very end\033[0m\n", s);
    return true;
}

// relative to ledgers folder when inside it
// otherwise absolute
void shown_path(const char *ledger, const char *strategy, char *out, size_t n){
    char full[PATH_MAX], dir[PATH_MAX], copy[PATH_MAX];
    snprintf(copy, sizeof copy, "%s", ledger);
    if(!realpath(strategy, full)){
        snprintf(out, n, "%s", strategy);
        return;
    }
    size_t len = realpath(dirname(copy), dir) ? strlen(dir) : 0;
    if(len && strncmp(full, dir, len) == 0 && full[len] == '/') snprintf(out, n, "%s", full + len + 1);
    else snprintf(out, n, "%s", full);
}

void date(double t, char *out, size_t n){
    time_t s = (time_t)t;
    strftime(out, n, "%Y-%m-%d", gmtime(&s));
}

uint64_t fnv(uint64_t h, const void *p, size_t n){
    const unsigned char *b = p;
    for(size_t i = 0; i < n; i++){
        h ^= b[i];
        h *= 0x100000001b3;
    }
    return h;
}

uint64_t fnv_file(uint64_t h, const char *path){
    FILE *f = fopen(path, "rb");
    if(!f) return fnv(h, path, strlen(path));

    char buf[65536];
    size_t got;
    while((got = fread(buf, 1, sizeof buf, f)) > 0) h = fnv(h, buf, got);

    fclose(f);
    return h;
}

void no_tabs(char *s){
    for(; *s; s++) if(*s == '\t' || *s == '\n') *s = ' ';
}
