#pragma once

namespace HookControls
{
    void Install(RE::TESDataHandler* data);
    void Ground(std::uint32_t serial, bool locked, bool enemy);
    void ClearWindow();
    void Event(std::string_view tag);
    void Tick();
    void Listen();
    void Reset();
}
