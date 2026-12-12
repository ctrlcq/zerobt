-- This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
-- If a copy of the MPL was not distributed with this file, you can obtain one at https://mozilla.org/MPL/2.0/.
--
-- Port to zerobt (in lua) of "Strategy Myth-Busting #1 - UT Bot+STC+Hull+ [MYN]" by myn (TradingView, MPL 2.0),
-- which combines "UT Bot Alerts" by QuantNomad, "STC Indicator - A Better MACD [SHK]" by shayankm
-- and "Hull Suite" by InSilico. Defaults = MYN's inputs.
--
--   Long:  in the ut bot buy zone and stc rising and below 25 and hull green
--   Short: in the ut bot sell zone and stc falling and above 75 and hull red
--   An opposite entry flips the position.
--   Stop: close 15% against the entry (his tps are 100%: never hit.)
--
-- Run with his 0.075% commission:
--   zbt binance:BTCUSDT:5m:2020-01:2025-12 examples/myth_busting_1/strategy.lua --fee 0.075
--   zbt binance:BTCUSDT:5m:2020-01:2025-12 examples/myth_busting_1/strategy.lua --fee 0.075 --sweep

local key    = param("key", 2, 1, 3, 0.5)
local period = param("period", 6, 4, 14, 2)
local cycle  = param("cycle", 80, 20, 80, 20)
local fast   = param("fast", 27, 27, 27, 1)
local slow   = param("slow", 50, 50, 50, 1)
local hullLen = param("hull", 55, 25, 85, 30)
local slPct   = param("sl", 15, 15, 15, 1)

local STC_SMOOTH = 0.5

-- ---------- UT bot state ----------
local stop, prevClose = 0/0, 0/0
local lastBuy, lastSell = -1, -1

-- ---------- Stc state ----------
local macdHist, dHist = {}, {}
local k1, d1, k2, stc, prevStc = 0, 0, 0, 0, 0/0

local function range(t, n)
    local len = #t
    if len < n then return nil end
    local lo, hi = t[len], t[len]
    for j = len - n + 1, len - 1 do
        local v = t[j]
        if v < lo then lo = v end
        if v > hi then hi = v end
    end
    return lo, hi
end

-- ---------- Hull state ----------
local raw, hull = {}, {}
local half  = math.floor(hullLen / 2)
local sqrtN = math.floor(math.sqrt(hullLen) + 0.5)

local function wmaClose(i, n)
    local sum = 0
    for k = 0, n - 1 do sum = sum + close[i - k] * (n - k) end
    return sum / (n * (n + 1) / 2)
end

local function wmaList(t, n)
    local len, sum = #t, 0
    for k = 0, n - 1 do sum = sum + t[len - k] * (n - k) end
    return sum / (n * (n + 1) / 2)
end

local side, entryPrice = 0, 0

function update(i)
    local c = close[i]

    -- Stc
    local macd = ema(close, fast) - ema(close, slow)
    if macd == macd then                           -- check not nan
        macdHist[#macdHist + 1] = macd
        local lo, hi = range(macdHist, cycle)
        if lo and hi - lo > 0 then k1 = (macd - lo) / (hi - lo) * 100 end   -- else keep the last one
        d1 = d1 + STC_SMOOTH * (k1 - d1)
        dHist[#dHist + 1] = d1
        lo, hi = range(dHist, cycle)
        if lo and hi - lo > 0 then k2 = (d1 - lo) / (hi - lo) * 100 end
        prevStc = stc
        stc = stc + STC_SMOOTH * (k2 - stc)
    end

    -- Hull
    if i >= hullLen then
        raw[#raw + 1] = 2 * wmaClose(i, half) - wmaClose(i, hullLen)
        if #raw >= sqrtN then hull[#hull + 1] = wmaList(raw, sqrtN) end
    end

    -- Ut bot
    local a = atr(period)
    if a ~= a then return end
    local loss = key * a
    if stop ~= stop then stop = c - loss prevClose = c return end
    local prevStop = stop
    local newStop
    if c > prevStop and prevClose > prevStop then
        newStop = math.max(prevStop, c - loss)
    elseif c < prevStop and prevClose < prevStop then
        newStop = math.min(prevStop, c + loss)
    elseif c > prevStop then
        newStop = c - loss
    else
        newStop = c + loss
    end
    if prevClose <= prevStop and c > newStop then lastBuy = i end
    if prevClose >= prevStop and c < newStop then lastSell = i end
    stop, prevClose = newStop, c

    -- wait until every indicator has warmed up
    if #hull < 3 or #dHist < cycle or prevStc ~= prevStc then return end

    -- his rules
    local hullUp  = hull[#hull] > hull[#hull - 2]
    local hullDn  = hull[#hull] < hull[#hull - 2]
    local longOk  = lastBuy > lastSell and stc > prevStc and stc < 25 and hullUp
    local shortOk = lastSell > lastBuy and stc < prevStc and stc > 75 and hullDn

    -- what the engine really holds (orders fill at the next open, so this is up to date)
    if broker.positionCount() == 0 then
        side = 0
    else
        local p = broker.openPositions()[1]
        side = (p.side == 0) and 1 or -1
        entryPrice = p.price
    end

    local qty = broker.equity() / c
    if longOk and side ~= 1 then
        if side == -1 then broker.flatten() end
        broker.buyMarket(qty)
        side, entryPrice = 1, c
    elseif shortOk and side ~= -1 then
        if side == 1 then broker.flatten() end
        broker.sellMarket(qty)
        side, entryPrice = -1, c
    elseif side == 1 and c < entryPrice * (1 - slPct / 100) then
        broker.flatten() side = 0
    elseif side == -1 and c > entryPrice * (1 + slPct / 100) then
        broker.flatten() side = 0
    end
end
