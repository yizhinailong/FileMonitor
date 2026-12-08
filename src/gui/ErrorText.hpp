#pragma once

#include <cstddef>
#include <string_view>

import file_monitor.core;

namespace file_monitor::gui {

    void render_error(std::string_view message);
    void render_error(std::string_view label, std::string_view message);
    void render_session_errors(core::MonitorSession const& session, std::size_t group_index);
    [[nodiscard]] bool has_session_errors(
        core::MonitorSession const& session,
        std::size_t group_index);

} // namespace file_monitor::gui
