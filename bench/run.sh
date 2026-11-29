#!/usr/bin/env bash
# run benchmark (usage: bench/run.sh [data.bin] (default bench/data/btc_1m_1M.bin))
# runs the same strategy in c, c++, lua and js. pinned to 1 core (taskset)

set -e
export LC_ALL=C
cd "$(dirname "$0")/.."
data=${1:-bench/data/btc_1m_1M.bin}
N=${N:-21}
[ -f "$data" ] || { echo "no $data, run bench/fetch_data.sh first"; exit 1; }
[ -x zbt ] || make zbt

mkdir -p bench/data
cc  -O2 -fPIC -shared -Wl,-Bsymbolic -Isrc bench/ma.c   -o bench/data/ma_c.so
c++ -O2 -fPIC -shared -Wl,-Bsymbolic -Isrc bench/ma.cpp -o bench/data/ma_cpp.so

printf "%-6s %12s %14s %12s %8s\n" lang median bars/sec equity fills
for s in bench/data/ma_c.so bench/data/ma_cpp.so bench/ma.lua bench/ma.js; do
    out=$(./zbt "$data" "$s")
    bars=$(echo "$out" | grep -m1 "equity (" | sed 's/.*(\([0-9]*\) bars).*/\1/')
    equity=$(echo "$out" | grep "final equity" | awk '{print $3}')
    fills=$(echo "$out" | grep "total fills" | awk '{print $3}')
    us=$(for i in $(seq $N); do taskset -c 2 ./zbt "$data" "$s" | grep "backtested in" | sed 's/.*(\([0-9]*\)us).*/\1/'; done |
         sort -n | awk '{a[NR]=$1} END {print a[int((NR+1)/2)]}')
    lang=$(basename "$s" | sed 's/ma[._]//; s/\.so//')
    printf "%-6s %10.2fms %13.1fM %12.2f %8s\n" "$lang" "$(echo "$us / 1000" | bc -l)" "$(echo "$bars / $us" | bc -l)" "$equity" "$fills"
done
