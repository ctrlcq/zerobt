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
int load(struct data *d);
void run_loaded(struct account *a);
void unload(void);
void run_test(struct data *test, int n, struct results *out);
void print_row(struct results *s);
double deflated_sharpe(int combos, double *noise);
double norm_cdf(double x);
double norm_inv(double p);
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

// todo warm up indicators
int run_split(struct data *d, const char *path, struct config *config, double split){
    uint32_t cut = d->length * split;
    struct data part[2] = { data_slice(d, 0, cut), data_slice(d, cut, d->length) };

    printf("\n%-6s %8s %12s %9s %9s %7s %7s %7s %7s\n", "", "bars", "equity", "return%", "maxdd%", "sharpe", "trades", "win%", "pf");
    for(int i = 0; i < 2; i++){
        struct account a = init_account(config);
        run_strategy(&part[i], &a, path);
        struct results r = calculate_results(&a, &part[i]);
        printf("%-6s %8u ", i ? "test" : "train", part[i].length);
        print_row(&r);
        printf("\n");
        destroy_account(&a);
    }
    return 0;
}

int run_sweep(struct data *d, const char *path, struct config *config, int threads, const char *sort, const char *out, double split){
    job.sort = find_stat(sort);
    if(job.sort < 0){
        fprintf(stderr, "unknown --sort %s, one of:", sort);
        for(int i = 0; i < stat_count; i++) fprintf(stderr, " %s", stat_fields[i].name);
        fprintf(stderr, "\n");
        return 1;
    }

    // sweep on train only, top ones get rerun on test
    struct data train = *d, test = {0};
    if(split){
        uint32_t cut = d->length * split;
        train = data_slice(d, 0, cut);
        test = data_slice(d, cut, d->length);
        printf("train %u bars, test %u bars\n", train.length, test.length);
    }

    // 1. one normal run, param() calls register what to sweep
    struct account first = init_account(config);
    zb_set_quiet(true);
    run_strategy(&train, &first, path);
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

    job.data = &train;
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

    int top = combos < TOP ? combos : TOP;
    struct results tested[TOP];
    if(split) run_test(&test, top, tested);

    printf("\nsorted by %s%s\n", sort, split ? " on train" : "");
    if(split) printf("%-17s | %s\n", "train", "test");
    if(split) printf("%9s %7s | %9s %9s %7s %7s", "return%", "sharpe", "return%", "maxdd%", "sharpe", "trades");
    else printf("%12s %9s %9s %7s %7s %7s %7s", "equity", "return%", "maxdd%", "sharpe", "trades", "win%", "pf");
    for(int i = 0; i < sweep.count; i++) printf(" %12s", sweep.params[i].name);
    printf("\n");

    double values[MAX_SWEEP_PARAMS];
    for(int r = 0; r < top; r++){
        struct results *s = &job.results[r].stats;
        combo_values(job.results[r].combo, values);
        if(split){
            struct results *t = &tested[r];
            printf("%9.2f %7.2f | %9.2f %9.2f %7.2f %7.0f",
                   s->return_pct, s->sharpe, t->return_pct, t->max_dd_pct, t->sharpe, t->trades);
        }else{
            print_row(s);
        }
        for(int i = 0; i < sweep.count; i++) printf(" %12g", values[i]);
        printf("\n");
    }

    double noise;
    double dsr = deflated_sharpe(combos, &noise);
    if(!isnan(dsr))
        printf("\ndeflated sharpe %.2f  (P(real sharpe > 0) for the top one, best of %ld noise strats ≈ sharpe %.2f)\n",
               dsr, combos, noise);

    int err = out ? write_sweep(out, combos) : 0;
    free(job.results);
    return err;
}

