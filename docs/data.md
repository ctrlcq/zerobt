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

## Your own data

- **`.json`:** `{"candles": [[t, o, h, l, c, v], ...]}`. zbt also writes a `.bin` next to it, so pass that next time
- **`.bin`:** the format is in [engine](engine.md#data-format). `bench/to_bin.py` shows how to write one
- **Extra series** (funding, open interest, etc..) a `time,value` csv passed with `--series name=file.csv`. Each row counts as known at the **close** of the bar it falls in, so the time must be when the value became known. See [strategies](strategies.md#api-js--lua)
