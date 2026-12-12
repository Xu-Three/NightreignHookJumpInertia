#pragma once

namespace PileLight
{
    // 仅在主更新中采样第三人称模型，切存档时主动撤灯。
    void Tick();
    void Reset();
}
