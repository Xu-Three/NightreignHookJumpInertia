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

        // 原生配置允许行末注释。只接受完整的有限数字，避免非法值传播进物理计算。
        std::string Scalar(const char* section, const char* key)
        {
            auto s = Str(section, key, "");
            if (auto p = s.find_first_of(";#"); p != std::string::npos) s.resize(p);
            const auto first = s.find_first_not_of(" \t");
            if (first == std::string::npos) return {};
            return s.substr(first, s.find_last_not_of(" \t") - first + 1);
        }

        float Float(const char* section, const char* key, float fallback)
        {
            const auto s = Scalar(section, key);
            if (s.empty()) return fallback;
            try {
                std::size_t used{};
                const auto value = std::stof(s, &used);
                if (used == s.size() && std::isfinite(value)) return value;
            } catch (const std::exception&) {}
            return fallback;
        }

        int Steps(const char* section, const char* key, int fallback)
        {
            const auto n = Float(section, key, static_cast<float>(fallback));
            return static_cast<int>(std::clamp(n, 1.f, 8.f));
        }

        bool Bool(const char* section, const char* key, bool fallback)
        {
            auto s = Scalar(section, key);
            for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (s == "1" || s == "true" || s == "on" || s == "yes") return true;
            if (s == "0" || s == "false" || s == "off" || s == "no") return false;
            return fallback;
        }

        RE::FormID Hex(const char* section, const char* key, RE::FormID fallback)
        {
            const auto s = Scalar(section, key);
            if (s.empty() || s.front() == '-') return fallback;
            try {
                std::size_t used{};
                const auto value = std::stoul(s, &used, 16);
                if (used == s.size()) return static_cast<RE::FormID>(value);
            } catch (const std::exception&) {}
            return fallback;
        }

        std::vector<std::string> List(const char* a_section, const char* a_key, const std::vector<std::string>& a_def)
        {
            const auto s = Scalar(a_section, a_key);
            if (s.empty()) {
                return a_def;
            }
            std::vector<std::string> out;
            std::string cur;
            for (char c : s + ",") {
                if (c == ',') {
                    if (!cur.empty()) {
                        out.push_back(cur);
                    }
                    cur.clear();
                } else if (c != ' ' && c != '\t') {
                    cur += c;
                }
            }
            return out.empty() ? a_def : out;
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
            endEvents = List(S, "sEndEvents", endEvents);
            logger::info("[惯性] 启用 {}，空中标记 {:X}，保持 {:.2f} s，交接 {:.2f} s，最低速度 {:.0f}，空中打桩爆炸 {}", enabled, airMarkID,
                holdTime, carryTime, minSpeed, pileBlast);
        }

        void LoadHook()
        {
            constexpr auto S = "Hook";
            const float strength = Float(S, "fRopeInertia", 1.0f);
            ropeInertia = std::clamp(strength, 0.0f, 1.5f);
            hookSkin = Bool(S, "bContinuousRope", hookSkin);
            hookPuppet = Bool(S, "bPuppet", hookPuppet);
            markerID = Hex(S, "sMarkerFormID", markerID);
            mouthRight = Float(S, "fMouthRight", mouthRight);
            mouthAhead = Float(S, "fMouthAhead", mouthAhead);
            mouthUp = Float(S, "fMouthUp", mouthUp);
            aimAhead = Float(S, "fAimAhead", aimAhead);
            aimRight = Float(S, "fAimRight", aimRight);
            aimUp = Float(S, "fAimUp", aimUp);
            aimCamera = Bool(S, "bAimCamera", aimCamera);
            aimRange = (std::max)(Float(S, "fAimRange", aimRange), 200.0f);
            terrainHorizontal = std::clamp(Float(S, "fTerrainHorizontal", terrainHorizontal), 200.f, 3000.f);
            terrainVertical = std::clamp(Float(S, "fTerrainVertical", terrainVertical), 200.f, 3000.f);
            terrainDistance = std::clamp(Float(S, "fTerrainDistance", terrainDistance), 200.f, 3000.f);
            groundLaunch = std::clamp(Float(S, "fGroundLaunch", groundLaunch), .07f, .20f);
            aimTurn = Bool(S, "bAimTurn", aimTurn);
            speed = (std::max)(Float(S, "fSpeed", speed), 500.0f);
            range = (std::max)(Float(S, "fRange", range), 1.f);
            dropGravity = Float(S, "fDropGravity", dropGravity);
            dropKeep = Float(S, "fDropKeep", dropKeep);
            dropDecay = (std::max)(Float(S, "fDropDecay", dropDecay), 0.01f);
            maxDropTime = Float(S, "fMaxDropTime", maxDropTime);
            forceDrop = Bool(S, "bForceDrop", forceDrop);
            dropStepTime = (std::max)(Float(S, "fDropStepTime", dropStepTime), 0.02f);
            dropSteps = Steps(S, "iDropSteps", dropSteps);
            dropMaxFall = (std::max)(Float(S, "fDropMaxFall", dropMaxFall), 50.0f);
            maxAimPitch = std::clamp(Float(S, "fMaxAimPitch", maxAimPitch), 5.0f, 80.0f);
            targetPull = Bool(S, "bTargetPull", targetPull);
            targetMassLimit = Float(S, "fTargetMassLimit", targetMassLimit);
            targetMaxRange = (std::max)(Float(S, "fTargetMaxRange", targetMaxRange), 200.0f);
            targetZOffset = Float(S, "fTargetZOffset", targetZOffset);
            pullStopGap = (std::max)(Float(S, "fPullStopGap", pullStopGap), 20.0f);
            // 4.6.0：重目标钩点与平滑牵引
            heavySnap = Bool(S, "bHeavySnap", heavySnap);
            dragDuration = (std::max)(Float(S, "fDragDuration", dragDuration), 0.0f);
            pullLaunch = Float(S, "fPullLaunch", pullLaunch);
            pullRelease = Float(S, "fPullRelease", pullRelease);
            pullBack = Float(S, "fPullBack", pullBack);
            pullStartEvent = Str(S, "sPullStartEvent", pullStartEvent);
            startFallback = std::clamp(Float(S, "fStartFallback", startFallback), 0.3f, 1.4f);
            // 4.9.1：起手停止事件（none = 不发）、空中标记与冷却 FormID
            startStopEvents = List(S, "sStartStopEvents", startStopEvents);
            if (startStopEvents.size() == 1 && (startStopEvents[0] == "none" || startStopEvents[0] == "None")) {
                startStopEvents.clear();
            }
            airCastMarkID = Hex(S, "sAirCastMarkFormID", airCastMarkID);
            cooldown1ID = Hex(S, "sCooldown1FormID", cooldown1ID);
            cooldown2ID = Hex(S, "sCooldown2FormID", cooldown2ID);
            hookLog = Bool(S, "bLog", hookLog);
            lockFacing = Bool(S, "bLockFacing", lockFacing);
            lockUntil = Float(S, "fLockUntil", lockUntil);
            lockMax = Float(S, "fLockMax", lockMax);
            unlockEvents = List(S, "sUnlockEvents", unlockEvents);
            pullEnabled = Bool(S, "bPull", pullEnabled);
            pullStart = (std::max)(Float(S, "fPullStart", pullStart), 0.0f);
            terrainPullStart = std::clamp(Float(S, "fTerrainPullStart", terrainPullStart), 0.f, pullStart);
            pullEnd = (std::max)(Float(S, "fPullEnd", pullEnd), pullStart + 0.05f);
            pullSpeedMax = (std::max)(Float(S, "fPullSpeedMax", pullSpeedMax), 100.0f);
            pullSpeedNominal = (std::max)(Float(S, "fPullSpeedNominal", pullSpeedNominal), 100.0f);
            pullMinTime = (std::max)(Float(S, "fPullMinTime", pullMinTime), 0.1f);
            pullMaxTime = (std::max)(Float(S, "fPullMaxTime", pullMaxTime), pullMinTime);
            pullStopBefore = (std::max)(Float(S, "fPullStopBefore", pullStopBefore), 0.0f);
            pullArrive = (std::max)(Float(S, "fPullArrive", pullArrive), 1.0f);
            // 4.1.0 钩爪跳交接
            jumpHandoff = Bool(S, "bJumpHandoff", jumpHandoff);
            jumpBlendTime = (std::max)(Float(S, "fJumpBlendTime", jumpBlendTime), 0.05f);
            jumpHandoffTime = (std::max)(Float(S, "fJumpHandoffTime", jumpHandoffTime), jumpBlendTime + 0.02f);
            jumpForwardSpeed = (std::max)(Float(S, "fJumpForwardSpeed", jumpForwardSpeed), 100.0f);
            pullEndEvents = List(S, "sPullEndEvents", pullEndEvents);
            // 4.11.0 落地滑行
            landSlide = Bool(S, "bLandSlide", landSlide);
            landSlideTime = std::clamp(Float(S, "fLandSlideTime", landSlideTime), 0.1f, 1.5f);
            landSlideMinSpeed = (std::max)(Float(S, "fLandSlideMinSpeed", landSlideMinSpeed), 50.0f);
            // 4.11.2：极短行程补足与滑行时长缩放
            landSlideFloor = Bool(S, "bLandSlideFloor", landSlideFloor);
            landSlideFloorSpeed = std::clamp(Float(S, "fLandSlideFloorSpeed", landSlideFloorSpeed), 50.0f, 1000.0f);
            landSlideFloorTravel = (std::max)(Float(S, "fLandSlideFloorTravel", landSlideFloorTravel), 0.0f);
            // 4.11.4 跨来源互斥 / 去重
            attackGuard = Bool(S, "bAttackGuard", attackGuard);
            attackGuardTime = std::clamp(Float(S, "fAttackGuardTime", attackGuardTime), 0.05f, 2.0f);
            attackGuardLanding = std::clamp(Float(S, "fAttackGuardLanding", attackGuardLanding), 0.0f, 1.0f);
            attackGuardStop = Str(S, "sAttackGuardStop", attackGuardStop);
            // 4.12.0 空中命中实体自动派生钩爪跳
            airJumpDerive = Bool(S, "bAirJumpDerive", airJumpDerive);
            jumpDeriveDirection = Bool(S, "bJumpDeriveDirection", jumpDeriveDirection);
            jumpDeriveArt = Bool(S, "bJumpDeriveArt", jumpDeriveArt);
            // 4.8.0 空中施放诊断 / 4.8.1 命中判定模式
            airDiag = Bool(S, "bAirDiag", airDiag);
            airFlatAim = Bool(S, "bAirFlatAim", airFlatAim);
            // 4.10.9 A+B：空中多点向下探测参数（地面参数不变）
            airDownProbe = Bool(S, "bAirDownProbe", airDownProbe);
            airDropStart = std::clamp(Float(S, "fAirDropStart", airDropStart), (std::min)(200.f, range), range);
            airProbeSteps = Steps(S, "iAirProbeSteps", airProbeSteps);
            airDropMaxFall = (std::max)(Float(S, "fAirDropMaxFall", airDropMaxFall), dropMaxFall);
            airDownProbeRange = std::clamp(Float(S, "fAirDownProbeRange", airDownProbeRange), 500.0f, 4000.0f);
            logger::info("[钩爪] 空中施放诊断 {}，命中判定 {}", airDiag ? "开" : "关",
                airFlatAim ? "强制水平（4.8.0 旧行为）" : "3D 可扎地面");
            logger::info("[钩爪] 空中探测（A+B）：最大距离 {:.0f}，{} 点，向下 {}（最长 {:.0f}），兜底上限 {:.0f}",
                airDropStart, airProbeSteps, airDownProbe ? "开" : "关", airDownProbeRange, airDropMaxFall);
            logger::info("[钩爪] 起手停止事件 {} 个（插件同帧发出），剪辑开始兜底 {:.2f} s", startStopEvents.size(), startFallback);
            logger::info("[钩爪] 木偶 {}，速度 {:.0f}，直线 {:.0f}，下落重力 {:.0f}，钩点 前 {:.0f}", hookPuppet, speed, range, dropGravity,
                aimAhead);
            logger::info("[钩爪] 拉目标：重目标钩点 {}，平滑牵引 {:.2f} s（0 = 单次瞬移）",
                heavySnap ? "跟随目标" : "走场景射线", dragDuration);
            logger::info("[拉拽] 启用 {}，最晚 {:.2f} s 结束，名义 {:.0f} / 最大 {:.0f} 单位/s，用时 {:.2f}~{:.2f} s，停在钩点前 {:.0f}（只水平拉）",
                pullEnabled, pullEnd, pullSpeedNominal, pullSpeedMax, pullMinTime, pullMaxTime, pullStopBefore);
            logger::info("[拉拽] 落地滑行 {}：{:.2f} s 上限（随初速缩放），低于 {:.0f} 单位/s 不接管；短行程补足 {}（{:.0f} 单位/s，行程 <{:.0f}）",
                landSlide ? "开" : "关", landSlideTime, landSlideMinSpeed,
                landSlideFloor ? "开" : "关", landSlideFloorSpeed, landSlideFloorTravel);
            logger::info("[钩爪] 攻击守卫 {}：施放前 {:.2f} s 内有跳跃攻击则同帧发 {}，落地 {:.2f} s 内不仲裁",
                attackGuard ? "开" : "关", attackGuardTime, attackGuardStop.c_str(), attackGuardLanding);
            logger::info("[钩爪] 空中命中派生钩爪跳 {}（接触实体时发 NWS_HookAirJumpGo，沿朝向惯性交接）",
                airJumpDerive ? "开" : "关");
            logger::info("[钩爪] 派生交接方向对齐钩点 {}（0 = 玩家朝向；速度曲线与 {:.2f} s 时长不变）",
                jumpDeriveDirection ? "开" : "关", jumpHandoffTime);
            logger::info("[钩爪] 派生钩爪跳专用机械序列 {}（施放帧起播，松钩 +{:.2f} s / 交接 +{:.2f} s）",
                jumpDeriveArt ? "开" : "关", jumpArtRelease, jumpArtBack);
        }
    }

    void Load()
    {
        plugin = Str("General", "sPlugin", plugin);
        LoadInertia();
        LoadHook();

        batchBounds = Bool("Performance", "bBatchBounds", true);
        reuseTube = Bool("Performance", "bReuseTube", true);
        fastPile = Bool("Performance", "bFastPile", true);
        castTiming = Bool("Performance", "bCastTiming", false);
        pileDamage.initial = Float("PileDamage", "fBase", 40.f);
        pileDamage.perLevel = Float("PileDamage", "fPerLevel", 1.f);
        pileDamage.burnRatio = Float("PileDamage", "fBurnRatio", .125f);
        constexpr auto section = "PileHeatLight";
        pileLight = Bool(section, "bEnabled", true);
        pileLog = Bool(section, "bLog", false);
        const float intensity = Float(section, "fIntensity", 1.15f);
        const float radius = Float(section, "fRadiusScale", 1.0f);
        pileIntensity = std::clamp(intensity, 0.0f, 3.0f);
        pileRadiusScale = std::clamp(radius, 0.25f, 2.0f);
        logger::info("[红温灯] 启用 {}，亮度 {:.2f}，半径倍率 {:.2f}", pileLight, pileIntensity, pileRadiusScale);
    }
}
