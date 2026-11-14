-- 追踪者钩爪跳惯性补丁（NightreignHookJumpInertia）：SKSE 插件，CommonLibSSE-NG（alandtse/CommonLibVR ng 分支，构建时克隆到 lib/commonlibsse-ng）。
-- 构建模板参照 Attack Animation Fling Fix NG 0.1.8（MaskPlague，同一 CommonLib 提交 8c4025b0，已在本整合包 SE 1.5.97 上运行）。
-- 本地没有 C++ 工具链，由 GitHub Actions（.github/workflows/build.yml）在云端编译。
set_xmakever("3.0.0")

includes("lib/commonlibsse-ng")

set_project("NightreignHookJumpInertia")
set_version("0.2.0")
set_license("MIT")

set_languages("c++23")
set_warnings("allextra")
set_encodings("utf-8")

add_rules("mode.debug", "mode.releasedbg")

-- CommonLibSSE-NG v4.0.0+
add_cxflags("/Zc:preprocessor")

target("NightreignHookJumpInertia")
    add_deps("commonlibsse-ng")
    add_rules("commonlibsse-ng.plugin", {
        name = "NightreignHookJumpInertia",
        author = "Hyperionxu",
        description = "Nightreign Wylder Skills optional patch: keep hook-jump inertia during BFCO jump attacks"
    })
    set_pcxxheader("src/pch.h")
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
