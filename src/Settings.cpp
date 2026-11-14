#include "Settings.h"

namespace Settings
{
    namespace
    {
        constexpr auto kPath = "Data\\SKSE\\Plugins\\NightreignHookJumpInertia.ini";

        std::string Str(const char* a_key, const std::string& a_def)
        {
            char buf[512]{};
            GetPrivateProfileStringA("General", a_key, a_def.c_str(), buf, sizeof(buf), kPath);
            return buf;
        }

        float Float(const char* a_key, float a_def)
        {
            const auto s = Str(a_key, "");
            if (s.empty()) {
                return a_def;
            }
            try {
                return std::stof(s);
            } catch (...) {
                return a_def;
            }
        }

        bool Bool(const char* a_key, bool a_def)
        {
            const auto s = Str(a_key, a_def ? "1" : "0");
            return !(s == "0" || s == "false" || s == "False");
        }
    }

    void Load()
    {
        enabled = Bool("bEnabled", enabled);
        plugin = Str("sPlugin", plugin);
        const auto id = Str("sAirMarkFormID", "");
        if (!id.empty()) {
            try {
                airMarkID = static_cast<RE::FormID>(std::stoul(id, nullptr, 16));
            } catch (...) {
            }
        }
        holdTime = Float("fHoldTime", holdTime);
        carryTime = Float("fCarryTime", carryTime);
        if (carryTime <= holdTime) {
            carryTime = holdTime + 0.05f;
        }
        minSpeed = Float("fMinSpeed", minSpeed);
        clampRise = Bool("bClampRise", clampRise);
        debugLog = Bool("bDebugLog", debugLog);
        pileBlast = Bool("bPileBlast", pileBlast);
        blastEvent = Str("sBlastEvent", blastEvent);
        blastPayload = Str("sBlastPayload", blastPayload);
        blastLead = Float("fBlastLead", blastLead);
        blastRiseHeight = Float("fBlastRiseHeight", blastRiseHeight);
        blastRiseTime = (std::max)(Float("fBlastRiseTime", blastRiseTime), 0.05f);
        blastZHold = Float("fBlastZHold", blastZHold);
        gravity = Float("fGravity", gravity);
        blastBackPeak = Float("fBlastBackPeak", blastBackPeak);
        blastBackRamp = (std::max)(Float("fBlastBackRamp", blastBackRamp), 0.02f);
        blastBackDecay = (std::max)(Float("fBlastBackDecay", blastBackDecay), 0.05f);
        blastBackKeep = Float("fBlastBackKeep", blastBackKeep);
        blastMaxTime = Float("fBlastMaxTime", blastMaxTime);
        logger::info("空中打桩爆炸：启用 {}，上升 {:.0f} / {:.2f} s，后撤峰值 {:.0f}（{:.2f} s 升、衰减 {:.2f} s）", pileBlast, blastRiseHeight,
            blastRiseTime, blastBackPeak, blastBackRamp, blastBackDecay);
        const auto ends = Str("sEndEvents", "");
        if (!ends.empty()) {
            endEvents.clear();
            std::string cur;
            for (char c : ends + ",") {
                if (c == ',') {
                    if (!cur.empty()) {
                        endEvents.push_back(cur);
                    }
                    cur.clear();
                } else if (c != ' ') {
                    cur += c;
                }
            }
        }
        logger::info("设置：启用 {}，插件 {} 标记 {:X}，保持 {:.2f} s，交接完成 {:.2f} s，最低速度 {:.0f}，限制上升 {}，结束事件 {} 个",
            enabled, plugin, airMarkID, holdTime, carryTime, minSpeed, clampRise, endEvents.size());
    }
}
