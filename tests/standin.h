#pragma once
// 仅用于离线测试。只替代引擎边界，路径、选点、位移、序号和配置使用插件原代码。
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace RE
{
    using FormID = std::uint32_t;
    struct bhkCharacterController;

    struct NiPoint3
    {
        float x{}, y{}, z{};
        NiPoint3 operator+(NiPoint3 b) const { return { x + b.x, y + b.y, z + b.z }; }
        NiPoint3 operator-(NiPoint3 b) const { return { x - b.x, y - b.y, z - b.z }; }
        NiPoint3 operator*(float k) const { return { x * k, y * k, z * k }; }
        NiPoint3 operator/(float k) const { return { x / k, y / k, z / k }; }
        float Dot(NiPoint3 b) const { return x * b.x + y * b.y + z * b.z; }
        float Length() const { return std::sqrt(Dot(*this)); }
    };

    struct PlayerCharacter
    {
        NiPoint3 GetPosition() const { return {}; }
        float GetAngleZ() const { return 0.f; }
    };
}

namespace logger
{
    template <class... Args>
    void info(Args&&...) {}
}

inline std::map<std::string, std::string> ini;

inline void GetPrivateProfileStringA(const char* section, const char* key, const char* fallback,
    char* out, std::size_t size, const char*)
{
    const auto it = ini.find(std::string(section) + "." + key);
    const std::string value = it == ini.end() ? fallback : it->second;
    const auto n = std::min(value.size(), size - 1);
    std::copy_n(value.begin(), n, out);
    out[n] = '\0';
}
