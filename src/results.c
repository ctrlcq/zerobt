#include "results.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <math.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define STAT(x) { #x, offsetof(struct results, x) }

const struct stat_field stat_fields[] = {
    STAT(equity), STAT(balance), STAT(profit), STAT(return_pct),
    STAT(max_dd), STAT(max_dd_pct), STAT(sharpe), STAT(bar_seconds), STAT(exposure_pct), STAT(skew), STAT(kurt),
    STAT(fills), STAT(fees), STAT(breakeven_fee), STAT(breakeven_pts), STAT(trades), STAT(wins), STAT(win_rate),
    STAT(avg_win), STAT(avg_loss), STAT(avg_trade_pct), STAT(profit_factor), STAT(best), STAT(worst),
    STAT(open_positions), STAT(unrealized),
};
const int stat_count = sizeof(stat_fields) / sizeof(stat_fields[0]);

const char *reason_names[] = { "", "order", "market", "manual", "stop_loss", "take_profit", "liquidated" };

void plot(const char *title, const double *v, int n, int height, double base, const char *base_label, bool fill);
void meter(double frac, const char *col);
void histogram(struct account *acc, trade_sum *t);
void write_json(FILE *f, struct results *r, struct account *acc, trade_sum *t);
void write_csv(FILE *f, struct account *acc, trade_sum *t);
bool ends_with(const char *s, const char *ext);
int by_value(const void *a, const void *b);
int fit_width(int margin, int max);
void print_checks(struct account *acc, double bar_seconds);

struct { const char *red, *green, *yellow, *dim, *bold, *off; } color;

struct results calculate_results(struct account *acc, struct data *d){
    struct results r = {
        .equity = acc->equity,
        .balance = acc->balance,
        .fills = acc->fills.len,
        .profit = acc->equity - acc->start_balance,
    };
    r.return_pct = r.profit / acc->start_balance * 100;
    double traded = 0, contracts = 0;
    for(int i = 0; i < acc->fills.len; i++){
        r.fees += acc->fills.items[i].fee;
        traded += acc->fills.items[i].price * acc->fills.items[i].qty;
        contracts += acc->fills.items[i].qty;
    }
    traded *= acc->symbol.multiplier;
    r.breakeven_fee = traded > 0 ? (r.profit + r.fees) / traded * 100 : 0;
    r.breakeven_pts = contracts > 0 ? r.profit / (contracts * acc->symbol.multiplier) : 0;

    // 1. drawdown + sharpe
    double *e = acc->equity_history;
    int n = acc->equity_history_length;
    double peak = acc->start_balance, sum = 0, sq = 0, cu = 0, qu = 0;
    int k = 0;
    for(int i = 0; i < n; i++){
        if(e[i] > peak) peak = e[i];
        double dd = e[i] - peak;
        if(dd < r.max_dd) r.max_dd = dd;
        if(peak > 0 && dd / peak * 100 < r.max_dd_pct) r.max_dd_pct = dd / peak * 100;

        double prev = i ? e[i - 1] : acc->start_balance;
        if(prev <= 0) continue;
        double ret = e[i] / prev - 1;
        double r2 = ret * ret;
        sum += ret;
        sq += r2;
        cu += r2 * ret;
        qu += r2 * r2;
        k++;
    }
    if(k > 1 && n > 1 && n <= (int)d->length){
        double mean = sum / k, var = sq / k - mean * mean;
        r.bar_seconds = (d->t[n - 1] - d->t[0]) / (n - 1);
        // crypto -> 365 days, risk free 0 (todo)
        if(var > 0 && r.bar_seconds > 0) r.sharpe = mean / sqrt(var) * sqrt(365 * 86400 / r.bar_seconds);

        double m2 = mean * mean;
        double m3 = cu / k - 3 * mean * sq / k + 2 * m2 * mean;
        double m4 = qu / k - 4 * mean * cu / k + 6 * m2 * sq / k - 3 * m2 * m2;
        if(var > 0){
            r.skew = m3 / (var * sqrt(var));
            r.kurt = m4 / (var * var);
        }
    }
    r.exposure_pct = n ? 100.0 * acc->bars_in_market / n : 0;

    r.open_positions = acc->open.len;
    for(int i = 0; i < acc->open.len; i++) r.unrealized += acc->open.items[i].unrealized;

