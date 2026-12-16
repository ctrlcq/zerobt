local ffi = require("ffi")
ffi.cdef[[
void zb_step(uint32_t i);
uint32_t zb_bars(void);
const double *zb_series(int col);
int zb_series_count(void);
const char *zb_series_name(int i);
const double *zb_series_named(const char *name);
const char *zb_error(void);
double zb_ta(int indicator, const double *series, double p0, double p1, double p2, double p3);
void zb_ta_all(int indicator, const double *series, double *out, double p0, double p1, double p2, double p3);
int zb_ta_count(void);
const char *zb_ta_name(int i);
bool zb_ta_bars(int i);
int zb_ta_outputs(int i);
typedef struct {
    double id, order_id;
    double price, qty, unrealized;
    double opened_at;
    int side;
} zb_pos;
typedef struct {
    const char *name, *market;
    double multiplier, tick;
    double maker, taker, commission, slippage, slippage_points;
    double initial, maintenance;
    double initial_margin, maintenance_margin;
    int shortable;
} zb_sym;
zb_sym zb_symbol(void);
int zb_position_count(void);
zb_pos zb_position(int i);
double zb_equity(void);
double zb_balance(void);
double zb_free_margin(void);
double zb_buy_market(double qty, double sl, double sl_qty, double tp, double tp_qty);
double zb_sell_market(double qty, double sl, double sl_qty, double tp, double tp_qty);
double zb_buy_limit(double price, double qty, double sl, double sl_qty, double tp, double tp_qty);
double zb_sell_limit(double price, double qty, double sl, double sl_qty, double tp, double tp_qty);
void zb_tag(double order_id, const char *tag);
void zb_close(double id);
void zb_flatten(void);
void zb_mark(int side);
double zb_param(const char *name, double def, double min, double max, double step);
bool zb_quiet(void);
]]
local C = ffi.C
local nan = 0/0

-- bars (why is lua 1 indexed...)
bars   = C.zb_bars()
time   = C.zb_series(0)
open   = C.zb_series(1)
high   = C.zb_series(2)
low    = C.zb_series(3)
close  = C.zb_series(4)
volume = C.zb_series(5)

-- the config's symbol, read only
do
    local s = C.zb_symbol()
    local t = { name = ffi.string(s.name), market = ffi.string(s.market), multiplier = s.multiplier, tick = s.tick,
                maker = s.maker, taker = s.taker, slippage = s.slippage, slippage_points = s.slippage_points, commission = s.commission,
                initial = s.initial, maintenance = s.maintenance, initial_margin = s.initial_margin,
                maintenance_margin = s.maintenance_margin, shortable = s.shortable ~= 0 }
    symbol = setmetatable({}, { __index = t, __newindex = function(_, k) error("symbol." .. tostring(k) .. " is read only, set it in the config", 2) end })
end

-- time helpers
function hour(t) return t % 86400 / 3600 end                 -- 13.5 = 13:30
function weekday(t) return (math.floor(t / 86400) + 3) % 7 end -- 0 = monday .. 6 = sunday
function day(t) return math.floor(t / 86400) end               -- changes at 00:00

-- --series
local function series()
    for i = 0, C.zb_series_count() - 1 do
        local name = ffi.string(C.zb_series_name(i))
        if _G[name] ~= nil then error("--series " .. name .. ": name already used by lua or zbt, pick another", 0) end
        _G[name] = C.zb_series_named(name)
    end
end

-- sl/tp can be a price or { price = , qty = }
local function bracket(v)
    if v == nil then return nan, nan end
    if type(v) == "table" then return v.price, v.qty or nan end
    return v, nan
end

local function brackets(o)
    if o == nil then return nan, nan, nan, nan end
    local sl, sl_qty = bracket(o.sl)
    local tp, tp_qty = bracket(o.tp)
    return sl, sl_qty, tp, tp_qty
end

