#include "sweep.h"
#include "zb.h"
#include "backtest.h"
#include "lua_run.h"
#include "native.h"
#include "results.h"
#include "report.h"
#include "trials.h"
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

// walk fwd
struct oos {
    double scale, peak, max_dd_pct;
    double sum, sq, trades, bar_seconds;
    int n;
};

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
    int pbo;
    double *blocks;
    atomic_int next;
    atomic_int done;
    atomic_int running;
} job;

void *worker(void *arg);
int load(struct data *d);
void run_loaded(struct account *a);
void unload(void);
void run_test(struct data *test, int n, struct results *out, struct oos *oos);
void chain(struct oos *o, struct account *a, struct results *r);
int check_sort(const char *sort);
int sweep_combos(struct data *train, const char *path, struct config *config, int threads, int blocks, bool verbose);
void print_date(double t);
void print_row(struct results *s, bool pts);
double deflated_sharpe(int combos, double *noise);
double norm_cdf(double x);
void block_sums(struct account *a, double *b);
double pbo(int combos, int *splits);
void subset_sums(double *b, int h, double lo[][3], double hi[][3], double *all);
double block_sharpe(double *x);
double norm_inv(double p);
int frontend(const char *path);
void show_progress(double started);
double now(void);
void combo_values(int combo, double *values);
int by_stat(const void *a, const void *b);
int write_sweep(const char *out, int combos);
int sweep_report(struct data *full, struct results *tested, int top, double *info, const char *sort);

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

int run_split(struct data *d, const char *path, struct config *config, double split){
    uint32_t cut = d->length * split;
    struct data part[2] = { data_slice(d, 0, cut), data_slice(d, cut, d->length) };

    bool pts = in_points(&config->symbol);
    printf("\n%-6s %8s %12s %9s %9s %7s %7s %7s %7s %8s\n", "", "bars", "equity", "return%", "maxdd%", "sharpe", "trades", "win%", "pf", pts ? "be pt" : "be fee%");
    for(int i = 0; i < 2; i++){
        struct account a = init_account(config);
        run_strategy(&part[i], &a, path);
        if(i == 0 && zb_check_overrides(path)){
            destroy_account(&a);
            return 1;
        }
        struct results r = calculate_results(&a, &part[i]);
        printf("%-6s %8u ", i ? "test" : "train", part[i].length);
        print_row(&r, pts);
        printf("\n");
        trial_result("%s: trades=%.0f avg=%+.4f%% ret=%.2f%% sharpe=%.2f", i ? "test" : "train",
                     r.trades, r.avg_trade_pct, r.return_pct, r.sharpe);
        destroy_account(&a);
    }
    return 0;
}

int check_sort(const char *sort){
    job.sort = find_stat(sort);
    if(job.sort >= 0) return 0;
    fprintf(stderr, "unknown --sort %s, one of:", sort);
    for(int i = 0; i < stat_count; i++) fprintf(stderr, " %s", stat_fields[i].name);
    fprintf(stderr, "\n");
    return 1;
}

