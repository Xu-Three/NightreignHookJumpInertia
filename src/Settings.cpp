#include "Settings.h"

namespace Settings
{
    namespace
    {
        constexpr auto kPath = "Data\\SKSE\\Plugins\\NightreignWylderSkills.ini";

        std::string Str(const char* a_section, const char* a_key, const std::string& a_def)
        {
            char buf[512]{};
            GetPrivateProfileStringA(a_section, a_key, a_def.c_str(), buf, sizeof(buf), kPath);
            return buf;
        }

        float Float(const char* a_section, const char* a_key, float a_def)
        {
            const auto s = Str(a_section, a_key, "");
            if (s.empty()) {
                return a_def;
            }
            try {
                return std::stof(s);
            } catch (...) {
                return a_def;
            }
        }

        bool Bool(const char* a_section, const char* a_key, bool a_def)
        {
            const auto s = Str(a_section, a_key, a_def ? "1" : "0");
            return !(s == "0" || s == "false" || s == "False");
        }

        RE::FormID Hex(const char* a_section, const char* a_key, RE::FormID a_def)
        {
            const auto s = Str(a_section, a_key, "");
            if (s.empty()) {
                return a_def;
            }
            try {
                return static_cast<RE::FormID>(std::stoul(s, nullptr, 16));
            } catch (...) {
                return a_def;
            }
        }

        void LoadInertia()
        {
            constexpr auto S = "Inertia";
            enabled = Bool(S, "bEnabled", enabled);
            airMarkID = Hex(S, "sAirMarkFormID", airMarkID);
            holdTime = Float(S, "fHoldTime", holdTime);
            carryTime = Float(S, "fCarryTime", carryTime);
            if (carryTime <= holdTime) {
                carryTime = holdTime + 0.05f;
            }
            minSpeed = Float(S, "fMinSpeed", minSpeed);
            clampRise = Bool(S, "bClampRise", clampRise);
            debugLog = Bool(S, "bDebugLog", debugLog);
            pileBlast = Bool(S, "bPileBlast", pileBlast);
            blastEvent = Str(S, "sBlastEvent", blastEvent);
            blastPayload = Str(S, "sBlastPayload", blastPayload);
            blastLead = Float(S, "fBlastLead", blastLead);
            blastRiseHeight = Float(S, "fBlastRiseHeight", blastRiseHeight);
            blastRiseTime = (std::max)(Float(S, "fBlastRiseTime", blastRiseTime), 0.05f);
            blastZHold = Float(S, "fBlastZHold", blastZHold);
            gravity = Float(S, "fGravity", gravity);
            blastBackPeak = Float(S, "fBlastBackPeak", blastBackPeak);
            blastBackRamp = (std::max)(Float(S, "fBlastBackRamp", blastBackRamp), 0.02f);
            blastBackDecay = (std::max)(Float(S, "fBlastBackDecay", blastBackDecay), 0.05f);
            blastBackKeep = Float(S, "fBlastBackKeep", blastBackKeep);
            blastMaxTime = Float(S, "fBlastMaxTime", blastMaxTime);
            const auto ends = Str(S, "sEndEvents", "");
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
            logger::info("[惯性] 启用 {}，空中标记 {:X}，保持 {:.2f} s，交接 {:.2f} s，最低速度 {:.0f}，空中打桩爆炸 {}", enabled, airMarkID,
                holdTime, carryTime, minSpeed, pileBlast);
        }

        void LoadHook()
        {
            constexpr auto S = "Hook";
            hookAim = Bool(S, "bAim", hookAim);
            hookRope = Bool(S, "bRope", hookRope);
            markerID = Hex(S, "sMarkerFormID", markerID);
            aimGlobalID = Hex(S, "sAimGlobalFormID", aimGlobalID);
            originRight = Float(S, "fOriginRight", originRight);
            originAhead = Float(S, "fOriginAhead", originAhead);
            originUp = Float(S, "fOriginUp", originUp);
            anchorRight = Float(S, "fAnchorRight", anchorRight);
            anchorAhead = Float(S, "fAnchorAhead", anchorAhead);
            anchorUp = Float(S, "fAnchorUp", anchorUp);
            rayOvershoot = (std::max)(Float(S, "fRayOvershoot", rayOvershoot), 1.0f);
            minHitDistance = Float(S, "fMinHitDistance", minHitDistance);
            activeTime = Float(S, "fActiveTime", activeTime);
            headBlendRadius = Float(S, "fHeadBlendRadius", headBlendRadius);
            hookLog = Bool(S, "bLog", hookLog);
            logger::info("[钩爪] 判定 {}，钩索 {}，标记 {:X}，全局 {:X}，钩点 前 {:.0f} 右 {:.0f} 高 {:.0f}，超出 ×{:.2f}", hookAim, hookRope,
                markerID, aimGlobalID, anchorAhead, anchorRight, anchorUp, rayOvershoot);
        }
    }

    void Load()
    {
        plugin = Str("General", "sPlugin", plugin);
        LoadInertia();
        LoadHook();
    }
}
