#pragma once

#include "HookAim.h"

namespace HookAim
{
    // 调用者持有施放锁。序号只在进程启动时初始化，0 永远表示没有施放。
    // 即使读档时旧的主线程任务还在排队，也不能拿到新角色的首发。
    class Cast
    {
    public:
        std::uint32_t Begin(Clock::time_point now, float launch, float release, float back)
        {
            Reset();
            if (++sequence == 0) ++sequence;
            shot.serial = sequence;
            shot.cast = now;
            shot.launch = launch;
            shot.release = release;
            shot.back = back;
            return sequence;
        }

        void Reset()
        {
            shot = {};
            yielded = false;
            resolving = requireClip = false;
        }

        bool Current(std::uint32_t id) const { return id && !yielded && shot.serial == id; }
        bool Pending(std::uint32_t id) const { return Current(id) && !shot.fired; }

        // 地面松键与异步施放通知共用入口。先到者取得这一次起手，再入和晚到任务都不重复停招。
        bool TakeResolution(std::uint32_t id)
        {
            if (!Pending(id) || resolving) return false;
            resolving = true;
            return true;
        }

        // 原生请求返回成功并不表示剪辑已开播。到期仍无事件，禁止凭估算时间发布爪头。
        bool ExpireUnplayed()
        {
            if (!requireClip || !Pending(shot.serial) || shot.started) return false;
            yielded = true;
            return true;
        }

        bool requireClip{};
        Shot shot;
        bool yielded{};

    private:
        std::uint32_t sequence{};
        bool resolving{};
    };
}
