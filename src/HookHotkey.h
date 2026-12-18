#pragma once

namespace HookHotkey
{
    void Load(RE::TESDataHandler* data);
    void PrepareModels();
    bool Ready(RE::PlayerCharacter* player);
    bool Button(RE::PlayerCharacter* player, RE::ButtonEvent* key, int code, std::string_view action, bool cancel);
    void Interrupt();
    void Tick();
    void Reset();
}
