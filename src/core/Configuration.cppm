export module file_monitor.core:configuration;

import std;
import nlohmann.json;
import :utils;

namespace file_monitor::core {

    export struct ConfigurationGroup {
        std::string name;
        std::vector<std::filesystem::path> directories;
        std::vector<std::filesystem::path> excluded_directories;

        bool operator==(ConfigurationGroup const&) const = default;
    };

    export struct Configuration {
        std::vector<ConfigurationGroup> groups;

        bool operator==(Configuration const&) const = default;
    };

    namespace {

        constexpr std::string_view DEFAULT_GROUP_NAME{ "配置组" };
        constexpr std::string_view INVALID_FILE_NAME_CHARACTERS{ "<>:\"/\\|?*" };
        constexpr std::array RESERVED_FILE_NAMES{
            "CON",
            "PRN",
            "AUX",
            "NUL",
            "COM1",
            "COM2",
            "COM3",
            "COM4",
            "COM5",
            "COM6",
            "COM7",
            "COM8",
            "COM9",
            "LPT1",
            "LPT2",
            "LPT3",
            "LPT4",
            "LPT5",
            "LPT6",
            "LPT7",
            "LPT8",
            "LPT9",
            "CONIN$",
            "CONOUT$",
        };

        char ascii_lower(char character)
        {
            if (character >= 'A' && character <= 'Z') {
                return static_cast<char>(character - 'A' + 'a');
            }
            return character;
        }

        bool names_equal(std::string_view left, std::string_view right)
        {
            return std::ranges::equal(
                left,
                right,
                [](char left_character, char right_character) {
                    return ascii_lower(left_character) == ascii_lower(right_character);
                });
        }

        std::string_view trimmed(std::string_view text)
        {
            constexpr std::string_view WHITESPACE{ " \t\r\n" };
            auto const start{ text.find_first_not_of(WHITESPACE) };
            if (start == std::string_view::npos) {
                return {};
            }
            auto const end{ text.find_last_not_of(WHITESPACE) };
            return text.substr(start, end - start + 1);
        }

        bool is_reserved_file_name(std::string_view name)
        {
            auto const dot{ name.find('.') };
            auto const base{ name.substr(0, dot) };
            return std::ranges::any_of(
                RESERVED_FILE_NAMES,
                [base](char const* reserved) {
                    return names_equal(base, reserved);
                });
        }

        std::string group_log_name(std::string_view name)
        {
            std::string log_name;
            log_name.reserve(name.size());
            for (auto const character : name) {
                auto const byte{ static_cast<unsigned char>(character) };
                if (byte < 0x20 || INVALID_FILE_NAME_CHARACTERS.contains(character)) {
                    log_name.push_back('_');
                } else {
                    log_name.push_back(character);
                }
            }
            while (!log_name.empty() && (log_name.back() == ' ' || log_name.back() == '.')) {
                log_name.pop_back();
            }
            if (log_name.empty()) {
                log_name = DEFAULT_GROUP_NAME;
            }
            if (is_reserved_file_name(log_name)) {
                log_name.insert(log_name.begin(), '_');
            }
            return log_name;
        }

        // Directories are stored as absolute paths without a trailing separator,
        // so a relative input does not depend on the working directory of a later
        // run and "C:\a\" is not added next to "C:\a".
        std::filesystem::path normalize_directory(std::filesystem::path directory)
        {
            std::error_code absolute_error;
            auto absolute_directory{ std::filesystem::absolute(directory, absolute_error) };
            if (!absolute_error) {
                directory = std::move(absolute_directory);
            }
            directory = directory.lexically_normal();
            if (directory.has_relative_path() && !directory.has_filename()) {
                directory = directory.parent_path();
            }
            return directory;
        }

    } // namespace

    export std::string next_group_name(std::span<ConfigurationGroup const> groups)
    {
        for (auto number{ std::size_t{ 1 } };; ++number) {
            auto name{ std::format("{} {}", DEFAULT_GROUP_NAME, number) };
            auto const is_used{
                std::ranges::any_of(groups, [&name](ConfigurationGroup const& group) {
                    return names_equal(name, group.name);
                })
            };
            if (!is_used) {
                return name;
            }
        }
    }

