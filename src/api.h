#pragma once
#include "quickjs/quickjs.h"
#include <stdint.h>

extern _Thread_local uint32_t api_bar;

JSValue js_buy_market(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_sell_market(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_buy_limit(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_sell_limit(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_position_count(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_equity(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_balance(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_free_margin(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_open_positions(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_close(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_flatten(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);

JSValue js_mark(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
void js_symbol(JSContext *ctx, JSValue global);
JSValue js_param(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);

JSValue js_console_log(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_console_debug(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_console_warn(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
JSValue js_console_error(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
