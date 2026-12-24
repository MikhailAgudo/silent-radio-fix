includes("lib/commonlibf4")

set_project("SilentRadioFix")
set_version("0.3.0")
set_license("GPL-3.0")
set_languages("c++23")
set_warnings("allextra")

add_rules("mode.release", "mode.releasedbg")
add_defines("COMMONLIB_RUNTIMECOUNT=3")

target("SilentRadioFix")
    add_rules("commonlibf4.plugin", {
        name = "SilentRadioFix",
        author = "MikhailAgudo",
        description = "Finds Fallout 4 radio stations that have gone silent and restarts them"
    })
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
    set_pcxxheader("src/pch.h")
