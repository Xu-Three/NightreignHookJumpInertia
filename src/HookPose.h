#pragma once
namespace HookPose
{
    inline RE::NiPoint3 Normalize(const RE::NiPoint3& a_v)
    {
        const float n = a_v.Length();
        return n > 1e-6f ? a_v / n : RE::NiPoint3(0.0f, 1.0f, 0.0f);
    }

    inline RE::NiPoint3 Col(const RE::NiMatrix3& a_m, int a_j) { return { a_m.entry[0][a_j], a_m.entry[1][a_j], a_m.entry[2][a_j] }; }

    inline RE::NiMatrix3 FromCols(const RE::NiPoint3& a_x, const RE::NiPoint3& a_y, const RE::NiPoint3& a_z)
    {
        RE::NiMatrix3 m;
        for (int i = 0; i < 3; ++i) {
            m.entry[i][0] = a_x[i];
            m.entry[i][1] = a_y[i];
            m.entry[i][2] = a_z[i];
        }
        return m;
    }

    inline RE::NiMatrix3 Transpose(const RE::NiMatrix3& a_m)
    {
        RE::NiMatrix3 t;
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                t.entry[i][j] = a_m.entry[j][i];
            }
        }
        return t;
    }

    // 四元数（w, x, y, z）：矩阵互转、最小转角、球面插值
    inline std::array<float, 4> ToQuat(const RE::NiMatrix3& a_m)
    {
        const auto& e = a_m.entry;
        std::array<float, 4> q{};
        const float tr = e[0][0] + e[1][1] + e[2][2];
        if (tr > 0.0f) {
            const float s = std::sqrt(tr + 1.0f) * 2.0f;
            q = { 0.25f * s, (e[2][1] - e[1][2]) / s, (e[0][2] - e[2][0]) / s, (e[1][0] - e[0][1]) / s };
        } else if (e[0][0] > e[1][1] && e[0][0] > e[2][2]) {
            const float s = std::sqrt(1.0f + e[0][0] - e[1][1] - e[2][2]) * 2.0f;
            q = { (e[2][1] - e[1][2]) / s, 0.25f * s, (e[0][1] + e[1][0]) / s, (e[0][2] + e[2][0]) / s };
        } else if (e[1][1] > e[2][2]) {
            const float s = std::sqrt(1.0f + e[1][1] - e[0][0] - e[2][2]) * 2.0f;
            q = { (e[0][2] - e[2][0]) / s, (e[0][1] + e[1][0]) / s, 0.25f * s, (e[1][2] + e[2][1]) / s };
        } else {
            const float s = std::sqrt(1.0f + e[2][2] - e[0][0] - e[1][1]) * 2.0f;
            q = { (e[1][0] - e[0][1]) / s, (e[0][2] + e[2][0]) / s, (e[1][2] + e[2][1]) / s, 0.25f * s };
        }
        return q;
    }

    inline RE::NiMatrix3 FromQuat(const std::array<float, 4>& a_q)
    {
        const float w = a_q[0], x = a_q[1], y = a_q[2], z = a_q[3];
        RE::NiMatrix3 m;
        m.entry[0][0] = 1 - 2 * (y * y + z * z);
        m.entry[0][1] = 2 * (x * y - z * w);
        m.entry[0][2] = 2 * (x * z + y * w);
        m.entry[1][0] = 2 * (x * y + z * w);
        m.entry[1][1] = 1 - 2 * (x * x + z * z);
        m.entry[1][2] = 2 * (y * z - x * w);
        m.entry[2][0] = 2 * (x * z - y * w);
        m.entry[2][1] = 2 * (y * z + x * w);
        m.entry[2][2] = 1 - 2 * (x * x + y * y);
        return m;
    }

    inline RE::NiMatrix3 Slerp(const RE::NiMatrix3& a_a, const RE::NiMatrix3& a_b, float a_u)
    {
        auto qa = ToQuat(a_a), qb = ToQuat(a_b);
        float d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
        if (d < 0.0f) {
            for (auto& v : qb) {
                v = -v;
            }
            d = -d;
        }
        std::array<float, 4> q{};
        if (d > 0.9995f) {
            for (int i = 0; i < 4; ++i) {
                q[i] = qa[i] + (qb[i] - qa[i]) * a_u;
            }
        } else {
            const float th = std::acos(d), s = std::sin(th);
            const float wa = std::sin((1 - a_u) * th) / s, wb = std::sin(a_u * th) / s;
            for (int i = 0; i < 4; ++i) {
                q[i] = qa[i] * wa + qb[i] * wb;
            }
        }
        const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (auto& v : q) {
            v /= n;
        }
        return FromQuat(q);
    }

    // 把 a_rot 的 +Y 最小转角转到 a_dir（保留滚转）
    inline RE::NiMatrix3 TurnTo(const RE::NiMatrix3& a_rot, const RE::NiPoint3& a_dir)
    {
        const auto a = Normalize(Col(a_rot, 1)), b = Normalize(a_dir);
        const auto c = a.Cross(b);
        const float d = a.Dot(b);
        if (d < -0.9999f) {
            auto x = Normalize(b.Cross(Col(a_rot, 2)));
            return FromCols(x, b, x.Cross(b));
        }
        std::array<float, 4> q{ 1.0f + d, c.x, c.y, c.z };
        const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (auto& v : q) {
            v /= n;
        }
        return FromQuat(q) * a_rot;
    }

}
