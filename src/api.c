#include "api.h"
#include "broker.h"
#include "quickjs/quickjs.h"
#include "trading_types.h"
#include "zb.h"
#include <stdlib.h>
#include <math.h>

_Thread_local uint32_t api_bar = 0;

int read_bracket(JSContext *ctx, JSValueConst opts, const char *name, double *price, double *qty){
    JSValue v = JS_GetPropertyStr(ctx, opts, name);
    if(JS_IsUndefined(v) || JS_IsNull(v)) return 0;

    //full pos
    *qty = -1;
    int err = 0;
    if(JS_IsObject(v)){
        JSValue p = JS_GetPropertyStr(ctx, v, "price");
        JSValue q = JS_GetPropertyStr(ctx, v, "qty");
        err |= JS_ToFloat64(ctx, price, p);
        if(!JS_IsUndefined(q)) err |= JS_ToFloat64(ctx, qty, q);
        JS_FreeValue(ctx, p);
        JS_FreeValue(ctx, q);
    }else{
        err |= JS_ToFloat64(ctx, price, v);
    }
    JS_FreeValue(ctx, v);
    return err ? -1 : 1;
}

int read_brackets(JSContext *ctx, int argc, JSValueConst *argv, int i, double *b){
    b[0] = b[1] = b[2] = b[3] = NAN;
    if(argc <= i || JS_IsUndefined(argv[i]) || JS_IsNull(argv[i])) return 0;

    JSValue opts = JS_ToObject(ctx, argv[i]);
    if(JS_IsException(opts)) return -1;
    //b: sl, sl qty, tp, tp qty
    int has_sl = read_bracket(ctx, opts, "sl", &b[0], &b[1]);
    int has_tp = read_bracket(ctx, opts, "tp", &b[2], &b[3]);
    JS_FreeValue(ctx, opts);
    return has_sl < 0 || has_tp < 0 ? -1 : 0;
}

int read_tag(JSContext *ctx, int argc, JSValueConst *argv, int i, double id){
    if(!id || argc <= i || !JS_IsObject(argv[i])) return 0;
    JSValue v = JS_GetPropertyStr(ctx, argv[i], "tag");
    if(JS_IsException(v)) return -1;
    if(JS_IsUndefined(v)) return 0;

    JSValue s = JS_JSONStringify(ctx, v, JS_UNDEFINED, JS_UNDEFINED);
    JS_FreeValue(ctx, v);
    if(JS_IsException(s)) return -1;
    if(JS_IsString(s)){
        const char *text = JS_ToCString(ctx, s);
        zb_tag(id, text);
        JS_FreeCString(ctx, text);
    }
    JS_FreeValue(ctx, s);
    return 0;
}

JSValue js_buy_market(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    double qty, b[4];
    if (JS_ToFloat64(ctx, &qty, argv[0])) return JS_EXCEPTION;
    if (read_brackets(ctx, argc, argv, 1, b)) return JS_EXCEPTION;

    double id = zb_buy_market(qty, b[0], b[1], b[2], b[3]);
    if (read_tag(ctx, argc, argv, 1, id)) return JS_EXCEPTION;
    return JS_NewFloat64(ctx, id);
}

JSValue js_sell_market(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    double qty, b[4];
    if (JS_ToFloat64(ctx, &qty, argv[0])) return JS_EXCEPTION;
    if (read_brackets(ctx, argc, argv, 1, b)) return JS_EXCEPTION;

    double id = zb_sell_market(qty, b[0], b[1], b[2], b[3]);
    if (read_tag(ctx, argc, argv, 1, id)) return JS_EXCEPTION;
    return JS_NewFloat64(ctx, id);
}

