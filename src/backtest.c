#include "backtest.h"
#include "matching_engine.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "api.h"
#include "ta.h"
#include "zb.h"
#include "quickjs/quickjs.h"

struct matching_engine;

static void print_exception(JSContext *ctx) {
    JSValue exc = JS_GetException(ctx);
    const char *msg = JS_ToCString(ctx, exc);
    fprintf(stderr, "JS error: %s\n", msg ? msg : "(unknown)");
    JS_FreeCString(ctx, msg);

    //stack has the line numbers
    JSValue stack = JS_GetPropertyStr(ctx, exc, "stack");
    if(JS_IsString(stack)){
        const char *s = JS_ToCString(ctx, stack);
        if(s) fprintf(stderr, "%s", s);
        JS_FreeCString(ctx, s);
    }
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, exc);
}

static int set_series(JSContext *ctx, JSValue global, const char *name, double *vals, uint32_t n){
    // js reads column mem directly (0 copy)
    size_t bytes = (size_t)n * sizeof(double);
    JSValue buf = JS_NewArrayBuffer(ctx, (uint8_t *)vals, bytes, 0, NULL, NULL, false);
    if (JS_IsException(buf)) return -1;
    JS_SetImmutableArrayBuffer(buf, true);

    JSValue arr = JS_NewTypedArray(ctx, 1, (JSValueConst *)&buf, JS_TYPED_ARRAY_FLOAT64);
    JS_FreeValue(ctx, buf);
    if (JS_IsException(arr)) return -1;

    //takes ownership of arr
    JS_SetPropertyStr(ctx, global, name, arr);
    return 0;
}

char *wrap_source(const char *src, size_t src_len, const char **names, int count, size_t *out_len);

const char *exposed[] = { "time", "open", "high", "low", "close", "volume", "broker", "param", "mark", "console" };
int exposed_count = sizeof(exposed) / sizeof(exposed[0]);

#define MAX_NAMES 128

static int expose_bars(JSContext *ctx, JSValue global, struct data *d){
    uint32_t n = d->length;
    int err = 0;
    err |= set_series(ctx, global, "time",   d->t, n);
    err |= set_series(ctx, global, "open",   d->o, n);
    err |= set_series(ctx, global, "high",   d->h, n);
    err |= set_series(ctx, global, "low",    d->l, n);
    err |= set_series(ctx, global, "close",  d->c, n);
    err |= set_series(ctx, global, "volume", d->v, n);

    for(int k = 0; k < d->extra && !err; k++){
        JSAtom atom = JS_NewAtom(ctx, d->names[k]);
        int used = JS_HasProperty(ctx, global, atom);
        JS_FreeAtom(ctx, atom);
        if(used){
            fprintf(stderr, "--series %s: name already used by js or zbt, pick another\n", d->names[k]);
            return -2;
        }
        err |= set_series(ctx, global, d->names[k], d->x[k], n);
    }
    return err;
}

char *wrap_source(const char *src, size_t src_len, const char **names, int count, size_t *out_len){
    const char *footer = "\n;return { init: typeof init == 'function' ? init : undefined,"
                         " update: typeof update == 'function' ? update : undefined };})";

    size_t len = strlen("(function(){") + strlen(footer) + src_len;
    for(int i = 0; i < count; i++){
        len += strlen(names[i]) + 1;
    }

    char *out = malloc(len + 1);
    if(!out) return NULL;

    char *p = out;
    p += sprintf(p, "(function(");
    for(int i = 0; i < count; i++){
        p += sprintf(p, i ? ",%s" : "%s", names[i]);
    }
    p += sprintf(p, "){");
    memcpy(p, src, src_len);
    p += src_len;
    p += sprintf(p, "%s", footer);

    *out_len = p - out;
    return out;
}

//for sweeps
_Thread_local struct js {
    JSRuntime *rt;
    JSContext *ctx;
    JSValue global;
    JSValue wrapper;
    JSValue args[MAX_NAMES];
    int count;
    const char *path;
} js;

void run(struct data *d, struct account *account, const char *path){
    if(js_load_strategy(d, path) == 0) js_run_strategy(account);
    js_free_strategy();
}

