#pragma once

// 只在中心线上叠加低频横向运动。两个阻尼振型分别响应两端同向移动和反向移动。
// 不改变游戏轨迹、钩头姿态和施放时钟。状态由每一发的 HookRope::State 独立持有。
namespace HookInertia
{
    using Vec = RE::NiPoint3;
    struct Mode
    {
        Vec offset{}, velocity{};
    };
    struct History
    {
        Mode belly{}, twist{};
        Vec mouth{}, tip{};
        float time = 0;
        bool active = false;
    };

    inline float Ramp(float x)
    {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    inline Vec Transverse(const Vec& v, const Vec& axis)
    {
        return v - axis * v.Dot(axis);
    }

    inline Vec Saturate(const Vec& v, float limit)
    {
        return v * (limit / std::sqrt(limit*limit + v.SqrLength()));
    }

    // 区间内端点等速，偏移相对运动中的基准线，速度使用世界空间。
    // 欠阻尼弹簧的解析解避免大帧间隔下显式积分发散。
    inline void Step(Mode& m, const Vec& axis, const Vec& drive, const Vec& gravity,
                     float dt, float omega, float damping)
    {
        const float alpha = omega * damping;
        const float beta = omega * std::sqrt(1.0f - damping*damping);
        const float fade = std::exp(-alpha * dt);
        const float c = std::cos(beta * dt);
        const float h = std::sin(beta * dt) / beta;
        const Vec equilibrium = (gravity - drive * (2.0f * alpha)) / (omega * omega);
        const Vec x = Transverse(m.offset, axis) - equilibrium;
        const Vec v = Transverse(m.velocity, axis) - drive;
        m.offset = equilibrium + (x * (c + alpha*h) + v * h) * fade;
        m.velocity = drive + (v * (c - alpha*h) - x * (omega*omega*h)) * fade;
    }

    template <class Input, class Output>
    float Apply(const Input& in, History& state, Output& out)
    {
        const float scale = in.scale;
        const Vec chord = out.head - in.mouth;
        const float distance = chord.Length();
        const float dt = in.tau - state.time;
        if (!(in.inertia > 0 && in.inertia <= 1.5f && scale > 0 && scale <= 10 &&
              distance > 1.0f * scale && distance < 100000 && std::isfinite(in.tau)) ||
            in.tau >= in.release + in.span) {
            state = {};
            return 0;
        }
        const Vec arm = in.mouth - state.mouth;
        const Vec tip = out.head - state.tip;
        const Vec axis = chord / distance;
        // 迟到、传送、打断后重新出现时只采样本帧，不补算丢失的运动。
        if (!state.active || !(dt >= 0 && dt <= 0.1001f) ||
            arm.Length() > scale * (96.0f + 3500.0f*dt) ||
            (in.tau < in.release && state.time >= in.travel && tip.Length() > scale * (96.0f + 4200.0f*dt))) {
            state = {};
            state.active = true;
            state.mouth = in.mouth;
            state.tip = out.head;
            state.time = in.tau;
            return 0;
        }

        const float phase = (in.tau - in.release) / (std::max)(0.001f, in.span);
        const float taut = in.contact ? Ramp((in.tau - in.travel + 0.020f) / 0.090f) *
            (1.0f - Ramp(phase / 0.32f)) : 0.0f;
        const float settle = 1.0f - Ramp((phase - 0.48f) / 0.39f);
        const float omega = 23.0f + 18.0f * taut;
        if (dt > 0.00001f) {
            const Vec wristSpeed = Saturate(Transverse(arm / dt, axis), 900.0f * scale);
            const Vec headSpeed = Saturate(Transverse(tip / dt, axis), 900.0f * scale);
            const Vec gravity = Transverse(Vec{0, 0, -3000.0f * scale}, axis);
            Step(state.belly, axis, (wristSpeed + headSpeed) * 0.5f, gravity, dt, omega, 0.64f);
            Step(state.twist, axis, (wristSpeed - headSpeed) * 0.5f, Vec{}, dt, omega * 1.72f, 0.72f);
            state.mouth = in.mouth;
            state.tip = out.head;
            state.time = in.tau;
        }
        // 弦很短时避免把原收纳圈拉开。靠近两端用零斜率权重，避免钩头连接处折弯。
        const float lengthGain = Ramp((distance / scale - 22.0f) / 310.0f);
        const float limit = (19.0f - 10.0f * taut) * scale;
        const float gain = in.inertia * settle * lengthGain;
        if (!(gain > 0)) return 0;
        const Vec lag = Saturate(state.belly.offset, limit);
        const Vec bend = Saturate(state.twist.offset, 0.65f * limit);
        float peak2 = 0;
        for (std::size_t i = 1; i+1 < out.points.size(); ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(out.points.size()-1);
            const float shape = 4.0f * u * (1.0f-u);
            const Vec delta = (lag + bend * (2.0f - 4.0f*u)) * (gain * shape * shape);
            out.points[i] = out.points[i] + delta;
            peak2 = (std::max)(peak2, delta.SqrLength());
        }
        return std::sqrt(peak2);
    }
}
