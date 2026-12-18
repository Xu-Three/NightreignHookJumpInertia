#pragma once

namespace HookHotkey
{
    void Load(RE::TESDataHandler* data, bool bfco);
    bool BindStart(std::uint32_t serial);
    void Start(std::uint32_t serial);
    void PrepareModels();
    bool Ready(RE::PlayerCharacter* player);
    bool Button(RE::PlayerCharacter* player, RE::ButtonEvent* key, int code, std::string_view action, bool cancel);
    void Interrupt();
    void Branched(std::uint32_t serial);
    void Tick();
    void Reset();
}
