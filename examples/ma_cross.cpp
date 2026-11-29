#include "zb.h"
#include <cmath>
#include <limits>

namespace {
constexpr double none = std::numeric_limits<double>::quiet_NaN();

struct ma_cross {
    const double *close = zb_series(ZB_CLOSE);
    double len = zb_param("len", 20, 2, 200, 1);
    double last_ma = none;

    void update(uint32_t i){
        double ma = zb_ta(ZB_SMA, close, len, 0, 0, 0);
        if(std::isnan(ma)) return;
        if(std::isnan(last_ma)){ last_ma = ma; return; }

        if(close[i] > last_ma && zb_position_count() == 0){
            zb_buy_market(1, 1900, 1, none, none);
        }else if(close[i] < last_ma && zb_position_count() > 0){
            zb_flatten();
        }
        last_ma = ma;
    }
};
ma_cross s;
}

extern "C" void init(void){ s = ma_cross{}; }
extern "C" void update(uint32_t i){ s.update(i); }