    // 2. trades
    trade_sum *t = sum_trades(acc);
    double won = 0, lost = 0, entered = 0;
    for(int i = 0; i < acc->closed.len; i++){
        double p = t[acc->closed.items[i].id].pnl;
        entered += t[acc->closed.items[i].id].entry_value;
        if(r.trades == 0 || p > r.best) r.best = p;
        if(r.trades == 0 || p < r.worst) r.worst = p;
        r.trades++;
        if(p > 0){ r.wins++; won += p; }
        else lost += p;
    }
    free(t);

    double losses = r.trades - r.wins;
    r.win_rate = r.trades ? 100 * r.wins / r.trades : 0;
    r.avg_win = r.wins ? won / r.wins : 0;
    r.avg_loss = losses ? lost / losses : 0;
    // net pnl per $ put in so trades of any size count by their size
    entered *= acc->symbol.multiplier;
    r.avg_trade_pct = entered > 0 ? (won + lost) / entered * 100 : 0;
    r.profit_factor = lost < 0 ? won / -lost : won > 0 ? INFINITY : 0;
    return r;
}

// indexed by position id
trade_sum *sum_trades(struct account *acc){
    uint64_t max_id = 0;
    for(int i = 0; i < acc->fills.len; i++)
        if(acc->fills.items[i].position_id > max_id) max_id = acc->fills.items[i].position_id;

    trade_sum *t = calloc(max_id + 1, sizeof(trade_sum));
    for(int i = 0; i < acc->closed.len; i++) t[acc->closed.items[i].id].side = acc->closed.items[i].side;
    for(int i = 0; i < acc->open.len; i++) t[acc->open.items[i].id].side = acc->open.items[i].side;

    for(int i = 0; i < acc->fills.len; i++){
        fill *f = &acc->fills.items[i];
        trade_sum *s = &t[f->position_id];
        s->pnl += f->pnl - f->fee;
        if(f->side != s->side){
            s->exit_qty += f->qty;
            s->exit_value += f->qty * f->price;
        }else{
            s->entry_value += f->qty * f->price;
        }
    }
    return t;
}

void set_colors(void){
    bool tty = isatty(STDOUT_FILENO);
    color.red    = tty ? "\033[31m" : "";
    color.green  = tty ? "\033[32m" : "";
    color.yellow = tty ? "\033[33m" : "";
    color.dim    = tty ? "\033[2m"  : "";
    color.bold   = tty ? "\033[1m"  : "";
    color.off    = tty ? "\033[0m"  : "";
}

// warn when a backtest looks better than it would trade
void print_warnings(struct results *r, struct symbol_config *s, const char *who){
    set_colors();
    if(r->max_dd_pct <= -100 && s->market == MARKET_NONE)
        printf("%swarning: %sequity hit 0. without \"market\" in the config there's no margin check, so orders can be way bigger than the account%s\n",
               color.yellow, who, color.off);
    if(!(r->profit > 0 && r->trades)) return;

    if(in_points(s)){
        double tick = s->tick ? s->tick : s->slippage_points;
        if(tick && r->breakeven_pts < tick)
            printf("%swarning: %s+%.4g pt per fill wipes out the profit, less than %s (%g)%s\n", color.yellow, who,
                   r->breakeven_pts, s->tick ? "1 tick" : "the slippage already in", tick, color.off);
    }else if(r->breakeven_fee < 0.05){
        printf("%swarning: %sbreak-even fee is %.4f%% per fill, below real fees (~0.02-0.1%%). try --fee 0.05 --slip 0.005%s\n",
               color.yellow, who, r->breakeven_fee, color.off);
    }
}

bool in_points(struct symbol_config *s){
    return s->multiplier != 1 || s->slippage_points > 0 || s->commission > 0;
}

