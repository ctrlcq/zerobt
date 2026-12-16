#include "study.h"
#include "results.h"
#include "trials.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

#define RESAMPLES 2000

enum { KEPT, MERGED, PAST_END, NO_BASE };

struct mark { uint32_t bar; int side; };

struct event {
    double time;
    int file, side;
    double r[MAX_HORIZONS], base[MAX_HORIZONS];
    uint8_t state[MAX_HORIZONS];
};

_Thread_local struct study {
    bool on;
    struct mark *marks;
    int len, cap;
    uint64_t seed;
} study;

struct pool {
    struct event *ev;
    int len, cap;
    int files, dropped;
    double bar;
} pool;

double forward(struct data *d, uint32_t i, int h);
int64_t find_bar(struct data *d, double t);
int by_time(const void *a, const void *b);
double bar_length(struct data *d);
void horizon_label(char *out, size_t n, int h, double bar);
void bootstrap(double *x, int m, double *lo, double *hi, double *se);
uint64_t next_seed(void);

void study_start(void){
    free(study.marks);
    study = (struct study){ .on = true };
}

void study_mark(uint32_t bar, int side){
    if(!study.on) return;
    // max one mark per bar (1st one wins)
    if(study.len && study.marks[study.len - 1].bar == bar) return;
    if(study.len == study.cap){
        study.cap = study.cap ? study.cap * 2 : 256;
        study.marks = realloc(study.marks, sizeof *study.marks * study.cap);
    }
    study.marks[study.len++] = (struct mark){ bar, side < 0 ? -1 : 1 };
}

double forward(struct data *d, uint32_t i, int h){
    return d->o[i + 1 + h] / d->o[i + 1] - 1;
}

void study_collect(struct data *d, int file, const int *horizons, int count, struct data *base){
    uint32_t n = d->length;
    double all[MAX_HORIZONS] = {0};
    int64_t last[MAX_HORIZONS];

    for(int k = 0; k < count; k++){
        int h = horizons[k];
        last[k] = -1;
        if(base || n < (uint32_t)h + 2) continue;
        // baseline = every bar
        for(uint32_t i = 0; i + 1 + h < n; i++) all[k] += forward(d, i, h);
        all[k] /= n - 1 - h;
    }
    double bar = bar_length(d);
    if(bar > 0 && (pool.bar == 0 || bar < pool.bar)) pool.bar = bar;
    pool.files++;

    for(int j = 0; j < study.len; j++){
        struct mark mk = study.marks[j];
        struct event e = { .time = d->t[mk.bar], .file = file, .side = mk.side };
        int64_t b = base ? find_bar(base, e.time) : -1;

        for(int k = 0; k < count; k++){
            int h = horizons[k];
            if(mk.bar + 1 + h >= n){ e.state[k] = PAST_END; continue; }

            // dont overlap windows
            if(last[k] >= 0 && mk.bar - last[k] < h){ e.state[k] = MERGED; continue; }
            last[k] = mk.bar;

            e.r[k] = mk.side * forward(d, mk.bar, h);
            if(!base) e.base[k] = mk.side * all[k];
            else if(b >= 0 && b + 1 + h < base->length) e.base[k] = mk.side * forward(base, b, h);
            else e.state[k] = NO_BASE;
        }
        if(pool.len == pool.cap){
            pool.cap = pool.cap ? pool.cap * 2 : 256;
            pool.ev = realloc(pool.ev, sizeof *pool.ev * pool.cap);
        }
        pool.ev[pool.len++] = e;
    }
    study.len = 0;
}

