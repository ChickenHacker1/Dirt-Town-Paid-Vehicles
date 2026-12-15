#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace linked_runs {
inline constexpr std::string_view record_prefix = "paid_vehicles:run1:";

struct Run {
    std::string group;
    std::string id;
    unsigned number = 0;
};

std::optional<Run> decode(std::string_view record);
std::string encode(const Run& run);
std::vector<Run> list(const std::filesystem::path& map, std::string_view group);
Run create(const std::filesystem::path& map, std::string_view group);
std::optional<Run> saved_run(const std::filesystem::path& save);
void select_pending(std::filesystem::path map, Run run);
void clear_pending();
std::optional<Run> take_pending(const std::filesystem::path& map, std::string_view group);
} // namespace linked_runs
