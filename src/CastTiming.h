#pragma once

namespace CastTiming
{
    bool Register(RE::BSScript::IVirtualMachine* vm);
    void Install();
    void OnLoad();
    void Tick();
}
