export module file_monitor.tui:main_window;

import std;
import file_monitor.core;
import ftxui;
import :change_list;
import :clipboard;
import :group_bar;
import :key_hint_bar;
import :settings_window;
import :text_layout;
import :widgets;

#define FILE_MONITOR_STRINGIFY_IMPL(value) #value
#define FILE_MONITOR_STRINGIFY(value)      FILE_MONITOR_STRINGIFY_IMPL(value)

namespace file_monitor::tui {

    namespace {

        constexpr std::string_view APP_TITLE = "文件监控 v" FILE_MONITOR_STRINGIFY(FILE_MONITOR_VERSION);
        constexpr auto MAIN_PAGE{ 0 };
        constexpr auto SETTINGS_PAGE{ 1 };
        constexpr auto GAP{ 2 };
        constexpr auto FILTER_TEXT_MAX_WIDTH{ 20 };
        constexpr ftxui::Box HIDDEN_BOX{ .x_min = 0, .x_max = -1, .y_min = 0, .y_max = -1 };

        struct MonitorState {
            std::string_view text;
            ftxui::Color foreground;
            ftxui::Color background;
        };

        MonitorState monitor_state(core::MonitorSession const& session, std::size_t group_index)
        {
            if (session.GroupConfiguration(group_index).directories.empty()) {
                return { "未监控", ftxui::Color::Black, ftxui::Color::Yellow };
            }
            if (!session.MonitorError(group_index).empty()) {
                return { "出错", ftxui::Color::White, ftxui::Color::Red };
            }
            return { "监控中", ftxui::Color::Black, ftxui::Color::Green };
        }

        std::size_t status_index(core::FileChangeStatus status)
        {
            return static_cast<std::size_t>(std::to_underlying(status));
        }

        ftxui::Element gap()
        {
            return ftxui::text(std::string(GAP, ' '));
        }

        // A line of elements together with its width in columns.
        struct Line {
            ftxui::Elements elements;
            int width{ 0 };

            void Append(ftxui::Element element, std::string_view text)
            {
                if (!elements.empty()) {
                    elements.push_back(gap());
                    width += GAP;
                }
                elements.push_back(std::move(element));
                width += ftxui::string_width(text);
            }
        };

    } // namespace

    export class MainWindow final : public ftxui::ComponentBase {
    public:
        MainWindow(core::MonitorSession& session, std::function<void()> on_quit)
            : m_session{ session },
              m_on_quit{ std::move(on_quit) },
              m_change_list{ session, 0 },
              m_group_bar{},
              m_key_hints{ keyHints() },
              m_filter_hints{ filterHints() },
              m_filter_input{ makeFilterInput() }
        {
            m_settings_window = ftxui::Make<SettingsWindow>(
                m_session,
                [this](std::size_t group_index, bool groups_changed) {
                    closeSettings(group_index, groups_changed);
                });

            auto main_view{ ftxui::Renderer([this] { return renderMainView(); }) };
            // Settings take the whole screen: a dialog over the change table would
            // leave less room for long paths, and a wide glyph under its left edge
            // would hide the dialog border.
            Add(ftxui::Container::Tab({ std::move(main_view), m_settings_window }, &m_page));
        }

        [[nodiscard]] bool Update()
        {
            auto const update{ m_session.Update() };
            return update.changes_added || update.errors_changed;
        }

        bool OnEvent(ftxui::Event event) override
        {
            if (m_page == MAIN_PAGE) {
                if (is_user_input(event)) {
                    m_notice.clear();
                }
                return m_editing_filter ? onFilterEvent(std::move(event)) : onMainEvent(std::move(event));
            }
            return ComponentBase::OnEvent(std::move(event));
        }

    private:
        core::MonitorSession& m_session;
        std::function<void()> m_on_quit;
        ChangeList m_change_list;
        GroupBar m_group_bar;
        std::size_t m_selected_group{ 0 };
        std::size_t m_group_count_before_settings{ 0 };
        KeyHintBar m_key_hints;
        KeyHintBar m_filter_hints;
        std::string m_filter_text;
        ftxui::Component m_filter_input;
        bool m_editing_filter{ false };
        // The outcome of copying or showing a path, shown in the footer until
        // the next key or click.
        std::string m_notice;
        bool m_notice_failed{ false };
        // The status counts of the header, which toggle the status filters.
        std::array<ftxui::Box, core::FILE_CHANGE_STATUS_COUNT> m_status_boxes{};
        std::shared_ptr<SettingsWindow> m_settings_window;
        int m_page{ 0 };

