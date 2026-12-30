-- This file is included from xmake/, so relative paths would resolve against
-- that directory instead of the project root.
local project_dir = os.projectdir()

-- `xmake install` publishes the executable in the install root, without the
-- standard bin/ directory, so a published copy keeps its data/FileMonitor
-- directory beside it.
local install_dir = path.join(project_dir, "dist")

local function install_binary(target)
    os.mkdir(target:installdir())
    os.vcp(target:targetfile(), target:installdir())
end

local function uninstall_binary(target)
    os.tryrm(path.join(target:installdir(), path.filename(target:targetfile())))
end

-- clang-cl maps the "smallest" optimize level to /O1, which the compiler turns
-- into -Os. The published executable statically links SDL3, ImGui and the C++
-- runtime, so optimizing the program's own code for size reduces the binary
-- without changing behavior. Debug builds keep the default -Od.
local function optimize_release_for_size()
    if is_mode("release") then
        set_optimize("smallest")
    end
end

-- `xmake clean` also removes the binaries published by `xmake install`.
rule("dist_clean", function()
    after_clean(function()
        os.tryrm(install_dir)
    end)
end)

target("FileMonitorCore", function()
    set_kind("static")
    optimize_release_for_size()
    -- Internal library: built as a dependency, but not installed by default.
    set_default(false)
    -- Public: the frontend imports file_monitor.core, so its module interfaces
    -- must be visible in the module graph of every target that depends on this.
    add_files(path.join(project_dir, "src/core/**.cppm"), { public = true })
    -- Public: the module interface of nlohmann_json is part of this target's
    -- module graph, so targets that depend on FileMonitorCore also need the
    -- package's include directories to scan that interface.
    add_packages("nlohmann_json", "spdlog", { public = true })
    -- show_in_explorer() calls ShellExecuteW; the MSVC linker's default
    -- libraries are not part of xmake's clang-cl link line.
    add_syslinks("shell32", { public = true })
end)

if has_config("gui") then
    target("FileMonitor", function()
        set_kind("binary")
        optimize_release_for_size()
        add_deps("FileMonitorCore")
        add_rules("dist_clean")
        add_files(path.join(project_dir, "src/main.cpp"))
        add_files(path.join(project_dir, "src/gui/*.cppm"))
        add_files(path.join(project_dir, "app.rc"))
        add_defines("FILE_MONITOR_VERSION=" .. PROJECT_VERSION)
        add_packages("imgui", "libsdl3")
        add_syslinks("opengl32")
        add_ldflags("/subsystem:windows", { force = true })
        set_installdir(install_dir)
        on_install(install_binary)
        on_uninstall(uninstall_binary)
    end)
end
