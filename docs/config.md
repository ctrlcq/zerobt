# Config

[← back to the README](../README.md)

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
| `commission` | fixed fee per contract on every fill, entry and exit (CME ES: ~2.50 all-in per side). On top of `maker` / `taker`, and not scaled by `multiplier` |
| `slippage` | % against you on market orders + stops/SLs: `price * (1 ± pct / 100)`. Limits/TPs don't slip |
| `slippage_points` | same, but a fixed price amount: `price ± points`. Better for forex (pips) and futures (ticks), where costs don't scale with price. Both can be set, they add up |
| `volume_pct` | max % of a bar's volume you can fill on that bar, shared by all orders (0 = unlimited). The rest stays open as a partial fill and continues next bar. Liquidations ignore it |

- Fees are `price * qty * pct / 100 + qty * commission`, charged on every fill, entry and exit. Both go into the `fees` stat
- Everything defaults to 0; missing keys keep the default
- Flags override the file: `--balance n`, `--slip pct` or `--slip 0.0001pt` (price points, replaces both slippage keys), `--fee pct` (sets maker + taker)
- One symbol per run for now: the first one in `symbols`. Its name goes on every order/position
- Parsed once before the run, so there's no per-bar cost

> [!IMPORTANT]
> Unknown keys are an error. A typo like `"taker_fee"` would otherwise silently mean 0 fees.

## Margin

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
| `multiplier` | contract size / point value (default 1). PnL, fees and margin all scale by it |
| `tick` | smallest price step (ES: 0.25). The engine doesn't use it, strategies read it as `symbol.tick` |
| `shortable` | `true` / `false` |

- **Orders:** an entry is rejected (returns id 0 with no sl/tp attached) when free margin can't cover its margin + taker fee. Free margin = equity − margin on open positions − margin on pending entries. Reducing a position is always allowed however, and shorts are rejected when not shortable. It's checked again at the fill price, so an entry that no longer fits gets canceled along with its sl/tp
- **Liquidation:** when the bar's low (long) / high (short) reaches the price where equity = maintenance margin, everything closes at that price (or at the open if it gapped past it). Pending orders get canceled
- Cross margin only for now.
