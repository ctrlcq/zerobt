#include "ta.h"
#include "api.h"
#include "zb.h"
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

#define PUSH(list, val) do {                                              \
    if ((list).len == (list).cap) {                                       \
        (list).cap = (list).cap ? (list).cap * 2 : 16;                    \
        (list).items = realloc((list).items, sizeof *(list).items * (list).cap); \
    }                                                                     \
    (list).items[(list).len++] = (val);                                   \
} while (0)

#define MAX_PARAMS 4

typedef const char *(*indicator_fn)(const double *in, size_t n, double *params, double *out);

typedef struct {
    const char *name;
    indicator_fn fn;
    int param_count;
    const char *usage;
    bool bars;
} indicator;

typedef struct {
    int indicator;
    const void *key; // series identifier (js obj or data col ptr)
    JSValue series; // keep array alive (js only)
    double params[MAX_PARAMS];
    double *values;
    size_t n;
} line;

typedef struct { line *items; int len, cap; } line_list;

const char *sma(const double *in, size_t n, double *params, double *out);
const char *ema(const double *in, size_t n, double *params, double *out);
const char *rsi(const double *in, size_t n, double *params, double *out);
const char *atr(const double *in, size_t n, double *params, double *out);

line *find_line(int indicator, const void *key, double *params);
line *compute_line(int indicator, const void *key, const double *series, size_t n, double *params, const char **err);
bool same_line(line *l, int indicator, const void *key, double *params);
JSValue js_indicator(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic);

indicator indicators[] = {
    { .name = "sma", .fn = sma, .param_count = 1, .usage = "sma(series, length)" },
    { .name = "ema", .fn = ema, .param_count = 1, .usage = "ema(series, length)" },
    { .name = "rsi", .fn = rsi, .param_count = 1, .usage = "rsi(series, length)" },
    { .name = "atr", .fn = atr, .param_count = 1, .usage = "atr(length)", .bars = true },
};
int indicator_count = sizeof(indicators) / sizeof(indicators[0]);

#define MAX_INDICATORS 64
_Static_assert(sizeof(indicators) / sizeof(indicators[0]) <= MAX_INDICATORS, "raise MAX_INDICATORS");

_Thread_local struct cache {
    line_list lines;
    int last[MAX_INDICATORS];
} cache;

int ta_count(void){
    return indicator_count;
}

const char *ta_name(int i){
    return indicators[i].name;
}

bool ta_bars(int i){
    return indicators[i].bars;
}

void ta_register(JSContext *ctx, JSValue global){
    for(int i = 0; i < indicator_count; i++){
        indicator *ind = &indicators[i];
        // magic = idx into indicators[] so one js fn handles all
        JSValue fn = JS_NewCFunctionMagic(ctx, js_indicator, ind->name, 1 + ind->param_count, JS_CFUNC_generic_magic, i);
        JS_SetPropertyStr(ctx, global, ind->name, fn);
    }
}

void ta_cleanup(JSContext *ctx){
    for(int i = 0; i < cache.lines.len; i++){
        if(ctx) JS_FreeValue(ctx, cache.lines.items[i].series);
        free(cache.lines.items[i].values);
    }
    free(cache.lines.items);
    cache = (struct cache){0};
}

JSValue js_indicator(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic){
    indicator *ind = &indicators[magic];
    int first = ind->bars ? 0 : 1;
    if(argc < first + ind->param_count) return JS_ThrowTypeError(ctx, "usage: %s", ind->usage);

    double params[MAX_PARAMS] = {0};
    for(int i = 0; i < ind->param_count; i++){
        if(JS_VALUE_GET_TAG(argv[first + i]) == JS_TAG_INT){
            params[i] = JS_VALUE_GET_INT(argv[first + i]);
        }else if(JS_ToFloat64(ctx, &params[i], argv[first + i])){
            return JS_EXCEPTION;
        }
    }

    if(ind->bars){
        const char *err = NULL;
        struct data *d = zb_data();
        double v = ta_value(magic, d->c, d->length, params, &err);
        if(err) return JS_ThrowRangeError(ctx, "%s: %s", ind->name, err);
        return JS_NewFloat64(ctx, v);
    }

    if(JS_VALUE_GET_TAG(argv[0]) != JS_TAG_OBJECT)
        return JS_ThrowTypeError(ctx, "%s: series must be a Float64Array like close", ind->name);
    void *key = JS_VALUE_GET_PTR(argv[0]);

    // already computed -> just return the value at this bar
    line *l = find_line(magic, key, params);
    if(l) return JS_NewFloat64(ctx, api_bar < l->n ? l->values[api_bar] : NAN);

    // otherwise get the raw data, compute the whole line and cache it
    if(JS_GetTypedArrayType(argv[0]) != JS_TYPED_ARRAY_FLOAT64)
        return JS_ThrowTypeError(ctx, "%s: series must be a Float64Array like close", ind->name);

    size_t offset, byte_len, elem_size, buf_size;
    JSValue buf = JS_GetTypedArrayBuffer(ctx, argv[0], &offset, &byte_len, &elem_size);
    if(JS_IsException(buf)) return JS_EXCEPTION;

    uint8_t *raw = JS_GetArrayBuffer(ctx, &buf_size, buf);
    JS_FreeValue(ctx, buf);
    if(!raw) return JS_EXCEPTION;

    const double *series = (const double *)(raw + offset);
    size_t n = byte_len / sizeof(double);

    const char *err = NULL;
    l = compute_line(magic, key, series, n, params, &err);
    if(!l) return JS_ThrowRangeError(ctx, "%s: %s", ind->name, err);

    l->series = JS_DupValue(ctx, argv[0]);
    return JS_NewFloat64(ctx, api_bar < l->n ? l->values[api_bar] : NAN);
}