int sweep_combos(struct data *train, const char *path, struct config *config, int threads, int blocks, bool verbose){
    // 1. one normal run, param() calls register what to sweep
    if(sweep.count == 0){
        struct account first = init_account(config);
        zb_set_quiet(true);
        run_strategy(train, &first, path);
        zb_set_quiet(false);
        destroy_account(&first);
        if(zb_check_overrides(path)) return 0;
    }
    if(sweep.count == 0){
        fprintf(stderr, "%s has no param() calls, nothing to sweep\n", path);
        return 0;
    }

    // 2. every combo of every param
    long combos = 1;
    for(int i = 0; i < sweep.count; i++){
        struct param *p = &sweep.params[i];
        job.counts[i] = (int)floor((p->max - p->min) / p->step + 1e-9) + 1;
        combos *= job.counts[i];
        if(verbose) printf("param %-12s %g -> %g step %g (%d values)\n", p->name, p->min, p->max, p->step, job.counts[i]);
        if(combos > MAX_COMBOS){
            fprintf(stderr, "too many combos (> %d), use bigger steps\n", MAX_COMBOS);
            return 0;
        }
    }
    if(threads < 1) threads = 1;
    if(threads > MAX_THREADS) threads = MAX_THREADS;
    if(threads > combos) threads = combos;
    if(verbose) printf("%ld combos on %d threads\n", combos, threads);

    job.data = train;
    job.path = path;
    job.config = *config;
    job.frontend = frontend(path);
    job.combos = combos;
    job.results = malloc(sizeof(result) * combos);
    job.pbo = blocks;
    job.blocks = blocks ? malloc(sizeof(double) * combos * blocks * 3) : NULL;
    atomic_store(&job.next, 0);
    atomic_store(&job.done, 0);
    atomic_store(&job.running, threads);
    if(!job.results || (blocks && !job.blocks)){
        fprintf(stderr, "out of memory\n");
        return 0;
    }
    // -inf = didnt run (strat failed to load)
    for(int i = 0; i < combos; i++) job.results[i] = (result){ .stats.equity = -INFINITY, .combo = i };

    // 3. run them
    pthread_t tids[MAX_THREADS];
    for(int i = 0; i < threads; i++) pthread_create(&tids[i], NULL, worker, NULL);
    show_progress(now());
    for(int i = 0; i < threads; i++) pthread_join(tids[i], NULL);

    qsort(job.results, combos, sizeof(result), by_stat);
    return combos;
}

int run_sweep(struct data *d, const char *path, struct config *config, int threads, const char *sort, const char *out, double split, int blocks){
    if(check_sort(sort)) return 1;

    struct data train = *d, test = {0};
    if(split){
        uint32_t cut = d->length * split;
        train = data_slice(d, 0, cut);
        test = data_slice(d, cut, d->length);
        printf("train %u bars, test %u bars\n", train.length, test.length);
    }

    bool pts = in_points(&config->symbol);
    int combos = sweep_combos(&train, path, config, threads, blocks, true);
    if(!combos) return 1;

    // 4. display best first
    int top = combos < TOP ? combos : TOP;
    struct results tested[TOP];
    if(split) run_test(&test, top, tested, NULL);

    printf("\nsorted by %s%s\n", sort, split ? " on train" : "");
    if(split) printf("%-17s | %s\n", "train", "test");
    if(split) printf("%9s %7s | %9s %9s %7s %7s", "return%", "sharpe", "return%", "maxdd%", "sharpe", "trades");
    else printf("%12s %9s %9s %7s %7s %7s %7s %8s", "equity", "return%", "maxdd%", "sharpe", "trades", "win%", "pf", pts ? "be pt" : "be fee%");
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
            print_row(s, pts);
        }
        for(int i = 0; i < sweep.count; i++) printf(" %12g", values[i]);
        printf("\n");
    }

    double noise = NAN;
    double dsr = deflated_sharpe(combos, &noise);
    if(!isnan(dsr))
        printf("\ndeflated sharpe %.2f  (P(real sharpe > 0) for the top one, best of %d noise strats ≈ sharpe %.2f)\n",
               dsr, combos, noise);

    int splits;
    double p = blocks ? pbo(combos, &splits) : NAN;
    if(!isnan(p))
        printf("pbo %.2f  (in %.0f%% of %d train/test splits the best sharpe on train was below the median on test)\n",
               p, p * 100, splits);
    if(job.results[0].stats.equity != -INFINITY) print_warnings(&job.results[0].stats, &config->symbol, "top one: ");

    struct results *best = &job.results[0].stats;
    trial_count(combos);
    trial_result("combos=%d best: trades=%.0f avg=%+.4f%% pf=%.2f ret=%.2f%% sharpe=%.2f", combos,
                 best->trades, best->avg_trade_pct, best->profit_factor, best->return_pct, best->sharpe);
    if(split) trial_result("test: ret=%.2f%% sharpe=%.2f", tested[0].return_pct, tested[0].sharpe);
    if(!isnan(dsr)) trial_result("dsr=%.2f", dsr);
    if(!isnan(p)) trial_result("pbo=%.2f", p);

    double info[] = { split, dsr, noise, p, blocks ? splits : 0 };
    int err = report.path ? sweep_report(d, tested, top, info, sort) : 0;
    if(out) err |= write_sweep(out, combos);
    free(job.results);
    free(job.blocks);
    return err;
}

