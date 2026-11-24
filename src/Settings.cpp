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
            hookPuppet = Bool(S, "bPuppet", hookPuppet);
            markerID = Hex(S, "sMarkerFormID", markerID);
            aimGlobalID = Hex(S, "sAimGlobalFormID", aimGlobalID);
            tierGlobalID = Hex(S, "sTierGlobalFormID", tierGlobalID);
            mouthRight = Float(S, "fMouthRight", mouthRight);
            mouthAhead = Float(S, "fMouthAhead", mouthAhead);
            mouthUp = Float(S, "fMouthUp", mouthUp);
            aimRange = Float(S, "fAimRange", aimRange);
            speed = (std::max)(Float(S, "fSpeed", speed), 500.0f);
            range = Float(S, "fRange", range);
            dropGravity = Float(S, "fDropGravity", dropGravity);
            dropKeep = Float(S, "fDropKeep", dropKeep);
            dropDecay = (std::max)(Float(S, "fDropDecay", dropDecay), 0.01f);
            maxDropDepth = Float(S, "fMaxDropDepth", maxDropDepth);
            maxDropTime = Float(S, "fMaxDropTime", maxDropTime);
            anchorAhead = Float(S, "fAnchorAhead", anchorAhead);
            minPull = Float(S, "fMinPull", minPull);
            fullTravel = Float(S, "fFullTravel", fullTravel);
            const auto t = Str(S, "sTiers", "");
            if (!t.empty()) {
                tiers.clear();
                std::string cur;
                for (char c : t + ",") {
                    if (c == ',') {
                        try {
                            if (!cur.empty()) {
                                tiers.push_back(std::stof(cur));
                            }
                        } catch (...) {
                        }
                        cur.clear();
                    } else if (c != ' ') {
                        cur += c;
                    }
                }
            }
            faceAnchor = Bool(S, "bFaceAnchor", faceAnchor);
            pullLaunch = Float(S, "fPullLaunch", pullLaunch);
            pullRelease = Float(S, "fPullRelease", pullRelease);
            pullBack = Float(S, "fPullBack", pullBack);
            missLaunch = Float(S, "fMissLaunch", missLaunch);
            missRelease = Float(S, "fMissRelease", missRelease);
            missBack = Float(S, "fMissBack", missBack);
            pullStartEvent = Str(S, "sPullStartEvent", pullStartEvent);
            missStartEvent = Str(S, "sMissStartEvent", missStartEvent);
            startFallback = Float(S, "fStartFallback", startFallback);
            hookLog = Bool(S, "bLog", hookLog);
            logger::info("[钩爪] 判定 {}，木偶 {}，速度 {:.0f}，直线 {:.0f}，下落重力 {:.0f}，分档 {} 个，转身 {}", hookAim, hookPuppet, speed,
                range, dropGravity, tiers.size(), faceAnchor);
        }
    }

    void Load()
    {
        plugin = Str("General", "sPlugin", plugin);
        LoadInertia();
        LoadHook();
    }
}
