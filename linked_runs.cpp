#define NOMINMAX
#include <windows.h>
#include <objbase.h>

#include "linked_runs.hpp"
#include "catalog.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#pragma comment(lib, "Ole32.lib")

namespace linked_runs {
namespace fs = std::filesystem;
namespace {
struct Pending { fs::path map; Run run; };
thread_local std::optional<Pending> pending;

fs::path directory(const fs::path& map, std::string_view group) {
    if (map.empty() || !valid_ownership_group(group)) throw std::runtime_error("Invalid linked map group");
    return map.parent_path().parent_path().parent_path() / L"career-overhaul-runs" / fs::u8path(group);
}

unsigned run_number(std::string_view text) {
    if (text.empty()) return 0;
    unsigned value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() ? value : 0;
}

std::string new_id() {
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) throw std::runtime_error("Could not assign a linked save ID");
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    const auto* bytes = reinterpret_cast<const unsigned char*>(&guid);
    for (size_t i = 0; i < sizeof(guid); ++i) {
        result.push_back(hex[bytes[i] >> 4]);
        result.push_back(hex[bytes[i] & 15]);
    }
    return result;
}
} // namespace

std::optional<Run> decode(std::string_view record) {
    if (record.substr(0, record_prefix.size()) != record_prefix) return {};
    record.remove_prefix(record_prefix.size());
    if (record.size() < 67 || record[32] != ':' || record[65] != ':') return {};
    const auto group = record.substr(0, 32);
    const auto id = record.substr(33, 32);
    const auto number = run_number(record.substr(66));
    if (!valid_ownership_group(group) || !valid_ownership_group(id) || !number) return {};
    return Run{std::string(group), std::string(id), number};
}

std::string encode(const Run& run) {
    return std::string(record_prefix) + run.group + ':' + run.id + ':' + std::to_string(run.number);
}

std::vector<Run> list(const fs::path& map, std::string_view group) {
    const auto path = directory(map, group);
    if (!fs::exists(path)) return {};
    std::vector<Run> result;
    for (const auto& entry : fs::directory_iterator(path)) {
        if (entry.path().extension() != L".run" || !entry.is_regular_file() || entry.file_size() > 128) continue;
        std::ifstream input(entry.path(), std::ios::binary);
        std::string record;
        if (!std::getline(input, record)) continue;
        auto run = decode(record);
        if (run && run->group == group && run->number == run_number(entry.path().stem().u8string()))
            result.push_back(std::move(*run));
    }
    std::sort(result.begin(), result.end(), [](const Run& a, const Run& b) { return a.number < b.number; });
    return result;
}

Run create(const fs::path& map, std::string_view group) {
    const auto path = directory(map, group);
    fs::create_directories(path);
    Run run{std::string(group), new_id(), 0};
    const auto existing = list(map, group);
    if (!existing.empty()) run.number = existing.back().number;
    const auto temp = path / fs::u8path(run.id + ".tmp");
    struct RemoveTemp {
        fs::path path;
        ~RemoveTemp() { std::error_code ignored; fs::remove(path, ignored); }
    } cleanup{temp};

    // Claim the next number without overwriting another run created by a concurrent launch.
    for (unsigned attempt = 0; attempt < 256; ++attempt) {
        if (++run.number == 0) break;
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        output << encode(run) << '\n';
        output.close();
        if (!output) throw std::runtime_error("Could not write the linked save record");
        const auto target = path / fs::u8path(std::to_string(run.number) + ".run");
        if (MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) return run;
        const auto error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
            throw std::system_error(error, std::system_category(), "Could not register the linked save");
    }
    throw std::runtime_error("Could not assign a linked save number");
}

std::optional<Run> saved_run(const fs::path& save) {
    std::ifstream input(save, std::ios::binary | std::ios::ate);
    if (!input) return {};
    const auto size = static_cast<std::streamoff>(input.tellg());
    if (size < 24) return {};
    input.seekg(0);
    char magic[8];
    if (!input.read(magic, sizeof(magic)) || std::string_view(magic, sizeof(magic)) != "DIGSAVEG") return {};

    // The native serializer writes the class strings near the end of the save.
    // Each string has a one-byte length in this size range.
    constexpr std::streamoff window = 1024 * 1024;
    const auto count = std::min(size, window);
    input.seekg(size - count);
    std::string tail(static_cast<size_t>(count), '\0');
    if (!input.read(tail.data(), count)) return {};
    size_t offset = tail.find(record_prefix, 1);
    while (offset != std::string::npos) {
        const auto length = static_cast<unsigned char>(tail[offset - 1]);
        if (length <= tail.size() - offset) {
            if (auto run = decode(std::string_view(tail).substr(offset, length))) return run;
        }
        offset = tail.find(record_prefix, offset + 1);
    }
    return {};
}

void select_pending(fs::path map, Run run) { pending = Pending{std::move(map), std::move(run)}; }
void clear_pending() { pending.reset(); }

std::optional<Run> take_pending(const fs::path& map, std::string_view group) {
    auto selection = std::exchange(pending, std::nullopt);
    if (!selection || selection->map != map || selection->run.group != group) return {};
    return std::move(selection->run);
}
} // namespace linked_runs