// walk forward (anchored)
int run_walk(struct data *d, const char *path, struct config *config, int threads, const char *sort, int steps){
    if(check_sort(sort)) return 1;
    uint32_t size = d->length / (steps + 1);
    if(size < 2){
        fprintf(stderr, "too few bars for --walk %d\n", steps);
        return 1;
    }

    struct oos oos = { .scale = 1, .peak = 1 };
    double values[MAX_SWEEP_PARAMS];
    int won = 0, combos = 0;
    for(int k = 1; k <= steps; k++){
        struct data train = data_slice(d, 0, k * size);
        struct data test = data_slice(d, k * size, k == steps ? d->length : (k + 1) * size);
        if(!(combos = sweep_combos(&train, path, config, threads, 0, k == 1))) return 1;
        if(job.results[0].stats.equity == -INFINITY){
            free(job.results);
            return 1;
        }

        if(k == 1){
            printf("\nsorted by %s, best on train trades the next part\n", sort);
            printf("%-28s | %-17s | %s\n", "", "train (best)", "test");
            printf("%4s %-23s | %9s %7s | %9s %9s %7s %7s", "step", "test", "return%", "sharpe", "return%", "maxdd%", "sharpe", "trades");
            for(int i = 0; i < sweep.count; i++) printf(" %12s", sweep.params[i].name);
            printf("\n");
        }

        struct results t;
        run_test(&test, 1, &t, &oos);
        if(t.return_pct > 0) won++;

        struct results *s = &job.results[0].stats;
        combo_values(job.results[0].combo, values);

        printf("%4d ", k);
        print_date(test.t[0]);
        printf(" - ");
        print_date(test.t[test.length - 1]);
        printf(" | %9.2f %7.2f | %9.2f %9.2f %7.2f %7.0f", s->return_pct, s->sharpe, t.return_pct, t.max_dd_pct, t.sharpe, t.trades);
        for(int i = 0; i < sweep.count; i++) printf(" %12g", values[i]);
        printf("\n");

        free(job.results);
        job.results = NULL;
    }

    double mean = oos.n ? oos.sum / oos.n : 0, var = oos.n ? oos.sq / oos.n - mean * mean : 0;
    double sharpe = var > 0 && oos.bar_seconds > 0 ? mean / sqrt(var) * sqrt(365 * 86400 / oos.bar_seconds) : 0;

    printf("%4s %-23s | %17s | %9.2f %9.2f %7.2f %7.0f\n", "all", "(test parts chained)", "", (oos.scale - 1) * 100, oos.max_dd_pct, sharpe, oos.trades);
    printf("\n%d/%d test parts profitable. only the test columns are out of sample\n", won, steps);

    trial_count(combos);
    trial_result("combos=%d oos: ret=%.2f%% maxdd=%.2f%% sharpe=%.2f trades=%.0f won=%d/%d",
                 combos, (oos.scale - 1) * 100, oos.max_dd_pct, sharpe, oos.trades, won, steps);

    return 0;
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
        if(job.pbo) block_sums(&a, job.blocks + (size_t)c * job.pbo * 3);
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

// top n combos again on the test bars. oos != NULL -> the top one's equity gets chained onto it
void run_test(struct data *test, int n, struct results *out, struct oos *oos){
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
        if(oos && r == 0) chain(oos, &a, &out[r]);
        destroy_account(&a);
    }

    unload();
    zb_set_params(NULL);
    zb_set_quiet(false);
}

