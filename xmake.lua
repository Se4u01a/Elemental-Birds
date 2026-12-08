set_xmakever("3.0.8")
set_languages("c++23")
set_defaultplat("windows")
set_defaultarchs("x64")
set_allowedplats("windows")
set_allowedarchs("x64")
set_defaultmode("releasedbg")
add_rules("mode.debug", "mode.releasedbg", "mode.release")
set_policy("build.c++.modules", true)

option("diagnostics")
    set_default(false)
    set_description("Compile detailed flight, fire-trail, and silhouette diagnostics")
option_end()

option("commonlib")
    set_default(os.getenv("CommonLibSSE-NG") or "D:/Games/Issen/CommonLibSSE-NG")
    set_description("CommonLibSSE-NG source checkout")
option_end()

includes(get_config("commonlib"))

set_project("Firebird")
set_version("0.2.0")
set_config("skyrim_se", true)
set_config("skyrim_ae", true)
set_config("skyrim_vr", true)

target("Firebird")
    add_rules("commonlibsse-ng.plugin", {
        name = "Firebird",
        author = "Sequoia",
        description = "Homing animated creature projectiles with fire trail and 3D ghost silhouette trail"
    })
    add_includedirs("src", "include")
    set_pcxxheader("src/PCH.h")
    add_files("src/*.cpp", "src/*.ixx", "src/domain/*.ixx")
    add_headerfiles("src/PCH.h", "include/Firebird/*.h", "include/Firebird/*.hpp")
    add_cxxflags("/utf-8", "/Zc:preprocessor", "/W4", "/WX", {tools = "cl"})
    on_load(function (target)
        target:add("files", path.join(target:autogendir(), "commonlib-plugin.rc"), {always_added = true})
        target:add("files", path.join(target:autogendir(), "commonlibsse-ng-plugin.cpp"), {always_added = true})
    end)
    if has_config("diagnostics") then
        add_defines("FIREBIRD_DIAGNOSTICS")
        set_targetdir("build/diagnostics/$(plat)/$(arch)/$(mode)")
    end

target("Firebird.FlightMathTests")
    set_kind("binary")
    set_default(false)
    add_files(
        "src/domain/EventBus.ixx",
        "src/domain/FlightMath.ixx",
        "src/domain/Guardian.ixx",
        "src/domain/ProjectileModes.ixx",
        "src/domain/Swarm.ixx",
        "tests/FlightMathTests.cpp"
    )
    add_cxxflags("/utf-8", "/Zc:preprocessor", "/W4", "/WX", {tools = "cl"})

target("Firebird.CoverageTests")
    set_kind("binary")
    set_default(false)
    add_files("src/domain/Coverage.ixx", "tests/CoverageTests.cpp")
    add_cxxflags("/utf-8", "/Zc:preprocessor", "/W4", "/WX", {tools = "cl"})

target("Firebird.NavigationTests")
    set_kind("binary")
    set_default(false)
    add_files("src/domain/FlightMath.ixx", "src/domain/Navigation.ixx", "tests/NavigationTests.cpp")
    add_cxxflags("/utf-8", "/Zc:preprocessor", "/W4", "/WX", {tools = "cl"})

target("Firebird.ConfigTests")
    set_kind("binary")
    set_default(false)
    add_includedirs("include", "src")
    add_files(
        "src/domain/FlightMath.ixx",
        "src/domain/Coverage.ixx",
        "src/domain/Guardian.ixx",
        "src/domain/Json.ixx",
        "src/domain/Navigation.ixx",
        "src/domain/ProjectileModes.ixx",
        "src/domain/Swarm.ixx",
        "src/domain/Config.ixx",
        "src/domain/SpellMenu.ixx",
        "src/domain/SpellPatch.ixx",
        "tests/ConfigTests.cpp"
    )
    add_cxxflags("/utf-8", "/Zc:preprocessor", "/W4", "/WX", {tools = "cl"})

target("Firebird.ApiTests")
    set_kind("binary")
    set_default(false)
    set_languages("c11", "c++20")
    set_policy("build.c++.modules", false)
    add_includedirs("include")
    add_files("tests/ApiC11Test.c", "tests/ApiHeaderTests.cpp")
    add_cflags("/utf-8", "/Zc:preprocessor", "/W4", "/WX", {tools = "cl"})
    add_cxxflags("/utf-8", "/Zc:preprocessor", "/W4", "/WX", {tools = "cl"})

target("Firebird.ValidateProfile")
    set_kind("binary")
    set_default(false)
    add_files(
        "src/domain/FlightMath.ixx",
        "src/domain/Coverage.ixx",
        "src/domain/Guardian.ixx",
        "src/domain/Json.ixx",
        "src/domain/Navigation.ixx",
        "src/domain/ProjectileModes.ixx",
        "src/domain/Swarm.ixx",
        "src/domain/Config.ixx",
        "tools/ValidateProfile.cpp"
    )
    add_cxxflags("/utf-8", "/Zc:preprocessor", "/W4", "/WX", {tools = "cl"})
