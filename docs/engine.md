# Engine

[← back to the README](../README.md)

## Engine features

- **Netting mode** (default): one position per symbol, opposite orders reduce / close / flip it
- **Hedging mode:** every order opens its own position (currently only switchable in code: `state.mode` in `matching_engine_init`)
- **Order types:** market, limit, stop (stop-limit todo), plus SL/TP brackets on entries
- **Partial fills:** `volume_pct` in the config caps fills at a % of each bar's volume, shared by all orders on that bar. The rest fills on later bars (see [Config](config.md))
- **Margin + liquidation** per market type (see [Margin](config.md#margin))
- Reduce-only support in the engine
- Position ids are separate from order ids
- Fills record order id, position id, price, qty, side, realized PnL, fee

**Fill rules:**
- Market orders fill at the open of the next bar
- Limits/stops trigger by direction. On a gap they fill at the open (limits get the better price, stops the worse one)
- SL/TP get their own pass after entries. SL is checked first, and if both are hit in one bar the SL is assumed (pessimistic)
- Entry filled mid-bar (limit/stop) -> its TP waits a bar, its SL can still hit that bar (pessimistic)
- SL/TP/close orders only ever close their own position; the other bracket gets cancelled (OCO)

## Results

```text
performance
  net profit         -1491.63    -14.92%
  max drawdown       -9776.30    -56.99%  ███████████░░░░░░░░░
  sharpe                -0.62   per bar, 365d/yr, 60.65s bars, rf 0
  exposure                        50.03%  ██████████░░░░░░░░░░
  fees                   0.00
  break-even fee                -0.0010%  per fill, profit would be 0 at this fee

trades 2596
  win rate                        23.73%  █████░░░░░░░░░░░░░░░  616W / 1980L
  avg win              100.34
  avg loss             -31.98
  avg trade                     -0.0020%  net, of the trade's size
  profit factor          0.98
  best / worst        1317.76 / -276.70
  held                    4.0   median, max 111.0, in bars
  exits                         manual 2596
  added to                  0   entered more than once (same-side orders net into one position)
  open                  26.91   1 still open (unrealized), not in trade stats
```

Followed by 3 graphs: equity, drawdown %, and a trade PnL histogram.

**Warnings** for results that look better than they'd trade:
- **break-even fee below 0.05%:** the edge per trade is smaller than what an exchange charges (Binance: ~0.02% maker, 0.05% futures taker, 0.1% spot taker per fill). Lots of tiny trades with a huge return and 0 fees is a classic case
- **futures / forex** (a `multiplier` other than 1, `slippage_points` or `commission` set): costs there are in price points, so the break-even line is in points instead, `+0.149 pt per fill on top of today's costs`, and the warning fires when it's under 1 `tick` (or under `slippage_points` with no tick): `+0.149 pt per fill wipes out the profit, less than 1 tick (0.25)`. Sweeps and `--split` show it as the `be pt` column
- **equity hit 0 with no `market` in the config:** nothing checks margin, so a `buyMarket(1)` on BTC with $10k is ~10× leverage and the returns (and drawdowns) are that much bigger

<details>
<summary><b>How the stats are defined</b></summary>

| Stat | Definition |
|---|---|
| Trade | a closed position, PnL after fees (entry + exit) |
| Open positions | not counted as trades; unrealized PnL goes into net profit + equity and gets its own `open` line |
| Position qty | `starting_qty` = first fill, `total_qty` = everything added (both modes). Exports use `total_qty` |
| Max drawdown | biggest drop from a running equity peak, per bar |
| Sharpe | mean / std of per-bar equity returns, annualised with bars per year from the data's own average bar spacing (365 days, crypto), risk free 0 |
| Skew / kurt | of the same per-bar returns as the Sharpe. Kurtosis isn't excess (normal = 3) |
| Exposure | % of bars with an open position at the close |
| Break-even fee | `(profit + fees) / value of all fills`: the fee per fill (same unit as `--fee`) that would make net profit 0, keeping the same trades and slippage |
| Break-even pt | `profit / (contracts filled * multiplier)`: extra price points against you on every fill, on top of the fees and slippage already paid, that would make net profit 0 (`breakeven_pts` in exports and `--sort`) |
| Avg trade | net PnL of closed trades / their entry value, so a trade counts by its size |
| Profit factor | gross wins / gross losses (`inf` with no losses) |
| Held | closed trades' `closed_at - opened_at` in bars, median and max. 0 = closed in the bar it opened |
| Exits | closed trades per `reason` (see export below). `market`/`order` = closed by an opposite order |
| Added to | closed trades with `total_qty > starting_qty`. Held, exits and added to are just sanity checks. For example a max held way past your exit rule, an exit reason you never coded, or adds you didn't plan mean a bug in the strategy |
| Histogram | range = 1st..99th percentile, outliers go in the outer rows, 0 is always a row edge |

Verified against an independent Python recompute from the exported JSON (`max_dd`, Sharpe, win rate, avg win/loss, PF, best/worst all match).

</details>

**Stat names** (for `--sort` and exports):
`equity` `balance` `profit` `return_pct` `max_dd` `max_dd_pct` `sharpe` `bar_seconds` `exposure_pct` `skew` `kurt` `fills` `fees` `breakeven_fee` `trades` `wins` `win_rate` `avg_win` `avg_loss` `avg_trade_pct` `profit_factor` `best` `worst` `open_positions` `unrealized`

**Export:**
- `--out run.json` -> `stats`, `trades` (id, side, opened/closed at, qty, entry, exit, pnl, reason) and `equity` per bar. `inf`/`nan` become `null`
- `--out trades.csv` -> just the trade list
- `reason` is how the trade closed: `order`, `market`, `manual`, `stop_loss`, `take_profit` or `liquidated`. The results also show a `liquidated` line when it happened

## Baseline

A profitable backtest doesn't mean the signal works. A long-only strategy in a bull market makes money with any entry. `--baseline` checks it against chance:

```text
baseline  1000 runs, trades replayed at bar opens with the same fee + slip
  strategy            3.1234%   avg trade, replayed
  random side        -0.1933%   median, 5-95% [-2.7539, 2.6383], strategy beats 97.9%
  random time         1.9026%   median, 5-95% [-0.6789, 4.2729], strategy beats 79.7%
```

- **Strategy:** every closed trade is replayed with the same entry bar and the same hold. It enters at that bar's open and exits at the open `held` bars later, with `--fee` and `--slip` on both sides. Each trade counts the same, whatever its size. With time-based exits this equals the real avg trade when all trades are the same size
- **Random side:** same entry bars and holds, with a coin flip for long or short. Tests whether the signal picks the right **direction**
- **Random time:** same sides and holds, with random entry bars. Tests whether the signal picks the right **moment**. In a trend it's often the hard one to beat, since any long made money
- **Strategy beats:** the share of the 1000 random runs it did better than. Below ~95% it's hard to tell from luck. The example (BTC 1d, long on a 20-day high, hold 10 days, 2020–2024) beats random sides easily, but only 80% of random times: most of the profit came from BTC going up
- **SL/TP exits:** they fill mid-bar, so the replay exits at the next open, and the baselines reuse those holds. The holds came from your stops, so the comparison is only rough. A line says how many trades this affects
- The seed is fixed, so runs repeat. Only on a normal run for now, not with `--sweep` or `--split`

## Trial ledger

Every idea you test makes your best result look better than it is. Try 20 and one will look significant - by luck. So the number of tries matters as much as the result. Set `ZBT_TRIALS` and zbt keeps count for you:

```sh
export ZBT_TRIALS=~/research/trials.tsv
```

Every run, study, sweep, split and walk-forward appends one line, and prints the total at the end:

```
trial 14  (+3 new, ~/research/trials.tsv)
```

| Column | |
|---|---|
| `date` `kind` | when, and `run` / `study` / `sweep` / `walk` / `split` (`holdout-` in front when the data reached the holdout) |
| `strategy` | path relative to the ledger's folder (absolute when it's outside it) |
| `hash` | the setup: the strategy file's contents, config file, data and its range, fee, slip, balance, series, horizons, split / walk |
| `data` `from` `to` `bars` | what it ran on |
| `settings` | the same settings in readable form |
| `trials` | how many tries this line is: 1 per run, 1 per horizon in a study, 1 per combination in a sweep |
| `result` | the headline numbers (avg trade, pf, sharpe / excess and t per horizon / best combo, dsr, pbo) |

- **Counting:** each distinct hash counts once. Running the exact same thing again adds a line but no trial; changing one number in the strategy or one flag is a new trial
- A walk-forward counts its combinations once (the same ones compete at every step)
- It's a plain TSV: `column -t -s $'\t' trials.tsv`, `grep`, `sort` and a spreadsheet all work.
- Unset, nothing is written and the output doesn't change.

**Holdout:** set `ZBT_HOLDOUT=2026-01-01` (your own cutoff) and any run whose data reaches it gets a red warning and a `holdout-` kind in the ledger. Running the same strategy file on the holdout again warns that it isn't out of sample anymore, even if the code changed. Nothing is refused though, it's your call, the ledger just remembers.

## HTML report

```sh
zbt binance:BTCUSDT:1h:2023-01:2026-10 strat.lua --config cfg.json --html report.html
zbt binance:BTCUSDT:1h:2023-01:2026-10 strat.lua --sweep --split 0.7 --pbo 16 --html sweep.html
```

One `.html` file with everything you need inside.

- **Run:** stat tiles, the warnings, equity vs buy & hold (log scale toggle) with drawdown under it, trade PnL histogram, monthly returns, all stats, and the trade list.
- **Sweep:** combos / best / deflated Sharpe / PBO with a verdict each, then a stat-by-param chart (1 param) or a parameter heatmap. Equity, return, Sharpe and PF are colored around break-even so losing combos are red. Then a sortable combo table (with the test columns for `--split`), and the top combo rerun over all bars with the full run report. With `--split` the test part is shaded
- Size stays small on any data: the equity curve is cut to ~4000 points (each bucket's min and max, so drawdowns stay exact), the trade list to the last 10,000 (the histogram still uses all of them), the combo table to the best 50,000
- The page is `src/report.html`, embedded into the binary with `#embed`; the C side only writes the data into it.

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
