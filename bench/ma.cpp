#include "zb.h"
#include <cmath>

namespace {
const double *close;
double last_ma;
}

extern "C" void init(void){
    close = zb_series(ZB_CLOSE);
    last_ma = NAN;
}

extern "C" void update(uint32_t i){
    double ma = zb_ta(ZB_SMA, close, 20, 0, 0, 0);
    if(std::isnan(ma)) return;
    if(std::isnan(last_ma)){ last_ma = ma; return; }

    if(close[i] > last_ma && zb_position_count() == 0){
        zb_buy_market(1, close[i] * 0.99, 1, NAN, NAN);
    }else if(close[i] < last_ma && zb_position_count() > 0){
        zb_flatten();
    }
    last_ma = ma;
}