JSValue js_buy_limit(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if(argc < 2) return JS_ThrowTypeError(ctx, "usage: buyLimit(price, qty, { sl, tp })");

    double price, qty, b[4];
    if (JS_ToFloat64(ctx, &price, argv[0])) return JS_EXCEPTION;
    if (JS_ToFloat64(ctx, &qty, argv[1])) return JS_EXCEPTION;
    if (read_brackets(ctx, argc, argv, 2, b)) return JS_EXCEPTION;

    double id = zb_buy_limit(price, qty, b[0], b[1], b[2], b[3]);
    if (read_tag(ctx, argc, argv, 2, id)) return JS_EXCEPTION;
    return JS_NewFloat64(ctx, id);
}

JSValue js_sell_limit(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if(argc < 2) return JS_ThrowTypeError(ctx, "usage: sellLimit(price, qty, { sl, tp })");

    double price, qty, b[4];
    if (JS_ToFloat64(ctx, &price, argv[0])) return JS_EXCEPTION;
    if (JS_ToFloat64(ctx, &qty, argv[1])) return JS_EXCEPTION;
    if (read_brackets(ctx, argc, argv, 2, b)) return JS_EXCEPTION;

    double id = zb_sell_limit(price, qty, b[0], b[1], b[2], b[3]);
    if (read_tag(ctx, argc, argv, 2, id)) return JS_EXCEPTION;
    return JS_NewFloat64(ctx, id);
}

JSValue js_position_count(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    struct account *acct = JS_GetContextOpaque(ctx);
    if(!acct) return JS_ThrowInternalError(ctx, "account is not available");

    return JS_NewInt32(ctx, acct->open.len);
}

JSValue js_equity(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return JS_NewFloat64(ctx, zb_equity());
}

JSValue js_balance(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return JS_NewFloat64(ctx, zb_balance());
}

JSValue js_free_margin(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return JS_NewFloat64(ctx, zb_free_margin());
}

JSValue js_open_positions(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    struct account *acct = JS_GetContextOpaque(ctx);
    if(!acct) return JS_ThrowInternalError(ctx, "account is not available");

    JSValue open = JS_NewArray(ctx);
    for(int i = 0; i < acct->open.len; i++){
        JSValue pos = JS_NewObject(ctx);
        JS_DefinePropertyValueStr(ctx, pos, "id", JS_NewInt64(ctx, acct->open.items[i].id), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "orderId", JS_NewInt64(ctx, acct->open.items[i].order_id), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "price", JS_NewFloat64(ctx, acct->open.items[i].price), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "startingQty", JS_NewFloat64(ctx, acct->open.items[i].starting_qty), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "remainingQty", JS_NewFloat64(ctx, acct->open.items[i].remaining_qty), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "side", JS_NewInt64(ctx, acct->open.items[i].side), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "status", JS_NewInt64(ctx, acct->open.items[i].status), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "type", JS_NewInt64(ctx, acct->open.items[i].type), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "symbol", JS_NewString(ctx, acct->open.items[i].symbol), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "unrealized", JS_NewFloat64(ctx, acct->open.items[i].unrealized), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "openedAt", JS_NewInt64(ctx, acct->open.items[i].opened_at), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "updatedAt", JS_NewInt64(ctx, acct->open.items[i].updated_at), JS_PROP_NORMAL);
        JS_DefinePropertyValueStr(ctx, pos, "closedAt", JS_NewInt64(ctx, acct->open.items[i].closed_at), JS_PROP_NORMAL);
        JS_DefinePropertyValueUint32(ctx, open, i, pos, JS_PROP_NORMAL);
    }

    return open;
}


JSValue js_close(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    double id;
    if (JS_ToFloat64(ctx, &id, argv[0])) return JS_EXCEPTION;

    struct account *acct = JS_GetContextOpaque(ctx);
    if(!acct) return JS_ThrowInternalError(ctx, "account is not available");

    acct->close_position(acct, id);

    return JS_UNDEFINED;
}

JSValue js_flatten(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    struct account *acct = JS_GetContextOpaque(ctx);
    if(!acct) return JS_ThrowInternalError(ctx, "account is not available");

    // backwards cus close swap removes from open
    for(int i = acct->open.len - 1; i >= 0; i--)
        acct->close_position(acct, acct->open.items[i].id);

    return JS_UNDEFINED;
}

