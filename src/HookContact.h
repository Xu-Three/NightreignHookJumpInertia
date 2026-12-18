#pragma once
#include "HookAim.h"

// 用本发实际写入的爪头发送两段 Precision 事件。动作事件、物理回执均只更新状态，主循环负责施放和移动。
namespace HookContact
{
    void Install();
    void Reset();
    void Begin(std::uint32_t serial);
    bool AlignLaunch(std::uint32_t serial, float elapsed, float& launch, bool ready = true);
    void Event(std::string_view tag);
    void Expect(std::uint32_t serial, RE::FormID target);
    bool Active(std::uint32_t serial);
    bool Interrupted(std::uint32_t serial);
    bool Confirmed(std::uint32_t serial, bool pullTarget = false);
    bool OutboundFinished(std::uint32_t serial);
    void Pose(const HookAim::Shot& shot, float travel, float elapsed, float finish, RE::NiAVObject* head, bool multiple);
    void Commit();
    void PrepareNext(std::uint32_t serial);  // 主线程，下一发起手发停止事件之前
    void CloseSweep();  // 仅主线程，在清掉本发记录之前调用
}
