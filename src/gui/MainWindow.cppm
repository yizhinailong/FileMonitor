module;

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

export module file_monitor.gui:main_window;

import std;
import file_monitor.core;
export import :drop;
export import :settings_window;
import :change_table;
import :error_text;
import :style;
import :widgets;

namespace file_monitor::gui {
    namespace {

        constexpr auto ADD_DIRECTORY_LABEL{ "添加文件夹…" };
        constexpr auto SETTINGS_LABEL{ "设置" };
        constexpr auto COPY_PATH_LABEL{ "复制路径" };
        constexpr auto SHOW_IN_EXPLORER_LABEL{ "打开位置" };
        constexpr auto CLEAR_FILTERS_LABEL{ "清除过滤" };
        constexpr auto FILTER_HINT{ "过滤路径 (Ctrl+F)" };
        constexpr auto FILTER_WIDTH{ 220.0F };
        constexpr auto GROUP_TREE_TITLE{ "配置组" };
        constexpr auto ADD_GROUP_LABEL{ "添加" };
        constexpr auto GROUP_TREE_WIDTH{ 240.0F };
        constexpr auto DELETE_GROUP_POPUP{ "删除配置组###DeleteGroup" };
        constexpr auto NOTICE_DURATION{ std::chrono::seconds{ 3 } };

        struct MonitorState {
            std::string_view text;
            ImVec4 color;
        };

        MonitorState monitor_state(core::MonitorSession const& session, std::size_t group_index)
        {
            if (session.GroupConfiguration(group_index).directories.empty()) {
                return { "未监控", warning_color() };
            }
            if (!session.MonitorError(group_index).empty()) {
                return { "出错", error_color() };
            }
            return { "监控中", success_color() };
        }

        std::string directory_summary(core::ConfigurationGroup const& configuration)
        {
            if (configuration.excluded_directories.empty()) {
                return std::format("{} 个文件夹", configuration.directories.size());
            }
            return std::format(
                "{} 个文件夹，排除 {} 个",
                configuration.directories.size(),
                configuration.excluded_directories.size());
        }

        std::string size_description(core::FileChange const& change)
        {
            // Directories have no size.
            if (change.size == "-") {
                return "文件夹";
            }
            return std::format("大小 {}", change.size);
        }

