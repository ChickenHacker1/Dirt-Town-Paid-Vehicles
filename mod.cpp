#define NOMINMAX
#include <windows.h>
#include "modloader.h"
#include "catalog.hpp"
#include "native_build.hpp"
#include "native_site.hpp"
#include "new_save.hpp"
#include "ownership.hpp"
#include "pricing_editor.hpp"
#include "register_runs.hpp"
#include "station.hpp"
#include "vehicle_cleanup.hpp"
#include "vehicle_entry.hpp"
#include "framework/gui/gui.hpp"
#include "framework/session_log.hpp"
#include "framework/site_register.hpp"
#include "framework/release_features.hpp"
#include <cstdio>
#include <cstdlib>

namespace fs = std::filesystem;
using framework::LogLevel;
static HMODULE module;
static const MLApi* api;
static Catalog catalog;
static size_t current;
static bool visible;
static bool failed;
static bool prices_loaded;
static fs::path global_tuning_path;
static const char* mod = "paid_vehicles";

static framework::site_register::GroupKeys register_groups(const fs::path& path) {
    framework::site_register::GroupKeys groups;
    try {
        const auto local = pricing_site::local_map(path, pricing_site::local_root());
        if (!local.empty()) {
            std::vector<std::string> warnings;
            const auto pricing = read_map_pricing(map_pricing_path(local), warnings);
            if (pricing.editable && pricing.map_only_ownership) groups.vehicles = pricing.ownership_group;
        }
    } catch (const std::exception&) {}
    using GetCashGroup = int32_t (*)(const wchar_t*, const char*, char*, size_t);
    auto cash = GetModuleHandleW(L"cash_control.dll");
    if (!cash) cash = GetModuleHandleW(L"cash_control.1.dll");
    const auto get_group = cash ? reinterpret_cast<GetCashGroup>(GetProcAddress(cash, "CCGetRegisterGroup")) : nullptr;
    char key[96]{};
    if (get_group && get_group(path.c_str(), groups.vehicles.c_str(), key, sizeof(key))) groups.cash = key;
    return groups;
}

extern "C" __declspec(dllexport) int32_t PVShowsRegisterGroups() {
    return framework::release_features::linked_maps && framework::site_register::available();
}

struct PricingPaths {
    fs::path packaged, personal, global, map;
    std::vector<fs::path> roots;
};

struct FileStamp {
    fs::file_time_type modified{};
    std::uintmax_t size = 0;
    bool operator==(const FileStamp& other) const { return modified == other.modified && size == other.size; }
};

struct CatalogSource {
    uintptr_t site = 0;
    fs::path filename;
    PricingPaths paths;
    std::array<FileStamp, 4> stamps;
    std::optional<PriceTuning> save_tuning;
};
static CatalogSource source;

static FileStamp stamp(const fs::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    const auto modified = fs::last_write_time(path, error);
    if (error) return {};
    const auto size = fs::file_size(path, error);
    return error ? FileStamp{} : FileStamp{modified, size};
}

static std::array<FileStamp, 4> pricing_stamps(const PricingPaths& paths) {
    return {stamp(paths.packaged), stamp(paths.personal), stamp(paths.global), stamp(paths.map)};
}

static fs::path game_directory() {
    wchar_t game[32768];
    const DWORD length = GetModuleFileNameW(nullptr, game, 32768);
    if (!length || length >= 32768) throw std::runtime_error("Cannot locate game directory");
    return fs::path(game).parent_path();
}

static fs::path pricing_config_directory(const fs::path& game_dir) {
    return game_dir / "mod_configs" / "paid_vehicles";
}

static void initialize_global_pricing() noexcept {
    try {
        global_tuning_path = pricing_config_directory(game_directory()) / "tuning.toml";
        create_default_global_pricing(global_tuning_path);
    } catch (const std::exception& error) {
        framework::log(LogLevel::warning, "pricing", "Unable to create mod_configs/paid_vehicles/tuning.toml: %s",
                       error.what());
    }
}

