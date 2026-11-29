#include "sweep.h"
#include "zb.h"
#include "backtest.h"
#include "lua_run.h"
#include "native.h"
#include "results.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdbool.h>
#include <time.h>
#include <unistd.h>

#define MAX_COMBOS 10000000
#define MAX_THREADS 256
#define TOP 10

enum { FRONTEND_JS, FRONTEND_LUA, FRONTEND_NATIVE };

typedef struct {
    struct results stats;
    int combo;
} result;

// shared by all threads and read only except atomics
struct job {
    struct data *data;
    const char *path;
    struct config config;
    int frontend;
    int sort;
    int combos;
    int counts[MAX_SWEEP_PARAMS];
    result *results;
    atomic_int next;
    atomic_int done;
    atomic_int running;
} job;

void *worker(void *arg);
int frontend(const char *path);
void show_progress(double started);
double now(void);
void combo_values(int combo, double *values);
int by_stat(const void *a, const void *b);
int write_sweep(const char *out, int combos);

int frontend(const char *path){
    size_t len = strlen(path);
    if(len > 4 && strcmp(path + len - 4, ".lua") == 0) return FRONTEND_LUA;
    if(is_native(path)) return FRONTEND_NATIVE;
    return FRONTEND_JS;
}

void run_strategy(struct data *d, struct account *account, const char *path){
    switch(frontend(path)){
        case FRONTEND_LUA:    run_lua(d, account, path); break;
        case FRONTEND_NATIVE: run_native(d, account, path); break;
        default:              run(d, account, path); break;
    }
}

