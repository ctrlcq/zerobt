-- name, default, min, max, step (--sweep runs every value)
local len = param("len", 20, 2, 200, 1)
local lastMa = 0/0

function update(i)
    local ma = sma(close, len)
    if ma ~= ma then return end
    if lastMa ~= lastMa then lastMa = ma return end

    if close[i] > lastMa and broker.positionCount() == 0 then
        broker.buyMarket(1, { sl = { price = 1900, qty = 1 } })
    elseif close[i] < lastMa and broker.positionCount() > 0 then
        broker.flatten()
    end

    lastMa = ma
end