static PricingPaths pricing_paths(const fs::path& filename) {
    wchar_t file[32768];
    DWORD n = GetModuleFileNameW(module, file, 32768);
    if (!n || n >= 32768) throw std::runtime_error("Cannot locate prices.toml");
    const auto game_dir = game_directory();
    const auto config = pricing_config_directory(game_dir);
    const auto profiles = pricing_site::local_root();
    const auto map = pricing_site::local_map(filename, profiles);
    PricingPaths paths{fs::path(file).parent_path() / "prices.toml", config / "prices.toml",
                       config / "tuning.toml", pricing_site::site_pricing_path(filename), {}};
    if (!map.empty()) {
        const auto mods = map.parent_path().parent_path().parent_path() / "mods";
        if (fs::is_directory(mods)) paths.roots.push_back(mods);
    } else if (!profiles.empty() && fs::is_directory(profiles)) {
        for (const auto& profile : fs::directory_iterator(profiles))
            if (fs::is_directory(profile.path() / "mods")) paths.roots.push_back(profile.path() / "mods");
    }
    if (paths.roots.size() > 1)
        throw std::runtime_error("Multiple profiles: use the preview CLI with the intended mods folder");
    paths.roots.push_back(game_dir.parent_path().parent_path() / "workshop/content/5275590");
    return paths;
}

EditorPricing load_editor_pricing(const fs::path& map) {
    const auto paths = pricing_paths(map);
    std::vector<std::string> warnings;
    const auto global = read_global_pricing(paths.global, warnings);
    for (const auto& warning : warnings)
        framework::log(LogLevel::warning, "pricing editor", "%s", warning.c_str());
    return {EquipmentPricing(paths.roots, paths.packaged, paths.personal), global};
}

static void publish_catalog(Catalog next) {
    next.revision = catalog.revision + 1;
    catalog = std::move(next);
    current = 0;
    failed = !catalog.available;
    prices_loaded = true;
    if (!catalog.available) return;
    framework::log(LogLevel::info, "catalog", "Pricing scan returned %zu quotes and %zu warnings",
                   catalog.entries.size(), catalog.warnings.size());
    for (const auto& warning : catalog.warnings)
        framework::log(LogLevel::warning, "catalog", "%s", warning.c_str());
}

static const Catalog& reload_catalog(uintptr_t site, fs::path filename) {
    source = {};
    source.site = site;
    source.filename = std::move(filename);
    if (const auto* saved = saved_price_tuning(site)) source.save_tuning = *saved;
    try {
        source.paths = pricing_paths(source.filename);
        source.stamps = pricing_stamps(source.paths);
        const auto& paths = source.paths;
        std::vector<std::string> warnings;
        const auto global = read_global_pricing(paths.global, warnings);
        const auto map = read_map_pricing(paths.map, warnings);
        const auto tuning = source.save_tuning ? *source.save_tuning : resolve_price_tuning(global, map.fields);
        auto next = scan(paths.roots, paths.packaged, paths.personal, tuning, map.equipment);
        next.warnings.insert(next.warnings.end(), warnings.begin(), warnings.end());
        publish_catalog(std::move(next));
    } catch (const std::exception& e) {
        Catalog unavailable;
        unavailable.available = false;
        publish_catalog(std::move(unavailable));
        framework::log(LogLevel::error, "catalog", "Pricing scan failed: %s", e.what());
    }
    return catalog;
}

static fs::path catalog_site(uintptr_t site) {
    try {
        return pricing_site::native_filename(site);
    } catch (const std::exception&) {
        return {};
    }
}

const Catalog& refresh_price_catalog(uintptr_t site) {
    return reload_catalog(site, catalog_site(site));
}

const Catalog& current_price_catalog(uintptr_t site) {
    const auto filename = catalog_site(site);
    const auto* saved = saved_price_tuning(site);
    const bool tuning_changed = saved ? !source.save_tuning || saved->values != source.save_tuning->values
                                      : source.save_tuning.has_value();
    if (!prices_loaded || site != source.site || filename != source.filename ||
        tuning_changed || pricing_stamps(source.paths) != source.stamps)
        return reload_catalog(site, filename);
    return catalog;
}

static void leave_site() {
    visible = false;
    prices_loaded = false;
}

static bool native_price_key(const char* setting, const char* default_key) {
    char binding[48]{};
    api->Setting(mod, setting, binding, sizeof(binding));
    const char* name = binding[0] ? binding : default_key;
    ImGuiKeyChord modifiers = 0;
    for (const char* plus = std::strchr(name, '+'); plus; plus = std::strchr(name, '+')) {
        const std::string_view modifier(name, plus - name);
        if (modifier == "Alt") modifiers |= ImGuiMod_Alt;
        else if (modifier == "Ctrl") modifiers |= ImGuiMod_Ctrl;
        else if (modifier == "Shift") modifiers |= ImGuiMod_Shift;
        else if (modifier == "Super") modifiers |= ImGuiMod_Super;
        else return false;
        name = plus + 1;
    }
    if (ImGui::GetIO().KeyMods != modifiers) return false;
    for (auto key = ImGuiKey_Tab; key <= ImGuiKey_F24; key = static_cast<ImGuiKey>(key + 1)) {
        if (_stricmp(ImGui::GetKeyName(key), name) == 0) return ImGui::IsKeyPressed(key, false);
    }
    return false;
}