void print_results(struct results *r, struct account *acc){
    set_colors();
    const char *pl = r->profit >= 0 ? color.green : color.red;
    printf("\n%sperformance%s\n", color.bold, color.off);
    printf("  %-14s %s%12.2f %9.2f%%%s\n", "net profit", pl, r->profit, r->return_pct, color.off);
    printf("  %-14s %s%12.2f %9.2f%%%s  ", "max drawdown", color.red, r->max_dd, r->max_dd_pct, color.off);
    meter(-r->max_dd_pct / 100, color.red);
    printf("\n  %-14s %12.2f   %sper bar, 365d/yr, %.2fs bars, rf 0%s\n",
           "sharpe", r->sharpe, color.dim, r->bar_seconds, color.off);
    printf("  %-14s %12s %9.2f%%  ", "exposure", "", r->exposure_pct);
    meter(r->exposure_pct / 100, "");
    printf("\n  %-14s %12.2f\n", "fees", r->fees);
    if(in_points(&acc->symbol))
        printf("  %-14s %12s %+9.4g pt  %sper fill on top of today's costs, profit would be 0%s\n",
               "break-even", "", r->breakeven_pts, color.dim, color.off);
    else
        printf("  %-14s %12s %9.4f%%  %sper fill, profit would be 0 at this fee%s\n",
               "break-even fee", "", r->breakeven_fee, color.dim, color.off);

    int longs = 0;
    for(int i = 0; i < acc->closed.len; i++) longs += acc->closed.items[i].side == SIDE_LONG;
    printf("\n%strades%s %.0f  %s(%d long / %d short)%s\n", color.bold, color.off, r->trades,
           color.dim, longs, acc->closed.len - longs, color.off);
    printf("  %-14s %12s %9.2f%%  ", "win rate", "", r->win_rate);
    meter(r->win_rate / 100, color.green);
    printf("  %.0fW / %.0fL\n", r->wins, r->trades - r->wins);
    printf("  %-14s %s%12.2f%s\n", "avg win", color.green, r->avg_win, color.off);
    printf("  %-14s %s%12.2f%s\n", "avg loss", color.red, r->avg_loss, color.off);
    printf("  %-14s %12s %9.4f%%  %snet, of the trade's size%s\n", "avg trade", "", r->avg_trade_pct, color.dim, color.off);
    printf("  %-14s %12.2f\n", "profit factor", r->profit_factor);
    printf("  %-14s %s%12.2f%s / %s%.2f%s\n", "best / worst", color.green, r->best, color.off, color.red, r->worst, color.off);
    print_checks(acc, r->bar_seconds);
    if(r->open_positions)
        printf("  %-14s %12.2f   %s%.0f still open (unrealized), not in trade stats%s\n",
               "open", r->unrealized, color.dim, r->open_positions, color.off);

    trade_sum *t = sum_trades(acc);
    int liq = 0;
    position *first = NULL;
    for(int i = 0; i < acc->closed.len; i++){
        position *p = &acc->closed.items[i];
        if(p->close_reason != CLOSE_REASON_LIQUIDATED) continue;
        if(!first) first = p;
        liq++;
    }
    if(first){
        trade_sum *s = &t[first->id];
        printf("  %s%-14s %12d   first at %.2f, t %lu%s\n", color.red, "liquidated", liq,
               s->exit_qty ? s->exit_value / s->exit_qty : first->price, first->closed_at, color.off);
    }

    int n = acc->equity_history_length;
    if(n <= 0 || !acc->equity_history){ free(t); return; }
    plot("equity", acc->equity_history, n, 15, acc->start_balance, "start balance", false);

    // drawdown in %
    double *dd = malloc(sizeof(double) * n);
    double peak = acc->start_balance;
    for(int i = 0; i < n; i++){
        double e = acc->equity_history[i];
        if(e > peak) peak = e;
        dd[i] = peak > 0 ? (e - peak) / peak * 100 : 0;
    }
    plot("drawdown %", dd, n, 8, 0, "peak", true);
    free(dd);

    histogram(acc, t);
    free(t);
}

void print_checks(struct account *acc, double bar_seconds){
    int n = acc->closed.len, added = 0;
    if(!n || bar_seconds <= 0) return;
    double *held = malloc(sizeof(double) * n);
    int reasons[CLOSE_REASON_LIQUIDATED + 1] = {0};
    for(int i = 0; i < n; i++){
        position *p = &acc->closed.items[i];
        held[i] = (double)(p->closed_at - p->opened_at) / bar_seconds;
        if(p->close_reason <= CLOSE_REASON_LIQUIDATED) reasons[p->close_reason]++;
        if(p->total_qty > p->starting_qty) added++;
    }
    qsort(held, n, sizeof(double), by_value);

    printf("  %-14s %12.1f   %smedian, max %.1f, in bars%s\n", "held", held[n / 2], color.dim, held[n - 1], color.off);
    printf("  %-14s %12s  ", "exits", "");
    for(int k = 1; k <= CLOSE_REASON_LIQUIDATED; k++)
        if(reasons[k]) printf(" %s %d", reason_names[k], reasons[k]);
    printf("\n  %-14s %12d   %sentered more than once (same-side orders net into one position)%s\n",
           "added to", added, color.dim, color.off);
    free(held);
}

