#include "baseline.h"
#include "results.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

#define RUNS 1000

int bar_at(double t);
double replay(int entry, int held, int side);
uint64_t next_random(void);
void print_runs(const char *name, double *avg, double strat);

struct baseline { struct data *d; double fee, slip, slip_pts, commission, mult; uint64_t seed; } bl;

void print_baseline(struct account *acc, struct data *d, double fee, double slip){
    int n = acc->closed.len;
    if(!n || d->length < 2) return;
    bl = (struct baseline){ .d = d, .fee = fee, .slip = slip, .slip_pts = acc->symbol.slippage_points,
                           .commission = acc->symbol.commission, .mult = acc->symbol.multiplier, .seed = 0x9e3779b97f4a7c15 };

    int *entry = malloc(sizeof(int) * n * 3), *held = entry + n, *side = held + n;
    double strat = 0;
    int stops = 0;
    for(int i = 0; i < n; i++){
        position *p = &acc->closed.items[i];
        // sl/tp/liquidation fill mid-bar -> out at the next open
        bool mid = p->close_reason >= CLOSE_REASON_STOP_LOSS;
        stops += mid;
        entry[i] = bar_at(p->opened_at);
        held[i] = bar_at(p->closed_at) + mid - entry[i];
        side[i] = p->side == SIDE_LONG ? 1 : -1;
        strat += replay(entry[i], held[i], side[i]);
    }
    strat /= n;

    double *by_side = malloc(sizeof(double) * RUNS * 2), *by_time = by_side + RUNS;
    for(int r = 0; r < RUNS; r++){
        double a = 0, b = 0;
        for(int i = 0; i < n; i++){
            a += replay(entry[i], held[i], next_random() & 1 ? 1 : -1);
            int room = (int)d->length - held[i];
            b += replay(room > 0 ? (int)(next_random() % room) : 0, held[i], side[i]);
        }
        by_side[r] = a / n;
        by_time[r] = b / n;
    }

    printf("\nbaseline  %d runs, trades replayed at bar opens with the same fee + slip\n", RUNS);
    printf("  %-14s %11.4f%%   avg trade, replayed\n", "strategy", strat);
    print_runs("random side", by_side, strat);
    print_runs("random time", by_time, strat);
    if(stops)
        printf("  %d of %d trades closed on sl/tp: replayed as a fixed hold to the next open, so only roughly comparable\n", stops, n);
    free(entry);
    free(by_side);
}

void print_runs(const char *name, double *avg, double strat){
    qsort(avg, RUNS, sizeof(double), by_value);
    int beaten = 0;
    for(int r = 0; r < RUNS; r++) if(strat > avg[r]) beaten++;
    printf("  %-14s %11.4f%%   median, 5-95%% [%.4f, %.4f], strategy beats %.1f%%\n",
           name, avg[RUNS / 2], avg[RUNS / 20], avg[RUNS - 1 - RUNS / 20], 100.0 * beaten / RUNS);
}

int bar_at(double t){
    int lo = 0, hi = bl.d->length - 1;
    while(lo < hi){
        int mid = (lo + hi + 1) / 2;
        if(bl.d->t[mid] <= t) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

double replay(int entry, int held, int side){
    int out = entry + held;
    if(out >= (int)bl.d->length) out = bl.d->length - 1;

    double buy = bl.d->o[entry] * (1 + side * bl.slip / 100) + side * bl.slip_pts;
    double sell = bl.d->o[out] * (1 - side * bl.slip / 100) - side * bl.slip_pts;

    return (side * (sell - buy) - (buy + sell) * bl.fee / 100 - 2 * bl.commission / bl.mult) / buy * 100;
}

// splitmix64
uint64_t next_random(void){
    uint64_t z = (bl.seed += 0x9e3779b97f4a7c15);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
}