int run_sweep(struct data *d, const char *path, struct config *config, int threads, const char *sort, const char *out){
    job.sort = find_stat(sort);
    if(job.sort < 0){
        fprintf(stderr, "unknown --sort %s, one of:", sort);
        for(int i = 0; i < stat_count; i++) fprintf(stderr, " %s", stat_fields[i].name);
        fprintf(stderr, "\n");
        return 1;
    }

    // 1. one normal run, param() calls register what to sweep
    struct account first = init_account(config);
    zb_set_quiet(true);
    run_strategy(d, &first, path);
    zb_set_quiet(false);
    destroy_account(&first);

    if(sweep.count == 0){
        fprintf(stderr, "%s has no param() calls, nothing to sweep\n", path);
        return 1;
    }

    // 2. every combo of every param
    long combos = 1;
    for(int i = 0; i < sweep.count; i++){
        struct param *p = &sweep.params[i];
        job.counts[i] = (int)floor((p->max - p->min) / p->step + 1e-9) + 1;
        combos *= job.counts[i];
        printf("param %-12s %g -> %g step %g (%d values)\n", p->name, p->min, p->max, p->step, job.counts[i]);
        if(combos > MAX_COMBOS){
            fprintf(stderr, "too many combos (> %d), use bigger steps\n", MAX_COMBOS);
            return 1;
        }
    }
    if(threads < 1) threads = 1;
    if(threads > MAX_THREADS) threads = MAX_THREADS;
    if(threads > combos) threads = combos;
    printf("%ld combos on %d threads\n", combos, threads);

    job.data = d;
    job.path = path;
    job.config = *config;
    job.frontend = frontend(path);
    job.combos = combos;
    job.results = malloc(sizeof(result) * combos);
    atomic_store(&job.next, 0);
    atomic_store(&job.done, 0);
    atomic_store(&job.running, threads);
    if(!job.results){
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    // -inf = didnt run (strat failed to load)
    for(int i = 0; i < combos; i++) job.results[i] = (result){ .stats.equity = -INFINITY, .combo = i };

    // 3. run them
    pthread_t tids[MAX_THREADS];
    for(int i = 0; i < threads; i++) pthread_create(&tids[i], NULL, worker, NULL);
    show_progress(now());
    for(int i = 0; i < threads; i++) pthread_join(tids[i], NULL);

    // 4. display and sort best first
    qsort(job.results, combos, sizeof(result), by_stat);

    printf("\nsorted by %s\n", sort);
    printf("%12s %9s %9s %7s %7s %7s %7s", "equity", "return%", "maxdd%", "sharpe", "trades", "win%", "pf");
    for(int i = 0; i < sweep.count; i++) printf(" %12s", sweep.params[i].name);
    printf("\n");

    double values[MAX_SWEEP_PARAMS];
    for(int r = 0; r < combos && r < TOP; r++){
        struct results *s = &job.results[r].stats;
        combo_values(job.results[r].combo, values);
        printf("%12.2f %9.2f %9.2f %7.2f %7.0f %7.2f %7.2f",
               s->equity, s->return_pct, s->max_dd_pct, s->sharpe, s->trades, s->win_rate, s->profit_factor);
        for(int i = 0; i < sweep.count; i++) printf(" %12g", values[i]);
        printf("\n");
    }

    int err = out ? write_sweep(out, combos) : 0;
    free(job.results);
    return err;
}

void *worker(void *arg){
    double values[MAX_SWEEP_PARAMS];
    zb_set_quiet(true);
    zb_set_params(values);

    int err;
    switch(job.frontend){
        case FRONTEND_LUA:    err = lua_load_strategy(job.data, job.path); break;
        case FRONTEND_NATIVE: err = native_load_strategy(job.data, job.path); break;
        default:              err = js_load_strategy(job.data, job.path); break;
    }

    int c;
    while(!err && (c = atomic_fetch_add(&job.next, 1)) < job.combos){
        combo_values(c, values);

        struct account a = init_account(&job.config);
        switch(job.frontend){
            case FRONTEND_LUA:    lua_run_strategy(&a); break;
            case FRONTEND_NATIVE: native_run_strategy(&a); break;
            default:              js_run_strategy(&a); break;
        }
        job.results[c] = (result){
            .stats = calculate_results(&a, job.data),
            .combo = c,
        };
        destroy_account(&a);
        atomic_fetch_add(&job.done, 1);
    }

    switch(job.frontend){
        case FRONTEND_LUA:    lua_free_strategy(); break;
        case FRONTEND_NATIVE: native_free_strategy(); break;
        default:              js_free_strategy(); break;
    }
    atomic_fetch_sub(&job.running, 1);
    return NULL;
}

void show_progress(double started){
    // 1 line on stderr (only show for slow sweeps tho)
    bool shown = false;
    double last_draw = 0;
    while(atomic_load(&job.running) > 0){
        usleep(5000);
        double took = now() - started;
        int done = atomic_load(&job.done);
        if(took < 0.5 || done == 0 || took - last_draw < 0.1) continue;
        last_draw = took;

        double per_sec = done / took;
        double eta = (job.combos - done) / per_sec;
        fprintf(stderr, "\r%d/%d combos  %.0f/s  eta %.1fs   ", done, job.combos, per_sec, eta);
        shown = true;
    }
    if(shown) fprintf(stderr, "\r\033[K");
}

double now(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

void combo_values(int combo, double *values){
    for(int i = 0; i < sweep.count; i++){
        int idx = combo % job.counts[i];
        combo /= job.counts[i];
        values[i] = sweep.params[i].min + idx * sweep.params[i].step;
    }
}

// high to low, combos that didnt run last
int by_stat(const void *a, const void *b){
    struct results *ra = &((result *)a)->stats, *rb = &((result *)b)->stats;
    bool fa = ra->equity == -INFINITY, fb = rb->equity == -INFINITY;
    if(fa || fb) return fa - fb;

    double ea = stat(ra, job.sort), eb = stat(rb, job.sort);
    return (ea < eb) - (ea > eb);
}

int write_sweep(const char *out, int combos){
    FILE *f = fopen(out, "w");
    if(!f){ perror(out); return 1; }

    size_t len = strlen(out);
    bool csv = len > 4 && strcmp(out + len - 4, ".csv") == 0;
    double values[MAX_SWEEP_PARAMS];

    if(csv){
        for(int i = 0; i < sweep.count; i++) fprintf(f, "%s,", sweep.params[i].name);
        for(int i = 0; i < stat_count; i++) fprintf(f, "%s%c", stat_fields[i].name, i + 1 < stat_count ? ',' : '\n');
    }else{
        fprintf(f, "[");
    }

    for(int r = 0; r < combos; r++){
        struct results *s = &job.results[r].stats;
        combo_values(job.results[r].combo, values);
        if(csv){
            for(int i = 0; i < sweep.count; i++) fprintf(f, "%.10g,", values[i]);
            for(int i = 0; i < stat_count; i++) fprintf(f, "%.10g%c", stat(s, i), i + 1 < stat_count ? ',' : '\n');
            continue;
        }
        fprintf(f, "%s\n  {", r ? "," : "");
        for(int i = 0; i < sweep.count; i++) fprintf(f, "\"%s\": %.10g, ", sweep.params[i].name, values[i]);
        for(int i = 0; i < stat_count; i++){
            fprintf(f, "%s\"%s\": ", i ? ", " : "", stat_fields[i].name);
            write_number(f, stat(s, i));
        }
        fprintf(f, "}");
    }
    if(!csv) fprintf(f, "\n]\n");

    fclose(f);
    printf("wrote %s\n", out);
    return 0;
}