    export std::expected<std::string, std::string> normalize_group_name(
        std::string_view name,
        std::span<ConfigurationGroup const> groups,
        std::size_t editing_index)
    {
        auto const trimmed_name{ trimmed(name) };
        if (trimmed_name.empty()) {
            return std::unexpected{ "配置组名称不能为空" };
        }

        auto const log_name{ group_log_name(trimmed_name) };
        for (auto const [index, group] : std::views::enumerate(groups)) {
            if (static_cast<std::size_t>(index) == editing_index) {
                continue;
            }
            if (names_equal(trimmed_name, group.name)) {
                return std::unexpected{
                    std::format("配置组名称「{}」已存在", trimmed_name)
                };
            }
            if (names_equal(log_name, group_log_name(group.name))) {
                return std::unexpected{
                    std::format(
                        "配置组名称「{}」的日志文件夹与「{}」相同",
                        trimmed_name,
                        group.name)
                };
            }
        }
        return std::string{ trimmed_name };
    }

    export std::filesystem::path group_log_directory(
        std::filesystem::path const& data_directory,
        std::string_view group_name)
    {
        return data_directory / "logs" / utils::utf8_to_path(group_log_name(group_name));
    }

    export bool add_directory(
        std::vector<std::filesystem::path>& directories,
        std::filesystem::path directory)
    {
        directory = normalize_directory(std::move(directory));
        auto const is_added{
            std::ranges::any_of(directories, [&directory](std::filesystem::path const& added) {
                return utils::paths_equal(added, directory);
            })
        };
        if (is_added) {
            return false;
        }

        directories.emplace_back(std::move(directory));
        return true;
    }

    export std::expected<void, std::string> add_directory_input(
        std::vector<std::filesystem::path>& directories,
        std::string_view input)
    {
        if (input.empty()) {
            return std::unexpected{ "请输入文件夹路径" };
        }

        std::filesystem::path directory;
        try {
            directory = utils::utf8_to_path(input);
        } catch (std::exception const& error) {
            return std::unexpected{ "文件夹路径无效：" + std::string{ error.what() } };
        }

        std::error_code check_error;
        auto const is_directory{ std::filesystem::is_directory(directory, check_error) };
        if (check_error) {
            return std::unexpected{ "检查文件夹失败：" + check_error.message() };
        }
        if (!is_directory) {
            return std::unexpected{ "路径不是存在的文件夹" };
        }
        if (!add_directory(directories, std::move(directory))) {
            return std::unexpected{ "该文件夹已添加" };
        }
        return {};
    }

    namespace {

        std::string config_error(
            std::string_view operation,
            std::filesystem::path const& config_path,
            std::string_view detail)
        {
            return std::format(
                "{} {}：{}",
                operation,
                utils::path_to_utf8(config_path),
                detail);
        }

        std::expected<void, std::string> load_directories(
            nlohmann::json const& config_data,
            std::string_view key,
            std::vector<std::filesystem::path>& directories,
            bool required)
        {
            auto const directory_values{ config_data.find(key) };
            if (directory_values == config_data.end()) {
                if (required) {
                    return std::unexpected{ std::format("{} 必须是数组", key) };
                }
                return {};
            }
            if (!directory_values->is_array()) {
                return std::unexpected{ std::format("{} 必须是数组", key) };
            }

            for (auto const& directory_value : *directory_values) {
                if (!directory_value.is_string()) {
                    return std::unexpected{
                        std::format("{} 中的文件夹路径必须是字符串", key)
                    };
                }

                auto const& directory_text{ directory_value.get_ref<std::string const&>() };
                if (directory_text.empty()) {
                    return std::unexpected{
                        std::format("{} 中的文件夹路径不能为空", key)
                    };
                }

                add_directory(directories, utils::utf8_to_path(directory_text));
            }
            return {};
        }

