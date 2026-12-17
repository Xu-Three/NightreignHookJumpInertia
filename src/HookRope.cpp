#include "HookRope.h"
#include "HookPose.h"
#include <fstream>

namespace HookRope
{
    using namespace HookPose;
    namespace
    {
        struct Frame
        {
            Point head;
            std::array<float, 4> q;
            Curve offset;
        };
        static_assert(sizeof(Frame) == 202 * sizeof(float));
        std::array<Frame, 29> motion{};
        bool ready = false;

        float Clamp(float t) { return std::clamp(t, 0.0f, 1.0f); }
        float Ease(float t) { t = Clamp(t); return t * t * (3.0f - 2.0f * t); }
        Point Mix(Point a, Point b, float t) { return a + (b - a) * t; }

        // 三次均匀 B 样条。近手段允许沿弦折返，不能按与腕部距离排序。
        struct Sample
        {
            int begin, end, k;
            float t;
            Sample(int a, int b, float u) : begin(a), end(b)
            {
                const float f = a + Clamp(u) * (b - a);
                k = static_cast<int>(f);
                t = f - k;
            }
            const Frame& At(int i) const { return motion[std::clamp(k + i, begin, end)]; }
            Point Read(int j) const
            {
                auto get = [&](int i) { return j < 0 ? At(i).head : At(i).offset[j]; };
                const float a = 1.0f - t;
                return (get(-1) * (a*a*a) + get(0) * (4.0f - 6.0f*t*t + 3.0f*t*t*t) +
                        get(1) * (4.0f - 6.0f*a*a + 3.0f*a*a*a) + get(2) * (t*t*t)) / 6.0f;
            }
            Matrix Rotation() const
            {
                // 先在相邻姿态间消除四元数正负号跳变，再做球面插值。
                auto filtered = [&](int i) {
                    auto mid = Slerp(FromQuat(At(i-1).q), FromQuat(At(i+1).q), 0.5f);
                    return Slerp(FromQuat(At(i).q), mid, 0.20f);
                };
                return Slerp(filtered(0), filtered(1), Ease(t));
            }
        };

        void Flight(const Input& in, State& s, Output& out)
        {
            const float f = Clamp(in.tau / (std::max)(in.travel, 0.001f));
            const float age = (std::max)(0.0f, in.tau - in.travel);
            const float turn = Ease(in.tau / std::clamp(in.travel, 0.001f, 0.05f));
            out.head = in.anchor + s.initialOffset * (1.0f - Ease(f));
            if (in.tau >= in.travel && s.valid && s.lastTime >= in.travel) {
                out.rotation = s.last;  // 入射方向锁定，随拖拽只移动拴绳端
            } else {
                const auto aim = TurnTo(s.launch, in.tangent);
                out.rotation = Slerp(s.launch, aim, turn);
            }
            const auto chord = out.head - in.mouth;
            if (chord.Length() > 0.01f) {
                s.transport = TurnTo(s.transport, chord);
            }
            const float strength = (std::min)(in.scale, chord.Length() / 430.0f);
            const float wave = ready ? strength * Ease(f / 0.27f) * (1.0f - 0.82f * Ease((f - 0.55f) / 0.45f)) *
                (1.0f - Ease(age / 0.050f)) : 0.0f;
            const float snap = in.contact && age > 0 ? 3.4f * strength * std::sin(Clamp(age / 0.09f) * 6.2831853f) *
                (1.0f - Ease(age / 0.09f)) : 0.0f;
            const Sample sample(0, 18, f);
            for (int i = 1; i < samples - 1; ++i) {
                const float u = i / 64.0f;
                auto offset = wave > 0 ? sample.Read(i) * wave : Point{};
                offset.z += snap * (4.0f * u * (1.0f-u));
                out.points[i] = in.mouth + chord * u + s.transport * offset;
            }
        }

        // 两端用相同时间加减速，中段匀速，避免一个物理步跨过大半段回程。
        float ReturnTravel(float phase)
        {
            constexpr float ramp = 0.14f;
            const float t = Clamp(phase / 0.78f);
            const float d = (std::min)(t, 1.0f - t);
            const float arc = d < ramp ? d * d / (2.0f * ramp) : d - 0.5f * ramp;
            const float progress = arc / (1.0f - ramp);
            return t < 0.5f ? progress : 1.0f - progress;
        }

        void Retract(const Input& in, State& s, Output& out)
        {
            if (!s.released) {
                s.released = true;
                s.lockPos = s.valid ? s.previous : in.anchor;
                s.lockRotation = s.valid ? s.last : in.launcher;
                s.reach = (s.lockPos - in.mouth).Length();
            }
            const float phase = Clamp((in.tau - in.release) / (std::max)(0.001f, in.span));
            // 先快速接近，再让钩头带绳回卷。短距离限制回卷半径，避免反向甩出。
            const float join = std::clamp(1.0f - 0.150f / (std::max)(in.span, 0.001f), 0.25f, 0.55f);
            const float quick = Ease(phase / (join + 0.085f));
            // 远处先沿发射器轴线收回，临近手臂再接入卷绳姿态。短绳、跳跃仍走原曲线。
            const float line = in.recall ? Ease((s.reach / in.scale - 300.0f) / 380.0f) : 0.0f;
            const float blend = quick + line * (ReturnTravel(phase) - quick);
            const float coil = 1.0f - line * (1.0f - Ease((phase - 0.57f) / 0.23f));
            const float u = Clamp((phase - join) / (1.0f - join));
            const float gain = ready ? (std::min)(1.0f, s.reach / (360.0f * in.scale)) : 0.0f;
            const Sample dock(19, 28, u);
            const float settle = 1.0f - Ease((u - 0.60f) / 0.40f);
            const float follow = gain * settle * coil;
            const auto local = in.launcher * (dock.Read(-1) * in.scale);
            const auto nearHead = Mix(in.rest, in.mouth + local, follow);
            const float time = (std::max)(0.0f, in.tau - in.release);
            const auto carry = s.velocity * (time * (1.0f - blend) * (1.0f - blend));
            out.head = Mix(s.lockPos, nearHead, blend) + carry;
            const auto dockRot = ready ? Slerp(in.launcher, in.launcher * dock.Rotation(), follow) : in.launcher;
            out.rotation = Slerp(s.lockRotation, dockRot, blend * coil);
            for (int i = 1; i < samples - 1; ++i) {
                const float weight = in.scale * blend * gain * coil * (1.0f - Ease((u - 0.76f) / 0.24f));
                out.points[i] = Mix(in.mouth, out.head, i / 64.0f) + in.launcher * (dock.Read(i) * weight);
            }
        }
    }

