#include "study.h"
#include "results.h"
#include "trials.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <math.h>

#define RESAMPLES 2000

struct mark { uint32_t bar; int side; };

_Thread_local struct study {
    bool on;
    struct mark *marks;
    int len, cap;
    uint64_t seed;
} study;

double forward(struct data *d, uint32_t i, int h);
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

struct study_row study_row(struct data *d, int h){
    struct study_row row = {0};
    uint32_t n = d->length;
    if(n < (uint32_t)h + 2) return row;

    // baseline = every bar
    double all = 0;
    for(uint32_t i = 0; i + 1 + h < n; i++) all += forward(d, i, h);
    all /= n - 1 - h;

    double *x = malloc(sizeof(double) * (study.len ? study.len : 1));
    int m = 0;
    int up = 0;

    int64_t last = -1;
    for(int k = 0; k < study.len; k++){
        struct mark mk = study.marks[k];
        if(mk.bar + 1 + h >= n){ row.past_end++; continue; }

        // dont overlap windows
        if(last >= 0 && mk.bar - last < (uint32_t)h){ row.merged++; continue; }
        last = mk.bar;

        double r = mk.side * forward(d, mk.bar, h);
        row.mean += r;
        row.base += mk.side * all;
        up += r > 0;
        x[m++] = r - mk.side * all;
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

void print_study(struct data *d, int *horizons, int count, double fee, double slip){
    int up = 0;
    for(int k = 0; k < study.len; k++) up += study.marks[k].side > 0;
    trial_count(count);
    trial_result("events=%d", study.len);
    printf("\nstudy  %d events (%d up / %d down), measured from the next open\n", study.len, up, study.len - up);
    if(!study.len){
        printf("  nothing marked. call mark(1) / mark(-1) in update()\n");
        return;
    }

    double bar = bar_length(d);
    printf("  %-16s %7s %9s %9s %9s   %-21s %6s %6s\n", "horizon", "events", "mean", "base", "excess", "95% ci", "t", "hit");
    int fewest = study.len, past_end = 0, merged = 0;
    for(int k = 0; k < count; k++){
        struct study_row row = study_row(d, horizons[k]);
        char label[32], ci[48];
        horizon_label(label, sizeof label, horizons[k], bar);

        if(row.events > 1) snprintf(ci, sizeof ci, "[%+.3f, %+.3f]", row.lo, row.hi);
        else snprintf(ci, sizeof ci, "-");

        printf("  %-16s %7d %+8.3f%% %+8.3f%% %+8.3f%%   %-21s %6.2f %5.1f%%\n", label, row.events, row.mean, row.base, row.excess, ci, row.t, row.hit);

        trial_result("%d:n=%d,ex=%+.3f%%,t=%.2f", horizons[k], row.events, row.excess, row.t);
        if(row.events < fewest) fewest = row.events;
        if(row.past_end > past_end) past_end = row.past_end;
        if(row.merged > merged) merged = row.merged;
    }

    printf("\n  excess = mean - base, base = all bars' return over the same horizon, signed like the event\n");
    printf("  round trip cost %.3f%% (fee %g + slip %g, x2), not taken off\n", 2 * (fee + slip), fee, slip);

    if(merged) printf("  up to %d events merged (inside an earlier event's horizon)\n", merged);
    if(past_end) printf("  %d events too close to the end of the data for the longest horizon\n", past_end);
    if(count > 1) printf("  %d horizons = %d trials\n", count, count);
    if(fewest < 100) printf("  warning: under 100 events (%d), too few to trust\n", fewest);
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
