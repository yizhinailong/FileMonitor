export module file_monitor.tui:settings_window;

import std;
import file_monitor.core;
import ftxui;
import :directory_list;
import :group_bar;
import :key_hint_bar;
import :path_completion;
import :widgets;

namespace file_monitor::tui {

    namespace {

        constexpr auto GAP{ 2 };
        constexpr std::string_view UNSAVED_GROUP_MESSAGE{ "有未保存的修改，先保存或取消" };

        bool is_click(ftxui::Event event)
        {
            return event.is_mouse() &&
                event.mouse().button == ftxui::Mouse::Left &&
                event.mouse().motion == ftxui::Mouse::Pressed;
        }

    } // namespace

    // The settings page shows the configuration groups as tabs, the monitored
    // and the excluded directories of the selected group, and one input that
    // adds a directory to either list or renames the group.
    export class SettingsWindow final : public ftxui::ComponentBase {
    public:
        SettingsWindow(
            core::MonitorSession& session,
            std::function<void(std::size_t, bool)> on_close)
            : m_session{ session },
              m_on_close{ std::move(on_close) },
              m_monitored_list{ m_pending_configuration.directories, "监控文件夹" },
              m_excluded_list{ m_pending_configuration.excluded_directories, "不监控文件夹" },
              m_input_field{ makeInputField() },
              m_list_hints{ listHints() },
              m_input_hints{ inputHints() },
              m_rename_hints{ renameHints() } {}

        void Open(std::size_t group_index)
        {
            m_groups_changed = false;
            loadGroup(std::min(group_index, m_session.GroupCount() - 1));
            m_focus = m_pending_configuration.directories.empty() ? Focus::Input : Focus::Monitored;
            m_target = Focus::Monitored;
        }

        ftxui::Element OnRender() override
        {
            auto const width{ page_width() };
            auto title{
                hasUnsavedChanges() ?
                    ftxui::text("有未保存的修改") | ftxui::color(ftxui::Color::Yellow) :
                    ftxui::emptyElement()
            };
            ftxui::Elements rows{
                ftxui::hbox({ ftxui::text("设置") | ftxui::bold, ftxui::filler(), std::move(title) }),
                renderGroupBar(width),
                ftxui::separatorLight(),
            };
            if (has_session_errors(m_session, m_group_index)) {
                rows.push_back(session_error_text(m_session, m_group_index));
                rows.push_back(ftxui::separatorLight());
            }
            rows.push_back(m_monitored_list.Render(m_focus == Focus::Monitored, width) | ftxui::flex);
            rows.push_back(ftxui::separatorLight());
            rows.push_back(m_excluded_list.Render(m_focus == Focus::Excluded, width) | ftxui::flex);
            rows.push_back(ftxui::separatorLight());
            rows.push_back(renderInputLine());
            if (!m_completions.empty()) {
                auto const candidates{
                    m_completions | std::views::join_with(std::string_view{ "  " }) | std::ranges::to<std::string>()
                };
                rows.push_back(
                    ftxui::hbox({
                        ftxui::text(std::format("{} 个匹配：", m_completions.size())),
                        ftxui::text(candidates),
                    }) |
                    ftxui::dim);
            }
            rows.push_back(error_text(m_input_error));
            rows.push_back(ftxui::separatorLight());
            rows.push_back(renderFooter(width));
            return page(ftxui::vbox(std::move(rows)));
        }

        bool OnEvent(ftxui::Event event) override
        {
            m_cancel_requested = false;
            auto const user_input{ is_user_input(event) };
            if (user_input) {
                m_message.clear();
            }
            auto const handled{ handleEvent(std::move(event)) };
            // Anything but a second Esc withdraws the request to discard changes.
            if (user_input && !m_cancel_requested) {
                m_confirm_discard = false;
            }
            return handled;
        }

        // The page handles its keys itself and has no focusable children, so
        // the container of MainWindow only passes it keys if it says so.
        [[nodiscard]] bool Focusable() const override
        {
            return true;
        }

    private:
        enum class Focus {
            Monitored,
            Excluded,
            Input,
        };

        core::MonitorSession& m_session;
        std::function<void(std::size_t, bool)> m_on_close;
        std::size_t m_group_index{ 0 };
        core::ConfigurationGroup m_pending_configuration;
        DirectoryList m_monitored_list;
        DirectoryList m_excluded_list;
        GroupBar m_group_bar;
        Focus m_focus{ Focus::Monitored };
        // The list that the input adds to.
        Focus m_target{ Focus::Monitored };
        std::string m_input;
        int m_input_cursor{ 0 };
        std::string m_input_error;
        // The directories that the last Tab press could complete the input
        // with.
        std::vector<std::string> m_completions;
        ftxui::Component m_input_field;
        ftxui::Box m_input_box{ .x_min = 0, .x_max = -1, .y_min = 0, .y_max = -1 };
        bool m_renaming_group{ false };
        bool m_confirm_discard{ false };
        bool m_cancel_requested{ false };
        bool m_groups_changed{ false };
        std::string m_message;
        KeyHintBar m_list_hints;
        KeyHintBar m_input_hints;
        KeyHintBar m_rename_hints;

