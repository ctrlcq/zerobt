# Strategies

[← back to the README](../README.md)

## Writing a strategy

The same strategy in every language: SMA cross with a stop loss, `len` is sweepable.

<details open>
<summary><b>JavaScript</b></summary>

```js
const len = param("len", 20, 5, 100, 5);   // name, default, min, max, step

let lastMa = NaN;
function update(i) {                       // runs after bar i closes
    const ma = sma(close, len);
    if (isNaN(ma)) return;                 // indicators are NaN until they have enough bars
    if (isNaN(lastMa)) { lastMa = ma; return; }

    if (close[i] > lastMa && !broker.positionCount()) {
        broker.buyMarket(1, { sl: { price: close[i] * 0.99, qty: 1 } });
    } else if (close[i] < lastMa && broker.positionCount()) {
        broker.flatten();
    }
    lastMa = ma;
}
```

</details>

<details>
<summary><b>Lua</b></summary>

```lua
local len = param("len", 20, 5, 100, 5)

local lastMa = 0/0
function update(i)
    local ma = sma(close, len)
    if ma ~= ma then return end            -- NaN check
    if lastMa ~= lastMa then lastMa = ma return end

    if close[i] > lastMa and broker.positionCount() == 0 then
        broker.buyMarket(1, { sl = { price = close[i] * 0.99, qty = 1 } })
    elseif close[i] < lastMa and broker.positionCount() > 0 then
        broker.flatten()
    end
    lastMa = ma
end
```

