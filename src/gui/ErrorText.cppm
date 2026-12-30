module;

#include <imgui.h>

export module file_monitor.gui:error_text;

import std;
import file_monitor.core;
import :style;

namespace file_monitor::gui {

    export void render_error(std::string_view message)
    {
        if (message.empty()) {
            return;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, error_color());
        ImGui::TextWrapped("%.*s", static_cast<int>(message.size()), message.data());
        ImGui::PopStyleColor();
    }

    export void render_error(std::string_view label, std::string_view message)
    {
        if (message.empty()) {
            return;
        }
        render_error(std::format("{}：{}", label, message));
    }

    export void render_session_errors(core::MonitorSession const& session, std::size_t group_index)
    {
        render_error("监控失败", session.MonitorError(group_index));
        render_error("配置失败", session.ConfigurationError());
        render_error("日志失败", session.LogError(group_index));
    }

    export [[nodiscard]] bool has_session_errors(
        core::MonitorSession const& session,
        std::size_t group_index)
    {
        return !session.MonitorError(group_index).empty() ||
            !session.ConfigurationError().empty() ||
            !session.LogError(group_index).empty();
    }

} // namespace file_monitor::gui
