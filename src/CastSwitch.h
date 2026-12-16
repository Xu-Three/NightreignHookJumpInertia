#pragma once

namespace CastSwitch
{
    void Install();
    void Reset();
    float TakeoffDelay();   // 仅在钩爪跳开始、图变量尚未稳定时推迟选招
    float OpeningDelay();   // 钩爪起手与钩爪跳还需让出的短时间，秒
}
