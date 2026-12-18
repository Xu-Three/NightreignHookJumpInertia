#pragma once

namespace CastSwitch
{
    void Install();
    void Reset();
    bool PileActive(RE::PlayerCharacter* player);  // 地面换招时区分桩柱与普通攻击
    void TickView();        // 主线程，临时保护已开始的第三人称动作
    void ConfirmAirBlast();    // 空中剪辑在击发前发出的事件，也覆盖选招后才离地的情况
    bool TakeAirPile();        // 每次击发只读取一次，下一次成功起手重新决定
    float TakeoffDelay();   // 仅在钩爪跳开始、图变量尚未稳定时推迟选招
    float OpeningDelay();   // 钩爪起手与钩爪跳还需让出的短时间，秒
}
