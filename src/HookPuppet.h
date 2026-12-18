#pragma once
// 4.13.0：取出膛点 → 发布轨迹 → 重新收集特效 → HookRope 解算 → 写入并在晚帧重放。
// NWS_PHead 始终是拴绳端；长节 NWS_PRope 和短节 NWS_DockRope 共用一条中心线。
namespace HookPuppet
{
    void Install();
    void Reset();
    bool ReadLaunchPoint(RE::PlayerCharacter* player, std::uint32_t serial, RE::NiPoint3& out, bool requireFlight);
}
