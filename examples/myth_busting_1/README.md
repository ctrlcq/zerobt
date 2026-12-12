# Myth-busting #1: the "98.3% win rate" scalp

[← back to the README](../../README.md)

A YouTube video ("The ULTIMATE Scalping Trading Strategy for 2022") claims a 98.3% win rate with UT Bot + STC + Hull Suite on the 5-minute chart. MYN automated it on TradingView as open source ([Strategy Myth-Busting #1](https://www.tradingview.com/script/s1ufMqI5-Strategy-Myth-Busting-1-UT-Bot-STC-Hull-MYN/)). [`strategy.lua`](strategy.lua) is a port of his exact code, with his inputs as defaults.

<p align="center"><img src="equity.png" alt="Equity of a $10,000 account on BTC/USDT 5m from 2020 to 2025: the exact settings end at $3 (−99.97%), the best of 360 settings ends at $2,236 (−77.6%)" width="800"></p>

## The rules

- **Long:** in the UT Bot buy zone (the last signal was a buy), STC rising and below 25, Hull green
- **Short:** in the UT Bot sell zone, STC falling and above 75, Hull red
- An opposite entry flips the position. Stop: the close 15% against the entry. 100% of equity, 0.075% fee per fill (his settings)

## Results

Binance 5m, 2020-01 to 2025-12, fee 0.075%, $10,000 start.

**Exact settings:**

| Market | Return | Trades | Win rate | Profit factor | Break-even fee |
|---|--:|--:|--:|--:|--:|
| BTCUSDT | −99.97% | 8,178 | 38.3% | 0.65 | −0.054% |
| ETHUSDT | −99.85% | 8,145 | 42.0% | 0.81 | −0.013% |
| SOLUSDT (from 2020-09) | −100.00% | 7,230 | 46.0% | 0.89 | −0.010% |

A negative break-even fee means it loses money even with zero fees.

**BTCUSDT by year:**

| 2020 | 2021 | 2022 | 2023 | 2024 | 2025 |
|--:|--:|--:|--:|--:|--:|
| −87.9% | −55.9% | −72.4% | −77.1% | −76.0% | −72.0% |

**360 settings** (`--sweep`: key 1–3, ATR 4–14, STC length 20–80, Hull 25/55/85), BTCUSDT:

- 0 of 360 made money. Median −99.7%
- Best, picked with hindsight (key 2.5, ATR 4, STC 40, Hull 85): −77.6%, 31.7% win rate
- Highest win rate of any setting: 42.5%
- 305 of 360 lose even with zero fees
- Deflated Sharpe of the best: 0.00
- 2,440,935 trades in total, swept in 43 s on 12 threads

PBO and walk-forward aren't shown: they test whether a winning setting is luck, and there's no winning setting here.

## Run it

```sh
zbt binance:BTCUSDT:5m:2020-01:2025-12 examples/myth_busting_1/strategy.lua --fee 0.075
zbt binance:BTCUSDT:5m:2020-01:2025-12 examples/myth_busting_1/strategy.lua --fee 0.075 --sweep
```

The first run downloads ~630k bars from Binance (a couple of minutes), then they're cached.

## Differences from TradingView

Not checked trade by trade (TradingView's free plan only shows recent bars. I'm not buying the paid plan lol). Known differences: the indicators start from the first bar of the data instead of TradingView's full history, and fills are at the next bar's open in both. Small differences like these move the win rate by a few points, not from 38% to 98%.

Want your own strategy tested the same way? [Order a stress test on Fiverr](http://www.fiverr.com/s/YLelYmN).

## License

`strategy.lua` is a port of MPL 2.0 code, so it's under the [Mozilla Public License 2.0](https://mozilla.org/MPL/2.0/), not the MIT license of the rest of zerobt. Credit: MYN (the strategy), QuantNomad (UT Bot Alerts), shayankm (STC Indicator - A Better MACD), InSilico (Hull Suite).
