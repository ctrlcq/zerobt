#!/usr/bin/env bash
# btcusdt 1m from binance public data -> bench/data/btc_1m_1M.bin (first 1 million bars from 2024-12)
set -e
cd "$(dirname "$0")"
mkdir -p data
cd data

url=https://data.binance.vision/data/spot/monthly/klines/BTCUSDT/1m
for ym in 2024-12 2025-01 2025-02 2025-03 2025-04 2025-05 2025-06 2025-07 2025-08 2025-09 2025-10 2025-11 \
          2025-12 2026-01 2026-02 2026-03 2026-04 2026-05 2026-06 2026-07 2026-08 2026-09 2026-10; do
    f=BTCUSDT-1m-$ym.zip
    [ -f $f ] || curl -fsSL -o $f $url/$f
    [ -f $f.CHECKSUM ] || curl -fsSL -o $f.CHECKSUM $url/$f.CHECKSUM
    sha256sum --quiet -c $f.CHECKSUM
    unzip -oq $f
done

python3 ../to_bin.py . btc_1m_1M.bin 1000000
