-- 追踪者技艺（NightreignWylderSkills）SKSE 插件，CommonLibSSE-NG（alandtse/CommonLibVR ng 分支，构建时克隆到 lib/commonlibsse-ng）。
-- 3.7.0：原独立补丁 NightreignHookJumpInertia 0.2.2 并入；版本号跟随追踪者技艺（src\NightreignWylderSkills\version.txt，构建脚本核对）。
-- 构建模板参照 Attack Animation Fling Fix NG 0.1.8（MaskPlague，同一 CommonLib 提交 8c4025b0，已在本整合包 SE 1.5.97 上运行）。
-- 5.1.0 加入本地 MSVC 构建入口 scripts/nightreign-skills/build_local_plugin.py，保留 GitHub Actions。
set_xmakever("3.0.0")

includes("lib/commonlibsse-ng")

set_project("NightreignWylderSkills")
set_version("5.1.4")
set_license("MIT")

set_languages("c++23")
set_warnings("allextra")
set_encodings("utf-8")

add_rules("mode.debug", "mode.releasedbg")

-- CommonLibSSE-NG v4.0.0+
add_cxflags("/Zc:preprocessor")

target("NightreignWylderSkills")
    add_deps("commonlibsse-ng")
    add_rules("commonlibsse-ng.plugin", {
        name = "NightreignWylderSkills",
        author = "Hyperionxu",
        description = "Nightreign Wylder Skills: hook-shot aim / rope, hook-jump inertia, air pile-bunker blast"
    })
    set_pcxxheader("src/pch.h")
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