int64_t find_bar(struct data *d, double t){
    int64_t lo = 0, hi = (int64_t)d->length - 1;
    while(lo <= hi){
        int64_t mid = (lo + hi) / 2;
        if(d->t[mid] == t) return mid;
        if(d->t[mid] < t) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

// max one event per bar time across files (first file wins)
void study_dedupe(void){
    qsort(pool.ev, pool.len, sizeof *pool.ev, by_time);
    int m = 0;
    for(int j = 0; j < pool.len; j++){
        if(m && pool.ev[m - 1].time == pool.ev[j].time){ pool.dropped++; continue; }
        pool.ev[m++] = pool.ev[j];
    }
    pool.len = m;
}

int by_time(const void *a, const void *b){
    const struct event *x = a, *y = b;
    if(x->time != y->time) return (x->time > y->time) - (x->time < y->time);
    return (x->file > y->file) - (x->file < y->file);
}

struct study_row study_row(int k){
    struct study_row row = {0};
    double *x = malloc(sizeof(double) * (pool.len ? pool.len : 1));
    int m = 0;
    int up = 0;

    for(int j = 0; j < pool.len; j++){
        struct event *e = &pool.ev[j];
        if(e->state[k] == MERGED){ row.merged++; continue; }
        if(e->state[k] == PAST_END){ row.past_end++; continue; }
        if(e->state[k] == NO_BASE){ row.no_base++; continue; }

        row.mean += e->r[k];
        row.base += e->base[k];
        up += e->r[k] > 0;
        x[m++] = e->r[k] - e->base[k];
    }

    row.events = m;
    if(m){
        row.mean = row.mean / m * 100;
        row.base = row.base / m * 100;
        row.excess = row.mean - row.base;
        row.hit = (double)up / m * 100;
    }
    if(m > 1){
        double se;
        bootstrap(x, m, &row.lo, &row.hi, &se);
        row.lo *= 100; row.hi *= 100;
        row.t = se > 0 ? row.excess / (se * 100) : 0;
    }
    free(x);

    return row;
}

void bootstrap(double *x, int m, double *lo, double *hi, double *se){
    int len = (int)round(cbrt(m));
    if(len < 1) len = 1;
    double *means = malloc(sizeof(double) * RESAMPLES);
    study.seed = 0x9e3779b97f4a7c15;

    double sum = 0, sq = 0;
    for(int r = 0; r < RESAMPLES; r++){
        double s = 0;
        int got = 0;
        while(got < m){
            int start = next_seed() % (m - len + 1);
            for(int j = 0; j < len && got < m; j++, got++) s += x[start + j];
        }
        means[r] = s / m;
        sum += means[r];
        sq += means[r] * means[r];
    }
    qsort(means, RESAMPLES, sizeof(double), by_value);

    *lo = means[(int)(RESAMPLES * 0.025)];
    *hi = means[(int)(RESAMPLES * 0.975)];
    double mean = sum / RESAMPLES;
    *se = sqrt(fmax(sq / RESAMPLES - mean * mean, 0));

    free(means);
}

void print_study(const int *horizons, int count, struct symbol_config *s, const char **files, const char *base){
    double fee = s->taker, slip = s->slippage;
    int marks = pool.len, up = 0;
    for(int j = 0; j < pool.len; j++) up += pool.ev[j].side > 0;
    trial_count(count);
    trial_result("events=%d", marks);
    printf("\nstudy  %d events (%d up / %d down), measured from the next open\n", marks, up, marks - up);
    if(!marks){
        printf("  nothing marked. call mark(1) / mark(-1) in update()\n");
        return;
    }
    study_dedupe();

    printf("  %-16s %7s %9s %9s %9s   %-21s %6s %6s\n", "horizon", "events", "mean", "base", "excess", "95% ci", "t", "hit");
    int fewest = marks, past_end = 0, merged = 0, no_base = 0;
    for(int k = 0; k < count; k++){
        struct study_row row = study_row(k);
        char label[32], ci[48];
        horizon_label(label, sizeof label, horizons[k], pool.bar);

        if(row.events > 1) snprintf(ci, sizeof ci, "[%+.3f, %+.3f]", row.lo, row.hi);
        else snprintf(ci, sizeof ci, "-");

        printf("  %-16s %7d %+8.3f%% %+8.3f%% %+8.3f%%   %-21s %6.2f %5.1f%%\n", label, row.events, row.mean, row.base, row.excess, ci, row.t, row.hit);

        trial_result("%d:n=%d,ex=%+.3f%%,t=%.2f", horizons[k], row.events, row.excess, row.t);
        if(row.events < fewest) fewest = row.events;
        if(row.past_end > past_end) past_end = row.past_end;
        if(row.merged > merged) merged = row.merged;
        if(row.no_base > no_base) no_base = row.no_base;
    }

    if(base) printf("\n  excess = mean - base, base = %s over the same bars, signed like the event\n", base);
    else printf("\n  excess = mean - base, base = all bars' return over the same horizon, signed like the event\n");
    printf("  round trip cost %.3f%% (fee %g + slip %g, x2)", 2 * (fee + slip), fee, slip);
    if(s->slippage_points) printf(" + 2 x %g price points slip", s->slippage_points);
    if(s->commission) printf(" + 2 x %g commission per contract", s->commission);
    printf(", not taken off\n");

    if(pool.files > 1){
        int top = 0, most = 0, *per = NULL, n = 0;
        for(int j = 0; j < pool.len; j++) if(pool.ev[j].file >= n) n = pool.ev[j].file + 1;
        per = calloc(n ? n : 1, sizeof *per);
        for(int j = 0; j < pool.len; j++) per[pool.ev[j].file]++;
        for(int f = 0; f < n; f++) if(per[f] > most) most = per[f], top = f;
        free(per);

        printf("  pooled over %d files, %d same-bar events dropped (first file in the list wins)\n", pool.files, pool.dropped);
        if(pool.len) printf("  most events: %s %d (%.0f%%)\n", files[top], most, 100.0 * most / pool.len);
    }
    if(merged) printf("  up to %d events merged (inside an earlier event's horizon)\n", merged);
    if(past_end) printf("  %d events too close to the end of the data for the longest horizon\n", past_end);
    if(no_base) printf("  %d events without a %s bar at the same time, left out\n", no_base, base);
    if(count > 1) printf("  %d horizons = %d trials\n", count, count);
    if(fewest < 100) printf("  warning: under 100 events (%d), too few to trust\n", fewest);
}

void study_free(void){
    free(pool.ev);
    pool = (struct pool){0};
    free(study.marks);
    study = (struct study){0};
}

double bar_length(struct data *d){
    double bar = 0;
    for(uint32_t i = 1; i < d->length; i++){
        double gap = d->t[i] - d->t[i - 1];
        if(gap > 0 && (bar == 0 || gap < bar)) bar = gap;
    }
    return bar;
}

void horizon_label(char *out, size_t n, int h, double bar){
    double s = h * bar;
    int len = snprintf(out, n, "%d bar%s", h, h == 1 ? "" : "s");

    if(s <= 0) return;
    if(fmod(s, 86400) == 0) snprintf(out + len, n - len, " (%gd)", s / 86400);
    else if(fmod(s, 3600) == 0) snprintf(out + len, n - len, " (%gh)", s / 3600);
    else if(fmod(s, 60) == 0) snprintf(out + len, n - len, " (%gm)", s / 60);
}

// splitmix64
uint64_t next_seed(void){
    uint64_t z = (study.seed += 0x9e3779b97f4a7c15);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
}