static void frame(uintptr_t site) {
    if (site) observe_vehicle_entry_site(site);
    track_vehicle_cleanup_frame(*api, site);
    if (!site) {
        leave_site();
        return;
    }
    if (api->KeyPressed(mod, "price catalog")) {
        visible = !visible;
        if (visible) refresh_price_catalog(site);
    }
    if (!visible) return;
    current_price_catalog(site);
    char line[512]{}, hint[512]{}, key[48]{};
    MLCard card{};
    card.title = "Paid Vehicles | Price preview";
    if (!catalog.entries.empty()) {
        if (api->KeyPressed(mod, "next quote")) current = (current + 1) % catalog.entries.size();
        const auto& q = catalog.entries[current];
        snprintf(line, sizeof(line), "%s   $%d", q.name.c_str(), q.price);
        snprintf(hint, sizeof(hint), "%s / %s | %s", q.mod.c_str(), q.item.c_str(), q.basis.c_str());
        card.state = line;
        card.hint = hint;
        card.keys = 1;
        api->KeyName(mod, "next quote", key, sizeof(key));
        card.key[0] = key;
        card.what[0] = "Next quote";
    } else {
        card.state = failed || !catalog.warnings.empty() ? "Catalog error: see modloader.log" : "No local format 2 vehicles or tools found";
    }
    api->Card(&card);
}

static void native_price_frame(uintptr_t site) {
    if (site) observe_vehicle_entry_site(site);
    if (!site) {
        leave_site();
        return;
    }
    const auto gui = framework::gui::capture(*api);
    const framework::gui::FrameScope frame(gui);
    auto* font = static_cast<ImFont*>(gui.font_bold);
    if (!frame || !font) return;
    if (native_price_key("price catalog", "Alt+V")) {
        visible = !visible;
        if (visible) refresh_price_catalog(site);
    }
    if (!visible) return;
    current_price_catalog(site);
    std::string text = "Paid Vehicles | Price preview\n";
    if (catalog.entries.empty()) {
        text += failed || !catalog.warnings.empty() ? "Catalog error. See modloader.log."
                                                    : "No local format 2 vehicles or tools found.";
    } else {
        if (native_price_key("next quote", "Alt+N")) current = (current + 1) % catalog.entries.size();
        const auto& quote = catalog.entries[current];
        text += quote.name + "   $" + std::to_string(quote.price) + "\n" + quote.mod + " / " + quote.item +
                " | " + quote.basis;
    }
    framework::gui::hud_label(*font, gui.scale, text, framework::gui::HudCorner::top_left);
}

static void* original_hud;

static void draw_with_price_catalog(uintptr_t renderer, uintptr_t site) {
    reinterpret_cast<void (*)(uintptr_t, uintptr_t)>(original_hud)(renderer, site);
    native_price_frame(site);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        module = instance;
        api = MLBind();
        if (api && native_build::supported(*api)) {
            framework::start_session_log(*api, mod, "0.3.13");
            initialize_global_pricing();
            if constexpr (framework::release_features::linked_maps) {
                if (!framework::site_register::initialize(*api, mod, &register_groups, [] { return true; }))
                    framework::log(LogLevel::error, "startup", "Paid Vehicles Site Register markers are unavailable");
            }
            const bool subscribed = api->engine ? framework::gui::subscribe_frame(*api, mod, frame) :
                api->HookCall(mod, 0x9121F6, 0xCE8D00, reinterpret_cast<void*>(&draw_with_price_catalog),
                              &original_hud) != 0;
            if (!subscribed)
                framework::log(LogLevel::error, "startup", "Price catalog frame event unavailable");
            const bool save_ready = initialize_ownership(*api);
            initialize_station_preview(*api, save_ready);
            if (vehicle_save_settings_available()) configure_vehicle_new_save(*api, global_tuning_path, &load_editor_pricing);
            if constexpr (framework::release_features::linked_maps) {
                if (ownership_enabled() && !initialize_linked_save_register(*api))
                    framework::log(LogLevel::error, "startup", "Linked saves cannot be selected from the Site Register");
            }
            initialize_vehicle_market(*api, &current_price_catalog);
            if (!initialize_vehicle_entry(*api, &current_price_catalog))
                framework::log(LogLevel::error, "startup", "Vehicle entry hooks unavailable");
            if (!initialize_pricing_editor(*api))
                framework::log(LogLevel::error, "startup", "Map pricing editor hooks unavailable");
        }
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        framework::close_session_log();
    }
    return TRUE;
}