// fast path for non js callers. true if already computed
bool ta_find(int indicator, const double *series, double *params, double *out){
    if(indicator < 0 || indicator >= indicator_count) return false;
    line *l = find_line(indicator, series, params);
    if(!l) return false;
    *out = api_bar < l->n ? l->values[api_bar] : NAN;
    return true;
}

// for non js callers. key = the series ptr itself
double ta_value(int indicator, const double *series, size_t n, double *params, const char **err){
    line *l = find_line(indicator, series, params);
    if(!l) l = compute_line(indicator, series, series, n, params, err);
    if(!l) return NAN;
    return api_bar < l->n ? l->values[api_bar] : NAN;
}

line *compute_line(int indicator, const void *key, const double *series, size_t n, double *params, const char **err){
    double *values = malloc(sizeof(double) * n);
    if(!values){
        *err = "out of memory";
        return NULL;
    }

    *err = indicators[indicator].fn(series, n, params, values);
    if(*err){
        free(values);
        return NULL;
    }

    line new_line = {
        .indicator = indicator,
        .key = key,
        .series = JS_UNDEFINED,
        .values = values,
        .n = n,
    };
    memcpy(new_line.params, params, sizeof(new_line.params));

    PUSH(cache.lines, new_line);
    cache.last[indicator] = cache.lines.len - 1;
    return &cache.lines.items[cache.lines.len - 1];
}

line *find_line(int indicator, const void *key, double *params){
    int last = cache.last[indicator];
    if(last < cache.lines.len && same_line(&cache.lines.items[last], indicator, key, params))
        return &cache.lines.items[last];

    for(int i = 0; i < cache.lines.len; i++){
        line *l = &cache.lines.items[i];
        if(!same_line(l, indicator, key, params)) continue;
        cache.last[indicator] = i;
        return l;
    }
    return NULL;
}

bool same_line(line *l, int indicator, const void *key, double *params){
    if(l->indicator != indicator || l->key != key) return false;
    for(int i = 0; i < indicators[indicator].param_count; i++){
        if(l->params[i] != params[i]) return false;
    }
    return true;
}

const char *sma(const double *in, size_t n, double *params, double *out){
    if(params[0] < 1) return "length must be >= 1";
    size_t length = (size_t)params[0];

    double sum = 0;
    for(size_t i = 0; i < n; i++){
        sum += in[i];
        if(i >= length) sum -= in[i - length];
        out[i] = i + 1 >= length ? sum / length : NAN;
    }
    return NULL;
}

const char *ema(const double *in, size_t n, double *params, double *out){
    if(params[0] < 1) return "length must be >= 1";
    size_t length = (size_t)params[0];

    double alpha = 2.0 / (length + 1);
    double sum = 0;
    for(size_t i = 0; i < n; i++){
        if(i + 1 < length){
            sum += in[i];
            out[i] = NAN;
        }else if(i + 1 == length){
            sum += in[i];
            out[i] = sum / length;
        }else{
            out[i] = alpha * in[i] + (1 - alpha) * out[i - 1];
        }
    }
    return NULL;
}

// wilder smoothing of the ups and downs
const char *rsi(const double *in, size_t n, double *params, double *out){
    if(params[0] < 1) return "length must be >= 1";
    size_t length = (size_t)params[0];

    double up = 0, down = 0;
    for(size_t i = 0; i < n; i++){
        out[i] = NAN;
        if(i == 0) continue;
        double change = in[i] - in[i - 1];
        double u = change > 0 ? change : 0, d = change < 0 ? -change : 0;
        if(i < length){
            up += u;
            down += d;
            continue;
        }
        if(i == length){
            up = (up + u) / length;
            down = (down + d) / length;
        }else{
            up = (up * (length - 1) + u) / length;
            down = (down * (length - 1) + d) / length;
        }
        out[i] = down == 0 ? 100 : up == 0 ? 0 : 100 - 100 / (1 + up / down);
    }
    return NULL;
}

const char *atr(const double *in, size_t n, double *params, double *out){
    if(params[0] < 1) return "length must be >= 1";
    size_t length = (size_t)params[0];
    struct data *d = zb_data();
    const double *h = d->h, *l = d->l;
    in = d->c;

    double sum = 0;
    for(size_t i = 0; i < n; i++){
        double tr = h[i] - l[i];
        if(i){
            double a = fabs(h[i] - in[i - 1]), b = fabs(l[i] - in[i - 1]);
            if(a > tr) tr = a;
            if(b > tr) tr = b;
        }
        if(i + 1 < length){
            sum += tr;
            out[i] = NAN;
        }else if(i + 1 == length){
            out[i] = (sum + tr) / length;
        }else{
            out[i] = (out[i - 1] * (length - 1) + tr) / length;
        }
    }
    return NULL;
}