void meter(double frac, const char *col){
    enum { CELLS = 20 };
    if(frac < 0) frac = 0;
    if(frac > 1) frac = 1;
    int full = (int)(frac * CELLS + 0.5);
    printf("%s", col);
    for(int i = 0; i < CELLS; i++) fputs(i < full ? "█" : "░", stdout);
    printf("%s", color.off);
}

// terminal width minus the labels, max when not a tty
int fit_width(int margin, int max){
    struct winsize ws;
    if(ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0 || ws.ws_col == 0) return max;
    int w = ws.ws_col - margin;
    return w < 20 ? 20 : w > max ? max : w;
}

void plot(const char *title, const double *v, int n, int height, double base, const char *base_label, bool fill){
    enum { WIDTH = 160 };

    // 1. min / max
    double top = v[0];
    double bottom = v[0];
    for(int i = 1; i < n; i++){
        if(v[i] > top) top = v[i];
        if(v[i] < bottom) bottom = v[i];
    }
    double span = top - bottom;
    if(fill && span <= 0) return;

    // 2. avg / worst (when filled) in bucket -> row
    int max = fit_width(15, WIDTH);
    int width = n < max ? n : max;
    int col[WIDTH];
    for(int x = 0; x < width; x++){
        int from = (long)x * n / width;
        int to   = (long)(x + 1) * n / width;

        double tot = 0, low = v[from];
        for(int i = from; i < to; i++){
            tot += v[i];
            if(v[i] < low) low = v[i];
        }
        double y = fill ? low : tot / (to - from);

        col[x] = span > 0 ? (int)((y - bottom) / span * (height - 1) + 0.5)
                          : height / 2;
    }

    // base row
    int row_base = -1;
    if(span > 0 && base >= bottom && base <= top)
        row_base = (int)((base - bottom) / span * (height - 1) + 0.5);

    // 3. draw
    printf("\n%s%s%s (%d bars)\n", color.bold, title, color.off, n);
    for(int row = height - 1; row >= 0; row--){
        if(row == height - 1)  printf("%12.2f |", top);
        else if(row == 0)      printf("%12.2f |", bottom);
        else                   printf("%12s |", "");

        if(fill) printf("%s", color.red);
        for(int x = 0; x < width; x++){
            bool on = fill ? row >= col[x] && row <= row_base : col[x] == row;
            if(on)                 fputs(fill ? "█" : "*", stdout);
            else if(row == row_base) putchar('-');
            else                   putchar(' ');
        }
        printf("%s\n", color.off);
    }
    printf("%12s +", "");
    for(int x = 0; x < width; x++) putchar('-');
    printf("\n%14s(- = %s %.2f)\n", "", base_label, base);
}

void histogram(struct account *acc, trade_sum *t){
    enum { BUCKETS = 15, WIDTH = 50 };
    int n = acc->closed.len;
    if(n == 0) return;

    double *p = malloc(sizeof(double) * n);
    for(int i = 0; i < n; i++) p[i] = t[acc->closed.items[i].id].pnl;
    qsort(p, n, sizeof(double), by_value);

    // 1st..99th percentile
    double lo = p[n / 100], hi = p[n - 1 - n / 100];
    if(lo > 0) lo = 0;
    if(hi < 0) hi = 0;
    if(hi <= lo){ free(p); return; }

    // 0 on a bucket edge (dont mix wins and losses)
    double w = (hi - lo) / BUCKETS;
    lo = -ceil(-lo / w - 1e-9) * w;

    // labels + count take ~40 cols
    int width = fit_width(40, WIDTH);
    int count[BUCKETS] = {0}, most = 0;
    for(int i = 0; i < n; i++){
        int b = (int)floor((p[i] - lo) / w);
        if(b < 0) b = 0;
        if(b >= BUCKETS) b = BUCKETS - 1;
        if(++count[b] > most) most = count[b];
    }
    free(p);

    printf("\n%strade pnl%s (%d trades, outer rows include the outliers)\n", color.bold, color.off, n);
    for(int b = BUCKETS - 1; b >= 0; b--){
        double from = lo + b * w, to = from + w;
        const char *c = to <= 1e-9 ? color.red : color.green;
        int len = count[b] ? (int)((double)count[b] * width / most + 0.5) : 0;
        if(count[b] && len == 0) len = 1;

        printf("%12.2f .. %-12.2f |%s", from, to, c);
        for(int i = 0; i < len; i++) fputs("█", stdout);
        printf("%s %d\n", color.off, count[b]);
    }
    printf("\n");
}

