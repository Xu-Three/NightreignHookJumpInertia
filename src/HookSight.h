#pragma once
#include "HookAim.h"

namespace HookSight
{
    void Start(RE::PlayerCharacter* player);
    void Draw(RE::PlayerCharacter* player);
    HookAim::Shot End(RE::PlayerCharacter* player);
    void Reset();
}
