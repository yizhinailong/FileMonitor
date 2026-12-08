export module file_monitor.core:monitor_session;

import std;
export import :configuration;
export import :file_system;
import :change_logger;
import :directory_monitor;
import :utils;

namespace file_monitor::core {
    namespace {

        constexpr auto MAX_FILE_CHANGES{ std::size_t{ 1000 } };
        constexpr auto CONFIG_FILE_NAME{ "config.json" };

    } // namespace

    export struct MonitorUpdate {
        bool changes_added{ false };
        bool errors_changed{ false };
    };

    export class MonitorSession final {
    public:
        MonitorSession()
            : m_data_directory{ utils::data_directory() }
        {
            auto configuration{ load_configuration(m_data_directory / CONFIG_FILE_NAME) };
            if (configuration) {
                for (auto& group : configuration->groups) {
                    m_groups.push_back(
                        std::make_unique<GroupState>(m_data_directory, std::move(group)));
                }
            } else {
                m_configuration_error = std::move(configuration.error());
                m_groups.push_back(
                    std::make_unique<GroupState>(
                        m_data_directory,
                        ConfigurationGroup{
                            .name = next_group_name(
                                std::span<ConfigurationGroup const>{}) }));
            }
            for (auto& group : m_groups) {
                startMonitor(*group);
            }
        }

        MonitorUpdate Update()
        {
            MonitorUpdate update;

            for (auto& group : m_groups) {
                auto changes{ group->monitor.TakeChanges() };
                if (!changes.empty()) {
                    auto const log_result{ group->logger.Write(changes) };
                    auto log_error{ log_result ? std::string{} : log_result.error() };
                    update.errors_changed = update.errors_changed || log_error != group->log_error;
                    group->log_error = std::move(log_error);

                    group->changes.append_range(changes | std::views::as_rvalue);
                    if (group->changes.size() > MAX_FILE_CHANGES) {
                        auto const excess_count{ group->changes.size() - MAX_FILE_CHANGES };
                        group->changes.erase(
                            group->changes.begin(),
                            group->changes.begin() + static_cast<std::ptrdiff_t>(excess_count));
                        group->first_change_sequence += excess_count;
                    }
                    update.changes_added = true;
                }

                auto monitor_error{ group->monitor.TakeError() };
                if (!monitor_error.empty()) {
                    group->monitor_error = std::move(monitor_error);
                    update.errors_changed = true;
                }
            }
            return update;
        }

        [[nodiscard]] std::size_t GroupCount() const
        {
            return m_groups.size();
        }

        [[nodiscard]] ConfigurationGroup const& GroupConfiguration(std::size_t group_index) const
        {
            return m_groups[group_index]->configuration;
        }

        [[nodiscard]] ConfigurationGroup const& CurrentConfiguration() const
        {
            return GroupConfiguration(0);
        }

        [[nodiscard]] std::span<FileChange const> Changes(std::size_t group_index) const
        {
            return m_groups[group_index]->changes;
        }

        [[nodiscard]] std::span<FileChange const> Changes() const
        {
            return Changes(0);
        }

        // Sequence number of Changes().front(); the change at index i has
        // number FirstChangeSequence() + i. A change keeps its number while it
        // stays in the list, and numbers are never reused, not even after the
        // monitor restarts and clears the list.
        [[nodiscard]] std::uint64_t FirstChangeSequence(std::size_t group_index) const
        {
            return m_groups[group_index]->first_change_sequence;
        }

        [[nodiscard]] std::uint64_t FirstChangeSequence() const
        {
            return FirstChangeSequence(0);
        }

        [[nodiscard]] std::filesystem::path LogDirectory(std::size_t group_index) const
        {
            return group_log_directory(
                m_data_directory,
                GroupConfiguration(group_index).name);
        }

        [[nodiscard]] std::string const& ConfigurationError() const
        {
            return m_configuration_error;
        }

        [[nodiscard]] std::string const& MonitorError(std::size_t group_index) const
        {
            return m_groups[group_index]->monitor_error;
        }

        [[nodiscard]] std::string const& MonitorError() const
        {
            return MonitorError(0);
        }

        [[nodiscard]] std::string const& LogError(std::size_t group_index) const
        {
            return m_groups[group_index]->log_error;
        }

        [[nodiscard]] std::string const& LogError() const
        {
            return LogError(0);
        }

