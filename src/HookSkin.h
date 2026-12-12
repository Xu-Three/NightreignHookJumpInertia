#pragma once
#include "HookRope.h"

namespace HookSkin
{
    void Begin();
    bool Draw(const HookRope::Output& curve, float scale, const RE::NiMatrix3& launcher, std::uint32_t serial);
    void End();
    void Reset();
}
