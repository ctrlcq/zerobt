#include "zb.h"
#include <math.h>

const double *close;
double len;
double last_ma;

// runs at the start of every run, reset state here
void init(void){
    close = zb_series(ZB_CLOSE);
    len = zb_param("len", 20, 2, 200, 1);
    last_ma = NAN;
}

void update(uint32_t i){
    double ma = zb_ta(ZB_SMA, close, len, 0, 0, 0);
    if(isnan(ma)) return;
    if(isnan(last_ma)){ last_ma = ma; return; }

    if(close[i] > last_ma && zb_position_count() == 0){
        zb_buy_market(1, 1900, 1, NAN, NAN);
    }else if(close[i] < last_ma && zb_position_count() > 0){
        zb_flatten();
    }
    last_ma = ma;
}
