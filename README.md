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
  <a href="docs/strategies.md"><img src="https://img.shields.io/badge/strategies-24292f?style=for-the-badge" alt="strategies"></a>
  <a href="docs/data.md"><img src="https://img.shields.io/badge/data-24292f?style=for-the-badge" alt="data"></a>
  <a href="docs/config.md"><img src="https://img.shields.io/badge/config-24292f?style=for-the-badge" alt="config"></a>
  <a href="docs/engine.md"><img src="https://img.shields.io/badge/engine-24292f?style=for-the-badge" alt="engine"></a>
  <a href="docs/performance.md"><img src="https://img.shields.io/badge/performance-24292f?style=for-the-badge" alt="performance"></a>
  <a href="docs/build.md"><img src="https://img.shields.io/badge/build-24292f?style=for-the-badge" alt="build"></a>
  <a href="docs/roadmap.md"><img src="https://img.shields.io/badge/roadmap-24292f?style=for-the-badge" alt="roadmap"></a>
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

zbt binance:BTCUSDT:1m:2026-01:2026-06 examples/ma_cross.lua           # downloads + caches the data
zbt binance:BTCUSDT:1m:2026-01:2026-06 examples/ma_cross.lua --sweep
```

> [!NOTE]
> AUR package coming soon.

Requirements: gcc 16+, cmake, LuaJIT. More in [build](docs/build.md).

## Usage

```sh
zbt <data.json|data.bin|binance:SYMBOL:INTERVAL:FROM[:TO]|dukascopy:SYMBOL:INTERVAL:FROM[:TO]|@list.txt> [strategy] [--config file.json] [--balance n]
    [--slip pct|0.5pt] [--fee pct] [--out file.json|csv] [--html report.html] [--series name=file.csv] [--param name=value] [--study 1,4,24] [--base data] [--baseline] [--sweep] [--split 0.7] [--pbo 16] [--walk 5] [--sort stat] [--threads n] [--version]
zbt fetch binance SYMBOL INTERVAL|funding FROM [TO] [--market spot|um] [--out file.bin|csv]
zbt fetch dukascopy SYMBOL INTERVAL FROM [TO] [--point n] [--out file.bin]

# example
zbt binance:ETHUSDT:15m:2025-01:2025-12 mystrategy.lua --config cfg.json --sweep --threads 12
```

Data: see [data](docs/data.md) for the Binance and forex (Dukascopy) downloads, the cache, and your own files.

The strategy is picked by extension: `.js` (QuickJS), `.lua` (LuaJIT), `.c`/`.cpp` (compiled at runtime) or a prebuilt `.so`.

| Flag | Does |
|---|---|
| `--config file.json` | account + market settings (see [config](docs/config.md)) |
| `--balance n` `--slip pct` `--fee pct` | override the config file. `--slip 0.5pt` slips a fixed price amount instead of a % (forex pips, futures ticks) |
| `--out file.json\|csv` | export results (see [results](docs/engine.md#results)) |
| `--html report.html` | one self-contained page with charts, works offline (see [HTML report](docs/engine.md#html-report)) |
| `--series name=file.csv` | an extra `time,value` series (funding, OI, etc...) as a global like `close`, known at the close of its bar (see [extra series](docs/strategies.md#api-js--lua)) |
| `--study 1,4,24` | event study: what price did after the bars marked with `mark(1)` / `mark(-1)`, at these horizons (in bars), vs all bars (see [event studies](docs/strategies.md#event-studies)) |
| `@list.txt` | instead of one data source: a `--study` pooled over every file in the list, one spec or path per line (see [many files](docs/strategies.md#many-files)) |
| `--base data` | `--study` compares each event to this data (like BTC) over the same bars, instead of the coin's own average |
| `--baseline` | compare the trades against 1000 random-side and random-time replays (see [baseline](docs/engine.md#baseline)) |
| `--param name=value` | set a `param()` without editing the strategy, repeatable. A sweep keeps it fixed, an unknown name is an error |
| `--sweep` | run every combination of the strategy's `param()`s, print the top 10 |
| `--sort stat` | stat to rank sweeps by (default `equity`) |
| `--split 0.7` | train on the first 70% of bars, test on the rest (see [sweeps](docs/strategies.md#train--test-split)) |
| `--pbo 16` | probability of backtest overfitting over 16 blocks (see [PBO](docs/strategies.md#probability-of-backtest-overfitting)) |
| `--walk 5` | walk-forward in 5 steps: sweep on the past, trade the next part with the best (see [walk-forward](docs/strategies.md#walk-forward)) |
| `--threads n` | sweep threads (default: all hardware threads) |

| Environment | |
|---|---|
| `ZBT_TRIALS=file.tsv` | log every run to a trial ledger and print the running trial count (see [trial ledger](docs/engine.md#trial-ledger)) |
| `ZBT_HOLDOUT=2026-01-01` | warn when the data reaches this date, and when a strategy runs on it more than once |

## Writing a strategy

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

Same strategy in [Lua and C/C++](docs/strategies.md), plus the full API.

A real one: [a "98.3% win rate" YouTube strategy](examples/myth_busting_1/), its exact code plus 360 variations on 6 years of BTC. None made money.

## Performance

1M real BTC 1m bars, SMA cross with a stop loss (116k fills), one thread:

| | 1,000,000 bars | bars / sec | 44,161 bars |
|---|--:|--:|--:|
| **C** | **32.4 ms** | **30.9M** | **1.84 ms** |
| C++ | 33.6 ms | 29.8M | 2.09 ms |
| Lua | 37.6 ms | 26.6M | 2.23 ms |
| JS | 176.7 ms | 5.7M | 8.34 ms |

~19× faster than vectorbt on a parameter sweep, and the results match to the cent. Full benchmarks in [performance](docs/performance.md).

## License

MIT, see [`LICENSE`](LICENSE), except [`examples/myth_busting_1/strategy.lua`](examples/myth_busting_1/strategy.lua), a port of MPL 2.0 code (see its README). cJSON, QuickJS-ng and LuaJIT are MIT too. cJSON's notice is in its source files; QuickJS keeps its own LICENSE in the submodule.
