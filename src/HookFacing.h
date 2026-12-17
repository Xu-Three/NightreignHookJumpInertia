#pragma once

// TDM 偏航控制和目标解析共用同一次施放。连发更新归属，保留第一次申请时的超时保护。
namespace HookFacing
{
    void OnPostLoad();
    void Acquire(std::uint32_t serial);
    void OnGraphEvent(std::string_view tag);
    void YieldToPile();
    void YieldToAttack();
    void OnGameLoaded();
    void Update();
    void FaceYaw(float yaw);
}
