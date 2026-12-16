#include "broker.h"
#include "backtest.h"
#include "data.h"
#include "results.h"
#include "sweep.h"
#include "fetch.h"
#include "report.h"
#include "baseline.h"
#include "study.h"
#include "trials.h"
#include "zb.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include <math.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

bool is_spec(const char *s);
int parse_horizons(const char *list, int *out);
int resolve(const char *arg, char *out, size_t n);
int load_series(struct data *d, const char **series, int count, const char *sym);
void symbol_of(const char *arg, char *out, size_t n);
int run_pool(const char *list, const char *path, struct config *config, const char *config_path, const char **series, int series_count, int *horizons, int count, struct data *base, const char *base_spec);

uint64_t get_microseconds(void){
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return (uint64_t)ts.tv_sec * 1000000ULL
         + ts.tv_nsec / 1000;
}

int main(int argc, char* argv[]){
    uint64_t start = get_microseconds();
    if(argc > 1 && strcmp(argv[1], "fetch") == 0) return fetch_main(argc - 1, argv + 1);

    char *data_path = NULL;
    const char *path = "strategy.js";
    const char *config_path = NULL;
    const char *out_path = NULL;
    const char *sort = "equity";
    const char *base_spec = NULL;
    bool sweeping = false, baseline = false;
    double start_balance = NAN, slippage = NAN, slip_points = NAN, fee = NAN, split = 0;
    int threads = sysconf(_SC_NPROCESSORS_ONLN), pbo = 0, walk = 0;
    int positional = 0;
    const char *series[MAX_SERIES];
    int series_count = 0;
    int horizons[MAX_HORIZONS], horizon_count = 0;
    const char *params[MAX_SWEEP_PARAMS];
    int param_count = 0;
    for(int i = 1; i < argc; i++){
        if(strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0){
            printf("zbt %s\n", ZB_VERSION);
            return 0;
        }else if(strcmp(argv[i], "--config") == 0 && i + 1 < argc){
            config_path = argv[++i];
        }else if(strcmp(argv[i], "--balance") == 0 && i + 1 < argc){
            start_balance = atof(argv[++i]);
        }else if(strcmp(argv[i], "--slip") == 0 && i + 1 < argc){
            char *end;
            double v = strtod(argv[++i], &end);
            if(strcmp(end, "pt") == 0){ slippage = 0; slip_points = v; }
            else if(!*end){ slippage = v; slip_points = 0; }
            else{
                fprintf(stderr, "bad --slip %s (0.01 for %%, 0.5pt for price points)\n", argv[i]);
                return 1;
            }
        }else if(strcmp(argv[i], "--fee") == 0 && i + 1 < argc){
            fee = atof(argv[++i]);
        }else if(strcmp(argv[i], "--out") == 0 && i + 1 < argc){
            out_path = argv[++i];
        }else if(strcmp(argv[i], "--html") == 0 && i + 1 < argc){
            report.path = argv[++i];
        }else if(strcmp(argv[i], "--sort") == 0 && i + 1 < argc){
            sort = argv[++i];
        }else if(strcmp(argv[i], "--sweep") == 0){
            sweeping = true;
        }else if(strcmp(argv[i], "--baseline") == 0){
            baseline = true;
        }else if(strcmp(argv[i], "--split") == 0 && i + 1 < argc){
            split = atof(argv[++i]);
            if(split <= 0 || split >= 1){
                fprintf(stderr, "--split must be between 0 and 1 (like 0.7)\n");
                return 1;
            }
        }else if(strcmp(argv[i], "--pbo") == 0 && i + 1 < argc){
            pbo = atoi(argv[++i]);
            if(pbo < 2 || pbo > 16 || pbo % 2){
                fprintf(stderr, "--pbo must be an even number of blocks from 2 to 16 (like 16)\n");
                return 1;
            }
        }else if(strcmp(argv[i], "--walk") == 0 && i + 1 < argc){
            walk = atoi(argv[++i]);
            if(walk < 1){
                fprintf(stderr, "--walk must be at least 1 step (like 5)\n");
                return 1;
            }
        }else if(strcmp(argv[i], "--series") == 0 && i + 1 < argc){
            if(series_count == MAX_SERIES){
                fprintf(stderr, "at most %d --series\n", MAX_SERIES);
                return 1;
            }
            series[series_count++] = argv[++i];
        }else if(strcmp(argv[i], "--study") == 0){
            const char *list = i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9' ? argv[++i] : "1,4,24";
            horizon_count = parse_horizons(list, horizons);
            if(horizon_count < 1) return 1;
        }else if(strcmp(argv[i], "--base") == 0 && i + 1 < argc){
            base_spec = argv[++i];
        }else if(strcmp(argv[i], "--param") == 0 && i + 1 < argc){
            if(zb_param_override(argv[++i])) return 1;
            params[param_count++] = argv[i];
        }else if(strcmp(argv[i], "--threads") == 0 && i + 1 < argc){
            threads = atoi(argv[++i]);
        }else if(positional == 0){
            data_path = argv[i];
            positional++;
        }else{
            path = argv[i];
            positional++;
        }
    }
    if(!data_path){
        fprintf(stderr, "usage: %s data.json|data.bin|binance:SYMBOL:INTERVAL:FROM[:TO]|dukascopy:SYMBOL:INTERVAL:FROM[:TO]|@list.txt [strategy.js|strategy.lua] [--config file.json] [--balance n] [--slip pct|0.5pt] [--fee pct] [--out file.json|csv] [--html report.html] [--series name=file.csv] [--param name=value] [--study 1,4,24] [--base data] [--baseline] [--sweep] [--split 0.7] [--pbo 16] [--walk 5] [--sort stat] [--threads n] [--version]\n", argv[0]);
        return 1;
    }
    if(horizon_count && (sweeping || split || walk || baseline || out_path || report.path)){
        fprintf(stderr, "--study works on a normal run, not with --sweep, --split, --walk, --baseline, --out or --html\n");
        return 1;
    }
    if(!horizon_count && (data_path[0] == '@' || base_spec)){
        fprintf(stderr, "%s needs --study\n", base_spec ? "--base" : "a @list of files");
        return 1;
    }
    if(baseline && (sweeping || split)){
        fprintf(stderr, "--baseline works on a normal run, not --sweep or --split yet\n");
        return 1;
    }
    if(pbo && !sweeping){
        fprintf(stderr, "--pbo needs --sweep\n");
        return 1;
    }
    if(walk && (!sweeping || split || pbo || out_path || report.path)){
        fprintf(stderr, "--walk needs --sweep and doesn't work with --split, --pbo, --out or --html yet\n");
        return 1;
    }
    if(report.path && split && !sweeping){
        fprintf(stderr, "--html works on a normal run or a --sweep, not --split alone\n");
        return 1;
    }
    // before anything runs or gets logged as a trial
    if(access(path, R_OK) != 0){
        perror(path);
        return 1;
    }
    report.strategy = path;
    report.data = data_path;

    // flags override the config file
    struct config config = default_config();
    if(config_path && read_config(config_path, &config)) return 1;
    if(!isnan(start_balance)) config.balance = start_balance;
    if(!isnan(slippage)) config.symbol.slippage = slippage;
    if(!isnan(slip_points)) config.symbol.slippage_points = slip_points;
    if(!isnan(fee)) config.symbol.maker = config.symbol.taker = fee;
    zb_set_symbol(&config.symbol);

    struct data d;
    struct account account = init_account(&config);

    // what makes  a run a different trial
    const char *data_arg = data_path;
    trial_setting("fee=%g slip=%g balance=%g", config.symbol.taker, config.symbol.slippage, config.balance);
    // only when set, so older trials keep their hash
    if(config.symbol.slippage_points) trial_setting("slip_pt=%g", config.symbol.slippage_points);

    for(int i = 0; i < series_count; i++) trial_setting("series=%s", series[i]);
    for(int i = 0; i < param_count; i++) trial_setting("param=%s", params[i]);
    if(horizon_count){
        char list[64] = {0};
        for(int i = 0, len = 0; i < horizon_count; i++) len += snprintf(list + len, sizeof list - len, i ? ",%d" : "%d", horizons[i]);
        trial_setting("study=%s", list);
    }
    if(base_spec) trial_setting("base=%s", base_spec);
    if(split) trial_setting("split=%g", split);
    if(walk) trial_setting("walk=%d", walk);

    // what every event is compared to (--base), read once
    struct data base = {0};
    char fetched[1024];
    if(base_spec && (resolve(base_spec, fetched, sizeof fetched) || read_data(fetched, &base))) return 1;

    if(data_path[0] == '@'){
        int err = run_pool(data_path, path, &config, config_path, series, series_count, horizons, horizon_count, base_spec ? &base : NULL, base_spec);
        if(base_spec) free_data(&base);
        destroy_account(&account);
        return err;
    }

    // 1. parse
    if(resolve(data_path, fetched, sizeof fetched)) return 1;
    if(read_data(fetched, &d)) return 1;
    char sym[64];
    symbol_of(data_path, sym, sizeof sym);
    if(load_series(&d, series, series_count, sym)){
        free_data(&d);
        return 1;
    }
    holdout_check(&d);
    uint64_t read = get_microseconds();
    printf("read in %zums (%zuus) \n", (read-start)/1000, read-start);

    if(sweeping){
        int err = walk ? run_walk(&d, path, &config, threads, sort, walk)
                       : run_sweep(&d, path, &config, threads, sort, out_path, split, pbo);
        uint64_t end = get_microseconds();
        printf("\nswept in %zums (%zuus) \n", (end-read)/1000, end-read);
        if(!err) err = trial_log(walk ? "walk" : "sweep", path, data_arg, config_path, &d);
        free_data(&d);
        destroy_account(&account);
        return err;
    }

    if(split){
        int err = run_split(&d, path, &config, split);
        if(!err) err = trial_log("split", path, data_arg, config_path, &d);
        free_data(&d);
        destroy_account(&account);
        return err;
    }

    // 2. backtest, frontend picked by strategy extension
    if(horizon_count) study_start();
    run_strategy(&d, &account, path);
    if(zb_check_overrides(path)){
        if(horizon_count) study_free();
        free_data(&d);
        if(base_spec) free_data(&base);
        destroy_account(&account);
        return 1;
    }

    // 3. export
    uint64_t end = get_microseconds();
    printf("backtested in %zums (%zuus) \n", (end-read)/1000, end-read);
    printf("total done in %zums (%zuus) \n", (end-start)/1000, end-start);

    if(horizon_count){
        study_collect(&d, 0, horizons, horizon_count, base_spec ? &base : NULL);
        print_study(horizons, horizon_count, config.symbol.taker, config.symbol.slippage, config.symbol.slippage_points, NULL, base_spec);
        int err = trial_log("study", path, data_arg, config_path, &d);
        study_free();
        free_data(&d);
        if(base_spec) free_data(&base);
        destroy_account(&account);
        return err;
    }

    printf("start balance: %f \n", account.start_balance);
    printf("final balance: %f \n", account.balance);
    printf("final equity: %f \n", account.equity);
    printf("total fills: %d \n", account.fills.len);

    struct results r = calculate_results(&account, &d);
    print_results(&r, &account);
    print_warnings(&r, config.symbol.market, "");
    if(baseline) print_baseline(&account, &d, config.symbol.taker, config.symbol.slippage);
    int err = out_path ? write_results(out_path, &r, &account) : 0;
    if(report.path){
        FILE *f = report_open(&d, &config);
        if(f){
            report_run(f, &r, &account, &d);
            err |= report_close(f);
        }else{
            err = 1;
        }
    }
    trial_result("trades=%.0f avg=%+.4f%% pf=%.2f ret=%.2f%% sharpe=%.2f maxdd=%.2f%%",
                 r.trades, r.avg_trade_pct, r.profit_factor, r.return_pct, r.sharpe, r.max_dd_pct);
    err |= trial_log("run", path, data_arg, config_path, &d);

    // 4. free & return
    free_data(&d);
    destroy_account(&account);
    return err;
}

