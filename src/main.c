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
    bool sweeping = false, baseline = false;
    double start_balance = NAN, slippage = NAN, fee = NAN, split = 0;
    int threads = sysconf(_SC_NPROCESSORS_ONLN), pbo = 0, walk = 0;
    int positional = 0;
    const char *series[MAX_SERIES];
    int series_count = 0;
    int horizons[MAX_HORIZONS], horizon_count = 0;
    for(int i = 1; i < argc; i++){
        if(strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0){
            printf("zbt %s\n", ZB_VERSION);
            return 0;
        }else if(strcmp(argv[i], "--config") == 0 && i + 1 < argc){
            config_path = argv[++i];
        }else if(strcmp(argv[i], "--balance") == 0 && i + 1 < argc){
            start_balance = atof(argv[++i]);
        }else if(strcmp(argv[i], "--slip") == 0 && i + 1 < argc){
            slippage = atof(argv[++i]);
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
        fprintf(stderr, "usage: %s data.json|data.bin|binance:SYMBOL:INTERVAL:FROM[:TO] [strategy.js|strategy.lua] [--config file.json] [--balance n] [--slip pct] [--fee pct] [--out file.json|csv] [--html report.html] [--series name=file.csv] [--study 1,4,24] [--baseline] [--sweep] [--split 0.7] [--pbo 16] [--walk 5] [--sort stat] [--threads n] [--version]\n", argv[0]);
        return 1;
    }
    if(horizon_count && (sweeping || split || walk || baseline || out_path || report.path)){
        fprintf(stderr, "--study works on a normal run, not with --sweep, --split, --walk, --baseline, --out or --html\n");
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
    if(!isnan(fee)) config.symbol.maker = config.symbol.taker = fee;

    struct data d;
    struct account account = init_account(&config);

    // what makes  a run a different trial
    const char *data_arg = data_path;
    trial_setting("fee=%g slip=%g balance=%g", config.symbol.taker, config.symbol.slippage, config.balance);

    for(int i = 0; i < series_count; i++) trial_setting("series=%s", series[i]);
    if(horizon_count){
        char list[64] = {0};
        for(int i = 0, len = 0; i < horizon_count; i++) len += snprintf(list + len, sizeof list - len, i ? ",%d" : "%d", horizons[i]);
        trial_setting("study=%s", list);
    }
    if(split) trial_setting("split=%g", split);
    if(walk) trial_setting("walk=%d", walk);

    // 1. parse (binance:... -> fetched into the cache)
    char fetched[1024];
    if(is_spec(data_path)){
        if(strstr(data_path, ":funding:")){
            fprintf(stderr, "funding isn't bars, pass it as --series funding=%s\n", data_path);
            return 1;
        }
        if(fetch_spec(data_path, fetched, sizeof fetched)) return 1;
        data_path = fetched;
    }
    if(read_data(data_path, &d)) return 1;
    // series
    for(int i = 0; i < series_count; i++){
        const char *arg = series[i], *eq = strchr(arg, '=');
        char resolved[1100], csv[1024];
        if(eq && is_spec(eq + 1)){
            if(!strstr(eq + 1, ":funding:")){
                fprintf(stderr, "--series takes a csv or binance-um:SYMBOL:funding:FROM[:TO]\n");
                free_data(&d);
                return 1;
            }
            if(fetch_spec(eq + 1, csv, sizeof csv)){
                free_data(&d);
                return 1;
            }
            snprintf(resolved, sizeof resolved, "%.*s=%s", (int)(eq - arg), arg, csv);
            arg = resolved;
        }
        if(read_series(arg, &d)){
            free_data(&d);
            return 1;
        }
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

    // 3. export
    uint64_t end = get_microseconds();
    printf("backtested in %zums (%zuus) \n", (end-read)/1000, end-read);
    printf("total done in %zums (%zuus) \n", (end-start)/1000, end-start);

    if(horizon_count){
        print_study(&d, horizons, horizon_count, config.symbol.taker, config.symbol.slippage);
        int err = trial_log("study", path, data_arg, config_path, &d);
        free_data(&d);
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
    return strncmp(s, "binance:", 8) == 0 || strncmp(s, "binance-um:", 11) == 0;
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