        bool onMainEvent(ftxui::Event event)
        {
            if (event == ftxui::Event::Character('q')) {
                m_on_quit();
                return true;
            }
            if (event == ftxui::Event::Character('s')) {
                openSettings();
                return true;
            }
            if (event == ftxui::Event::Character('[')) {
                switchGroup(-1);
                return true;
            }
            if (event == ftxui::Event::Character(']')) {
                switchGroup(1);
                return true;
            }
            if (event == ftxui::Event::Character('y')) {
                copySelectedPath();
                return true;
            }
            if (event == ftxui::Event::Character('o')) {
                showSelectedChange();
                return true;
            }
            if (event == ftxui::Event::Character('/')) {
                m_editing_filter = true;
                return true;
            }
            if (event == ftxui::Event::Character('0') ||
                (event == ftxui::Event::Escape && m_change_list.IsFiltered())) {
                clearFilters();
                return true;
            }
            for (auto index{ std::size_t{ 0 } }; index < core::FILE_CHANGE_STATUSES.size(); ++index) {
                if (event == ftxui::Event::Character(static_cast<char>('1' + index))) {
                    m_change_list.ToggleStatus(core::FILE_CHANGE_STATUSES[index]);
                    return true;
                }
            }
            return onGroupClick(event) ||
                onStatusClick(event) ||
                m_key_hints.OnEvent(event) ||
                m_change_list.OnEvent(event);
        }

        bool onFilterEvent(ftxui::Event event)
        {
            if (event == ftxui::Event::Escape) {
                cancelFilterEdit();
                return true;
            }
            if (event == ftxui::Event::Return) {
                m_editing_filter = false;
                return true;
            }
            if (event.is_mouse()) {
                return onGroupClick(event) ||
                    onStatusClick(event) ||
                    m_filter_hints.OnEvent(event) ||
                    m_change_list.OnEvent(event);
            }
            // Keys the input does not use, such as ↑ and ↓, still move the
            // selection.
            return m_filter_input->OnEvent(event) || m_change_list.OnEvent(event);
        }

        bool onGroupClick(ftxui::Event event)
        {
            if (!event.is_mouse()) {
                return false;
            }
            auto const& mouse{ event.mouse() };
            if (mouse.button != ftxui::Mouse::Left || mouse.motion != ftxui::Mouse::Pressed) {
                return false;
            }
            if (auto const group_index{ m_group_bar.ClickedGroup(mouse.x, mouse.y) }) {
                selectGroup(*group_index);
                return true;
            }
            return false;
        }

        bool onStatusClick(ftxui::Event event)
        {
            if (!event.is_mouse()) {
                return false;
            }
            auto const& mouse{ event.mouse() };
            if (mouse.button != ftxui::Mouse::Left || mouse.motion != ftxui::Mouse::Pressed) {
                return false;
            }
            for (auto index{ std::size_t{ 0 } }; index < m_status_boxes.size(); ++index) {
                if (m_status_boxes[index].Contain(mouse.x, mouse.y)) {
                    m_change_list.ToggleStatus(core::FILE_CHANGE_STATUSES[index]);
                    return true;
                }
            }
            return false;
        }

        ftxui::Element renderMainView()
        {
            auto const width{ page_width() };
            ftxui::Elements rows{
                renderHeader(width),
                renderGroupBar(width),
                ftxui::separatorLight(),
            };
            if (has_session_errors(m_session, m_selected_group)) {
                rows.push_back(session_error_text(m_session, m_selected_group));
                rows.push_back(ftxui::separatorLight());
            }
            rows.push_back(m_change_list.Render(width) | ftxui::flex);
            rows.push_back(m_change_list.RenderDetails(width));
            rows.push_back(ftxui::separatorLight());
            rows.push_back(m_editing_filter ? renderFilterFooter(width) : renderFooter(width));
            return page(ftxui::vbox(std::move(rows)));
        }

        ftxui::Element renderGroupBar(int width)
        {
            auto const title{ std::string{ "配置组 " } };
            auto const title_width{ ftxui::string_width(title) };
            return ftxui::hbox({
                ftxui::text(title) | ftxui::bold,
                m_group_bar.Render(m_session, m_selected_group, std::max(width - title_width, 0)) | ftxui::xflex,
            });
        }

