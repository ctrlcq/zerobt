# Roadmap

[← back to the README](../README.md)

## Current limitations

- Single symbol per run
- JS and Lua/C `openPositions` have different fields (JS has more)
- Hedging mode not selectable from JS/Lua/CLI
- Sweeps keep every result in memory (~150 bytes each, so 10M combos ≈ 1.5 GB, `--pbo 16` adds ~400 bytes each); 10M combination cap
- Indicators on your own arrays need the whole array up front, so no indicator of an indicator (`sma(rsi)`) yet
- Linux only for now (`dlopen`, `/tmp`, `pkg-config`)
- Margin: no isolated margin, funding, borrow fees or tiered maintenance yet

## Planned

- [ ] Sweeps: keep only the top N while running (constant memory), random search for huge grids, `--walk` in the html report / `--out`
- [ ] More order types (stop-limit, TIF), spread, tick/lot size, min notional, funding, isolated margin
- [ ] Stats: Sortino, Calmar, max drawdown duration, avg bars held, monthly returns table
- [ ] More indicators (MACD, stoch, ...)
- [ ] Engine perf (indicator handles instead of lookups, then `find_line` / `seek_ohlc`, etc.)
- [ ] AUR package
- [ ] `--series`: more than one value column per file (`--series oi=file.csv:2`), and `zbt fetch` for funding rates
