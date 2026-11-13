#pragma once

// 设置：Data\SKSE\Plugins\NightreignHookJumpInertia.ini（缺省值见 Settings.cpp）
namespace Settings
{
    inline bool        enabled = true;
    inline std::string plugin = "NightreignWylderSkills.esp";
    inline RE::FormID  airMarkID = 0xB3A;   // 追踪者技艺：钩爪跳空中标记 MGEF（起跳段施放、落地段移除）
    inline float       holdTime = 0.25f;    // 出招后完整保持惯性的时间（秒）
    inline float       carryTime = 0.9f;    // 出招后多久完全交给攻击动作自身位移（秒，> holdTime）
    inline float       minSpeed = 300.0f;   // 出招瞬间水平速度低于此值（单位/s）不处理
    inline bool        clampRise = true;    // 保持期间竖直速度不超过出招瞬间的上升速度（防其他插件把人抛高）
    inline bool        debugLog = true;     // 每次出招记录 0.1 / 0.3 / 0.6 s 的水平速度
    inline std::vector<std::string> endEvents{ "JumpLand", "JumpLandDirectional", "attackStop" };

    void Load();
}