int js_load_strategy(struct data *d, const char *path){
    //everything that doesnt change between runs

    js = (struct js){ .global = JS_UNDEFINED, .wrapper = JS_UNDEFINED, .path = path };
    zb_set_data(d);

    js.rt = JS_NewRuntime();
    js.ctx = js.rt ? JS_NewContext(js.rt) : NULL;
    if(!js.ctx){
        fprintf(stderr, "couldnt create js context\n");
        return -1;
    }
    JSContext *ctx = js.ctx;

    // 1. read script
    FILE *file = fopen(path, "r");
    if(file == NULL) {
        fprintf(stderr, "couldnt open %s\n", path);
        return -1;
    }

    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);

    char *src = malloc(size + 1);
    fread(src, 1, size, file);
    src[size] = '\0';
    fclose(file);
    size_t src_len = size;

    //2. expose commands
    JSValue global = js.global = JS_GetGlobalObject(ctx);
    JSValue broker = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, broker, "buyMarket", JS_NewCFunction(ctx, js_buy_market, "buyMarket", 1));
    JS_SetPropertyStr(ctx, broker, "sellMarket", JS_NewCFunction(ctx, js_sell_market, "sellMarket", 1));
    JS_SetPropertyStr(ctx, broker, "buyLimit", JS_NewCFunction(ctx, js_buy_limit, "buyLimit", 1));
    JS_SetPropertyStr(ctx, broker, "sellLimit", JS_NewCFunction(ctx, js_sell_limit, "sellLimit", 1));
    JS_SetPropertyStr(ctx, broker, "positionCount", JS_NewCFunction(ctx, js_position_count, "positionCount", 1));
    JS_SetPropertyStr(ctx, broker, "equity", JS_NewCFunction(ctx, js_equity, "equity", 0));
    JS_SetPropertyStr(ctx, broker, "balance", JS_NewCFunction(ctx, js_balance, "balance", 0));
    JS_SetPropertyStr(ctx, broker, "freeMargin", JS_NewCFunction(ctx, js_free_margin, "freeMargin", 0));
    JS_SetPropertyStr(ctx, broker, "openPositions", JS_NewCFunction(ctx, js_open_positions, "openPositions", 0));
    JS_SetPropertyStr(ctx, broker, "close", JS_NewCFunction(ctx, js_close, "close", 1));
    JS_SetPropertyStr(ctx, broker, "flatten", JS_NewCFunction(ctx, js_flatten, "flatten", 1));
    JS_SetPropertyStr(ctx, global, "broker", broker);
    JS_SetPropertyStr(ctx, global, "param", JS_NewCFunction(ctx, js_param, "param", 5));
    JS_SetPropertyStr(ctx, global, "mark", JS_NewCFunction(ctx, js_mark, "mark", 1));
    js_symbol(ctx, global);
    ta_register(ctx, global);

    JSValue console = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, console, "log", JS_NewCFunction(ctx, js_console_log, "log", 1));
    JS_SetPropertyStr(ctx, console, "debug", JS_NewCFunction(ctx, js_console_debug, "debug", 1));
    JS_SetPropertyStr(ctx, console, "warn", JS_NewCFunction(ctx, js_console_warn, "warn", 1));
    JS_SetPropertyStr(ctx, console, "error", JS_NewCFunction(ctx, js_console_error, "error", 1));
    JS_SetPropertyStr(ctx, global, "console", console);

    const char *time_js = "globalThis.hour = t => t % 86400 / 3600;"
                          "globalThis.weekday = t => (Math.floor(t / 86400) + 3) % 7;"
                          "globalThis.day = t => Math.floor(t / 86400);";
    JS_FreeValue(ctx, JS_Eval(ctx, time_js, strlen(time_js), "<time>", JS_EVAL_TYPE_GLOBAL));

    int exposed_err = expose_bars(ctx, global, d);
    if (exposed_err) {
        if(exposed_err == -1) print_exception(ctx);
        free(src);
        return -1;
    }

    //3. wrap script
    const char *names[MAX_NAMES];
    int count = 0;
    for(int i = 0; i < exposed_count && count < MAX_NAMES; i++) names[count++] = exposed[i];
    for(int i = 0; i < ta_count() && count < MAX_NAMES; i++) names[count++] = ta_name(i);
    for(int k = 0; k < d->extra && count < MAX_NAMES; k++) names[count++] = d->names[k];

    size_t wrapped_len;
    char *wrapped = wrap_source(src, src_len, names, count, &wrapped_len);
    free(src);
    if(!wrapped){
        fprintf(stderr, "out of memory\n");
        return -1;
    }

    js.wrapper = JS_Eval(ctx, wrapped, wrapped_len, path, JS_EVAL_TYPE_GLOBAL);
    free(wrapped);
    if(JS_IsException(js.wrapper)){
        print_exception(ctx);
        return -1;
    }

    for(int i = 0; i < count; i++){
        js.args[i] = JS_GetPropertyStr(ctx, global, names[i]);
    }
    js.count = count;
    return 0;
}

void js_run_strategy(struct account *account){
    JSContext *ctx = js.ctx;
    struct data *d = zb_data();
    JS_SetContextOpaque(ctx, account);
    zb_init(d, account);

    // calling the wrapper returns init and update
    JSValue fns = JS_Call(ctx, js.wrapper, JS_UNDEFINED, js.count, js.args);
    if(JS_IsException(fns)){
        print_exception(ctx);
        return;
    }

    //4. get fns
    JSValue init_fn   = JS_GetPropertyStr(ctx, fns, "init");
    JSValue update_fn = JS_GetPropertyStr(ctx, fns, "update");
    JS_FreeValue(ctx, fns);

    //5. run init
    if (JS_IsFunction(ctx, init_fn)) {
        JSValue ret = JS_Call(ctx, init_fn, JS_UNDEFINED, 0, NULL);
        if (JS_IsException(ret)) print_exception(ctx);
        JS_FreeValue(ctx, ret);
    }

    // 6. run update
    if (!JS_IsFunction(ctx, update_fn)) {
        fprintf(stderr, "%s has no update() function\n", js.path);
    } else {
        for(uint32_t i = 0; i < d->length; i++){
            zb_step(i);
            JSValue idx = JS_NewInt32(ctx, i);
            JSValue ret = JS_Call(ctx, update_fn, JS_UNDEFINED, 1, &idx);
            if (JS_IsException(ret)) {
                print_exception(ctx);
                break;
            }
            //ints dont need freeing in qjs
            JS_FreeValue(ctx, ret);
        }
    }
    
    // clean up
    JS_FreeValue(ctx, init_fn);
    JS_FreeValue(ctx, update_fn);
    ta_cleanup(ctx);
}

void js_free_strategy(void){
    if(js.ctx){
        for(int i = 0; i < js.count; i++) JS_FreeValue(js.ctx, js.args[i]);
        JS_FreeValue(js.ctx, js.wrapper);
        JS_FreeValue(js.ctx, js.global);
        ta_cleanup(js.ctx);
        JS_FreeContext(js.ctx);
    }
    if(js.rt) JS_FreeRuntime(js.rt);
    js = (struct js){0};
}