        ftxui::Element renderHeader(int width)
        {
            auto const& configuration{ m_session.GroupConfiguration(m_selected_group) };
            auto const state{ monitor_state(m_session, m_selected_group) };
            auto const badge{ std::format(" {} ", state.text) };
            auto const summary{
                configuration.excluded_directories.empty() ?
                    std::format("{} 个文件夹", configuration.directories.size()) :
                    std::format(
                        "{} 个文件夹，排除 {} 个",
                        configuration.directories.size(),
                        configuration.excluded_directories.size())
            };

            auto const make_line{ [&](bool with_title) {
                Line line;
                if (with_title) {
                    line.Append(ftxui::text(std::string{ APP_TITLE }) | ftxui::bold, APP_TITLE);
                }
                line.Append(
                    ftxui::text(badge) | ftxui::color(state.foreground) | ftxui::bgcolor(state.background),
                    badge);
                line.Append(ftxui::text(summary), summary);
                return line;
            } };

            // The number of changes per status. A status hidden by the filter
            // loses its color.
            std::array<std::size_t, core::FILE_CHANGE_STATUS_COUNT> counts{};
            for (auto const& change : m_session.Changes(m_selected_group)) {
                ++counts[status_index(change.status)];
            }
            Line count_line;
            for (auto index{ std::size_t{ 0 } }; index < m_status_boxes.size(); ++index) {
                auto const status{ core::FILE_CHANGE_STATUSES[index] };
                auto& box{ m_status_boxes[index] };
                box = HIDDEN_BOX;
                auto const label{ std::string{ core::file_change_status_text(status) } };
                auto const count{ std::format(" {}", counts[status_index(status)]) };
                auto count_element{
                    m_change_list.ShowsStatus(status) ?
                        ftxui::hbox({ file_change_status_element(status), ftxui::text(count) }) :
                        ftxui::text(label + count) | ftxui::dim
                };
                count_line.Append(std::move(count_element) | ftxui::reflect(box), label + count);
            }

            // Drop the title before the counts when the line is too narrow.
            for (auto const with_title : { true, false }) {
                auto line{ make_line(with_title) };
                if (line.width + GAP + count_line.width <= width) {
                    line.elements.push_back(ftxui::filler());
                    line.elements.push_back(ftxui::hbox(std::move(count_line.elements)));
                    return ftxui::hbox(std::move(line.elements));
                }
            }
            return ftxui::hbox(make_line(true).elements);
        }

        ftxui::Element renderFooter(int width)
        {
            std::string status;
            if (m_change_list.FollowsLatest()) {
                status = "跟随最新";
            } else if (auto const new_change_count{ m_change_list.NewChangeCount() }; new_change_count > 0) {
                status = std::format("有 {} 条新变更", new_change_count);
            } else {
                status = "已停止跟随";
            }
            if (m_change_list.RowCount() > 0) {
                status += std::format("  {}/{}", m_change_list.SelectedPosition(), m_change_list.RowCount());
            }
            if (m_change_list.IsFiltered()) {
                status += std::format(
                    "，共 {}",
                    m_session.Changes(m_selected_group).size());
            }

            Line left;
            if (!m_filter_text.empty()) {
                auto const filter{ std::format("过滤：{}", shorten_path(m_filter_text, FILTER_TEXT_MAX_WIDTH)) };
                left.Append(ftxui::text(filter) | ftxui::color(ftxui::Color::Yellow), filter);
                left.width += GAP;
                left.elements.push_back(gap());
            }
            auto const hints_width{ std::max(width - left.width - ftxui::string_width(status) - GAP, 0) };
            left.elements.push_back(m_key_hints.Render(hints_width));
            left.elements.push_back(ftxui::filler());
            if (m_notice.empty()) {
                left.elements.push_back(ftxui::text(std::move(status)) | ftxui::dim);
            } else {
                auto const notice_color{ m_notice_failed ? ftxui::Color::Red : ftxui::Color::Green };
                left.elements.push_back(ftxui::text(m_notice) | ftxui::color(notice_color));
            }
            return ftxui::hbox(std::move(left.elements));
        }

        ftxui::Element renderFilterFooter(int width)
        {
            auto status{ std::format(
                "匹配 {}/{}",
                m_change_list.RowCount(),
                m_session.Changes(m_selected_group).size()) };
            auto const hints_width{ std::max(width / 2 - ftxui::string_width(status) - GAP, 0) };
            return ftxui::hbox({
                ftxui::text("过滤 > ") | ftxui::bold,
                m_filter_input->Render() | ftxui::flex,
                gap(),
                m_filter_hints.Render(hints_width),
                gap(),
                ftxui::text(std::move(status)) | ftxui::dim,
            });
        }

