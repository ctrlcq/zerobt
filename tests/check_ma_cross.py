import struct
import sys

START_BALANCE = 10000
LEN = 20

raw = open(sys.argv[1], "rb").read()
magic, version, n = struct.unpack_from("<4sIQ", raw, 0)
assert magic == b"ZBTC" and version == 2
cols = [struct.unpack_from(f"<{n}d", raw, 16 + k * n * 8) for k in range(6)]
o, c = cols[1], cols[4]  # t, o, h, l, c, v

ma = [float("nan")] * n
s = 0.0
for i in range(n):
    s += c[i]
    if i >= LEN:
        s -= c[i - LEN]
    if i + 1 >= LEN:
        ma[i] = s / LEN

balance = START_BALANCE
fills = 0
long_at = None
pending = None
last = float("nan")
for i in range(n):
    if pending == "buy":
        long_at = o[i]; fills += 1
    elif pending == "close":
        balance += o[i] - long_at; long_at = None; fills += 1
    pending = None

    m = ma[i]
    if m != m:
        continue
    if last != last:
        last = m
        continue
    if c[i] > last and long_at is None:
        pending = "buy"
    elif c[i] < last and long_at is not None:
        pending = "close"
    last = m

print(f"final balance: {balance:.6f}")
print(f"total fills: {fills}")