bool is_spec(const char *s){
    return strncmp(s, "binance:", 8) == 0 || strncmp(s, "binance-um:", 11) == 0 || strncmp(s, "dukascopy:", 10) == 0;
}

// take ex."1,4,24" into bars
int parse_horizons(const char *list, int *out){
    int n = 0;
    const char *s = list;
    while(*s){
        char *end;
        long h = strtol(s, &end, 10);
        if(end == s || h < 1 || h > 100000 || (*end && *end != ',') || n == MAX_HORIZONS){
            fprintf(stderr, "--study wants up to %d horizons in bars, like 1,4,24\n", MAX_HORIZONS);
            return 0;
        }
        out[n++] = h;
        s = *end ? end + 1 : end;
    }
    return n;
}

int resolve(const char *arg, char *out, size_t n){
    if(!is_spec(arg)){
        snprintf(out, n, "%s", arg);
        return 0;
    }
    if(strstr(arg, ":funding:")){
        fprintf(stderr, "funding isn't bars, pass it as --series funding=%s\n", arg);
        return 1;
    }
    return fetch_spec(arg, out, n);
}

int load_series(struct data *d, const char **series, int count, const char *sym){
    for(int i = 0; i < count; i++){
        char arg[1100], resolved[1100], csv[1024];
        const char *at = strstr(series[i], "{SYM}");
        if(at) snprintf(arg, sizeof arg, "%.*s%s%s", (int)(at - series[i]), series[i], sym, at + 5);
        else snprintf(arg, sizeof arg, "%s", series[i]);

        const char *eq = strchr(arg, '=');
        const char *use = arg;
        if(eq && is_spec(eq + 1)){
            if(!strstr(eq + 1, ":funding:")){
                fprintf(stderr, "--series takes a csv or binance-um:SYMBOL:funding:FROM[:TO]\n");
                return 1;
            }
            if(fetch_spec(eq + 1, csv, sizeof csv)) return 1;
            snprintf(resolved, sizeof resolved, "%.*s=%s", (int)(eq - arg), arg, csv);
            use = resolved;
        }
        if(read_series(use, d)) return 1;
    }
    return 0;
}

