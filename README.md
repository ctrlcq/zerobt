<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-dark.svg">
    <img src="assets/logo-light.svg" alt="zerobt" width="420">
  </picture>
</p>

<p align="center"><b>A ridiculously fast event-driven backtesting engine, written in C.</b></p>

<p align="center">
  <a href="https://github.com/ctrlcq/zerobt/actions/workflows/ci.yml"><img src="https://github.com/ctrlcq/zerobt/actions/workflows/ci.yml/badge.svg" alt="ci"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="MIT"></a>
  <img src="https://img.shields.io/badge/language-C-555555.svg" alt="C">
  <img src="https://img.shields.io/badge/platform-linux-lightgrey.svg" alt="linux">
  <img src="https://img.shields.io/badge/strategies-Lua%20·%20JS%20·%20C%20·%20C%2B%2B-orange.svg" alt="strategies">
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#writing-a-strategy">Strategies</a> ·
  <a href="#sweeps">Sweeps</a> ·
  <a href="#performance">Performance</a> ·
  <a href="#engine-features">Engine</a> ·
  <a href="#roadmap">Roadmap</a>
</p>

<table align="center">
  <tr>
    <td align="center"><b>33 ms</b><br><sub>1M bars, one thread</sub></td>
    <td align="center"><b>30.9M</b><br><sub>bars / sec (C)</sub></td>
    <td align="center"><b>36 ms</b><br><sub>199-combo sweep, 44k bars, 12 threads</sub></td>
    <td align="center"><b>to the cent</b><br><sub>matches vectorbt</sub></td>
  </tr>
</table>

<p align="center">
  <img src="assets/demo.gif" alt="zbt running a backtest and a parameter sweep in the terminal" width="800">
</p>
<p align="center"><sub>1M real BTC 1m bars × 199 parameter combos (Lua, 12 threads) = 199M bars backtested in ~1.1 s (no fees)</sub></p>

## What it is

- **Event-driven:** your strategy sees one bar at a time, fills happen at the next open, SL/TP checked pessimistically
- **Polyglot:** write strategies in **JS**, **Lua**, or **C/C++**, all on the same C API
- **Batteries included:** multithreaded parameter sweeps (`--sweep`), stats, terminal graphs, JSON/CSV export

## Quick start

```sh
git clone --recursive https://github.com/ctrlcq/zerobt && cd zerobt
make && sudo make install

bench/fetch_data.sh                                   # ~1M real BTC 1m bars from Binance
zbt bench/data/btc_1m_1M.bin examples/ma_cross.lua
zbt bench/data/btc_1m_1M.bin examples/ma_cross.lua --sweep
```

> [!NOTE]
> AUR package coming soon.

## Build

**Requirements:** gcc 16+ (for `#embed`), cmake, LuaJIT (`pkg-config luajit`).

QuickJS-ng is a git submodule in `vendor/quickjs/` (v0.18, commit `d06a85c`). Clone with `--recursive`, or run `git submodule update --init` after a normal clone. The first `make` builds it automatically (into `vendor/quickjs/build/`), later builds reuse it.

| Target | Result |
|---|---|
| `make` | `./zbt` (fast, `-O2`) |
| `make debug` | `./zbt-debug` with ASan + UBSan |
| `make test` | engine tests on fake bars (ASan on) |
| `make run` | build + run on `data.bin` |
| `make clean` | remove build output |
| `sudo make install` | `zbt` → `/usr/local/bin`, headers → `/usr/local/include/zerobt` |
| `make install PREFIX=~/.local` | same without sudo (`~/.local/bin` must be on your `PATH`) |
| `make uninstall` | uninstall (use the same `PREFIX`) |

After `make install`, C/C++ strategies compile against the installed headers, so the repo can be deleted. They're compiled at runtime with `cc` / `c++`, so those need to be installed too.

## Usage

```sh
zbt <data.json|data.bin> [strategy] [--config file.json] [--balance n] [--slip pct] [--fee pct]
    [--out file.json|csv] [--sweep] [--sort stat] [--threads n] [--version]

# example
zbt BTCUSDT_1m_2025.bin mystrategy.lua --config cfg.json --sweep --threads 12
```

**Data:** `zbt data.json` parses the JSON, runs, and writes `data.bin` next to it. Later runs on `data.bin` load the binary cache about **160× faster** (~0.2 ms instead of ~32 ms).

**Strategy** is the 2nd argument, picked by extension (default `strategy.js`):