        // A label and a path that can be selected with the mouse but not
        // edited. A path longer than `width` loses its beginning and is shown
        // in full in a tooltip.
        void draw_path_field(
            char const* id,
            std::string_view label,
            std::string const& path,
            float width)
        {
            auto const& style{ ImGui::GetStyle() };
            ImGui::AlignTextToFramePadding();
            draw_disabled_text(label);
            ImGui::SameLine();

            auto const field_width{ width - text_width(label) - style.ItemSpacing.x };
            auto text{ path };
            ImGui::SetNextItemWidth(field_width);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{});
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 0.0F, style.FramePadding.y });
            ImGui::InputText(id, &text, ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_ElideLeft);
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            if (text_width(path) > field_width) {
                ImGui::SetItemTooltip("%s", path.c_str());
            }
        }

        // A filled circle as high as a line of text, in place of an icon.
        void draw_dot(ImVec4 const& color)
        {
            auto const height{ ImGui::GetFrameHeight() };
            auto const radius{ ImGui::GetFontSize() * 0.25F };
            auto const position{ ImGui::GetCursorScreenPos() };
            ImGui::GetWindowDrawList()->AddCircleFilled(
                { position.x + radius, position.y + height * 0.5F },
                radius,
                ImGui::GetColorU32(color));
            ImGui::Dummy({ radius * 2.0F, height });
        }

    } // namespace

    // The window content from top to bottom: a toolbar, the session errors if
    // there are any, the change table, the details of the selected change and
    // a status bar.
    export class MainWindow final {
    public:
        [[nodiscard]] SettingsWindow& Settings()
        {
            return m_settings_window;
        }

        // Takes the new changes from the monitor and writes them to the log;
        // returns whether Render() has something new to show. Call this also
        // while the window is minimized and Render() is not.
        [[nodiscard]] bool Update()
        {
            auto const update{ m_session.Update() };
            auto const directories_selected{ m_settings_window.Update() };
            auto const notice_ended{ !m_notice.empty() && std::chrono::steady_clock::now() >= m_notice_end };
            if (notice_ended) {
                m_notice.clear();
            }
            return update.changes_added || update.errors_changed || directories_selected || notice_ended;
        }

        void Render()
        {
            m_change_table.Refresh();

            auto const* viewport{ ImGui::GetMainViewport() };
            ImGui::SetNextWindowPos(viewport->WorkPos);
            ImGui::SetNextWindowSize(viewport->WorkSize);

            constexpr auto WINDOW_FLAGS = ImGuiWindowFlags_NoDecoration |
                ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_NoBringToFrontOnFocus;

            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
            ImGui::Begin("FileMonitorMainWindow", nullptr, WINDOW_FLAGS);
            ImGui::PopStyleVar(2);

            handleShortcuts();

            ImGui::BeginChild(
                "GroupTree",
                { GROUP_TREE_WIDTH, 0.0F },
                ImGuiChildFlags_Borders,
                ImGuiWindowFlags_NoScrollbar);
            renderGroupTree();
            ImGui::EndChild();

            ImGui::SameLine();
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ 0.0F, 0.0F });
            ImGui::BeginChild("MainPane", { 0.0F, 0.0F });
            renderToolbar();
            renderErrors();
            auto const& style{ ImGui::GetStyle() };
            auto const status_bar_height{ ImGui::GetFrameHeight() + style.ItemSpacing.y };
            if (m_change_table.RowCount() == 0) {
                renderEmptyState({ 0.0F, -status_bar_height });
            } else {
                // A row of the height of a button for the summary and one for each
                // path of the selected change.
                auto const* selected_change{ m_change_table.SelectedChange() };
                auto const renamed{ selected_change != nullptr && !selected_change->previous_absolute_path.empty() };
                auto const details_row_count{ renamed ? 3.0F : 2.0F };
                auto const details_height{
                    ImGui::GetFrameHeight() * details_row_count +
                    style.ItemSpacing.y * (details_row_count - 1.0F) +
                    style.WindowPadding.y * 2.0F
                };
                run(m_change_table.Render(
                    { 0.0F, -(details_height + style.ItemSpacing.y + status_bar_height) }));
                renderDetails(details_height);
            }
            renderStatusBar();
            ImGui::EndChild();
            ImGui::PopStyleVar();

            m_settings_window.Render(m_session);
            ImGui::End();
        }

        // Opens the settings with the dropped folders added to the monitored
        // ones, or adds them to the list of the open settings they fell on.
        void DropFiles(std::vector<DroppedFile> const& files)
        {
            if (files.empty()) {
                return;
            }
            if (m_settings_window.IsOpen()) {
                m_settings_window.DropFiles(files);
                return;
            }

            std::error_code error;
            std::vector<std::filesystem::path> directories;
            for (auto const& file : files) {
                if (std::filesystem::is_directory(file.path, error)) {
                    directories.push_back(file.path);
                }
            }
            if (directories.empty()) {
                showNotice("只能拖入文件夹", true);
                return;
            }
            m_settings_window.OpenWithDirectories(
                m_selected_group,
                m_session.GroupConfiguration(m_selected_group),
                std::move(directories));
            showNotice("拖入的文件夹已加入监控列表，保存后生效");
        }

    private:
        void renderGroupTree()
        {
            auto const title{ std::format("{}（{}）", GROUP_TREE_TITLE, m_session.GroupCount()) };
            ImGui::AlignTextToFramePadding();
            draw_text(title);
            auto const add_width{ button_width(ADD_GROUP_LABEL) };
            align_right(add_width);
            if (ImGui::Button(ADD_GROUP_LABEL)) {
                addGroup();
            }
            ImGui::SetItemTooltip("新建配置组");
            ImGui::Separator();

            ImGui::BeginChild("Groups", { 0.0F, 0.0F });
            for (auto index{ std::size_t{ 0 } }; index < m_session.GroupCount(); ++index) {
                renderGroupNode(index);
            }
            ImGui::EndChild();

            if (std::exchange(m_open_delete_popup, false)) {
                ImGui::OpenPopup(DELETE_GROUP_POPUP);
            }
            renderDeleteGroupPopup();
        }

        void renderGroupNode(std::size_t group_index)
        {
            auto const& group{ m_session.GroupConfiguration(group_index) };
            ImGui::PushID(static_cast<int>(group_index));

            if (m_renaming_group == group_index) {
                renderGroupRenameInput();
                ImGui::PopID();
                return;
            }

            auto flags{ ImGuiTreeNodeFlags_OpenOnArrow |
                        ImGuiTreeNodeFlags_SpanAvailWidth |
                        ImGuiTreeNodeFlags_DefaultOpen };
            if (group_index == m_selected_group) {
                flags |= ImGuiTreeNodeFlags_Selected;
            }

            auto const text_color{
                has_session_errors(m_session, group_index) ?
                    error_color() :
                    (group.directories.empty() ?
                         ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) :
                         ImGui::GetStyleColorVec4(ImGuiCol_Text))
            };
            ImGui::PushStyleColor(ImGuiCol_Text, text_color);
            auto const open{ ImGui::TreeNodeEx("##Group", flags, "%s", group.name.c_str()) };
            ImGui::PopStyleColor();

            auto const tooltip{ std::format("{}\n右键重命名或删除", directory_summary(group)) };
            ImGui::SetItemTooltip("%s", tooltip.c_str());

            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
                selectGroup(group_index);
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                selectGroup(group_index);
            }
            if (ImGui::BeginPopupContextItem("##GroupMenu")) {
                if (ImGui::MenuItem("重命名")) {
                    startRename(group_index);
                }
                if (ImGui::MenuItem("打开日志文件夹")) {
                    openGroupLogDirectory(group_index);
                }
                ImGui::Separator();
                auto const can_remove{ m_session.GroupCount() > 1 };
                if (ImGui::MenuItem("删除配置组", nullptr, false, can_remove)) {
                    requestRemoveGroup(group_index);
                }
                if (!can_remove) {
                    ImGui::SetItemTooltip("至少保留一个配置组");
                }
                ImGui::EndPopup();
            }

            if (open) {
                renderGroupDirectories(group_index);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }

        void renderGroupRenameInput()
        {
            ImGui::SetNextItemWidth(-1.0F);
            if (m_focus_rename) {
                ImGui::SetKeyboardFocusHere();
                m_focus_rename = false;
            }
            auto const submitted{ ImGui::InputText(
                "##Rename",
                &m_rename_text,
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll) };
            auto const cancelled{ ImGui::IsKeyPressed(ImGuiKey_Escape, false) };
            if (cancelled) {
                cancelRename();
            } else if (submitted || ImGui::IsItemDeactivated()) {
                commitRename();
            }
            if (!m_rename_error.empty()) {
                render_error(m_rename_error);
            }
        }

        void renderGroupDirectories(std::size_t group_index)
        {
            auto const& directories{ m_session.GroupConfiguration(group_index).directories };
            if (directories.empty()) {
                draw_disabled_text("尚未添加文件夹");
                return;
            }

            for (auto const [directory_index, directory] : std::views::enumerate(directories)) {
                ImGui::PushID(static_cast<int>(directory_index));

                auto const path_text{ core::utils::path_to_utf8(directory) };
                auto const directory_name{ directory.filename() };
                auto const name_text{
                    directory_name.empty() ?
                        path_text :
                        core::utils::path_to_utf8(directory_name)
                };
                auto flags{ ImGuiTreeNodeFlags_Leaf |
                            ImGuiTreeNodeFlags_NoTreePushOnOpen |
                            ImGuiTreeNodeFlags_SpanAvailWidth };
                if (group_index == m_selected_group && m_filter_text == path_text) {
                    flags |= ImGuiTreeNodeFlags_Selected;
                }

                ImGui::TreeNodeEx("##Directory", flags, "%s", name_text.c_str());
                if (ImGui::IsItemClicked()) {
                    selectGroup(group_index);
                    m_filter_text = path_text;
                    applyPathFilter();
                }
                ImGui::SetItemTooltip("%s", path_text.c_str());
                ImGui::PopID();
            }
        }

        void renderDeleteGroupPopup()
        {
            if (!m_group_to_remove) {
                return;
            }
            if (!ImGui::BeginPopupModal(
                    DELETE_GROUP_POPUP,
                    nullptr,
                    ImGuiWindowFlags_AlwaysAutoResize)) {
                m_group_to_remove.reset();
                return;
            }

            auto const& group{ m_session.GroupConfiguration(*m_group_to_remove) };
            ImGui::Text("确定删除配置组「%s」吗？", group.name.c_str());
            draw_disabled_text("只删除配置，不会删除监控的文件夹。");
            ImGui::Separator();

            if (ImGui::Button("删除", { 120.0F, 0.0F })) {
                if (removeRequestedGroup()) {
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("取消", { 120.0F, 0.0F })) {
                m_group_to_remove.reset();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        void openGroupLogDirectory(std::size_t group_index)
        {
            auto const log_directory{ m_session.LogDirectory(group_index) };
            if (core::show_in_explorer(core::utils::path_to_utf8(log_directory))) {
                showNotice("已打开日志文件夹");
            } else {
                showNotice("无法打开日志文件夹", true);
            }
        }

        void renderToolbar()
        {
            std::array<std::size_t, core::FILE_CHANGE_STATUS_COUNT> counts{};
            for (auto const& change : m_session.Changes(m_selected_group)) {
                ++counts[static_cast<std::size_t>(std::to_underlying(change.status))];
            }

            auto const& style{ ImGui::GetStyle() };
            auto const row_width{ ImGui::GetContentRegionAvail().x };
            auto const settings_width{ button_width(SETTINGS_LABEL) };
            auto const statuses_width{
                row_width - FILTER_WIDTH - settings_width - style.ItemSpacing.x * 4.0F
            };

            ImGui::SetNextItemWidth(FILTER_WIDTH);
            if (m_focus_filter) {
                ImGui::SetKeyboardFocusHere();
                m_focus_filter = false;
            }
            if (ImGui::InputTextWithHint(
                    "##Filter",
                    FILTER_HINT,
                    &m_filter_text,
                    ImGuiInputTextFlags_EscapeClearsAll)) {
                applyPathFilter();
            }
            ImGui::SameLine();

            // The status counts toggle their status. A hidden status loses its
            // color. The area is clipped in front of the settings button when the
            // window is narrow.
            auto& filter{ m_change_table.Filter() };
            auto const statuses_start{ ImGui::GetCursorScreenPos() };
            ImGui::PushClipRect(
                statuses_start,
                { statuses_start.x + std::max(statuses_width, 0.0F), statuses_start.y + ImGui::GetFrameHeight() },
                true);
            ImGui::AlignTextToFramePadding();
            for (auto const status : core::FILE_CHANGE_STATUSES) {
                auto const shows{ filter.ShowsStatus(status) };
                ImGui::PushStyleColor(
                    ImGuiCol_TextLink,
                    shows ? file_change_status_color(status) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                auto const label{ std::format(
                    "{} {}",
                    core::file_change_status_text(status),
                    counts[static_cast<std::size_t>(std::to_underlying(status))]) };
                if (ImGui::TextLink(label.c_str())) {
                    filter.ToggleStatus(status);
                    m_change_table.Refresh();
                }
                ImGui::SetItemTooltip(shows ? "点击隐藏这一类变更" : "点击显示这一类变更");
                ImGui::PopStyleColor();
                ImGui::SameLine(0.0F, style.ItemSpacing.x * 2.0F);
            }
            ImGui::PopClipRect();

            align_right(settings_width);
            if (ImGui::Button(SETTINGS_LABEL)) {
                openSettings();
            }
        }

        void renderErrors()
        {
            if (!has_session_errors(m_session, m_selected_group)) {
                return;
            }
            if (ImGui::BeginChild("Errors", { 0.0F, 0.0F }, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
                render_session_errors(m_session, m_selected_group);
            }
            ImGui::EndChild();
        }

        // Takes the place of the change table and the details while the table
        // has no rows.
        void renderEmptyState(ImVec2 size)
        {
            if (ImGui::BeginChild("NoChanges", size, ImGuiChildFlags_Borders)) {
                auto const monitoring{ !m_session.GroupConfiguration(m_selected_group).directories.empty() };
                auto const filtered{ !m_session.Changes(m_selected_group).empty() };
                std::string_view message;
                if (filtered) {
                    message = "没有符合过滤条件的变更";
                } else if (monitoring) {
                    message = "正在监控，还没有文件变更";
                } else {
                    message = "尚未添加监控文件夹";
                }
                auto const shows_button{ filtered || !monitoring };
                auto const button_height{ shows_button ? ImGui::GetFrameHeightWithSpacing() : 0.0F };
                auto const free_height{ ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeight() - button_height };
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(free_height * 0.5F, 0.0F));

                align_center(text_width(message));
                draw_disabled_text(message);
                if (filtered) {
                    align_center(button_width(CLEAR_FILTERS_LABEL));
                    if (ImGui::Button(CLEAR_FILTERS_LABEL)) {
                        clearFilters();
                    }
                } else if (!monitoring) {
                    align_center(button_width(ADD_DIRECTORY_LABEL));
                    if (ImGui::Button(ADD_DIRECTORY_LABEL)) {
                        openSettings();
                    }
                }
            }
            ImGui::EndChild();
        }

        void renderDetails(float height)
        {
            auto const& style{ ImGui::GetStyle() };
            auto const* change{ m_change_table.SelectedChange() };
            if (ImGui::BeginChild("Details", { 0.0F, height }, ImGuiChildFlags_Borders) && change == nullptr) {
                std::string_view const hint{ "选择一条变更，查看它完整的时间和路径" };
                auto const free_height{ ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeight() };
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(free_height * 0.5F, 0.0F));
                align_center(text_width(hint));
                draw_disabled_text(hint);
            } else if (change != nullptr) {
                // The buttons stay at the right edge and the texts are cut off in
                // front of them when the window is narrow.
                auto const row_start{ ImGui::GetCursorPos() };
                auto const row_position{ ImGui::GetCursorScreenPos() };
                auto const row_width{ ImGui::GetContentRegionAvail().x };
                auto const buttons_width{
                    button_width(COPY_PATH_LABEL) + style.ItemSpacing.x + button_width(SHOW_IN_EXPLORER_LABEL)
                };
                auto const texts_width{ row_width - buttons_width - style.ItemSpacing.x * 2.0F };
                ImGui::PushClipRect(
                    row_position,
                    { row_position.x + texts_width, row_position.y + ImGui::GetFrameHeight() },
                    true);
                ImGui::AlignTextToFramePadding();
                ImGui::PushStyleColor(ImGuiCol_Text, file_change_status_color(change->status));
                draw_text(core::file_change_status_text(change->status));
                ImGui::PopStyleColor();
                ImGui::SameLine(0.0F, style.ItemSpacing.x * 2.0F);
                draw_text(core::file_change_event_time(*change));
                ImGui::SameLine(0.0F, style.ItemSpacing.x * 2.0F);
                draw_text(size_description(*change));
                if (auto const creation_time{ core::file_change_creation_time(*change) }; !creation_time.empty()) {
                    ImGui::SameLine(0.0F, style.ItemSpacing.x * 2.0F);
                    draw_text(std::format("创建于 {}", creation_time));
                }
                ImGui::PopClipRect();

                ImGui::SameLine(row_start.x + row_width - buttons_width);
                if (ImGui::Button(COPY_PATH_LABEL)) {
                    run(ChangeAction::CopyPath);
                }
                ImGui::SetItemTooltip("Ctrl+C");
                ImGui::SameLine();
                if (ImGui::Button(SHOW_IN_EXPLORER_LABEL)) {
                    run(ChangeAction::ShowInExplorer);
                }
                ImGui::SetItemTooltip("在资源管理器中显示，也可以双击这条变更");

                if (change->previous_absolute_path.empty()) {
                    draw_path_field("##Path", "路径", change->absolute_path, row_width);
                } else {
                    draw_path_field("##PreviousPath", "原路径", change->previous_absolute_path, row_width);
                    draw_path_field("##Path", "新路径", change->absolute_path, row_width);
                }
            }
            ImGui::EndChild();
        }

        void renderStatusBar()
        {
            auto const& style{ ImGui::GetStyle() };
            auto const state{ monitor_state(m_session, m_selected_group) };
            ImGui::AlignTextToFramePadding();
            draw_dot(state.color);
            ImGui::SameLine(0.0F, style.ItemInnerSpacing.x * 1.5F);
            draw_text(state.text);
            ImGui::SameLine(0.0F, style.ItemSpacing.x * 2.0F);
            draw_disabled_text(directory_summary(m_session.GroupConfiguration(m_selected_group)));
            if (!m_notice.empty()) {
                ImGui::SameLine(0.0F, style.ItemSpacing.x * 2.0F);
                ImGui::PushStyleColor(ImGuiCol_Text, m_notice_failed ? error_color() : success_color());
                draw_text(m_notice);
                ImGui::PopStyleColor();
            }

            if (m_change_table.RowCount() == 0) {
                return;
            }
            auto const count_text{
                m_change_table.Filter().IsActive() ?
                    std::format(
                        "显示 {} / {} 条变更",
                        m_change_table.RowCount(),
                        m_session.Changes(m_selected_group).size()) :
                    std::format("{} 条变更", m_change_table.RowCount())
            };
            ImGui::SameLine();
            if (m_change_table.FollowsLatest()) {
                auto const follow_text{ count_text + "    跟随最新" };
                align_right(text_width(follow_text));
                draw_disabled_text(follow_text);
                return;
            }

            // The part after "###" identifies the button while its label changes.
            auto const new_change_count{ m_change_table.NewChangeCount() };
            auto const latest_label{
                new_change_count > 0 ?
                    std::format("↓ {} 条新变更###Latest", new_change_count) :
                    std::string{ "↓ 回到最新###Latest" }
            };
            align_right(text_width(count_text) + style.ItemSpacing.x * 2.0F + button_width(latest_label.c_str()));
            draw_disabled_text(count_text);
            ImGui::SameLine(0.0F, style.ItemSpacing.x * 2.0F);
            if (ImGui::Button(latest_label.c_str())) {
                m_change_table.ScrollToLatest();
            }
        }

        void handleShortcuts()
        {
            // A letter only counts as a shortcut while no text is being typed;
            // Dear ImGui sees to that.
            if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C) || ImGui::Shortcut(ImGuiKey_Y)) {
                run(ChangeAction::CopyPath);
            }
            if (ImGui::Shortcut(ImGuiKey_O)) {
                run(ChangeAction::ShowInExplorer);
            }
            // The focused table handles End itself by moving to its last row, so
            // the key is only looked at here, not taken.
            auto const focused{ ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) };
            if (focused && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_End, false)) {
                m_change_table.ScrollToLatest();
            }

            // The rest only counts while no text is being typed.
            if (ImGui::GetIO().WantTextInput) {
                return;
            }
            if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_F) || ImGui::IsKeyPressed(ImGuiKey_Slash, false)) {
                m_focus_filter = true;
            }
            for (auto const [index, status] : std::views::enumerate(core::FILE_CHANGE_STATUSES)) {
                if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_1 + index), false)) {
                    m_change_table.Filter().ToggleStatus(status);
                    m_change_table.Refresh();
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_0, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                clearFilters();
            }
        }

        void applyPathFilter()
        {
            m_change_table.Filter().SetPathText(m_filter_text);
            m_change_table.Refresh();
        }

        void clearFilters()
        {
            m_filter_text.clear();
            m_change_table.Filter().Clear();
            m_change_table.Refresh();
        }

        // Does what was asked for with the selected change, if there is one.
        void run(ChangeAction action)
        {
            auto const* change{ m_change_table.SelectedChange() };
            if (change == nullptr) {
                return;
            }
            switch (action) {
                case ChangeAction::None:
                    break;
                case ChangeAction::CopyPath:
                    ImGui::SetClipboardText(change->absolute_path.c_str());
                    showNotice("已复制路径");
                    break;
                case ChangeAction::CopyPreviousPath:
                    ImGui::SetClipboardText(change->previous_absolute_path.c_str());
                    showNotice("已复制原路径");
                    break;
                case ChangeAction::ShowInExplorer:
                    if (core::show_in_explorer(change->absolute_path)) {
                        showNotice("已在资源管理器中打开");
                    } else {
                        showNotice("无法打开资源管理器", true);
                    }
                    break;
                case ChangeAction::FilterDirectory:
                    m_filter_text = std::string{ core::directory_text(change->absolute_path) };
                    applyPathFilter();
                    showNotice("只看这个文件夹");
                    break;
            }
        }

        void showNotice(std::string_view text, bool failed = false)
        {
            m_notice = text;
            m_notice_failed = failed;
            m_notice_end = std::chrono::steady_clock::now() + NOTICE_DURATION;
        }

        void openSettings()
        {
            m_settings_window.Open(
                m_selected_group,
                m_session.GroupConfiguration(m_selected_group));
        }

        void selectGroup(std::size_t group_index)
        {
            if (group_index == m_selected_group) {
                return;
            }
            m_selected_group = group_index;
            m_filter_text.clear();
            m_change_table.SetGroup(group_index);
            m_change_table.Refresh();
        }

        void addGroup()
        {
            auto const group_index{ m_session.GroupCount() };
            if (!m_session.AddGroup()) {
                showNotice(m_session.ConfigurationError(), true);
                return;
            }
            m_selected_group = group_index;
            m_filter_text.clear();
            m_change_table.SetGroup(group_index);
            m_change_table.Refresh();
            startRename(group_index);
        }

        void startRename(std::size_t group_index)
        {
            m_renaming_group = group_index;
            m_rename_text = m_session.GroupConfiguration(group_index).name;
            m_rename_error.clear();
            m_focus_rename = true;
        }

        void commitRename()
        {
            if (!m_renaming_group) {
                return;
            }
            if (!m_session.RenameGroup(*m_renaming_group, m_rename_text)) {
                m_rename_error = m_session.ConfigurationError();
                return;
            }
            m_renaming_group.reset();
            m_rename_error.clear();
            showNotice("已重命名配置组");
        }

        void cancelRename()
        {
            m_renaming_group.reset();
            m_rename_text.clear();
            m_rename_error.clear();
        }

        void requestRemoveGroup(std::size_t group_index)
        {
            m_group_to_remove = group_index;
            m_open_delete_popup = true;
        }

        [[nodiscard]] bool removeRequestedGroup()
        {
            if (!m_group_to_remove) {
                return false;
            }
            auto const group_index{ *m_group_to_remove };
            if (!m_session.RemoveGroup(group_index)) {
                return false;
            }
            m_group_to_remove.reset();

            if (m_renaming_group) {
                if (*m_renaming_group == group_index) {
                    cancelRename();
                } else if (*m_renaming_group > group_index) {
                    --*m_renaming_group;
                }
            }

            auto selected_group{ m_selected_group };
            if (selected_group > group_index) {
                --selected_group;
            }
            selected_group = std::min(selected_group, m_session.GroupCount() - 1);
            m_selected_group = selected_group;
            m_filter_text.clear();
            m_change_table.SetGroup(selected_group);
            m_change_table.Refresh();
            showNotice("已删除配置组");
            return true;
        }

        core::MonitorSession m_session;
        ChangeTable m_change_table{ m_session, 0 };
        SettingsWindow m_settings_window;
        std::size_t m_selected_group{ 0 };
        std::optional<std::size_t> m_renaming_group;
        std::optional<std::size_t> m_group_to_remove;
        std::string m_rename_text;
        std::string m_rename_error;
        bool m_focus_rename{ false };
        bool m_open_delete_popup{ false };
        // The outcome of the last action, shown in the status bar for a few
        // seconds.
        std::string m_notice;
        bool m_notice_failed{ false };
        std::chrono::steady_clock::time_point m_notice_end;
        // The text of the filter box; the table filters by it as it changes.
        std::string m_filter_text;
        bool m_focus_filter{ false };
    };

} // namespace file_monitor::gui
