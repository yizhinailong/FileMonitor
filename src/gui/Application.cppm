module;

#include <cstdio>

export module file_monitor.gui:application;

import std;
import :main_window;
import :sdl_imgui_backend;

#define FILE_MONITOR_STRINGIFY_IMPL(value) #value
#define FILE_MONITOR_STRINGIFY(value)      FILE_MONITOR_STRINGIFY_IMPL(value)

namespace file_monitor::gui {
    namespace {

        constexpr std::string_view WINDOW_TITLE = "文件监控 v" FILE_MONITOR_STRINGIFY(FILE_MONITOR_VERSION);
        constexpr int WINDOW_WIDTH = 960;
        constexpr int WINDOW_HEIGHT = 640;

    } // namespace

    export class Application final {
    public:
        int Run()
        {
            auto const initialization{
                m_backend.Initialize(WINDOW_TITLE, WINDOW_WIDTH, WINDOW_HEIGHT)
            };
            if (!initialization) {
                std::println(stderr, "{}", initialization.error());
                return 1;
            }
            m_main_window.Settings().SetParentWindow(m_backend.NativeWindow());

            while (true) {
                // On every pass, also for a minimized window, so the changes made
                // meanwhile still reach the log.
                auto const content_changed{ m_main_window.Update() };
                auto const action{ m_backend.NextFrame(content_changed) };
                m_main_window.DropFiles(m_backend.TakeDroppedFiles());
                if (action == FrameAction::Quit) {
                    return 0;
                }
                if (action == FrameAction::Skip) {
                    continue;
                }

                m_backend.BeginFrame();
                m_main_window.Render();
                if (!m_backend.EndFrame()) {
                    return 1;
                }
            }
        }

    private:
        SdlImGuiBackend m_backend;
        MainWindow m_main_window;
    };

} // namespace file_monitor::gui

#undef FILE_MONITOR_STRINGIFY
#undef FILE_MONITOR_STRINGIFY_IMPL