        std::expected<ConfigurationGroup, std::string> load_group(
            nlohmann::json const& group_data,
            std::string_view group_key)
        {
            if (!group_data.is_object()) {
                return std::unexpected{ std::format("{} 必须是对象", group_key) };
            }

            auto const name_value{ group_data.find("name") };
            if (name_value == group_data.end() || !name_value->is_string()) {
                return std::unexpected{ std::format("{} 的 name 必须是字符串", group_key) };
            }

            ConfigurationGroup group;
            group.name = name_value->get<std::string>();

            auto const directories_result{
                load_directories(group_data, "directories", group.directories, true)
            };
            if (!directories_result) {
                return std::unexpected{
                    std::format("{}：{}", group_key, directories_result.error())
                };
            }
            auto const excluded_directories_result{
                load_directories(
                    group_data,
                    "excluded_directories",
                    group.excluded_directories,
                    false)
            };
            if (!excluded_directories_result) {
                return std::unexpected{
                    std::format("{}：{}", group_key, excluded_directories_result.error())
                };
            }
            return group;
        }

        std::string monitored_directory_warning(
            std::vector<std::filesystem::path> const& directories,
            std::size_t index)
        {
            auto const& directory{ directories[index] };
            std::error_code status_error;
            auto const status{ std::filesystem::status(directory, status_error) };
            if (status.type() == std::filesystem::file_type::not_found) {
                return "不存在";
            }
            if (status_error) {
                return "无法访问";
            }
            if (!std::filesystem::is_directory(status)) {
                return "不是文件夹";
            }
            for (auto const [other_index, other] : std::views::enumerate(directories)) {
                if (static_cast<std::size_t>(other_index) != index &&
                    utils::path_is_within(directory, other)) {
                    return "已在其他监控文件夹中";
                }
            }
            return {};
        }

    } // namespace

    export std::expected<Configuration, std::string> load_configuration(
        std::filesystem::path const& config_path)
    {
        std::error_code exists_error;
        auto const config_exists{ std::filesystem::exists(config_path, exists_error) };
        if (exists_error) {
            return std::unexpected{
                config_error("检查配置文件失败", config_path, exists_error.message())
            };
        }
        if (!config_exists) {
            return Configuration{
                .groups = { ConfigurationGroup{
                    .name = std::format("{} 1", DEFAULT_GROUP_NAME) } }
            };
        }

        std::ifstream input{ config_path, std::ios::binary };
        if (!input) {
            return std::unexpected{ config_error("打开配置文件失败", config_path, "无法读取") };
        }

        // nlohmann::json brace initialization would wrap the parsed value in an array.
        auto const config_data = nlohmann::json::parse(input, nullptr, false);
        if (input.bad()) {
            return std::unexpected{ config_error("读取配置文件失败", config_path, "读取错误") };
        }
        if (config_data.is_discarded()) {
            return std::unexpected{ config_error("解析配置文件失败", config_path, "JSON 格式无效") };
        }
        if (!config_data.is_object()) {
            return std::unexpected{ config_error("解析配置文件失败", config_path, "根节点必须是对象") };
        }

        Configuration configuration;
        auto const groups_value{ config_data.find("groups") };
        if (groups_value != config_data.end()) {
            if (!groups_value->is_array()) {
                return std::unexpected{
                    config_error("解析配置文件失败", config_path, "groups 必须是数组")
                };
            }
            if (groups_value->empty()) {
                return std::unexpected{
                    config_error("解析配置文件失败", config_path, "groups 不能为空")
                };
            }

            for (auto const [index, group_value] : std::views::enumerate(*groups_value)) {
                auto const group_key{ std::format("groups[{}]", index) };
                auto group{ load_group(group_value, group_key) };
                if (!group) {
                    return std::unexpected{
                        config_error("解析配置文件失败", config_path, group.error())
                    };
                }

                auto const name_result{
                    normalize_group_name(
                        group->name,
                        std::span<ConfigurationGroup const>{ configuration.groups },
                        static_cast<std::size_t>(index))
                };
                if (!name_result) {
                    return std::unexpected{
                        config_error(
                            "解析配置文件失败",
                            config_path,
                            std::format("{}：{}", group_key, name_result.error()))
                    };
                }
                group->name = std::move(*name_result);
                configuration.groups.push_back(std::move(*group));
            }
            return configuration;
        }

        if (config_data.contains("directories")) {
            ConfigurationGroup group{
                .name = next_group_name(std::span<ConfigurationGroup const>{})
            };
            auto const directories_result{
                load_directories(config_data, "directories", group.directories, true)
            };
            if (!directories_result) {
                return std::unexpected{
                    config_error("解析配置文件失败", config_path, directories_result.error())
                };
            }
            auto const excluded_directories_result{
                load_directories(
                    config_data,
                    "excluded_directories",
                    group.excluded_directories,
                    false)
            };
            if (!excluded_directories_result) {
                return std::unexpected{
                    config_error(
                        "解析配置文件失败",
                        config_path,
                        excluded_directories_result.error())
                };
            }
            configuration.groups.push_back(std::move(group));
            return configuration;
        }

        return std::unexpected{
            config_error("解析配置文件失败", config_path, "缺少 groups 或 directories")
        };
    }

