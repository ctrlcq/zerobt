// name, default, min, max, step (--sweep runs every value)
const len = param("len", 20, 2, 200, 1);
let lastMa = NaN;

function update(i) {
    const ma = sma(close, len);
    if(isNaN(ma)) return;
    if(isNaN(lastMa)) { lastMa = ma; return; }

    if(close[i] > lastMa && broker.positionCount() == 0){
        broker.buyMarket(1, { sl: { price: 1900, qty: 1 } });
    }else if(close[i] < lastMa && broker.positionCount() > 0){
        broker.flatten();
    }

    lastMa = ma;
}
