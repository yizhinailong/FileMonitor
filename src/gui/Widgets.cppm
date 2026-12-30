module;

#include <imgui.h>

export module file_monitor.gui:widgets;

import std;

namespace file_monitor::gui {

    // The width of a text in pixels in the current font.
    export [[nodiscard]] float text_width(std::string_view text)
    {
        return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x;
    }

    export void draw_text(std::string_view text)
    {
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
    }

    export void draw_disabled_text(std::string_view text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        draw_text(text);
        ImGui::PopStyleColor();
    }

    // The width of a button with this label; the part of the label after "##"
    // is not shown and does not count.
    export [[nodiscard]] float button_width(char const* label)
    {
        return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0F;
    }

    // Move the cursor so that the next item of this width ends at the right
    // edge of the available region, or sits in the middle of it.
    export void align_right(float width)
    {
        auto const free_width{ ImGui::GetContentRegionAvail().x - width };
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(free_width, 0.0F));
    }

    export void align_center(float width)
    {
        auto const free_width{ ImGui::GetContentRegionAvail().x - width };
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(free_width * 0.5F, 0.0F));
    }

} // namespace file_monitor::gui
