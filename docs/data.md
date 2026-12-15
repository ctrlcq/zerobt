# Data

[← back to the README](../README.md)

## Binance (built in)

zbt can download [Binance public data](https://data.binance.vision) itself. It's free and needs no account.

```sh
zbt binance:BTCUSDT:1h:2025-01:2025-06 strategy.lua     # fetches what's missing, then runs
zbt fetch binance BTCUSDT 1h 2025-01 2025-06            # just download -> prints the .bin path
zbt fetch binance ETHUSDT 4h 2025-01 --market um --out eth.bin
```

| Part | Meaning |
|---|---|
| `binance:` / `binance-um:` | spot / USDⓈ-M futures (perps). `--market spot\|um` for `zbt fetch` |
| `BTCUSDT` | symbol, uppercase |
| `1h` | interval: `1s` (spot only) `1m 3m 5m 15m 30m 1h 2h 4h 6h 8h 12h 1d` ... |
| `2025-01:2025-06` | first and last month (inclusive). Leave out the last one for a single month |

- **Cache:** `$XDG_CACHE_HOME/zerobt` (default `~/.cache/zerobt`). Zips go in `binance/<market>/<SYMBOL>/<interval>/`, built `.bin`s in `binance/<market>/`. Delete it any time
- Each zip is checked against Binance's sha256 checksum, and a month is only downloaded once
- With `binance:...`, an existing `.bin` is used right away, without any network access
- Monthly files only, so the current month isn't there yet
- Needs `curl`, `unzip` and `sha256sum`
- Timestamps are stored in seconds. Gaps from exchange downtime are kept as they are

### Funding rates

Perps only. Use `funding` as the interval, and pass it as a [`--series`](strategies.md#api-js--lua), not as the bars:

```sh
zbt binance-um:BTCUSDT:1h:2020-01:2024-12 strategy.lua --series funding=binance-um:BTCUSDT:funding:2020-01:2024-12
zbt fetch binance BTCUSDT funding 2020-01 2024-12 --market um    # just download -> prints the .csv path
```

- `funding[i]` is the last settled rate as a fraction (`0.0001` = 0.01% per period), NaN before the first one.
- Each rate is stamped with its settle time, so it counts as known at the close of the bar it settles in (08:00 is seen by the bar that closes at 08:00)
- Usually every 8h, but Binance changes the interval for some symbols (4h, 1h), so don't assume 3 a day
- BTCUSDT starts in 2020-01

## Forex (Dukascopy)

Tick data with bid and ask since ~2003, from [Dukascopy's archive](https://wiki.dukascopy.com/en/development/data-export/). It's in a **requester-pays** AWS bucket, so you need an AWS key and pay AWS for the download: a few cents per pair (Eur/Usd for all years is about 2.6 GB).

```sh
zbt dukascopy:EURUSD:1h:2020-01:2024-12 strategy.lua    # fetches what's missing, then runs
zbt fetch dukascopy USDJPY 15m 2024-01 2024-06          # just download -> prints the .bin path
```

Setup, once:
1. An AWS account, then an IAM user allowed `s3:GetObject` and `s3:ListBucket` on `cfg-public-proper-wallaby`.
2. An access key for that user, exported as `AWS_ACCESS_KEY_ID` and `AWS_SECRET_ACCESS_KEY` (plus `AWS_SESSION_TOKEN` if you use one).
3. **"Access denied (403)" on a new account:** (this took me a while to figure out) AWS's newer account setup ("Projects", free plan) blocks requester-pays reads and every region except a few, and upgrading the plan doesn't change that. You need to activate advanced features, then in organizations -> service control policies -> `AdvancedModeRegionRestrictionSecurityControlPolicy`, add `"s3:GetObject"` and `"s3:ListBucket"` to the `NotAction` list of the `RegionFloor` statement. The bucket is in eu-west-1.

- **Symbols:** Dukascopy's names, ~2700 of them. Forex like `EURUSD`, metals `XAUUSD`, indices `USATECHIDXUSD` (Nasdaq 100) `USA500IDXUSD` `DEUIDXEUR`, commodities `BRENTCMDUSD` `GASCMDUSD`, crypto `BTCUSD`, stocks `AAPLUSUSD`
- **Price scale:** prices are stored as integers (price = integer / point), and the point differs per instrument with no rule outside forex (gold 1000, natural gas 10000, VIX 100, BTC 10). Forex and the common metals, indices and commodities are built in, checked against real prices. Anything else (stocks, most crypto) needs `zbt fetch dukascopy AAPLUSUSD 1h 2024-01 --point 1000` once: check the `first open` it prints against a chart, then the cached `.bin` also works as `dukascopy:AAPLUSUSD:1h:2024-01`
- **Intervals:** `1m 5m 15m 1h 4h 1d`, anything that fits a day evenly. Bars are aligned to UTC, so `1d` runs 00:00 to 00:00, not the 17:00 New York close
- **Prices are the mid** (`(bid + ask) / 2`). Volume is the number of ticks, since forex has no central volume
- **Costs are the spread.** The fetch ends with a line like `avg spread 0.000030 (0.0027%), about --slip 0.000015pt or --slip 0.0014`. Half the spread is paid on each fill, so that `--slip` is a fair start (the `pt` one, a fixed price amount, is closer to how forex spreads behave) (use `--fee 0` unless your broker charges commission)
- No bars where there were no ticks, such as weekends and holidays, which are gaps.
- **Stocks and indices** only have bars in their trading hours (Apple: 14:30 to 21:00 UTC in winter)
- **Cache:** the raw day files in `dukascopy/<SYMBOL>/<year>/<month 00-11>/`, built `.bin`s in `dukascopy/`. A day with no ticks leaves a small `.none` file so it isn't asked for again
- One request per day (~260 a year), signed by `curl` itself, no AWS CLI needed. Needs `curl` and `xz`
- A stalled or dropped download is retried 5 times before the fetch stops. If it still stops, run it again: finished days are cached, so it picks up where it was.

## Your own data

- **`.json`:** `{"candles": [[t, o, h, l, c, v], ...]}`. zbt also writes a `.bin` next to it, so pass that next time
- **`.bin`:** the format is in [engine](engine.md#data-format). `bench/to_bin.py` shows how to write one
- **Extra series** (funding, open interest, etc..) a `time,value` csv passed with `--series name=file.csv`. Each row counts as known at the **close** of the bar it falls in, so the time must be when the value became known. See [strategies](strategies.md#api-js--lua)
