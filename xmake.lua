-- 追踪者技艺 SKSE 插件。CommonLib 的固定提交和构建参数见 .github/workflows/build.yml。
-- 构建模板参考 MaskPlague 的 Attack Animation Fling Fix NG 0.1.8。
set_xmakever("3.0.0")

includes("lib/commonlibsse-ng")

set_project("NightreignWylderSkills")
set_version("6.2.0")
set_license("MIT")

set_languages("c++23")
set_warnings("allextra")
set_encodings("utf-8")

add_rules("mode.debug", "mode.releasedbg")

-- CommonLibSSE-NG v4.0.0+
add_cxflags("/Zc:preprocessor")

-- 仅接受工作流校验过的依赖库。主插件、生成代码与本地构建均走正常编译流程。
if os.getenv("GITHUB_ACTIONS") == "true" and os.getenv("WYLDER_REUSE_COMMONLIB") == "1" then
    target("commonlibsse-ng", function()
        on_build(function (lib)
            local cached = path.join(os.projectdir(), "build", "commonlib-cache")
            local targetdir = path.directory(lib:targetfile())
            os.mkdir(targetdir)
            os.cp(path.join(cached, "commonlibsse-ng.lib"), lib:targetfile())
            os.cp(path.join(cached, "commonlibsse-ng.pdb"), targetdir)
            print("CommonLibSSE-NG: 使用已校验的静态库和编译符号")
        end)
    end)
end

target("NightreignWylderSkills")
    add_deps("commonlibsse-ng")
    add_rules("commonlibsse-ng.plugin", {
        name = "NightreignWylderSkills",
        author = "Hyperionxu",
        description = "Nightreign Wylder Skills — Claw Shot and Onslaught Stake"
    })
    -- Windows 资源编译器独立读取生成的 UTF-8 版本资源。
    add_mrcflags("-c65001", {force = true})
    set_pcxxheader("src/pch.h")
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
