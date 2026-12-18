#pragma once
#include "HookAim.h"

namespace HookSight
{
    void Prepare();
    void Start();
    void Draw(RE::PlayerCharacter* player);
    HookAim::Shot End();
    void Reset();
}