| Extension | Runs with |
|---|---|
| `.js` | QuickJS |
| `.lua` | LuaJIT |
| `.c` `.cpp` `.cc` | compiled to a `.so` in a temp dir (deleted on exit), then loaded |
| `.so` | loaded as is (build it yourself to skip the compile) |

| Flag | Does |
|---|---|
| `--config file.json` | account + market settings (see [Config](#config)) |
| `--balance n` `--slip pct` `--fee pct` | override the config file |
| `--out file.json\|csv` | export results (see [Results](#results)) |
| `--sweep` | run every combination of the strategy's `param()`s, print the top 10 |
| `--sort stat` | stat to rank sweeps by (default `equity`) |
| `--threads n` | sweep threads (default: all hardware threads) |

A single run prints read / backtest / total time, balance / equity, fill count, then stats and graphs.

## Results

```text
performance
  net profit         -1491.63    -14.92%
  max drawdown       -9776.30    -56.99%  ███████████░░░░░░░░░
  sharpe                -0.62   per bar, 365d/yr, 60.65s bars, rf 0
  exposure                        50.03%  ██████████░░░░░░░░░░
  fees                   0.00

trades 2596
  win rate                        23.73%  █████░░░░░░░░░░░░░░░  616W / 1980L
  avg win              100.34
  avg loss             -31.98
  profit factor          0.98
  best / worst        1317.76 / -276.70
  open                  26.91   1 still open (unrealized), not in trade stats
```

Followed by 3 graphs: equity, drawdown %, and a trade PnL histogram.

<details>
<summary><b>How the stats are defined</b></summary>

| Stat | Definition |
|---|---|
| Trade | a closed position, PnL after fees (entry + exit) |
| Open positions | not counted as trades; unrealized PnL goes into net profit + equity and gets its own `open` line |
| Position qty | `starting_qty` = first fill, `total_qty` = everything added (both modes). Exports use `total_qty` |
| Max drawdown | biggest drop from a running equity peak, per bar |
| Sharpe | mean / std of per-bar equity returns, annualised with bars per year from the data's own average bar spacing (365 days, crypto), risk free 0 |
| Exposure | % of bars with an open position at the close |
| Profit factor | gross wins / gross losses (`inf` with no losses) |
| Histogram | range = 1st..99th percentile, outliers go in the outer rows, 0 is always a row edge |

Verified against an independent Python recompute from the exported JSON (`max_dd`, Sharpe, win rate, avg win/loss, PF, best/worst all match).

</details>

**Stat names** (for `--sort` and exports):
`equity` `balance` `profit` `return_pct` `max_dd` `max_dd_pct` `sharpe` `bar_seconds` `exposure_pct` `fills` `fees` `trades` `wins` `win_rate` `avg_win` `avg_loss` `profit_factor` `best` `worst` `open_positions` `unrealized`

**Export:**
- `--out run.json` → `stats`, `trades` (id, side, opened/closed at, qty, entry, exit, pnl) and `equity` per bar. `inf`/`nan` become `null`
- `--out trades.csv` → just the trade list

## Config

Account and per-symbol market settings, reusable across runs (one file per market).

```json
{
  "balance": 10000,
  "symbols": {
    "BTCUSDT": { "maker": 0.02, "taker": 0.05, "slippage": 0.01 }
  }
}
```

| Key | Meaning |
|---|---|
| `balance` | starting balance (default `10000`) |
| `maker` | fee in % of trade value on limits + TPs |
| `taker` | fee in % of trade value on market orders, stops/SLs, closes |
| `slippage` | % against you on market orders + stops/SLs: `price * (1 ± pct / 100)`. Limits/TPs don't slip |

- Fees are `price * qty * pct / 100`, charged on every fill, entry and exit
- Everything defaults to 0; missing keys keep the default
- Flags override the file: `--balance n`, `--slip pct`, `--fee pct` (sets maker + taker)
- One symbol per run for now: the first one in `symbols`. Its name goes on every order/position
- Parsed once before the run, so there's no per-bar cost

> [!IMPORTANT]
> Unknown keys are an error. A typo like `"taker_fee"` would otherwise silently mean 0 fees.

### Margin

Optional, per symbol. Without `market` there's no margin model, so any size is allowed, and everything only gets closed (at the next open) once equity hits 0.

```json
"BTCUSDT": { "market": "perp", "leverage": 20, "maintenance": 0.5 },
"AAPL":    { "market": "stock" },
"ES":      { "market": "future", "multiplier": 50, "initial_margin": 12000, "maintenance_margin": 11000 }
```

`market` picks the config defaults and any key below overrides them:

| `market` | initial | maintenance | short |
|---|---|---|---|
| `spot` | 100% | 0 | no |
| `perp` | 10% (10x) | 0.4% | yes |
| `stock` | 50% | 25% | yes |
| `forex` | 3.33% (30:1) | 1.67% | yes |
| `future` | `initial_margin` (required) | `maintenance_margin` (defaults to initial) | yes |

| Key | Meaning |
|---|---|
| `leverage` | sets `initial` to `100 / leverage` |
| `initial` / `maintenance` | margin in % of notional (`qty * price * multiplier`) |
| `initial_margin` / `maintenance_margin` | fixed margin per contract, used instead of the % ones |
| `multiplier` | contract size / point value (default 1, only used for margin for now) |
| `shortable` | `true` / `false` |

- **Orders:** an entry is rejected (returns id 0 with no sl/tp attached) when free margin can't cover its margin + taker fee. Free margin = equity − margin on open positions − margin on pending entries. Reducing a position is always allowed however, and shorts are rejected when not shortable
- **Liquidation:** when the bar's low (long) / high (short) reaches the price where equity = maintenance margin, everything closes at that price (or at the open if it gapped past it). Pending orders get canceled
- Cross margin only for now.

## Data format

**JSON:** `{ "candles": [[time, open, high, low, close, volume], ...] }`

- Bad candles get skipped (zero/negative prices, high/low that don't contain the body, >10% garbage)
- Tiny (<0.1%) high/low mismatches get repaired instead of skipped
- Prints the first 5 skipped candles + a total
- Uses cJSON because it's lenient (accepts `5.`-style numbers some exporters write, which strict `JSON.parse` rejects)

<details>
<summary><b>The <code>.bin</code> format</b></summary>

```text
[16 byte header][all t][all o][all h][all l][all c][all v]      each column = count doubles
header: magic "ZBTC" · uint32 version (2) · uint64 bar count
```

- Same layout as in memory, so loading is one `fread` and no parsing
- JS gets the columns zero-copy (immutable `Float64Array`s pointing straight at the C memory); Lua/C get raw pointers
- Checks magic, version, and exact file size, so old/truncated files give a clear error instead of garbage

> [!NOTE]
> Raw little-endian doubles: fine on x86/arm64, won't load on big-endian.
> A stale cache isn't detected: if `data.json` changes, regenerate the `.bin` by running the JSON again.

</details>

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

Full versions: [`examples/ma_cross.c`](examples/ma_cross.c) and [`examples/ma_cross.cpp`](examples/ma_cross.cpp).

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
| `broker.buyMarket(qty, { sl, tp })` / `broker.sellMarket(...)` | market entry |
| `broker.buyLimit(price, qty, { sl, tp })` / `broker.sellLimit(...)` | limit entry |
| `broker.close(id)` | close one position |
| `broker.flatten()` | close everything |
| `broker.positionCount()` | number of open positions |
| `broker.openPositions()` | list of open positions (fields below) |

SL/TP are optional: either a price or `{ price, qty }`. With no qty it covers the whole position, sized when it triggers (so it covers partial fills and adds too).

`openPositions()` fields:
- **JS:** array of `{ id, orderId, price, startingQty, remainingQty, side, status, type, symbol, unrealized, openedAt, updatedAt, closedAt }`
- **Lua:** 1-indexed list of `{ id, order_id, price, qty, unrealized, opened_at, side }` (side 0 = long, 1 = short)
- **C:** `zb_position_count()` + `zb_position(i)` → `zb_pos` (same fields as Lua)

**Indicators:** `sma(series, length)`, `ema(series, length)`
- Return the value at the current bar, so no lookahead is possible through them
- Computed once over the whole series; every later call is a cached lookup
- EMA is seeded with the SMA of the first `length` bars (same as TradingView)
- Lua/C: the series has to be one of the data columns for now

**Misc:**
- `param(name, default, min, max, step)` → the default in a normal run, the combo's value in `--sweep`
- `console.log / debug / warn / error`: colored, muted during sweeps
- Errors include line numbers: `at update (strategy.js:4:9)` / `strategy.lua:2: sma: length must be >= 1`

### Rules & gotchas

> [!WARNING]
> **Lookahead:** you *can* read `close[i+1]`, which is in the future. Only read indices `<= i`. (Indicators are safe.)

- Every order placed in `update(i)` fills at the **open of bar `i+1`**, including `close()` / `flatten()`
- Equity is marked at the **close** of each bar
- Top-level code runs before `init()`, once per run
- JS: the strategy is wrapped in a function internally (for speed), so don't redeclare built-in names at top level (`let close = ...` is a SyntaxError). `var` is fine
- Sweeps reuse the runtime per thread: `let`/`const`/`local`/functions start fresh each run, but sloppy JS globals (`x = 1` without `let`) and Lua globals carry over between runs in the same thread

## Sweeps

Every `param()` call defines a dimension; every combination gets run.

1. One quiet normal run first collects the `param()` calls and their ranges
2. Combos = product of each param's value count (printed first, capped at 10M)
3. Threads grab the next combo off a shared counter until all are done
4. Stats per combo, sorted by `--sort stat` (default `equity`, high to low), top 10 printed

- `--sort` takes any [stat name](#results). Drawdowns are negative, so high to low = smallest drawdown first
- `--out sweep.csv|json` → every combo: params + all stats, in sorted order
- Progress line on stderr for sweeps longer than 0.5 s
- Results are identical for 1 vs N threads (checked)

<details>
<summary><b>Under the hood</b></summary>

- Each thread loads the strategy once (JS runtime + compile / Lua state + prelude / `dlopen`) and reuses it for every combo. LuaJIT's JIT stays warm between runs
- Engine state, indicator cache and current bar are `_Thread_local`; the bar data is shared read-only
- Stats cost ~3.5% of sweep time (40.3 vs 38.9 ms, 199 combos)

</details>

## Engine features

- **Netting mode** (default): one position per symbol, opposite orders reduce / close / flip it
- **Hedging mode:** every order opens its own position (currently only switchable in code: `state.mode` in `matching_engine_init`)
- **Order types:** market, limit, stop (stop-limit todo), plus SL/TP brackets on entries
- **Partial fills:** `bar_fill_power` = max qty fillable per bar (default 999)
- **Margin + liquidation** per market type (see [Margin](#margin))
- Reduce-only support in the engine
- Position ids are separate from order ids
- Fills record order id, position id, price, qty, side, realized PnL, fee

**Fill rules:**
- Market orders fill at the open of the next bar
- Limits/stops trigger by direction. On a gap they fill at the open (limits get the better price, stops the worse one)
- SL/TP get their own pass after entries. SL is checked first, and if both are hit in one bar the SL is assumed (pessimistic)
- Entry filled mid-bar (limit/stop) → its TP waits a bar, its SL can still hit that bar (pessimistic)
- SL/TP/close orders only ever close their own position; the other bracket gets cancelled (OCO)

## Performance

Machine: AMD Ryzen 5 7500F (6 cores / 12 threads), gcc 16.2, Linux, `make` build.

### 1M bars

```sh
bench/fetch_data.sh     # Binance public BTCUSDT 1m, 2024-12 → 2026-10, checksums verified
bench/run.sh            # or: bench/run.sh data.bin, N=41 bench/run.sh
```

| | 1,000,000 bars | bars / sec | 44,161 bars |
|---|--:|--:|--:|
| **C** | **32.4 ms** | **30.9M** | **1.84 ms** |
| C++ | 33.6 ms | 29.8M | 2.09 ms |
| Lua | 37.6 ms | 26.6M | 2.23 ms |
| JS | 176.7 ms | 5.7M | 8.34 ms |

- Same strategy in all 4 languages (`bench/ma.*`): SMA(20) cross, market entry with a 1% stop loss, flatten on cross down
- 116k fills, so the engine is actually doing work (fills, SL checks every bar, equity per bar)
- Median of 21, one thread, pinned to one core (`taskset`). All 4 give the same equity + fill count
- Timed: the backtest (strategy + indicators + fills + equity), including `.so` load (~0.1 ms). Not timed: reading data, compiling the strategy
- Per-bar cost drops with more data (fixed setup cost spread out). The run itself without `.so` load/unload is 1.71 ms for 44k bars in C

### vs vectorbt

44,161 1m BTC bars, the SMA cross above (~2,600 trades).

<table>
<tr><th>Single run (median of 41)</th><th>Sweep: <code>len</code> 2 → 200, 199 combos (median of 9)</th></tr>
<tr><td valign="top">

| | backtest |
|---|--:|
| **C** | **1.7 ms** |
| C++ | 1.6–1.8 ms |
| Lua | 2.3 ms |
| JS | 7.9 ms |
| vectorbt rust (warm) | 3.9 ms |
| vectorbt numba (warm) | 5.8 ms |
| vectorbt cold | ~3.3 s |

</td><td valign="top">

| | 1 thread | 12 threads |
|---|--:|--:|
| **C/C++ `.so`** | 226–230 ms | **36 ms** |
| C (`.c`, incl ~31 ms compile) | 260 ms | 69 ms |
| Lua | 261 ms | 51 ms |
| JS | 1298 ms | 211 ms |
| vectorbt numba | | 673 ms |
| vectorbt rust | | 804 ms |

</td></tr>
</table>

Yeah, not even close. **~19× faster** than vectorbt on the sweep, and the results match **to the cent** (len 20: both −1491.63 profit, 8508.37 final equity).

- vectorbt version 1.2.1; "cold" = import + numba compile
- Loading `data.bin` takes ~0.2 ms (JSON ~32 ms)
- C++ compile is ~115 ms, so pass a prebuilt `.so` for big C++ sweeps
- Not compared: vectorbt pro (paid, needs a license)

<details>
<summary><b>Why it's so fast</b></summary>

- Dense arrays + swap-remove instead of fixed-length loops
- Bars exposed zero-copy (typed arrays in JS, pointers in Lua/C)
- Indicators computed once over the whole series (O(n)); every later call is an O(1) cached lookup
- LuaJIT FFI calls straight into C (no per-call glue), and the bar loop runs inside Lua so the JIT compiles all of it
- JS: strategy globals captured as closure vars (~10% faster than global lookups)
- Binary data cache: one `fread`
- Sweeps: threads + load once per thread
- Fixed a CPU store-forwarding stall in the indicator lookup (`zb_ta` went from 39% → 6% of the profile)

**Tried, not worth it:**
- PGO on QuickJS (~2–5%), lean JS context (0 gain)
- LTO + `-march=native` (3–7%, noise level, and makes the binary CPU-specific)
- Lua: passing globals as locals (0 gain, LuaJIT already handles globals well)

JS time is mostly the QuickJS interpreter at this point; C time is mostly the engine itself (~1.4 ms floor).

</details>

## Correctness & tests

- **`make test`** → `tests/engine_test.c`: synthetic bars for gap through stop, SL vs TP in the same bar, limit fills, flatten at next open, whole-position SL, shorts, limit entry TP, maker/taker fees, netting adds, flips, oversized reduce-only, spot cash/no shorts, perp leverage, pending orders reserving margin, futures fixed margin, liquidation price
- **CI** ([`ci.yml`](.github/workflows/ci.yml)): clean Arch container (gcc 16), builds QuickJS + zbt, runs `make test`, then runs all 4 examples on a month of real Binance data and fails if they don't agree on equity + fills
- **`python tests/check_ma_cross.py data.bin`** → independent recompute of the SMA cross strategy (no engine code); must match exactly (8481.46 balance / 5193 fills)
- **Sanitizers:** `make debug` runs are ASan/UBSan clean (single runs + sweeps, all languages). TSan is clean for JS; for Lua it flags a race inside libgcc_s (LuaJIT registering unwind info for JIT code), almost certainly a false positive

## Current limitations

- Single symbol per run
- JS and Lua/C `openPositions` have different fields (JS has more)
- Hedging mode not selectable from JS/Lua/CLI
- Sweeps keep every result in memory (~150 bytes each, so 10M combos ≈ 1.5 GB); 10M combination cap
- Lua/C indicators only work on the data columns, not your own arrays
- Linux only for now (`dlopen`, `/tmp`, `pkg-config`)
- Margin: checked when an order is placed and not when it fills. No isolated margin, funding, borrow fees or tiered maintenance yet. `multiplier` isn't applied to pnl/fees yet

## Roadmap

- [ ] Sweeps: keep only the top N while running (constant memory), train/test split, random search for huge grids
- [ ] More order types (stop-limit, TIF), spread, tick/lot size, min notional, funding, isolated margin
- [ ] Stats: Sortino, Calmar, max drawdown duration, avg bars held, monthly returns table
- [ ] More indicators (RSI; MACD/Bollinger need multi-output support in `ta.c`)
- [ ] Engine perf (indicator handles instead of lookups, then `find_line` / `seek_ohlc`, etc.)
- [ ] AUR package

## License

MIT, see [`LICENSE`](LICENSE). cJSON, QuickJS-ng and LuaJIT are MIT too. cJSON's notice is in its source files; QuickJS keeps its own LICENSE in the submodule.