-- tags are stored as json
local function json(v)
    local t = type(v)
    if t == "string" then
        return '"' .. v:gsub('[%c"\\]', function(c)
            if c == '"' or c == "\\" then return "\\" .. c end
            return string.format("\\u%04x", c:byte())
        end) .. '"'
    elseif t == "number" then
        if v ~= v or v == math.huge or v == -math.huge then return "null" end
        return string.format("%.14g", v)
    elseif t == "boolean" then
        return tostring(v)
    elseif t == "table" then
        local out = {}
        -- a list if it has [1], else an object
        if v[1] ~= nil then
            for i = 1, #v do out[i] = json(v[i]) end
            return "[" .. table.concat(out, ",") .. "]"
        end
        for k, x in pairs(v) do out[#out + 1] = json(tostring(k)) .. ":" .. json(x) end
        return "{" .. table.concat(out, ",") .. "}"
    end
    return "null"
end

local function tagged(id, o)
    if id ~= 0 and o and o.tag ~= nil then C.zb_tag(id, json(o.tag)) end
    return id
end

broker = {}
function broker.buyMarket(qty, o) return tagged(C.zb_buy_market(qty, brackets(o)), o) end
function broker.sellMarket(qty, o) return tagged(C.zb_sell_market(qty, brackets(o)), o) end
function broker.buyLimit(price, qty, o) return tagged(C.zb_buy_limit(price, qty, brackets(o)), o) end
function broker.sellLimit(price, qty, o) return tagged(C.zb_sell_limit(price, qty, brackets(o)), o) end
function broker.positionCount() return C.zb_position_count() end
function broker.equity() return C.zb_equity() end
function broker.balance() return C.zb_balance() end
function broker.freeMargin() return C.zb_free_margin() end

-- 1 indexed (:c)
function broker.openPositions()
    local t = {}
    for i = 0, C.zb_position_count() - 1 do t[i + 1] = C.zb_position(i) end
    return t
end
function broker.close(id) C.zb_close(id) end
function broker.flatten() C.zb_flatten() end

-- one global per indicator
for i = 0, C.zb_ta_count() - 1 do
    local id, name = i, ffi.string(C.zb_ta_name(i))
    local function fail()
        local e = C.zb_error()
        -- level 3 = the strat line that called the indicator
        if e ~= nil then error(name .. ": " .. ffi.string(e), 3) end
    end
    -- tables / nil would reach c as a bad ptr or NULL (= close)
    local function bad(s)
        error(name .. ": series must be an array like close or ffi.new(\"double[?]\", bars), got " .. type(s), 3)
    end
    if C.zb_ta_outputs(i) > 1 then
        -- multiple returns
        local out = ffi.new("double[4]")
        _G[name] = function(s, a, b, c, d)
            if type(s) ~= "cdata" then bad(s) end
            C.zb_ta_all(id, s, out, a or 0, b or 0, c or 0, d or 0)
            if out[0] ~= out[0] then fail() end
            return out[0], out[1], out[2], out[3]
        end
    elseif C.zb_ta_bars(i) then
        -- bar indicators (atr) have no series arg
        _G[name] = function(a, b, c, d)
            local v = C.zb_ta(id, nil, a or 0, b or 0, c or 0, d or 0)
            if v ~= v then fail() end
            return v
        end
    else
        _G[name] = function(s, a, b, c, d)
            if type(s) ~= "cdata" then bad(s) end
            local v = C.zb_ta(id, s, a or 0, b or 0, c or 0, d or 0)
            if v ~= v then fail() end
            return v
        end
    end
end

function param(name, def, min, max, step)
    return C.zb_param(name, def, min or def, max or def, step or 1)
end

function mark(side) C.zb_mark((side or 1) < 0 and -1 or 1) end

local function logger(style)
    return function(...)
        if C.zb_quiet() then return end
        local t = {...}
        for i = 1, select("#", ...) do t[i] = tostring(t[i]) end
        io.stderr:write("\27[" .. style .. "m" .. table.concat(t, " ") .. "\27[0m\n")
    end
end
console = { log = logger("0"), debug = logger("90"), warn = logger("3;33"), error = logger("1;31") }
series()

-- load compiles the strategy and returns a fn that does 1 backtest
-- keep bar loop in lua so jit can compile all of it (and stay compield between runs)
return function(path)
    local chunk, err = loadfile(path)
    if not chunk then error(err, 0) end

    return function()
        init, update = nil, nil
        chunk()

        if init then init() end
        local update = update
        if type(update) ~= "function" then error(path .. " has no update() function", 0) end

        local step = C.zb_step
        for i = 0, bars - 1 do
            step(i)
            update(i)
        end
    end
end
