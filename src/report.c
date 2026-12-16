#include "report.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#define POINTS 2000
#define TRADES 10000
#define MARK "/*DATA*/null"

const char report_html[] = {
#embed "report.html"
, 0 };

struct report report;

void equity_points(FILE *f, struct account *acc, struct data *d);
void months(FILE *f, struct account *acc, struct data *d);
void trades(FILE *f, struct account *acc);
void numbers(FILE *f, const char *key, const double *v, const int *idx, int n, const char *fmt);
time_t next_month(time_t t);

// the page up to the data, then the meta
FILE *report_open(struct data *d, struct config *c){
    FILE *f = fopen(report.path, "w");
    if(!f){ perror(report.path); return NULL; }

    const char *at = strstr(report_html, MARK);
    fwrite(report_html, 1, at - report_html, f);

    struct symbol_config *s = &c->symbol;
    fprintf(f, "{\"version\": \"%s\", \"strategy\": ", ZB_VERSION);
    json_str(f, report.strategy);
    fprintf(f, ", \"data\": ");
    json_str(f, report.data);
    fprintf(f, ", \"bars\": %u, \"from\": %.0f, \"to\": %.0f", d->length, d->length ? d->t[0] : 0, d->length ? d->t[d->length - 1] : 0);
    fprintf(f, ", \"config\": {\"symbol\": ");
    json_str(f, s->name);
    fprintf(f, ", \"market\": \"%s\", \"balance\": %.10g, \"initial\": %.10g, \"maintenance\": %.10g, "
               "\"maker\": %.10g, \"taker\": %.10g, \"slippage\": %.10g, \"slippage_points\": %.10g, \"volume_pct\": %.10g, "
               "\"multiplier\": %.10g, \"tick\": %.10g, \"commission\": %.10g}",
            market_names[s->market], c->balance, s->initial, s->maintenance, s->maker, s->taker, s->slippage, s->slippage_points, s->volume_pct,
            s->multiplier, s->tick, s->commission);

    return f;
}

int report_close(FILE *f){
    fputc('}', f);
    fputs(strstr(report_html, MARK) + strlen(MARK), f);
    fclose(f);
    printf("wrote %s\n", report.path);
    return 0;
}

void report_run(FILE *f, struct results *r, struct account *acc, struct data *d){
    fprintf(f, ", \"run\": {\"stats\": {");
    for(int i = 0; i < stat_count; i++){
        fprintf(f, "%s\"%s\": ", i ? ", " : "", stat_fields[i].name);
        write_number(f, stat(r, i));
    }

    fprintf(f, "}, \"start\": %.10g", acc->start_balance);
    equity_points(f, acc, d);
    months(f, acc, d);
    trades(f, acc);
    fprintf(f, "}");
}

// min + max of every bucket, so the drawdowns stay exact
void equity_points(FILE *f, struct account *acc, struct data *d){
    int n = acc->equity_history_length;
    if(n > (int)d->length) n = d->length;
    double *equity = acc->equity_history;
    int *idx = malloc(sizeof(int) * (2 * POINTS + 2)), k = 0;

    int buckets = n > 2 * POINTS ? POINTS : n;
    for(int b = 0; b < buckets; b++){
        int from = (long)b * n / buckets;
        int to = (long)(b + 1) * n / buckets;

        int lo = from, hi = from;
        for(int i = from; i < to; i++){
            if(equity[i] < equity[lo]) lo = i;
            if(equity[i] > equity[hi]) hi = i;
        }

        idx[k++] = lo < hi ? lo : hi;
        if(lo != hi) idx[k++] = lo < hi ? hi : lo;
    }
    if(k && idx[k - 1] != n - 1) idx[k++] = n - 1;

    numbers(f, "t", d->t, idx, k, "%.0f");
    numbers(f, "equity", equity, idx, k, "%.8g");
    numbers(f, "close", d->c, idx, k, "%.8g");
    free(idx);
}

void months(FILE *f, struct account *acc, struct data *d){
    int n = acc->equity_history_length;
    if(n > (int)d->length) n = d->length;
    double *equity = acc->equity_history, start = acc->start_balance;

    fprintf(f, ", \"months\": [");
    time_t next = 0;
    int first = 1;
    for(int i = 0; i <= n; i++){
        if(i < n && (time_t)d->t[i] < next) continue;
        if(i){
            struct tm tm;
            time_t t = d->t[i - 1];
            gmtime_r(&t, &tm);

            fprintf(f, "%s[%d, %d, ", first ? "" : ", ", tm.tm_year + 1900, tm.tm_mon + 1);
            write_number(f, start > 0 ? (equity[i - 1] / start - 1) * 100 : NAN);
            fprintf(f, "]");

            start = equity[i - 1];
            first = 0;
        }
        if(i < n) next = next_month(d->t[i]);
    }
    fprintf(f, "]");
}

time_t next_month(time_t t){
    struct tm tm;
    gmtime_r(&t, &tm);
    tm.tm_mon++;
    tm.tm_mday = 1;
    tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
    return timegm(&tm);
}

// pnl of all trades + details of the last TRADES
void trades(FILE *f, struct account *acc){
    int n = acc->closed.len, from = n > TRADES ? n - TRADES : 0;
    trade_sum *t = sum_trades(acc);
    fprintf(f, ", \"trades\": {\"total\": %d, \"from\": %d, \"pnl\": [", n, from);

    for(int i = 0; i < n; i++){
        if(i) fputc(',', f);

        double p = t[acc->closed.items[i].id].pnl;
        if(isfinite(p)) fprintf(f, "%.2f", p);
        else fprintf(f, "null");
    }

    // [opened, closed, side, qty, entry, exit, reason, tag]
    fprintf(f, "], \"list\": [");
    for(int i = from; i < n; i++){
        position *p = &acc->closed.items[i];
        trade_sum *s = &t[p->id];
        fprintf(f, "%s[%lu,%lu,%d,", i > from ? "," : "", p->opened_at, p->closed_at, p->side);
        write_number(f, p->total_qty);
        fputc(',', f);
        write_number(f, p->price);
        fputc(',', f);
        write_number(f, s->exit_qty ? s->exit_value / s->exit_qty : p->price);
        fprintf(f, ",%d,", p->close_reason);
        // as a string, the page parses it
        const char *tag = tag_text(acc, p->tag);
        if(tag) json_str(f, tag);
        else fprintf(f, "null");
        fputc(']', f);
    }
    fprintf(f, "]}");
    free(t);
}

void numbers(FILE *f, const char *key, const double *v, const int *idx, int n, const char *fmt){
    fprintf(f, ", \"%s\": [", key);
    for(int i = 0; i < n; i++){
        if(i) fputc(',', f);
        double x = v[idx[i]];
        if(isfinite(x)) fprintf(f, fmt, x);
        else fprintf(f, "null");
    }
    fprintf(f, "]");
}

// escape < too so it cant close the script tag
void json_str(FILE *f, const char *s){
    fputc('"', f);
    for(; s && *s; s++){
        unsigned char ch = *s;
        if(ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if(ch < 0x20 || ch == '<') fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}