// appends a test part's equity (fresh account) scaled to where the chain is
void chain(struct oos *o, struct account *a, struct results *r){
    double *equity = a->equity_history;
    double start_balance = a->start_balance;

    int n = a->equity_history_length;
    if(start_balance <= 0 || n == 0) return;

    for(int i = 0; i < n; i++){
        double prev = i ? equity[i - 1] : start_balance;
        if(prev > 0){
            double ret = equity[i] / prev - 1;
            o->sum += ret;
            o->sq += ret * ret;
            o->n++;
        }
        double v = o->scale * equity[i] / start_balance;
        if(v > o->peak) o->peak = v;
        if(o->peak > 0 && (v - o->peak) / o->peak * 100 < o->max_dd_pct) o->max_dd_pct = (v - o->peak) / o->peak * 100;
    }
    // broke = stays broke
    o->scale *= equity[n - 1] > 0 ? equity[n - 1] / start_balance : 0;
    o->trades += r->trades;
    if(r->bar_seconds > 0) o->bar_seconds = r->bar_seconds;
}

void print_date(double t){
    time_t s = (time_t)t;
    char buf[16];
    strftime(buf, sizeof buf, "%Y-%m-%d", gmtime(&s));
    printf("%s", buf);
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

void block_sums(struct account *a, double *b){
    int n = a->equity_history_length, s = job.pbo;
    double *e = a->equity_history;
    memset(b, 0, sizeof(double) * s * 3);
    for(int i = 0; i < n; i++){
        double prev = i ? e[i - 1] : a->start_balance;
        if(prev <= 0) continue;
        double ret = e[i] / prev - 1;
        double *x = b + (long)i * s / n * 3;
        x[0]++;
        x[1] += ret;
        x[2] += ret * ret;
    }
}

double pbo(int combos, int *splits){
    // cscv

    int s = job.pbo, h = s / 2, n = 0, m = 0;
    while(n < combos && job.results[n].stats.equity != -INFINITY) n++;
    if(n < 2) return NAN;

    int masks[12870]; // 16 choose 8
    for(int mask = 0; mask < 1 << s; mask++) if(__builtin_popcount(mask) == h) masks[m++] = mask;
    struct { double train, test, rank; int best; } *c = calloc(m, sizeof *c);
    if(!c) return NAN;

    // 0 = best on train per split
    // 1= its rank 1..n on test (ties count half)
    for(int pass = 0; pass < 2; pass++){
        for(int i = 0; i < n; i++){
            double lo[256][3], hi[256][3], all[3];
            subset_sums(job.blocks + (size_t)job.results[i].combo * s * 3, h, lo, hi, all);
            for(int j = 0; j < m; j++){
                double *a = lo[masks[j] & ((1 << h) - 1)];
                double *b = hi[masks[j] >> h];

                double in[3] = { a[0] + b[0], a[1] + b[1], a[2] + b[2] };
                double out[3] = { all[0] - in[0], all[1] - in[1], all[2] - in[2] };

                if(pass == 0){
                    double train = block_sharpe(in);
                    if(i == 0 || train > c[j].train){
                        c[j].train = train;
                        c[j].test = block_sharpe(out);
                        c[j].rank = 1;
                        c[j].best = i;
                    }
                }else if(i != c[j].best){
                    double test = block_sharpe(out);
                    if(test < c[j].test) c[j].rank++;
                    else if(test == c[j].test) c[j].rank += 0.5;
                }
            }
        }
    }

    // below the median = logit <= 0
    int below = 0;
    for(int j = 0; j < m; j++) if(c[j].rank / (n + 1) <= 0.5) below++;
    free(c);
    *splits = m;

    return (double)below / m;
}

void subset_sums(double *b, int h, double lo[][3], double hi[][3], double *all){
    for(int x = 0; x < 3; x++) lo[0][x] = hi[0][x] = 0;
    for(int sub = 1; sub < 1 << h; sub++){
        int k = __builtin_ctz(sub), rest = sub & (sub - 1);
        for(int x = 0; x < 3; x++){
            lo[sub][x] = lo[rest][x] + b[k * 3 + x];
            hi[sub][x] = hi[rest][x] + b[(k + h) * 3 + x];
        }
    }
    int full = (1 << h) - 1;
    for(int x = 0; x < 3; x++) all[x] = lo[full][x] + hi[full][x];
}

double block_sharpe(double *x){
    if(x[0] < 2) return 0;
    double mean = x[1] / x[0], var = x[2] / x[0] - mean * mean;
    return var > 0 ? mean / sqrt(var) : 0;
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

void print_row(struct results *s, bool pts){
    printf("%12.2f %9.2f %9.2f %7.2f %7.0f %7.2f %7.2f %8.4f",
           s->equity, s->return_pct, s->max_dd_pct, s->sharpe, s->trades, s->win_rate, s->profit_factor, pts ? s->breakeven_pts : s->breakeven_fee);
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

int sweep_report(struct data *full, struct results *tested, int top, double *info, const char *sort){
    const char *cols[] = { "return_pct", "max_dd_pct", "sharpe", "trades", "win_rate", "profit_factor",
                           in_points(&job.config.symbol) ? "breakeven_pts" : "breakeven_fee", "avg_trade_pct", "equity", sort };
    int ncols = sizeof cols / sizeof cols[0], stats[16];
    for(int i = 0; i < ncols; i++) stats[i] = find_stat(cols[i]);

    FILE *f = report_open(full, &job.config);
    if(!f) return 1;

    fprintf(f, ", \"sweep\": {\"sort\": ");
    json_str(f, sort);

    const char *keys[] = { "split", "dsr", "noise", "pbo", "splits" };
    for(int i = 0; i < 5; i++){
        fprintf(f, ", \"%s\": ", keys[i]);
        write_number(f, info[i]);
    }

    uint32_t cut = full->length * info[0];
    fprintf(f, ", \"split_at\": %.0f, \"combos\": %d, \"params\": [", info[0] ? full->t[cut] : 0, job.combos);
    for(int i = 0; i < sweep.count; i++){
        struct param *p = &sweep.params[i];
        fprintf(f, "%s{\"name\": ", i ? ", " : "");
        json_str(f, p->name);
        fprintf(f, ", \"min\": %.10g, \"max\": %.10g, \"step\": %.10g, \"count\": %d}", p->min, p->max, p->step, job.counts[i]);
    }

    fprintf(f, "], \"cols\": [");
    for(int i = 0; i < ncols; i++){
        fprintf(f, "%s", i ? ", " : "");
        json_str(f, cols[i]);
    }

    // [param values..., stats...] (best first)
    fprintf(f, "], \"rows\": [");
    double values[MAX_SWEEP_PARAMS];
    int rows = job.combos < 50000 ? job.combos : 50000;
    for(int r = 0; r < rows && job.results[r].stats.equity != -INFINITY; r++){
        combo_values(job.results[r].combo, values);
        fprintf(f, "%s[", r ? "," : "");
        for(int i = 0; i < sweep.count; i++) fprintf(f, "%.10g,", values[i]);
        for(int i = 0; i < ncols; i++){
            if(i) fputc(',', f);
            write_number(f, stat(&job.results[r].stats, stats[i]));
        }
        fputc(']', f);
    }

    // [return %, max dd %, sharpe, trades] of the top ones on the test part
    fprintf(f, "], \"test\": [");
    for(int r = 0; info[0] && r < top; r++){
        fprintf(f, "%s[", r ? "," : "");
        write_number(f, tested[r].return_pct);
        fputc(',', f);
        write_number(f, tested[r].max_dd_pct);
        fputc(',', f);
        write_number(f, tested[r].sharpe);
        fputc(',', f);
        write_number(f, tested[r].trades);
        fputc(']', f);
    }
    fprintf(f, "]}");

    // the top one again over all the bars for its equity curve
    zb_set_quiet(true);
    zb_set_params(values);
    combo_values(job.results[0].combo, values);
    if(job.results[0].stats.equity != -INFINITY && !load(full)){
        struct account a = init_account(&job.config);
        run_loaded(&a);
        struct results r = calculate_results(&a, full);
        report_run(f, &r, &a, full);
        destroy_account(&a);
        unload();
    }
    zb_set_params(NULL);
    zb_set_quiet(false);
    return report_close(f);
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