    bool Load(const char* path)
    {
        ready = false;
        std::ifstream file(path, std::ios::binary);
        std::array<std::uint32_t, 4> header{};
        std::array<Frame, 29> tmp{};
        if (!file.read(reinterpret_cast<char*>(header.data()), sizeof(header)) ||
            header[0] != 0x3152574E || header[1] != 29 || header[2] != samples ||
            !file.read(reinterpret_cast<char*>(tmp.data()), sizeof(tmp)) || file.peek() != EOF) {
            return false;
        }
        std::uint32_t hash = 2166136261u;
        const auto* data = reinterpret_cast<const unsigned char*>(tmp.data());
        for (std::size_t i = 0; i < sizeof(tmp); ++i) {
            hash = (hash ^ data[i]) * 16777619u;
        }
        if (hash != header[3]) return false;
        auto valid = [](Point p) { return p.SqrLength() < 4000.0f * 4000.0f; };
        for (const auto& f : tmp) {
            float norm = 0;
            for (float v : f.q) norm += v*v;
            if (!(norm > 0.999f && norm < 1.001f) || !valid(f.head)) return false;
            for (auto p : f.offset) if (!valid(p)) return false;
        }
        motion = tmp;
        ready = true;
        return true;
    }

    void Evaluate(const Input& in, State& s, Output& out)
    {
        if (!s.valid) {
            s.launch = s.transport = in.launcher;
            s.initialOffset = in.rest - in.origin;
            // 收到迟到的轨迹时不要把飞行中的钩头硬拉回腕部。
            if (in.tau > 0.012f || s.initialOffset.Length() > 24.0f) s.initialOffset = Point{};
        }
        if (in.tau < in.release) {
            Flight(in, s, out);
            const float dt = in.tau - s.lastTime;
            if (s.valid && dt > 0.0001f && s.lastTime >= in.travel) {
                const auto v = (out.head - s.previous) / dt;
                const float limit = (std::min)(1100.0f, (out.head - in.mouth).Length() * 3.0f);
                s.velocity = v * (std::min)(1.0f, limit / (std::max)(0.001f, v.Length()));
            }
        } else {
            Retract(in, s, out);
        }
        s.valid = true;
        s.last = out.rotation;
        s.previous = out.head;
        s.lastTime = in.tau;
        out.points.front() = in.mouth;
        out.points.back() = out.head;
        out.deflection = ready ? HookInertia::Apply(in, s.dynamics, out) : 0.0f;
        out.arc = 0;
        for (int i = 1; i < samples; ++i) out.arc += (out.points[i]-out.points[i-1]).Length();
    }

    // 全程使用同一条中心线，按弧长选点。每节以实际弦长定标，内侧相邻开口轻微搭接。
    void Arrange(const Output& out, bool hasShort, float scale, Layout& layout)
    {
        layout.used = 0;
        if (out.arc < 1.0f || !std::isfinite(out.arc)) return;
        layout.usesShortSegments = hasShort && out.arc <= 520.0f * scale;
        const float unit = layout.usesShortSegments ? 8.0f : 32.0f;
        const int capacity = layout.usesShortSegments ? shortCount : longCount;
        const int count = std::clamp(static_cast<int>(std::round(out.arc / (unit * scale))), 1, capacity);
        float before = 0;
        int cursor = 1;
        auto a = out.points.front();
        Matrix frame = out.rotation;
        for (int i = 1; i <= count; ++i) {
            const float distance = i * out.arc / count;
            float edge = (out.points[cursor] - out.points[cursor-1]).Length();
            while (cursor < samples - 1 && before + edge < distance) {
                before += edge;
                ++cursor;
                edge = (out.points[cursor] - out.points[cursor-1]).Length();
            }
            const auto b = i == count ? out.head : Mix(out.points[cursor-1], out.points[cursor],
                Clamp((distance-before) / (std::max)(edge, 0.00001f)));
            const auto delta = b - a;
            const float len = delta.Length();
            if (len < 0.0001f) continue;
            const auto dir = delta / len;
            frame = TurnTo(frame, dir);
            auto& w = layout.pieces[layout.used++];
            const float overlap = (std::min)(0.20f * scale, len * 0.03f);
            const float left = i == 1 ? 0.0f : overlap;
            const float right = i == count ? 0.0f : overlap;
            w.translate = a + dir * ((len + right - left) * 0.5f);
            w.rotate = frame;
            w.scale = (len + left + right) / unit;
            a = b;
        }
    }
}
