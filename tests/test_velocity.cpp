// 模拟单个控制器，固定每个物理步的时间。测试不加载游戏或插件。
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <vector>
#include <xmmintrin.h>
#include "geometry_stub.h"

using namespace std::chrono_literals;

struct TestClock
{
    using time_point = std::chrono::steady_clock::time_point;
    using duration = std::chrono::steady_clock::duration;
    static inline time_point time{};
    static time_point now() { return time; }
};

namespace logger
{
    template<class... Args> void info(Args&&...) {}
}

namespace RE
{
    using FormID = std::uint32_t;
    enum class hkpCharacterStateType { kOnGround, kInAir };
    struct EffectSetting {};
    struct MagicTarget
    {
        bool HasMagicEffect(EffectSetting*) { return true; }
    };
    struct hkVector4 { __m128 quad; };
    struct bhkCharacterController
    {
        struct { hkpCharacterStateType currentState{ hkpCharacterStateType::kInAir }; } context;
        hkVector4 outVelocity{};
        void GetLinearVelocityImpl(hkVector4& out) { out = outVelocity; }
    };
    struct PlayerCharacter
    {
        bhkCharacterController cc;
        MagicTarget effects;
        bool ready{};
        auto* GetCharController() { return &cc; }
        auto* AsMagicTarget() { return ready ? &effects : nullptr; }
        float GetAngleZ() { return 0.f; }
    };
}

#include "Settings.h"
#include "velocity_impl.inl"

int main()
{
    RE::PlayerCharacter player;
    auto* cc = player.GetCharController();
    auto& v = cc->outVelocity.quad;
    RE::EffectSetting mark;
    Carry::g_airMark = &mark;
    Carry::Begin(nullptr);
    Carry::Begin(&player);
    assert(!Carry::g_state.active);
    player.ready = true;
    Settings::holdTime = .25f;
    Settings::carryTime = .75f;
    v = _mm_setr_ps(6, 8, 3, 1);
    Carry::Begin(&player);
    assert(Carry::g_state.active);
    TestClock::time += 100ms;
    v = _mm_setr_ps(0, 0, 9, 1);
    Carry::Apply(cc);
    assert(v.m128_f32[0] == 6 && v.m128_f32[1] == 8 && v.m128_f32[2] == 3);
    TestClock::time += 400ms;
    v = _mm_setr_ps(2, 4, -2, 1);
    Carry::Apply(cc);
    assert(v.m128_f32[0] == 4 && v.m128_f32[1] == 6 && v.m128_f32[2] == -2);
    TestClock::time += 251ms;
    Carry::Apply(cc);
    assert(!Carry::g_state.active && v.m128_f32[0] == 4);
    Carry::Begin(&player);
    assert(Carry::g_state.active);
    Carry::End("取消");
    v = _mm_setr_ps(0, 0, -2, 1);
    Carry::Apply(cc);
    assert(v.m128_f32[0] == 0 && v.m128_f32[1] == 0 && v.m128_f32[2] == -2);

    Settings::blastMaxTime = 1.5f;
    Settings::blastRiseTime = .5f;
    Settings::blastRiseHeight = 70;
    Settings::blastBackRamp = .1f;
    Settings::blastBackPeak = 350;
    Blast::Begin(nullptr, 1, 0);
    assert(!Blast::Active());
    Blast::Begin(&player, 2, 0);
    assert(Blast::Apply(cc) && v.m128_f32[1] == 0);
    assert(std::abs(v.m128_f32[2] * 69.99125f - 280.f) < .001f);
    TestClock::time += 100ms;
    assert(Blast::Apply(cc));
    assert(std::abs(v.m128_f32[1] * 69.99125f + 350.f) < .001f);
    TestClock::time += 300ms;
    assert(!Blast::Apply(cc) && !Blast::Active());
    Blast::Begin(&player, 3, 0);
    TestClock::time += 1600ms;
    assert(!Blast::Apply(cc) && !Blast::Active());
    Blast::Begin(&player, 4, 0);
    Blast::End("读档");
    assert(!Blast::Apply(cc) && !Blast::Active());
    std::puts("velocity: carry, blend, cancel, impulse, timeout and reload OK");
}