        std::vector<KeyHint> keyHints()
        {
            auto const is_filtered{ [this] { return m_change_list.IsFiltered(); } };
            auto const has_selection{ [this] { return m_change_list.SelectedChange() != nullptr; } };
            auto const has_groups{ [this] { return m_session.GroupCount() > 1; } };
            return {
                { .key = "↑↓", .label = "选择", .priority = 4 },
                { .key = "[/]", .label = "配置组", .action = [this] { switchGroup(1); }, .priority = 3, .available = has_groups },
                { .key = "/", .label = "过滤", .action = [this] { m_editing_filter = true; }, .priority = 3 },
                { .key = "1-5", .label = "状态", .priority = 1 },
                { .key = "0", .label = "清除过滤", .action = [this] { clearFilters(); }, .priority = 3, .available = is_filtered },
                { .key = "Enter", .label = "详情", .action = [this] { m_change_list.ToggleDetails(); }, .priority = 2 },
                { .key = "y", .label = "复制路径", .action = [this] { copySelectedPath(); }, .priority = 1, .available = has_selection },
                { .key = "o", .label = "打开位置", .action = [this] { showSelectedChange(); }, .priority = 1, .available = has_selection },
                { .key = "End", .label = "最新", .action = [this] { m_change_list.FollowLatest(); }, .priority = 3 },
                { .key = "s", .label = "设置", .action = [this] { openSettings(); }, .priority = 5 },
                { .key = "q", .label = "退出", .action = [this] { m_on_quit(); }, .priority = 5 },
            };
        }

        std::vector<KeyHint> filterHints()
        {
            std::vector<KeyHint> hints;
            hints.push_back({ .key = "Enter", .label = "确定", .action = [this] { m_editing_filter = false; }, .priority = 1 });
            hints.push_back({ .key = "Esc", .label = "清除", .action = [this] { cancelFilterEdit(); }, .priority = 2 });
            return hints;
        }

        ftxui::Component makeFilterInput()
        {
            ftxui::InputOption option;
            option.placeholder = "输入路径中的文字";
            option.multiline = false;
            option.on_change = [this] {
                m_change_list.SetPathFilter(m_filter_text);
            };
            option.transform = [](ftxui::InputState state) {
                if (state.is_placeholder) {
                    state.element |= ftxui::dim;
                }
                return state.element;
            };
            // The input stays outside the component tree: MainWindow passes it the
            // keys while the filter is edited, and a component without a parent
            // counts as focused, so it shows its cursor.
            return ftxui::Input(&m_filter_text, std::move(option));
        }

        void cancelFilterEdit()
        {
            m_filter_text.clear();
            m_change_list.SetPathFilter({});
            m_editing_filter = false;
        }

        void clearFilters()
        {
            m_filter_text.clear();
            m_change_list.ClearFilters();
        }

        void copySelectedPath()
        {
            auto const* change{ m_change_list.SelectedChange() };
            if (change == nullptr) {
                return;
            }
            m_notice_failed = !copy_to_clipboard(change->absolute_path);
            m_notice = m_notice_failed ? "无法复制路径" : "已复制路径";
        }

        void showSelectedChange()
        {
            auto const* change{ m_change_list.SelectedChange() };
            if (change == nullptr) {
                return;
            }
            m_notice_failed = !core::show_in_explorer(change->absolute_path);
            m_notice = m_notice_failed ? "无法打开资源管理器" : "已在资源管理器中打开";
        }

        void switchGroup(std::ptrdiff_t delta)
        {
            auto const group_count{ m_session.GroupCount() };
            if (group_count <= 1) {
                return;
            }
            auto group_index{ m_selected_group };
            if (delta < 0) {
                group_index = group_index == 0 ? group_count - 1 : group_index - 1;
            } else {
                group_index = (group_index + 1) % group_count;
            }
            selectGroup(group_index);
        }

        void selectGroup(std::size_t group_index)
        {
            if (group_index == m_selected_group) {
                return;
            }
            m_selected_group = group_index;
            m_filter_text.clear();
            m_editing_filter = false;
            m_change_list.SetGroup(group_index);
        }

        void openSettings()
        {
            m_group_count_before_settings = m_session.GroupCount();
            m_settings_window->Open(m_selected_group);
            m_page = SETTINGS_PAGE;
        }

        void closeSettings(std::size_t group_index, bool groups_changed)
        {
            m_page = MAIN_PAGE;
            group_index = std::min(group_index, m_session.GroupCount() - 1);
            if (group_index != m_selected_group ||
                groups_changed ||
                m_session.GroupCount() != m_group_count_before_settings) {
                m_selected_group = group_index;
                m_filter_text.clear();
                m_editing_filter = false;
                m_change_list.SetGroup(group_index);
            }
        }
    };

} // namespace file_monitor::tui

#undef FILE_MONITOR_STRINGIFY
#undef FILE_MONITOR_STRINGIFY_IMPL
