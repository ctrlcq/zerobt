let lastMa = NaN;
function update(i) {
    const ma = sma(close, 20);
    if(isNaN(ma)) return;
    if(isNaN(lastMa)) { lastMa = ma; return; }

    if(close[i] > lastMa && !broker.positionCount()){
        broker.buyMarket(1, { sl: { price: close[i] * 0.99, qty: 1 } });
    }else if(close[i] < lastMa && broker.positionCount()) {
        broker.flatten();
    }

    lastMa = ma;
}