    export std::expected<void, std::string> save_configuration(
        std::filesystem::path const& config_path,
        Configuration const& configuration)
    {
        auto const parent_path{ config_path.parent_path() };
        if (!parent_path.empty()) {
            std::error_code create_error;
            std::filesystem::create_directories(parent_path, create_error);
            if (create_error) {
                return std::unexpected{
                    config_error("创建配置目录失败", parent_path, create_error.message())
                };
            }
        }

        auto groups_data{ nlohmann::json::array() };
        for (auto const& group : configuration.groups) {
            nlohmann::json group_data;
            group_data["name"] = group.name;
            group_data["directories"] = group.directories |
                std::views::transform(utils::path_to_utf8) |
                std::ranges::to<std::vector<std::string>>();
            group_data["excluded_directories"] = group.excluded_directories |
                std::views::transform(utils::path_to_utf8) |
                std::ranges::to<std::vector<std::string>>();
            groups_data.push_back(std::move(group_data));
        }

        nlohmann::json config_data;
        config_data["groups"] = std::move(groups_data);

        std::ofstream output{ config_path, std::ios::binary | std::ios::trunc };
        if (!output) {
            return std::unexpected{ config_error("打开配置文件失败", config_path, "无法写入") };
        }
        output << config_data.dump(4) << '\n';
        output.close();
        if (!output) {
            return std::unexpected{ config_error("保存配置文件失败", config_path, "写入错误") };
        }
        return {};
    }

    // Why a directory of the configuration has no effect, one entry per
    // directory; an empty entry means the directory is fine. A monitored
    // directory has none if it cannot be read as a directory or lies in another
    // monitored directory, an excluded directory if it lies in no monitored
    // directory. Both look at the file system, so call them when the
    // configuration changes rather than for every frame.
    export std::vector<std::string> monitored_directory_warnings(
        ConfigurationGroup const& configuration)
    {
        auto const& directories{ configuration.directories };
        std::vector<std::string> warnings;
        warnings.reserve(directories.size());
        for (auto index{ std::size_t{ 0 } }; index < directories.size(); ++index) {
            warnings.push_back(monitored_directory_warning(directories, index));
        }
        return warnings;
    }

    export std::vector<std::string> excluded_directory_warnings(
        ConfigurationGroup const& configuration)
    {
        std::vector<std::string> warnings;
        warnings.reserve(configuration.excluded_directories.size());
        for (auto const& directory : configuration.excluded_directories) {
            auto const is_monitored{
                std::ranges::any_of(
                    configuration.directories,
                    [&directory](std::filesystem::path const& monitored) {
                        return utils::path_is_within(directory, monitored);
                    })
            };
            warnings.emplace_back(is_monitored ? "" : "不在监控文件夹中，不起作用");
        }
        return warnings;
    }

} // namespace file_monitor::core