// binance-um:XYZUSDT:1h:... -> XYZUSDT, path/XYZUSDT-1h-....bin -> XYZUSDT
void symbol_of(const char *arg, char *out, size_t n){
    const char *s = arg;
    size_t len;
    if(is_spec(arg)){
        s = strchr(arg, ':') + 1;
        len = strcspn(s, ":");
    }else{
        const char *slash = strrchr(arg, '/');
        if(slash) s = slash + 1;
        len = strcspn(s, "-.");
    }
    snprintf(out, n, "%.*s", (int)len, s);
}

// --study over every file in the list, pooled
int run_pool(const char *list, const char *path, struct config *config, const char *config_path, const char **series, int series_count, int *horizons, int count, struct data *base, const char *base_spec){
    uint64_t start = get_microseconds();
    FILE *f = fopen(list + 1, "r");
    if(!f){
        perror(list + 1);
        return 1;
    }

    char **names = NULL;
    int n = 0, cap = 0, failed = 0;
    double from = INFINITY, to = -INFINITY;
    uint32_t bars = 0;
    char line[1024];
    while(fgets(line, sizeof line, f)){
        line[strcspn(line, "\r\n")] = 0;
        if(!line[0] || line[0] == '#') continue;
        if(n == cap){
            cap = cap ? cap * 2 : 64;
            names = realloc(names, sizeof *names * cap);
        }
        char sym[64], file[1024];
        symbol_of(line, sym, sizeof sym);
        names[n] = strdup(sym);
        int at = n++;

        struct data d;
        if(resolve(line, file, sizeof file) || read_data(file, &d)){
            failed++;
            continue;
        }
        if(load_series(&d, series, series_count, sym)){
            free_data(&d);
            failed++;
            continue;
        }
        holdout_check(&d);

        struct account account = init_account(config);
        study_start();
        run_strategy(&d, &account, path);
        if(zb_check_overrides(path)){
            destroy_account(&account);
            free_data(&d);
            fclose(f);
            study_free();
            for(int i = 0; i < n; i++) free(names[i]);
            free(names);
            return 1;
        }
        study_collect(&d, at, horizons, count, base);
        if(d.length){
            from = fmin(from, d.t[0]);
            to = fmax(to, d.t[d.length - 1]);
            bars += d.length;
        }
        destroy_account(&account);
        free_data(&d);
    }
    fclose(f);

    uint64_t end = get_microseconds();
    printf("\nran %d files in %zums (%zuus)%s", n - failed, (end - start) / 1000, end - start, failed ? "" : "\n");
    if(failed) printf(", %d failed to load (errors above)\n", failed);

    print_study(horizons, count, config->symbol.taker, config->symbol.slippage, config->symbol.slippage_points, (const char **)names, base_spec);
    trial_span(from, to, bars);
    int err = trial_log("study", path, list, config_path, NULL);

    study_free();
    for(int i = 0; i < n; i++) free(names[i]);
    free(names);
    return err;
}
