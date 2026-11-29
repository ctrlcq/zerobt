# Roadmap

[← back to the README](../README.md)

## Current limitations

- Single symbol per run
- JS and Lua/C `openPositions` have different fields (JS has more)
- Hedging mode not selectable from JS/Lua/CLI
- Sweeps keep every result in memory (~150 bytes each, so 10M combos ≈ 1.5 GB); 10M combination cap
- Lua/C indicators only work on the data columns, not your own arrays
- Linux only for now (`dlopen`, `/tmp`, `pkg-config`)
- Margin: checked when an order is placed and not when it fills. No isolated margin, funding, borrow fees or tiered maintenance yet. `multiplier` isn't applied to pnl/fees yet

## Planned

- [ ] Sweeps: keep only the top N while running (constant memory), train/test split, random search for huge grids
- [ ] More order types (stop-limit, TIF), spread, tick/lot size, min notional, funding, isolated margin
- [ ] Stats: Sortino, Calmar, max drawdown duration, avg bars held, monthly returns table
- [ ] More indicators (RSI; MACD/Bollinger need multi-output support in `ta.c`)
- [ ] Engine perf (indicator handles instead of lookups, then `find_line` / `seek_ohlc`, etc.)
- [ ] AUR package
