#include <windows.h>
#include <winioctl.h>
#include "modloader.h"
#include "vendor/toml.hpp"
#include "workshop.hpp"
#include "../framework/session_log.hpp"
#include <algorithm>
#include <atomic>
#include <fstream>
#include <set>
#include <string_view>

namespace fs = std::filesystem;

namespace {
using framework::LogLevel;
const char mod[] = "paid_vehicles";

toml::table read_manifest(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return toml::parse(in, path.u8string());
}

bool contains_vehicle(const fs::path& folder, const toml::table& manifest) {
    const auto items = manifest["item"].as_array();
    if (!items) return false;
    for (const auto& item : *items) {
        auto file = fs::u8path(toml::node_view{item}["file"].value_or(std::string{}));
        if (file.has_parent_path() || file.has_root_path() || file.extension() != ".toml")
            continue;
        if (read_manifest(folder / file)["seat"].is_array()) return true;
    }
    return false;
}

struct JunctionData {
    DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
    WORD data_length{};
    WORD reserved{};
    WORD substitute_offset{};
    WORD substitute_length{};
    WORD print_offset{};
    WORD print_length{};
    wchar_t path[8000]{};
};
static_assert(offsetof(JunctionData, path) == 16);

void link_directory(const fs::path& path, const fs::path& target) {
    const auto display = fs::canonical(target).wstring();
    const auto substitute = display.rfind(L"\\\\", 0) == 0 ? L"\\??\\UNC\\" + display.substr(2)
                                                             : L"\\??\\" + display;
    JunctionData link;
    if (substitute.size() + display.size() + 2 > std::size(link.path))
        throw std::runtime_error("Workshop path is too long");
    link.substitute_length = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
    link.print_offset = link.substitute_length + sizeof(wchar_t);
    link.print_length = static_cast<WORD>(display.size() * sizeof(wchar_t));
    link.data_length = 8 + link.print_offset + link.print_length + sizeof(wchar_t);
    std::copy(substitute.begin(), substitute.end(), link.path);
    std::copy(display.begin(), display.end(), link.path + substitute.size() + 1);

    if (!fs::create_directory(path)) return;
    const auto handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    DWORD error = 0;
    if (handle == INVALID_HANDLE_VALUE) {
        error = GetLastError();
    } else {
        DWORD written{};
        if (!DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &link, 8 + link.data_length,
                             nullptr, 0, &written, nullptr)) error = GetLastError();
        CloseHandle(handle);
    }
    if (error) {
        RemoveDirectoryW(path.c_str());
        throw std::system_error(error, std::system_category(), "Cannot link Workshop vehicle mod");
    }
}

struct NativeString {
    const char* data;
    size_t size;
    char inline_storage[16];
};
static_assert(sizeof(NativeString) == 0x20);

struct NativeRoots {
    const NativeString* begin;
    const NativeString* end;
};

const MLApi* loader;
void* original_scan;
std::atomic<bool> scanned{false};

void report_import(const WorkshopSync& result) {
    framework::log(LogLevel::info, "workshop", "Workshop scan linked %zu mods with %zu warnings",
                   result.linked.size(), result.warnings.size());
    for (const auto& item : result.linked)
        framework::log(LogLevel::info, "workshop", "Linked %s", item.c_str());
    for (const auto& warning : result.warnings)
        framework::log(LogLevel::warning, "workshop", "%s", warning.c_str());
}

