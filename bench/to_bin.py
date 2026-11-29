# binance kline csvs to zerobt .bin (header + t, o, h, l, c, v cols)
import csv, glob, struct, sys

src, out, limit = sys.argv[1], sys.argv[2], int(sys.argv[3])
t, o, h, l, c, v = [], [], [], [], [], []
for path in sorted(glob.glob(src + "/BTCUSDT-1m-*.csv")):
    for row in csv.reader(open(path)):
        ts = int(row[0])
        # binance switched from ms to us timestamps in 2025
        ts = ts / 1e6 if ts > 1e14 else ts / 1e3
        t.append(ts); o.append(float(row[1])); h.append(float(row[2]))
        l.append(float(row[3])); c.append(float(row[4])); v.append(float(row[5]))
        if len(t) == limit: break
    if len(t) == limit: break

n = len(t)
gaps = sum(1 for i in range(1, n) if t[i] - t[i - 1] != 60)
with open(out, "wb") as f:
    f.write(struct.pack("<4sIQ", b"ZBTC", 2, n))
    for col in (t, o, h, l, c, v):
        f.write(struct.pack(f"<{n}d", *col))
print(f"wrote {out}: {n} bars, {gaps} gaps")
