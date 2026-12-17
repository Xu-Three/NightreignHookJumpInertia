#pragma once
#include "HookAim.h"

// 用本发实际写入的爪头发送两段 Precision 事件。动作事件、物理回执均只更新状态，主循环负责施放和移动。
namespace HookContact
{
    void Install();
    void Reset();
    void Begin(std::uint32_t serial);
    bool AlignLaunch(std::uint32_t serial, float elapsed, float& launch);
    void Event(std::string_view tag);
    struct ReturnHit
    {
        RE::ActorHandle actor;
        RE::NiPoint3 position;
    };
    void Expect(std::uint32_t serial, RE::FormID target, bool allowReturn = false);
    bool Reserve(std::uint32_t serial, RE::FormID target);  // 已经拉过或被格挡的对象，本发不再拉
    std::vector<ReturnHit> TakeReturns(std::uint32_t serial);
    bool Active(std::uint32_t serial);
    bool Interrupted(std::uint32_t serial);
    bool Confirmed(std::uint32_t serial);
    bool OutboundFinished(std::uint32_t serial);
    void Pose(const HookAim::Shot& shot, float travel, float elapsed, float finish, RE::NiAVObject* head, bool multiple);
    void Commit();
    void PrepareNext(std::uint32_t serial);  // 主线程，下一发起手发停止事件之前
    void CloseSweep();  // 仅主线程，在清掉本发记录之前调用
}