void js_symbol(JSContext *ctx, JSValue global){
    zb_sym s = zb_symbol();
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "name", JS_NewString(ctx, s.name));
    JS_SetPropertyStr(ctx, o, "market", JS_NewString(ctx, s.market));
    JS_SetPropertyStr(ctx, o, "multiplier", JS_NewFloat64(ctx, s.multiplier));
    JS_SetPropertyStr(ctx, o, "tick", JS_NewFloat64(ctx, s.tick));
    JS_SetPropertyStr(ctx, o, "maker", JS_NewFloat64(ctx, s.maker));
    JS_SetPropertyStr(ctx, o, "taker", JS_NewFloat64(ctx, s.taker));
    JS_SetPropertyStr(ctx, o, "slippage", JS_NewFloat64(ctx, s.slippage));
    JS_SetPropertyStr(ctx, o, "slippage_points", JS_NewFloat64(ctx, s.slippage_points));
    JS_SetPropertyStr(ctx, o, "commission", JS_NewFloat64(ctx, s.commission));
    JS_SetPropertyStr(ctx, o, "initial", JS_NewFloat64(ctx, s.initial));
    JS_SetPropertyStr(ctx, o, "maintenance", JS_NewFloat64(ctx, s.maintenance));
    JS_SetPropertyStr(ctx, o, "initial_margin", JS_NewFloat64(ctx, s.initial_margin));
    JS_SetPropertyStr(ctx, o, "maintenance_margin", JS_NewFloat64(ctx, s.maintenance_margin));
    JS_SetPropertyStr(ctx, o, "shortable", JS_NewBool(ctx, s.shortable));
    JS_FreezeObject(ctx, o);
    JS_SetPropertyStr(ctx, global, "symbol", o);
}

JSValue js_mark(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    double side = 1;
    if(argc > 0 && !JS_IsUndefined(argv[0]) && JS_ToFloat64(ctx, &side, argv[0])) return JS_EXCEPTION;
    zb_mark(side < 0 ? -1 : 1);
    return JS_UNDEFINED;
}

JSValue js_param(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    // param(name, default, min, max, step)
    // 
    if(argc < 2) return JS_ThrowTypeError(ctx, "usage: param(name, default, min, max, step)");

    const char *name = JS_ToCString(ctx, argv[0]);
    if(!name) return JS_EXCEPTION;

    double def, min, max, step = 1;
    int err = JS_ToFloat64(ctx, &def, argv[1]);
    min = max = def;
    if(argc > 2) err |= JS_ToFloat64(ctx, &min, argv[2]);
    if(argc > 3) err |= JS_ToFloat64(ctx, &max, argv[3]);
    if(argc > 4) err |= JS_ToFloat64(ctx, &step, argv[4]);
    if(err){
        JS_FreeCString(ctx, name);
        return JS_EXCEPTION;
    }

    double v = zb_param(name, def, min, max, step);
    JS_FreeCString(ctx, name);
    return JS_NewFloat64(ctx, v);
}

JSValue js_log(JSContext *ctx, int argc, JSValueConst *argv, const char *style){
    if(zb_quiet()) return JS_UNDEFINED;
    fprintf(stderr, "\x1b[%sm", style);
    for (int i = 0; i < argc; i++) {
        const char *s = JS_ToCString(ctx, argv[i]);
        if (!s) { fprintf(stderr, "\x1b[0m\n"); return JS_EXCEPTION; }
        fprintf(stderr, "%s%s", i ? " " : "", s);
        JS_FreeCString(ctx, s);
    }
    fprintf(stderr, "\x1b[0m\n");
    return JS_UNDEFINED;
}

JSValue js_console_log(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return js_log(ctx, argc, argv, "0");
}
JSValue js_console_debug(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv){
    return js_log(ctx, argc, argv, "90");
}
JSValue js_console_warn(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv){
    return js_log(ctx, argc, argv, "3;33");
}
JSValue js_console_error(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv){
    return js_log(ctx, argc, argv, "1;31");
}
