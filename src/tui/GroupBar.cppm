export module file_monitor.tui:group_bar;

import std;
import file_monitor.core;
import ftxui;

namespace file_monitor::tui {
    namespace {

        constexpr auto TAB_GAP{ 1 };
        constexpr auto MAX_TAB_WIDTH{ 28 };
        constexpr auto ELLIPSIS_WIDTH{ 1 };
        constexpr std::string_view ELLIPSIS{ "…" };
        constexpr ftxui::Box HIDDEN_BOX{ .x_min = 0, .x_max = -1, .y_min = 0, .y_max = -1 };

        std::string truncate_label(std::string_view label, int width)
        {
            if (ftxui::string_width(label) <= width) {
                return std::string{ label };
            }

            auto const glyphs{ ftxui::Utf8ToGlyphs(label) };
            std::string truncated;
            auto used_width{ 0 };
            for (auto const& glyph : glyphs) {
                auto const glyph_width{ ftxui::string_width(glyph) };
                if (used_width + glyph_width + ELLIPSIS_WIDTH > width) {
                    break;
                }
                truncated += glyph;
                used_width += glyph_width;
            }
            truncated += ELLIPSIS;
            return truncated;
        }

    } // namespace

    // The configuration groups as a row of clickable tabs. When they do not
    // fit, the tabs around the selected one stay visible and the others can be
    // reached with the group-switch keys.
    export class GroupBar final {
    public:
        ftxui::Element Render(
            core::MonitorSession const& session,
            std::size_t selected,
            int width)
        {
            auto const group_count{ session.GroupCount() };
            m_boxes.assign(group_count, HIDDEN_BOX);
            if (group_count == 0) {
                return ftxui::text("");
            }

            selected = std::min(selected, group_count - 1);
            auto const tab_width_limit{ std::max(std::min(width, MAX_TAB_WIDTH), 6) };
            std::vector<std::string> labels;
            std::vector<int> widths;
            labels.reserve(group_count);
            widths.reserve(group_count);
            for (auto index{ std::size_t{ 0 } }; index < group_count; ++index) {
                auto label{
                    std::format("[{} {}]", index + 1, session.GroupConfiguration(index).name)
                };
                label = truncate_label(label, tab_width_limit);
                widths.push_back(ftxui::string_width(label));
                labels.push_back(std::move(label));
            }

            auto total_width{ 0 };
            for (auto const label_width : widths) {
                total_width += label_width;
            }
            total_width += static_cast<int>(group_count - 1) * TAB_GAP;

            auto left{ selected };
            auto right{ selected };
            if (total_width > width) {
                auto used_width{ widths[selected] };
                while (true) {
                    auto expanded{ false };
                    if (left > 0 && used_width + TAB_GAP + widths[left - 1] <= width) {
                        used_width += TAB_GAP + widths[left - 1];
                        --left;
                        expanded = true;
                    }
                    if (right + 1 < group_count &&
                        used_width + TAB_GAP + widths[right + 1] <= width) {
                        used_width += TAB_GAP + widths[right + 1];
                        ++right;
                        expanded = true;
                    }
                    if (!expanded) {
                        break;
                    }
                }
            }

            ftxui::Elements elements;
            for (auto index{ left }; index <= right; ++index) {
                if (!elements.empty()) {
                    elements.push_back(ftxui::text(std::string(TAB_GAP, ' ')));
                }
                auto tab{ ftxui::text(labels[index]) };
                if (index == selected) {
                    tab |= ftxui::inverted;
                }
                elements.push_back(std::move(tab) | ftxui::reflect(m_boxes[index]));
            }
            return ftxui::hbox(std::move(elements));
        }

        [[nodiscard]] std::optional<std::size_t> ClickedGroup(int x, int y) const
        {
            for (auto index{ std::size_t{ 0 } }; index < m_boxes.size(); ++index) {
                if (m_boxes[index].Contain(x, y)) {
                    return index;
                }
            }
            return std::nullopt;
        }

    private:
        std::vector<ftxui::Box> m_boxes;
    };

} // namespace file_monitor::tui