        [[nodiscard]] bool SaveGroupConfiguration(
            std::size_t group_index,
            ConfigurationGroup configuration)
        {
            auto configuration_set{ configurationSet() };
            configuration_set.groups[group_index] = std::move(configuration);

            auto const name_result{
                normalize_group_name(
                    configuration_set.groups[group_index].name,
                    std::span<ConfigurationGroup const>{ configuration_set.groups },
                    group_index)
            };
            if (!name_result) {
                m_configuration_error = name_result.error();
                return false;
            }
            configuration_set.groups[group_index].name = std::move(*name_result);

            auto const save_result{
                save_configuration(m_data_directory / CONFIG_FILE_NAME, configuration_set)
            };
            if (!save_result) {
                m_configuration_error = save_result.error();
                return false;
            }
            m_configuration_error.clear();

            auto& group{ *m_groups[group_index] };
            auto const directories_changed{
                group.configuration.directories !=
                    configuration_set.groups[group_index].directories ||
                group.configuration.excluded_directories !=
                    configuration_set.groups[group_index].excluded_directories
            };
            group.configuration = std::move(configuration_set.groups[group_index]);
            group.logger.SetLogDirectory(
                group_log_directory(m_data_directory, group.configuration.name));
            if (directories_changed) {
                startMonitor(group);
            }
            return true;
        }

        [[nodiscard]] bool SaveConfiguration(ConfigurationGroup configuration)
        {
            return SaveGroupConfiguration(0, std::move(configuration));
        }

        [[nodiscard]] bool AddGroup()
        {
            auto configuration_set{ configurationSet() };
            auto group_configuration{ ConfigurationGroup{
                .name = next_group_name(
                    std::span<ConfigurationGroup const>{ configuration_set.groups }) } };
            configuration_set.groups.push_back(group_configuration);

            auto const save_result{
                save_configuration(m_data_directory / CONFIG_FILE_NAME, configuration_set)
            };
            if (!save_result) {
                m_configuration_error = save_result.error();
                return false;
            }
            m_configuration_error.clear();

            m_groups.push_back(
                std::make_unique<GroupState>(
                    m_data_directory,
                    std::move(configuration_set.groups.back())));
            startMonitor(*m_groups.back());
            return true;
        }

        [[nodiscard]] bool RemoveGroup(std::size_t group_index)
        {
            if (m_groups.size() <= 1) {
                m_configuration_error = "至少保留一个配置组";
                return false;
            }

            auto configuration_set{ configurationSet() };
            configuration_set.groups.erase(
                configuration_set.groups.begin() + static_cast<std::ptrdiff_t>(group_index));
            auto const save_result{
                save_configuration(m_data_directory / CONFIG_FILE_NAME, configuration_set)
            };
            if (!save_result) {
                m_configuration_error = save_result.error();
                return false;
            }
            m_configuration_error.clear();

            m_groups.erase(m_groups.begin() + static_cast<std::ptrdiff_t>(group_index));
            return true;
        }

        [[nodiscard]] bool RenameGroup(std::size_t group_index, std::string name)
        {
            auto configuration{ GroupConfiguration(group_index) };
            configuration.name = std::move(name);
            return SaveGroupConfiguration(group_index, std::move(configuration));
        }

    private:
        struct GroupState {
            ConfigurationGroup configuration;
            std::vector<FileChange> changes;
            std::uint64_t first_change_sequence{ 0 };
            DirectoryMonitor monitor;
            ChangeLogger logger;
            std::string monitor_error;
            std::string log_error;

            GroupState(
                std::filesystem::path const& data_directory,
                ConfigurationGroup group_configuration) : configuration{ std::move(group_configuration) }, logger{ group_log_directory(data_directory, configuration.name) } {}
        };

        [[nodiscard]] Configuration configurationSet() const
        {
            Configuration configuration;
            configuration.groups.reserve(m_groups.size());
            for (auto const& group : m_groups) {
                configuration.groups.push_back(group->configuration);
            }
            return configuration;
        }

        void startMonitor(GroupState& group)
        {
            group.first_change_sequence += group.changes.size();
            group.changes.clear();
            group.monitor_error.clear();

            // Writing the change log must not produce change events of its own.
            auto excluded_directories{ group.configuration.excluded_directories };
            excluded_directories.emplace_back(m_data_directory);
            group.monitor.Start(group.configuration.directories, excluded_directories);
        }

        std::filesystem::path m_data_directory;
        std::vector<std::unique_ptr<GroupState>> m_groups;
        std::string m_configuration_error;
    };

} // namespace file_monitor::core