Arrays are 0-indexed like JS (they're C pointers via FFI). Use `bars` for the number of bars (no `#close`).

</details>

<details>
<summary><b>C / C++</b></summary>

Full versions: [`examples/ma_cross.c`](../examples/ma_cross.c) and [`examples/ma_cross.cpp`](../examples/ma_cross.cpp).

```c
#include "zb.h"
#include <math.h>

const double *close;
double len, last_ma;

void init(void) {                   // runs at the start of EVERY run, so reset your state here
    close   = zb_series(ZB_CLOSE);
    len     = zb_param("len", 20, 5, 100, 5);
    last_ma = NAN;
}

void update(uint32_t i) {
    double ma = zb_ta(ZB_SMA, close, len, 0, 0, 0);
    ...
    zb_buy_market(1, close[i] * 0.99, 1, NAN, NAN);   // qty, sl, sl qty, tp, tp qty (NAN = none)
}
```

- C++: `init` and `update` need `extern "C"` (`zb.h` already has the guards)
- Globals keep their values between sweep runs (there's no top-level code to re-run like JS/Lua), so reset them in `init()`
- Each sweep thread loads its own copy of the `.so`, so globals don't need to be thread safe
- Compiled with `-Wl,-Bsymbolic` so a global called `close` doesn't clash with libc's `close()`

</details>

### API (JS + Lua)

**Bars:** `time` `open` `high` `low` `close` `volume` (immutable)

**Orders** (entries return the order id):

| Call | |
|---|---|
| `broker.buyMarket(qty, { sl, tp, tag })` / `broker.sellMarket(...)` | market entry |
| `broker.buyLimit(price, qty, { sl, tp, tag })` / `broker.sellLimit(...)` | limit entry |
| `broker.close(id)` | close one position |
| `broker.flatten()` | close everything |
| `broker.positionCount()` | number of open positions |
| `broker.openPositions()` | list of open positions (fields below) |

SL/TP are optional: either a price or `{ price, qty }`. With no qty it covers the whole position, sized when it triggers (so it covers partial fills and adds too).

`tag` is optional too: any value (a string, a number, an object) that goes on the trade the order opens, so you can split results by why you entered:

```js
broker.buyMarket(1, { sl: low[i], tag: { trigger: "ifvg", sweep: low[i - 1] } });
```

- It shows up in `--out` (JSON: a `tag` field per trade, CSV: a `tag` column with the JSON text) and as a column in the `--html` trades table
- Adding to an open position (same side, netting) keeps the first entry's tag
- **C:** `zb_tag(id, "{\"trigger\": \"ifvg\"}")` right after placing the order. JSON text, or plain text that becomes a string
- Pandas: `pd.json_normalize(json.load(open("out.json"))["trades"])` turns `tag.trigger` and `tag.sweep` into columns

`openPositions()` fields:
- **JS:** array of `{ id, orderId, price, startingQty, remainingQty, side, status, type, symbol, unrealized, openedAt, updatedAt, closedAt }`
- **Lua:** 1-indexed list of `{ id, order_id, price, qty, unrealized, opened_at, side }` (side 0 = long, 1 = short)
- **C:** `zb_position_count()` + `zb_position(i)` → `zb_pos` (same fields as Lua)

**Symbol:** `symbol` has the config's symbol, after `--fee` / `--slip`, with the same names as the config keys: `name` `market` `multiplier` `tick` `maker` `taker` `commission` `slippage` `slippage_points` `initial` `maintenance` `initial_margin` `maintenance_margin` `shortable`. Read only, so sizing can't drift from the config:

```js
const risk = broker.equity() * 0.01;                                         // 1% per trade
const qty = Math.floor(risk / (stopPoints * symbol.multiplier));            // contracts
const sl = close[i] - Math.round(stopPoints / symbol.tick) * symbol.tick;  // on the tick grid
```

C: `zb_symbol()` → `zb_sym` with the same fields. Without a config it's `name "symbol"`, `market "none"`, `multiplier 1`, and the rest 0.

**Account** (C: `zb_equity()` `zb_balance()` `zb_free_margin()`):

| Call | |
|---|---|
| `broker.equity()` | balance + unrealized PnL, marked at this bar's close |
| `broker.balance()` | cash after realized PnL and fees |
| `broker.freeMargin()` | equity − margin of open positions and pending entries. Without `market` in the config there's no margin, so it's the equity |

Size by the account instead of a fixed qty, so it grows and shrinks with your results:

```js
const half = broker.equity() * 0.5 / close[i];           // half the account, no leverage
const levered = broker.freeMargin() * 0.9 * 10 / close[i]; // 90% of what's free, at 10x (perp)
```

An entry that needs more than the free margin (+ its taker fee) is rejected, so keep some room for the fee and for the price moving to the next open.

**Indicators:**

| Call | C | |
|---|---|---|
| `sma(series, length)` | `ZB_SMA` | simple moving average |
| `ema(series, length)` | `ZB_EMA` | exponential, seeded with the SMA of the first `length` bars |
| `rsi(series, length)` | `ZB_RSI` | 0–100, first value at bar `length` |
| `atr(length)` | `ZB_ATR` | average true range, reads high/low/close itself. C: `zb_ta(ZB_ATR, NULL, 14, 0, 0, 0)` |
| `bb(series, length, mult)` | `ZB_BB` | Bollinger bands: middle (SMA), upper, lower = middle ± mult × stdev |

Indicators with more than one output (`bb`) return all of them (same order as Tradingview):

```js
const [mid, upper, lower] = bb(close, 20, 2);       // JS: array
```
```lua
local mid, upper, lower = bb(close, 20, 2)          -- Lua: multiple returns
```
```c
double b[3];                                         // C: zb_ta() gives only the first
zb_ta_all(ZB_BB, close, b, 20, 2, 0, 0);
```

- Return the value at the current bar, so no lookahead is possible through them
- Computed once over the whole series; every later call is a cached lookup
- NaN until there are enough bars
- RSI and ATR use Wilder's smoothing (`ta.rma`) seeded with an sma (like Tradingview). Checked against an independent python implementation on 300k bars (identical to 10 decimals, in JS, Lua and C)
- The series can be your own array too, as long as it has one value per bar and is filled **before** the first call (it's read whole then, so values you write later are never seen):

```js
const hl2 = new Float64Array(close.length);           // JS
for (let i = 0; i < close.length; i++) hl2[i] = (high[i] + low[i]) / 2;
```
```lua
local hl2 = require("ffi").new("double[?]", bars)      -- Lua: an ffi array, not a table
for i = 0, bars - 1 do hl2[i] = (high[i] + low[i]) / 2 end
```
```c
hl2 = malloc(sizeof(double) * zb_bars());              // C: in init(), zb_bars() values
```

Then `sma(hl2, 10)` like any column. Value `j` may only use bars `<= j`, or the lookahead goes into the indicator.

**Time** (UTC, `t` in seconds, usually `time[i]`):

| Call | C | |
|---|---|---|
| `hour(t)` | `zb_hour(t)` | hour of the day with minutes as a fraction: `13.5` = 13:30 |
| `weekday(t)` | `zb_weekday(t)` | `0` = Monday ... `6` = Sunday |
| `day(t)` | `zb_day(t)` | days since 1970, so `day(time[i]) ~= day(time[i-1])` means a new day started. It also works when the 00:00 bar is missing |

`time[i]` is when bar `i` **opens**, and an order placed in it fills at the next bar's open. On 15m bars, `hour(time[i]) == 13.75` is the bar from 13:45 to 14:00, and orders from it fill at 14:00. A range like 13:30–14:00 is `hour(t) >= 13.5 and hour(t) < 14`, never an `==`.

**Extra series** (`--series name=file.csv`):

```
zbt binance-um:BTCUSDT:1h:2020-01:2024-12 strategy.lua --series funding=funding.csv
```

The file has two columns, `time,value`, one row per value (a header line is skipped). Times can be in seconds, ms or µs, and must go up. The name becomes a global like `close`: `funding[i]` in JS and Lua, `zb_series_named("funding")` in C (NULL if not given). Up to 8.

> [!IMPORTANT]
> **A row counts as known at the close of the bar its time falls in.** On bar `i`, `funding[i]` is the last row with `time <= time[i] + bar length` (the moment `update(i)` runs). So the time column must be **when the value became known**, not the start of the period it describes. For example a daily value stamped 00:00 that is really only known at 23:59 leaks the whole day into the past.

- Before the first row it's NaN. After the last row the last value is held. zbt warns about both.
- Indicators work on it (`sma(funding, 24)`), and skip the NaNs before the first row
- One value column per file for now

**Misc:**
- `param(name, default, min, max, step)` -> the default in a normal run, the combo's value in `--sweep`. `--param len=50` sets it from the command line (repeatable). In a sweep that pins it to 50, and a name the strategy has no `param()` for is an error
- `mark(side)` -> marks this bar as an event for [`--study`](#event-studies): `1` = expect up (the default), `-1` = expect down. C: `zb_mark(side)`. Does nothing in a normal run.
- `console.log / debug / warn / error`: colored, muted during sweeps
- Errors include line numbers: `at update (strategy.js:4:9)` / `strategy.lua:2: sma: length must be >= 1`

### Rules & gotchas

> [!WARNING]
> **Lookahead:** you *can* read `close[i+1]`, which is in the future. Only read indices `<= i`. (Indicators are safe.)

- Lua and C: the bars are raw C arrays, so `close[i - 20]` with `i < 20` reads garbage memory instead of failing. Return early until `i` is big enough (JS gives `undefined`, so you get NaN math instead)
- Every order placed in `update(i)` fills at the **open of bar `i+1`**, including `close()` / `flatten()`
- Equity is marked at the **close** of each bar
- Top-level code runs before `init()`, once per run
- JS: the strategy is wrapped in a function internally (for speed), so don't redeclare built-in names at top level (`let close = ...` is a SyntaxError). `var` is fine
- Sweeps reuse the runtime per thread: `let`/`const`/`local`/functions start fresh each run, but sloppy JS globals (`x = 1` without `let`) and Lua globals carry over between runs in the same thread

## Event studies

Before building a strategy, check whether the idea moves price at all. Mark the bars where your event happens, and `--study` measures what price did afterwards, compared with every other bar. There are no orders, exits or positions, so there's much less to get wrong.

```js
function update(i) {
    if (hour(time[i]) == 20) mark(1);  // expect up after this bar
}
```
```
zbt binance:BTCUSDT:1h:2020-01:2024-12 idea.js --study 1,2,24 --fee 0.05 --slip 0.005
```
```
study  1827 events (1827 up / 0 down), measured from the next open
  horizon           events      mean      base    excess   95% ci                     t    hit
  1 bar (1h)          1827   +0.048%   +0.008%   +0.040%   [+0.006, +0.083]        2.05  54.7%
  2 bars (2h)         1827   +0.085%   +0.017%   +0.068%   [+0.030, +0.110]        3.30  53.9%
  24 bars (1d)        1811   +0.182%   +0.197%   -0.015%   [-0.172, +0.146]       -0.19  52.5%

  round trip cost 0.110% (fee 0.05 + slip 0.005, x2), not taken off
  3 horizons = 3 trials
```

- **Horizons** are in bars (default `1,4,24`, up to 8)
- **mean:** the return from the **next open** (where an order placed on that bar would fill) to `h` bars later, times the side. So a `mark(-1)` that's followed by a drop counts as positive
- **base:** the same horizon's average return over all bars, signed like each event. It's what you'd get by marking at random times with the same sides, so a short idea in a bull market isn't flattered or punished by the trend
- **excess** = mean − base, the part the event adds. **95% ci** and **t** come from a block bootstrap (2000 resamples of runs of consecutive events, so clustered events aren't counted as independent). **hit** = share of events with a positive return
- **Merging:** an event within `h` bars of the previous counted one is skipped at that horizon, so one move isn't counted many times. That's why the counts shrink at longer horizons
- Costs aren't taken off. Compare the excess with the round-trip cost line: an excess below it can't pay for a trade on its own
- Every horizon is a separate trial. Pick the horizons before you look, and expect one in 20 to show |t| > 2 by luck
- Under 100 events gives a warning. Works with `--series` and data specs, not with `--sweep`, `--split`, `--walk`, `--baseline`, `--out` or `--html`

### Many files

Sometimes you might want to test multiple symbols (for example in crypto where one coin rarely has enough events). Put many in a list, one data spec or path per line (`#` starts a comment), and the study pools them:

```
# midcaps.txt
binance-um:ENAUSDT:1h:2025-01:2025-12
binance-um:WIFUSDT:1h:2025-01:2025-12
```
```
zbt @midcaps.txt idea.js --study 1 --series 'funding=binance-um:{SYM}:funding:2025-01:2025-12'
```

- Each file is read, the strategy runs, its marks are kept, and the file is freed. Then one table over all events
- `{SYM}` in a `--series` becomes each file's symbol.
- **Max one event per bar time across files.** For example a market-wide flush makes many coins drop in the same hour. That's 1 event and not 10! The first file in the list keeps it, and the dropped count is printed
- `most events:` shows the file with the most events and its share. If one coin is most of the result, it's that coin, not the idea
- A file that fails to load is skipped and counted. Changing the list makes it a new trial in the [trial ledger](engine.md#trial-ledger)

### Base

`--base binance-um:BTCUSDT:1h:2020-01:2025-01` compares every event with that data over **the same bars**: excess = side × (coin return − base return). Use it when the coin's own average is the wrong yardstick, like new listings that bleed for weeks: their all-bar average is the bleed itself, so it would hide the effect. Events with no base bar at the same time are left out and counted.

## Sweeps

Every `param()` call defines a dimension; every combination gets run.

1. One quiet normal run first collects the `param()` calls and their ranges
2. Combos = product of each param's value count (printed first, capped at 10M)
3. Threads grab the next combo off a shared counter until all are done
4. Stats per combo, sorted by `--sort stat` (default `equity`, high to low), top 10 printed

- `--sort` takes any [stat name](engine.md#results). Drawdowns are negative, so high to low = smallest drawdown first
- `--out sweep.csv|json` → every combo: params + all stats, in sorted order
- Progress line on stderr for sweeps longer than 0.5 s
- Results are identical for 1 vs N threads (checked)

### Train / test split

```sh
zbt binance:BTCUSDT:1h:2023-01:2025-12 strat.lua --sweep --split 0.7
```

The sweep only sees the first 70% of the bars (train). The top 10 then get rerun on the last 30% (test), which they've never seen, each with a fresh account. If the train numbers are good and the test numbers arent then the params are overfit.

```text
train             | test
  return%  sharpe |   return%    maxdd%  sharpe  trades          len
  2371.12    4.72 |    636.89    -37.19    4.95   54196            2
  1600.49    4.16 |   -100.04   -100.03   -4.26   12033            5
```

- Without `--sweep` it runs train and test once each and prints both.
- Indicators on the data columns are warmed up on the train bars, so on the test part they have the same values as in a run over all the bars (your own arrays only cover the test bars, so they start cold). Your strategy, the account and the stats only see the test bars.
- `--out` only has the train stats for now.

### Walk-forward

```sh
zbt btc.bin strat.lua --sweep --walk 4
```

One `--split` tests one cut, which might've been a lucky period. Walk-forward does what you'd do live, a few times in a row: pick params on everything you have so far, trade them on the next part, repeat.

1. Cut the bars into 5 equal parts (`--walk 4` = 4 steps)
2. Step 1 sweeps part 1 and trades part 2 with the best combo, step 2 sweeps parts 1-2 and trades part 3, and so on (the train part grows, "anchored")
3. The test parts are chained into one curve, as if you'd rolled the money over

```text
                             | train (best)      | test
step test                    |   return%  sharpe |   return%    maxdd%  sharpe  trades          len
   1 2026-05-12 - 2026-06-23 |    148.90    7.53 |    -25.68    -59.09   -0.29   11016            2
   2 2026-06-23 - 2026-08-04 |    123.13    4.02 |     55.12    -30.53    3.09   10888            2
   3 2026-08-04 - 2026-09-14 |    178.25    3.70 |    172.18    -18.88    9.61   10674            2
   4 2026-09-14 - 2026-10-26 |    350.43    4.35 |    286.46    -18.50   11.19   10531            2
 all (test parts chained)    |                   |   1112.63    -67.08    4.37   43109

3/4 test parts profitable. only the test columns are out of sample
```

- The `all` row is really the numbers to look at. Every bar in it was traded with params picked without seeing it
- Params that jump around from step to step mean there's no stable best (just noise). Same params every step (like here) is a good sign.
- Each test part starts with a fresh account (positions don't carry over) and warm indicators
- Picks by `--sort`. Doesn't combine with `--split`, `--pbo`, `--out` or `--html` yet

### Deflated Sharpe

```text
deflated sharpe 0.98  (P(real sharpe > 0) for the top one, best of 199 noise strats ≈ sharpe 3.55)
```

Printed under every sweep. If you run 199 strategies with no edge at all, the best of them will still probably show a decent Sharpe, just by luck. The "noise" number is roughly how high that lucky best would be, based on how spread out your combos' Sharpes are. The deflated Sharpe is the probability that the top combo's real Sharpe is above 0 once you account for that, its fat tails and skew (`skew`, `kurt` stats), and how many bars it ran on ([Bailey & López de Prado, 2014](https://papers.ssrn.com/sol3/papers.cfm?abstract_id=2460551)).

- Above ~0.95 means it's probably not just the luck of picking the best. Below means don't trust it.
- It only knows about this sweep. If you've already tried 10 other ideas, the real number of trials is higher and the real DSR is lower
- With `--split` it's computed on the train part (where the picking happened)

### Probability of backtest overfitting

```sh
zbt btc.bin strat.lua --sweep --pbo 16
```
```text
pbo 0.31  (in 31% of 12870 train/test splits the best sharpe on train was below the median on test)
```

`--split` is one train/test cut. PBO tries all of them ([Bailey, Borwein, López de Prado & Zhu, 2015](https://papers.ssrn.com/sol3/papers.cfm?abstract_id=2326253), "CSCV"):

1. Cut the bars into 16 blocks, run every combo once over all of them.
2. For every way to pick 8 blocks as train (12870 ways), the other 8 are test
3. Take the combo with the best sharpe on train and see where it ranks on test among all combos
4. PBO = how often it lands in the bottom half

- 0 means picking the best on train also gives you an above average one on test. 0.5 is flipping a coin, so the sweep found nothing. Above 0.5 is worse than picking at random
- Always ranks by Sharpe (not `--sort`), and combos that didn't run are left out
- Blocks aren't in time order, so a test block can come before a train block. Fine for ranking combos, not a replacement for walk-forward
- Even number of blocks from 2 to 16. More blocks = more splits but fewer bars each
- Costs one extra pass over each combo's equity, plus the splits at the end (~40 ms for 199 combos, the same for any number of bars)

<details>
<summary><b>Under the hood</b></summary>

- Each thread loads the strategy once (JS runtime + compile / Lua state + prelude / `dlopen`) and reuses it for every combo. LuaJIT's JIT stays warm between runs
- Engine state, indicator cache and current bar are `_Thread_local`; the bar data is shared read-only
- Stats cost ~3.5% of sweep time (40.3 vs 38.9 ms, 199 combos)

</details>