void* scan_native_mods(void* output, const NativeRoots* roots) {
    // This call runs on the game's scan path, before the official loader reads
    // its profile folder. The game still validates and admits each mod.
    try {
        if (roots && roots->begin && roots->begin != roots->end) {
            const auto& root = *roots->begin;
            const auto profile_mods = fs::u8path(std::string_view(root.data, root.size));
            wchar_t exe[32768];
            const DWORD length = GetModuleFileNameW(nullptr, exe, std::size(exe));
            if (length && length < std::size(exe) && profile_mods.filename() == L"mods") {
                auto steamapps = fs::path(exe).parent_path().parent_path().parent_path();
                report_import(sync_workshop_vehicles(profile_mods, steamapps / "workshop/content/5275590"));
                scanned = true;
            }
        }
    } catch (const std::exception& e) {
        framework::log(LogLevel::error, "workshop", "Workshop vehicle scan failed: %s", e.what());
    }
    using Scan = void* (*)(void*, const NativeRoots*);
    return reinterpret_cast<Scan>(original_scan)(output, roots);
}
} // namespace

WorkshopSync sync_workshop_vehicles(const fs::path& profile_mods, const fs::path& workshop) {
    WorkshopSync result;
    if (!fs::is_directory(profile_mods) || !fs::is_directory(workshop)) return result;

    std::set<std::string> local_ids;
    for (const auto& folder : fs::directory_iterator(profile_mods)) {
        const auto file = folder.path() / "mod.toml";
        if (!fs::is_regular_file(file)) continue;
        try {
            auto id = read_manifest(file)["id"].value<std::string>();
            if (id) local_ids.insert(*id);
        } catch (const std::exception&) {
            // Leave invalid local definitions for the game's normal diagnostics.
        }
    }
    // In the event of duplicate Workshop IDs, try folders in item-ID order.
    std::vector<fs::path> folders;
    for (const auto& folder : fs::directory_iterator(workshop)) {
        auto number = folder.path().filename().wstring();
        if (!number.empty() && number.find_first_not_of(L"0123456789") == number.npos &&
            fs::is_regular_file(folder.path() / "mod.toml")) folders.push_back(folder.path());
    }
    std::sort(folders.begin(), folders.end());
    for (const auto& folder : folders) {
        try {
            auto manifest = read_manifest(folder / "mod.toml");
            auto id = manifest["id"].value_or(std::string{});
            if (id.empty() || manifest["format"].value_or(0) != 2 || local_ids.count(id) ||
                !contains_vehicle(folder, manifest)) continue;

            auto destination = profile_mods / (L"paid_vehicles_workshop_" + folder.filename().wstring());
            if (fs::symlink_status(destination).type() != fs::file_type::not_found) {
                result.warnings.push_back(id + ": local link name already in use");
                continue;
            }
            link_directory(destination, folder);
            local_ids.insert(id);
            result.linked.push_back(std::move(id));
        } catch (const std::exception& e) {
            result.warnings.push_back(folder.filename().u8string() + ": " + e.what());
        }
    }
    return result;
}

void initialize_workshop_import(const MLApi& api) {
    if (api.version < 3 || !api.game_id || std::string_view(api.game_id) != "5c25db8fe242") return;
    char enabled[16]{};
    api.Setting(mod, "import Workshop vehicles", enabled, sizeof enabled);
    if (std::string_view(enabled) == "off") {
        framework::log(LogLevel::info, "workshop", "Workshop import disabled in settings");
        return;
    }
    loader = &api;
    if (!api.HookCall(mod, 0x3E7053, 0x3E2A70, reinterpret_cast<void*>(&scan_native_mods), &original_scan))
        framework::log(LogLevel::warning, "workshop", "Startup scan hook rejected. The Shop can scan after startup.");
}

void prepare_workshop_import(const fs::path& profile_mods, const fs::path& workshop) {
    if (!loader || scanned.exchange(true)) return;
    // The community DLL loads on its own thread. If the game's scan ran first,
    // prepare the links here for the next launch instead of inventing Shop rows.
    try {
        auto result = sync_workshop_vehicles(profile_mods, workshop);
        report_import(result);
        if (!result.linked.empty())
            loader->Toast("Workshop vehicles linked. Restart Dirt Town to load them.");
    } catch (const std::exception& e) {
        framework::log(LogLevel::error, "workshop", "Workshop vehicle scan failed: %s", e.what());
    }
}
