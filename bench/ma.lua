local lastMa = 0/0
function update(i)
    local ma = sma(close, 20)
    if ma ~= ma then return end
    if lastMa ~= lastMa then lastMa = ma return end

    if close[i] > lastMa and broker.positionCount() == 0 then
        broker.buyMarket(1, { sl = { price = close[i] * 0.99, qty = 1 } })
    elseif close[i] < lastMa and broker.positionCount() > 0 then
        broker.flatten()
    end

    lastMa = ma
end
