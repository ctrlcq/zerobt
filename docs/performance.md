# Performance

[← back to the README](../README.md)

Machine: AMD Ryzen 5 7500F (6 cores / 12 threads), gcc 16.2, Linux, `make` build.

## 1M bars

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

## vs vectorbt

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
- **CI** ([`ci.yml`](../.github/workflows/ci.yml)): clean Arch container (gcc 16), builds QuickJS + zbt, runs `make test`, then runs all 4 examples on a month of real Binance data and fails if they don't agree on equity + fills
- **`python tests/check_ma_cross.py data.bin`** → independent recompute of the SMA cross strategy (no engine code); must match exactly (8481.46 balance / 5193 fills)
- **Sanitizers:** `make debug` runs are ASan/UBSan clean (single runs + sweeps, all languages). TSan is clean for JS; for Lua it flags a race inside libgcc_s (LuaJIT registering unwind info for JIT code), almost certainly a false positive