void *worker(void *arg){
    double values[MAX_SWEEP_PARAMS];
    zb_set_quiet(true);
    zb_set_params(values);

    int err = load(job.data);
    int c;
    while(!err && (c = atomic_fetch_add(&job.next, 1)) < job.combos){
        combo_values(c, values);

        struct account a = init_account(&job.config);
        run_loaded(&a);
        job.results[c] = (result){
            .stats = calculate_results(&a, job.data),
            .combo = c,
        };
        destroy_account(&a);
        atomic_fetch_add(&job.done, 1);
    }

    unload();
    atomic_fetch_sub(&job.running, 1);
    return NULL;
}

// top n combos again on the test bars
void run_test(struct data *test, int n, struct results *out){
    double values[MAX_SWEEP_PARAMS];
    zb_set_quiet(true);
    zb_set_params(values);

    int err = load(test);
    for(int r = 0; r < n; r++){
        out[r] = (struct results){ .return_pct = NAN, .max_dd_pct = NAN, .sharpe = NAN };
        if(err) continue;
        combo_values(job.results[r].combo, values);
        //fresh acc
        struct account a = init_account(&job.config);
        run_loaded(&a);
        out[r] = calculate_results(&a, test);
        destroy_account(&a);
    }

    unload();
    zb_set_params(NULL);
    zb_set_quiet(false);
}

double deflated_sharpe(int combos, double *noise){
    double bar_seconds = job.results[0].stats.bar_seconds;
    if(combos < 2 || bar_seconds <= 0 || job.results[0].stats.equity == -INFINITY) return NAN;
    double ann = sqrt(365 * 86400 / bar_seconds);

    // 1. spread of the (per bar) sharpes over all combos
    int n = 0;
    double sum = 0, sq = 0;
    for(int i = 0; i < combos; i++){
        if(job.results[i].stats.equity == -INFINITY) continue;
        double sr = job.results[i].stats.sharpe / ann;
        sum += sr; sq += sr * sr; n++;
    }
    if(n < 2) return NAN;
    double var = (sq - sum * sum / n) / (n - 1);
    const double euler = 0.5772156649;
    double sr0 = sqrt(var > 0 ? var : 0) * ((1 - euler) * norm_inv(1 - 1.0 / n) + euler * norm_inv(1 - 1.0 / (n * M_E)));
    *noise = sr0 * ann;

    // 2. psr of the top one with sr0 as the benchmark
    struct results *top = &job.results[0].stats;
    double sr = top->sharpe / ann;
    double den = 1 - top->skew * sr + (top->kurt - 1) / 4 * sr * sr;
    if(den <= 0) return NAN;
    return norm_cdf((sr - sr0) * sqrt(job.data->length - 1.0) / sqrt(den));
}

double norm_cdf(double x){
    return 0.5 * erfc(-x / M_SQRT2);
}

double norm_inv(double p){
    double lo = -40, hi = 40;
    for(int i = 0; i < 200; i++){
        double mid = (lo + hi) / 2;
        if(norm_cdf(mid) < p) lo = mid;
        else hi = mid;
    }
    return (lo + hi) / 2;
}

int load(struct data *d){
    switch(job.frontend){
        case FRONTEND_LUA:    return lua_load_strategy(d, job.path);
        case FRONTEND_NATIVE: return native_load_strategy(d, job.path);
        default:              return js_load_strategy(d, job.path);
    }
}

void run_loaded(struct account *a){
    switch(job.frontend){
        case FRONTEND_LUA:    lua_run_strategy(a); break;
        case FRONTEND_NATIVE: native_run_strategy(a); break;
        default:              js_run_strategy(a); break;
    }
}

void unload(void){
    switch(job.frontend){
        case FRONTEND_LUA:    lua_free_strategy(); break;
        case FRONTEND_NATIVE: native_free_strategy(); break;
        default:              js_free_strategy(); break;
    }
}

void print_row(struct results *s){
    printf("%12.2f %9.2f %9.2f %7.2f %7.0f %7.2f %7.2f",
           s->equity, s->return_pct, s->max_dd_pct, s->sharpe, s->trades, s->win_rate, s->profit_factor);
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