int find_stat(const char *name){
    for(int i = 0; i < stat_count; i++) if(strcmp(stat_fields[i].name, name) == 0) return i;
    return -1;
}

double stat(struct results *r, int i){
    return *(double *)((char *)r + stat_fields[i].offset);
}

// json has no inf/nan
void write_number(FILE *f, double x){
    if(isfinite(x)) fprintf(f, "%.10g", x);
    else fprintf(f, "null");
}

int write_results(const char *path, struct results *r, struct account *acc){
    FILE *f = fopen(path, "w");
    if(!f){ perror(path); return 1; }

    trade_sum *t = sum_trades(acc);
    if(ends_with(path, ".csv")) write_csv(f, acc, t);
    else write_json(f, r, acc, t);
    free(t);

    fclose(f);
    printf("wrote %s\n", path);
    return 0;
}

void write_json(FILE *f, struct results *r, struct account *acc, trade_sum *t){
    fprintf(f, "{\n  \"stats\": {");
    for(int i = 0; i < stat_count; i++){
        fprintf(f, "%s\n    \"%s\": ", i ? "," : "", stat_fields[i].name);
        write_number(f, stat(r, i));
    }

    fprintf(f, "\n  },\n  \"trades\": [");
    for(int i = 0; i < acc->closed.len; i++){
        position *p = &acc->closed.items[i];
        trade_sum *s = &t[p->id];
        fprintf(f, "%s\n    {\"id\": %lu, \"side\": \"%s\", \"opened_at\": %lu, \"closed_at\": %lu, \"qty\": ",
                i ? "," : "", p->id, p->side == SIDE_LONG ? "long" : "short", p->opened_at, p->closed_at);
        write_number(f, p->total_qty);
        fprintf(f, ", \"entry\": ");
        write_number(f, p->price);
        fprintf(f, ", \"exit\": ");
        write_number(f, s->exit_qty ? s->exit_value / s->exit_qty : p->price);
        fprintf(f, ", \"pnl\": ");
        write_number(f, s->pnl);
        fprintf(f, ", \"reason\": \"%s\", \"tag\": ", reason_names[p->close_reason]);
        const char *tag = tag_text(acc, p->tag);
        fprintf(f, "%s}", tag ? tag : "null");
    }

    fprintf(f, "\n  ],\n  \"equity\": [");
    for(int i = 0; i < acc->equity_history_length; i++){
        if(i) fputc(',', f);
        write_number(f, acc->equity_history[i]);
    }
    fprintf(f, "]\n}\n");
}

void write_csv(FILE *f, struct account *acc, trade_sum *t){
    fprintf(f, "id,side,opened_at,closed_at,qty,entry,exit,pnl,reason,tag\n");
    for(int i = 0; i < acc->closed.len; i++){
        position *p = &acc->closed.items[i];
        trade_sum *s = &t[p->id];
        fprintf(f, "%lu,%s,%lu,%lu,%.10g,%.10g,%.10g,%.10g,%s,",
                p->id, p->side == SIDE_LONG ? "long" : "short", p->opened_at, p->closed_at,
                p->total_qty, p->price, s->exit_qty ? s->exit_value / s->exit_qty : p->price, s->pnl,
                reason_names[p->close_reason]);
        // quoted, "" for a quote inside
        const char *tag = tag_text(acc, p->tag);
        if(tag){
            fputc('"', f);
            for(; *tag; tag++){
                if(*tag == '"') fputc('"', f);
                fputc(*tag, f);
            }
            fputc('"', f);
        }
        fputc('\n', f);
    }
}

int by_value(const void *a, const void *b){
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

bool ends_with(const char *s, const char *ext){
    size_t n = strlen(s), e = strlen(ext);
    return n >= e && strcmp(s + n - e, ext) == 0;
}