        bool handleEvent(ftxui::Event event)
        {
            if (event == ftxui::Event::CtrlS) {
                if (m_renaming_group) {
                    commitRename();
                    if (m_renaming_group) {
                        return true;
                    }
                }
                save();
                return true;
            }
            if (m_renaming_group) {
                return onRenameEvent(std::move(event));
            }
            if (is_click(event) && onClick(event)) {
                return true;
            }
            return m_focus == Focus::Input ? onInputEvent(std::move(event)) : onListEvent(std::move(event));
        }

        bool onRenameEvent(ftxui::Event event)
        {
            if (event == ftxui::Event::Escape) {
                cancelRename();
                return true;
            }
            if (event == ftxui::Event::Return) {
                commitRename();
                return true;
            }
            if (event.is_mouse()) {
                return false;
            }
            return m_input_field->OnEvent(std::move(event));
        }

        bool onListEvent(ftxui::Event event)
        {
            if (event == ftxui::Event::Escape) {
                cancel();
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
            if (event == ftxui::Event::Character('n')) {
                addGroup();
                return true;
            }
            if (event == ftxui::Event::Character('r')) {
                startRename();
                return true;
            }
            if (event == ftxui::Event::Character('x')) {
                removeGroup();
                return true;
            }
            if (event == ftxui::Event::Tab || event == ftxui::Event::TabReverse) {
                switchList();
                return true;
            }
            if (event == ftxui::Event::Character('a') || event == ftxui::Event::Insert) {
                focusInput();
                return true;
            }
            if (event == ftxui::Event::Delete || event == ftxui::Event::Character('d')) {
                removeSelectedDirectory();
                return true;
            }
            if (event.is_mouse()) {
                return m_monitored_list.OnEvent(event) || m_excluded_list.OnEvent(event);
            }
            return targetList().OnEvent(std::move(event));
        }

        bool onInputEvent(ftxui::Event event)
        {
            if (event == ftxui::Event::Escape) {
                focusList();
                return true;
            }
            if (event == ftxui::Event::Return) {
                addInputDirectory();
                return true;
            }
            if (event == ftxui::Event::Tab) {
                completeInput();
                return true;
            }
            if (event.is_mouse()) {
                return m_monitored_list.OnEvent(event) || m_excluded_list.OnEvent(event);
            }
            return m_input_field->OnEvent(std::move(event));
        }

        bool onClick(ftxui::Event event)
        {
            auto& hints{ activeHints() };
            if (hints.OnEvent(event)) {
                return true;
            }
            auto const& mouse{ event.mouse() };
            if (auto const group_index{ m_group_bar.ClickedGroup(mouse.x, mouse.y) }) {
                selectGroup(*group_index);
                return true;
            }
            if (m_monitored_list.OnClick(mouse.x, mouse.y)) {
                m_focus = m_target = Focus::Monitored;
                return true;
            }
            if (m_excluded_list.OnClick(mouse.x, mouse.y)) {
                m_focus = m_target = Focus::Excluded;
                return true;
            }
            if (m_input_box.Contain(mouse.x, mouse.y)) {
                focusInput();
                return true;
            }
            return false;
        }

        ftxui::Element renderGroupBar(int width)
        {
            auto const title{ std::string{ "配置组 " } };
            auto const title_width{ ftxui::string_width(title) };
            return ftxui::hbox({
                ftxui::text(title) | ftxui::bold,
                m_group_bar.Render(m_session, m_group_index, std::max(width - title_width, 0)) | ftxui::xflex,
            });
        }

        ftxui::Element renderInputLine()
        {
            auto label{
                m_renaming_group ?
                    ftxui::text("配置组名称 > ") | ftxui::bold :
                    ftxui::text(std::format("添加到{} > ", targetList().Title())) | ftxui::bold
            };
            auto input{
                m_focus == Focus::Input ?
                    m_input_field->Render() :
                    ftxui::text("按 a 输入文件夹路径") | ftxui::dim
            };
            return ftxui::hbox({ std::move(label), std::move(input) | ftxui::flex }) |
                ftxui::reflect(m_input_box);
        }

        ftxui::Element renderFooter(int width)
        {
            auto const status{
                m_confirm_discard ?
                    std::string{ "有未保存的修改，再按 Esc 放弃" } :
                    m_message
            };
            auto& hints{ activeHints() };
            auto const hints_width{ std::max(width - ftxui::string_width(status) - GAP, 0) };
            return ftxui::hbox({
                hints.Render(hints_width),
                ftxui::filler(),
                ftxui::text(status) | ftxui::color(ftxui::Color::Yellow),
            });
        }

        KeyHintBar& activeHints()
        {
            if (m_renaming_group) {
                return m_rename_hints;
            }
            return m_focus == Focus::Input ? m_input_hints : m_list_hints;
        }

        std::vector<KeyHint> listHints()
        {
            auto const has_directories{ [this] { return !targetList().Directories().empty(); } };
            auto const has_groups{ [this] { return m_session.GroupCount() > 1; } };
            return {
                { .key = "↑↓", .label = "选择", .priority = 3 },
                { .key = "[/]", .label = "切换组", .action = [this] { switchGroup(1); }, .priority = 2, .available = has_groups },
                { .key = "n", .label = "新建组", .action = [this] { addGroup(); }, .priority = 2 },
                { .key = "r", .label = "重命名组", .action = [this] { startRename(); }, .priority = 1 },
                { .key = "x", .label = "删除组", .action = [this] { removeGroup(); }, .priority = 1, .available = has_groups },
                { .key = "Tab", .label = "切换列表", .action = [this] { switchList(); }, .priority = 2 },
                { .key = "a", .label = "添加", .action = [this] { focusInput(); }, .priority = 5 },
                { .key = "Delete", .label = "删除", .action = [this] { removeSelectedDirectory(); }, .priority = 4, .available = has_directories },
                { .key = "Ctrl+S", .label = "保存", .action = [this] { save(); }, .priority = 5 },
                { .key = "Esc", .label = "取消", .action = [this] { cancel(); }, .priority = 5 },
            };
        }

        std::vector<KeyHint> inputHints()
        {
            std::vector<KeyHint> hints;
            hints.push_back({ .key = "Enter", .label = "添加", .action = [this] { addInputDirectory(); }, .priority = 5 });
            hints.push_back({ .key = "Tab", .label = "补全", .action = [this] { completeInput(); }, .priority = 3 });
            hints.push_back({ .key = "Esc", .label = "返回列表", .action = [this] { focusList(); }, .priority = 4 });
            hints.push_back({ .key = "Ctrl+S", .label = "保存", .action = [this] { save(); }, .priority = 5 });
            return hints;
        }

        std::vector<KeyHint> renameHints()
        {
            return {
                { .key = "Enter", .label = "确定", .action = [this] { commitRename(); }, .priority = 5 },
                {   .key = "Esc", .label = "取消", .action = [this] { cancelRename(); }, .priority = 5 },
            };
        }

        ftxui::Component makeInputField()
        {
            ftxui::InputOption option;
            option.placeholder = "输入文件夹路径，相对路径从当前工作目录算起";
            option.multiline = false;
            option.cursor_position = &m_input_cursor;
            option.on_change = [this] {
                m_input_error.clear();
                m_completions.clear();
            };
            option.transform = [](ftxui::InputState state) {
                if (state.is_placeholder) {
                    state.element |= ftxui::dim;
                }
                return state.element;
            };
            // Like the filter input of the main view, the input stays outside the
            // component tree and receives the keys while the input is focused.
            return ftxui::Input(&m_input, std::move(option));
        }

        DirectoryList& targetList()
        {
            return m_target == Focus::Excluded ? m_excluded_list : m_monitored_list;
        }

        void focusInput()
        {
            if (m_focus != Focus::Input) {
                m_target = m_focus;
                m_focus = Focus::Input;
            }
        }

        void focusList()
        {
            m_focus = m_target;
            m_input.clear();
            m_input_cursor = 0;
            m_input_error.clear();
            m_completions.clear();
        }

        void switchList()
        {
            m_target = m_target == Focus::Monitored ? Focus::Excluded : Focus::Monitored;
            if (m_focus != Focus::Input) {
                m_focus = m_target;
            }
        }

        void addInputDirectory()
        {
            auto& directories{
                m_target == Focus::Excluded ?
                    m_pending_configuration.excluded_directories :
                    m_pending_configuration.directories
            };
            auto const result{ core::add_directory_input(directories, m_input) };
            if (!result) {
                m_input_error = result.error();
                return;
            }

            m_input.clear();
            m_input_cursor = 0;
            m_input_error.clear();
            m_completions.clear();
            targetList().SelectLast();
            refreshWarnings();
        }

        void completeInput()
        {
            auto completion{ complete_directory_path(m_input) };
            if (!completion.matched) {
                m_input_error = "没有以此开头的文件夹";
                m_completions.clear();
                return;
            }
            // Assigning the text directly does not run on_change, which would
            // clear the candidates again.
            m_input = std::move(completion.text);
            m_input_cursor = static_cast<int>(m_input.size());
            m_input_error.clear();
            m_completions = std::move(completion.candidates);
        }

        void removeSelectedDirectory()
        {
            targetList().RemoveSelected();
            refreshWarnings();
        }

        void switchGroup(std::ptrdiff_t delta)
        {
            auto const group_count{ m_session.GroupCount() };
            if (group_count <= 1) {
                return;
            }
            auto group_index{ m_group_index };
            if (delta < 0) {
                group_index = group_index == 0 ? group_count - 1 : group_index - 1;
            } else {
                group_index = (group_index + 1) % group_count;
            }
            selectGroup(group_index);
        }

        void selectGroup(std::size_t group_index)
        {
            if (group_index == m_group_index) {
                return;
            }
            if (hasUnsavedChanges()) {
                m_message = UNSAVED_GROUP_MESSAGE;
                return;
            }
            loadGroup(group_index);
        }

        void loadGroup(std::size_t group_index)
        {
            m_group_index = group_index;
            m_pending_configuration = m_session.GroupConfiguration(group_index);
            m_monitored_list.Reset();
            m_excluded_list.Reset();
            m_input.clear();
            m_input_cursor = 0;
            m_input_error.clear();
            m_completions.clear();
            m_renaming_group = false;
            m_confirm_discard = false;
            m_cancel_requested = false;
            m_message.clear();
            refreshWarnings();
        }

        void addGroup()
        {
            if (hasUnsavedChanges()) {
                m_message = UNSAVED_GROUP_MESSAGE;
                return;
            }
            if (!m_session.AddGroup()) {
                m_message = m_session.ConfigurationError();
                return;
            }
            m_groups_changed = true;
            loadGroup(m_session.GroupCount() - 1);
            startRename();
        }

        void removeGroup()
        {
            if (hasUnsavedChanges()) {
                m_message = UNSAVED_GROUP_MESSAGE;
                return;
            }
            if (m_session.GroupCount() <= 1) {
                m_message = "至少保留一个配置组";
                return;
            }
            auto const group_index{ m_group_index };
            if (!m_session.RemoveGroup(group_index)) {
                m_message = m_session.ConfigurationError();
                return;
            }
            m_groups_changed = true;
            loadGroup(std::min(group_index, m_session.GroupCount() - 1));
            m_message = "已删除配置组";
        }

        void startRename()
        {
            if (hasUnsavedChanges()) {
                m_message = UNSAVED_GROUP_MESSAGE;
                return;
            }
            m_renaming_group = true;
            m_input = m_pending_configuration.name;
            m_input_cursor = static_cast<int>(m_input.size());
            m_input_error.clear();
            m_completions.clear();
            m_focus = Focus::Input;
        }

        void commitRename()
        {
            if (!m_session.RenameGroup(m_group_index, m_input)) {
                m_input_error = m_session.ConfigurationError();
                return;
            }
            m_pending_configuration.name = m_session.GroupConfiguration(m_group_index).name;
            m_renaming_group = false;
            m_input.clear();
            m_input_cursor = 0;
            m_input_error.clear();
            m_completions.clear();
            m_focus = m_target;
            refreshWarnings();
        }

        void cancelRename()
        {
            m_renaming_group = false;
            m_input.clear();
            m_input_cursor = 0;
            m_input_error.clear();
            m_completions.clear();
            m_focus = m_target;
        }

        void refreshWarnings()
        {
            m_monitored_list.SetWarnings(core::monitored_directory_warnings(m_pending_configuration));
            m_excluded_list.SetWarnings(core::excluded_directory_warnings(m_pending_configuration));
        }

        [[nodiscard]] bool hasUnsavedChanges() const
        {
            return m_pending_configuration != m_session.GroupConfiguration(m_group_index);
        }

        void save()
        {
            if (m_session.SaveGroupConfiguration(m_group_index, m_pending_configuration)) {
                m_on_close(m_group_index, m_groups_changed);
            }
        }

        // Closes the page, or with unsaved changes first asks to press Esc
        // again.
        void cancel()
        {
            if (hasUnsavedChanges() && !m_confirm_discard) {
                m_confirm_discard = true;
                m_cancel_requested = true;
                return;
            }
            m_on_close(m_group_index, m_groups_changed);
        }
    };

} // namespace file_monitor::tui
