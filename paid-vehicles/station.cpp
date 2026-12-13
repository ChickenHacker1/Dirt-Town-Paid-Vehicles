#include <windows.h>
#include "modloader.h"
#include "station.hpp"
#include "shop.hpp"
#include "ownership.hpp"
#include "../framework/session_log.hpp"
#include <atomic>
#include <cstddef>
#include <cstring>
#include <string_view>

namespace {
using framework::LogLevel;
constexpr char mod_id[] = "paid_vehicles";
constexpr char supported_build[] = "5c25db8fe242";
constexpr uint32_t visible_rva = 0x12C6DD0;
constexpr uint32_t order_rva = 0xCED7D0;
constexpr uint32_t dispatch_rva = 0x127C600;
constexpr uint32_t online_offset = 0x16308;

struct Key {
    const char* name;
    size_t length;
};

struct VisibilityKey {
    size_t length;
    const char* name;
};

struct NativeOrder {
    Key item;
    uint8_t item_storage[16];
    Key option;
};

static_assert(offsetof(NativeOrder, option) == 0x20);

using Visibility = bool (*)(const VisibilityKey*);
using Order = void (*)(uintptr_t, const NativeOrder*);
using Dispatch = int (*)(uintptr_t, uintptr_t, uintptr_t, uint8_t);
const MLApi* loader;
ReadStationCatalog read_catalog;
void* original_visibility[2];
void* original_order;
thread_local uintptr_t dispatch_site;
void* original_dispatch;
char preview_fleet[2048];
std::atomic<bool> enabled{false};

bool preview_owns(const Key& key) {
    const std::string_view id(key.name, key.length);
    std::string_view rows(preview_fleet);
    while (!rows.empty()) {
        auto split = rows.find(',');
        auto row = rows.substr(0, split);
        const auto first = row.find_first_not_of(" \t");
        if (first != row.npos && row.substr(first, row.find_last_not_of(" \t") - first + 1) == id)
            return true;
        if (split == rows.npos) break;
        rows.remove_prefix(split + 1);
    }
    return false;
}

bool dispatch_locked(uintptr_t site, const Key& key) {
    if (!enabled || !site || *reinterpret_cast<const uint8_t*>(site + online_offset) ||
        !key.name || !key.length || key.length > 128) return false;
    const std::string_view id(key.name, key.length);
    const auto kind = station_equipment_kind(id);
    if (kind == EquipmentKind::none) return false;
    if (ownership_active(site)) return !owns_vehicle(site, id);
    return kind == EquipmentKind::vehicle && !preview_owns(key);
}

template<int index>
bool visible_row(const VisibilityKey* key) {
    return !dispatch_locked(dispatch_site, {key->name, key->length}) &&
           reinterpret_cast<Visibility>(original_visibility[index])(key);
}

int draw_dispatch(uintptr_t ui, uintptr_t site, uintptr_t board, uint8_t mode) {
    auto previous = dispatch_site;
    dispatch_site = site;
    begin_vehicle_shop(ui, site, board);
    const int result = reinterpret_cast<Dispatch>(original_dispatch)(ui, site, board, mode);
    end_vehicle_shop();
    dispatch_site = previous;
    return result;
}

void authorize_station_order(uintptr_t site, const NativeOrder* request) {
    const bool paid = ownership_active(site);
    const Key* locked = nullptr;
    if (dispatch_locked(site, request->item)) locked = &request->item;
    else if (paid && dispatch_locked(site, request->option)) locked = &request->option;
    if (locked) {
        framework::log(LogLevel::info, "station", "Blocked order for %.*s (%s)",
                       static_cast<int>(locked->length), locked->name, paid ? "unowned" : "preview");
        loader->Toast(paid ? "Buy this equipment in the Shop first."
                                             : "Paid Vehicles preview: this vehicle is outside the test fleet.");
        return;
    }
    reinterpret_cast<Order>(original_order)(site, request);
}
}  // namespace

EquipmentKind station_equipment_kind(std::string_view id) {
    if (!read_catalog || id.empty()) return EquipmentKind::none;
    StationCatalog span{};
    read_catalog(&span);
    if (!span.rows || span.count > 4096) return EquipmentKind::none;
    for (size_t i = 0; i < span.count; ++i) {
        const auto& row = span.rows[i];
        if (row.name && id == row.name) return station_row_kind(row.kind);
    }
    return EquipmentKind::none;
}

void initialize_station_preview(const MLApi& api) {
    char setting[16]{};
    api.Setting(mod_id, "vehicle ownership", setting, sizeof(setting));
    const bool own = std::strcmp(setting, "off") != 0;
    setting[0] = '\0';
    api.Setting(mod_id, "station preview", setting, sizeof(setting));
    const bool preview = !own && std::strcmp(setting, "on") == 0;
    setting[0] = '\0';
    api.Setting(mod_id, "vehicles shop", setting, sizeof(setting));
    const bool shop = std::strcmp(setting, "off") != 0;
    framework::log(LogLevel::info, "station", "Settings ownership=%s shop=%s preview=%s",
                   own ? "on" : "off", shop ? "on" : "off", preview ? "on" : "off");
    if (!preview && !shop) return;
    if (api.version < 3 || !api.game_id || std::strcmp(api.game_id, supported_build) != 0) {
        framework::log(LogLevel::warning, "station", "Forward Station integration unavailable on this game build");
        return;
    }
    read_catalog = framework::station_catalog_reader(api.game);
    if (!read_catalog) {
        framework::log(LogLevel::error, "station", "Forward Station catalog entry point changed");
        return;
    }
    loader = &api;
    if (!api.HookCall(mod_id, 0x8AD2AD, dispatch_rva, reinterpret_cast<void*>(&draw_dispatch), &original_dispatch)) {
        framework::log(LogLevel::error, "station", "Forward Station dispatch hook rejected");
        return;
    }
    bool shop_ready = false;
    if (shop) {
        // The native catalog builder copies its stock rows before appending mods.
        constexpr uint32_t copy_size_rva = 0x4C2E4C;
        uint32_t copy_size{};
        std::memcpy(&copy_size, api.game + copy_size_rva + 2, sizeof copy_size);
        if (api.game[copy_size_rva] == 0x41 && api.game[copy_size_rva + 1] == 0xB8 &&
            copy_size > 0 && copy_size % sizeof(StationRow) == 0 && copy_size / sizeof(StationRow) <= 4096) {
            shop_ready = initialize_vehicle_shop(api, read_catalog, copy_size / sizeof(StationRow));
        } else {
            framework::log(LogLevel::error, "shop", "Stock catalog layout changed");
        }
    }
    const bool paid = own && shop_ready && initialize_ownership(api);
    if (!preview && !paid) return;
    if (preview) api.Setting(mod_id, "preview vehicle rows", preview_fleet, sizeof(preview_fleet));
    enabled = api.HookCall(mod_id, 0x127D062, visible_rva, reinterpret_cast<void*>(&visible_row<0>), &original_visibility[0]) &&
              api.HookCall(mod_id, 0x127D535, visible_rva, reinterpret_cast<void*>(&visible_row<1>), &original_visibility[1]) &&
              api.HookCall(mod_id, 0x8AE10F, order_rva, reinterpret_cast<void*>(&authorize_station_order), &original_order);
    if (enabled && paid) {
        enable_ownership();
        framework::log(LogLevel::info, "ownership", "Save-backed equipment ownership enabled for single-player");
    } else if (enabled) {
        framework::log(LogLevel::info, "station", "Station preview enabled for single-player. Test fleet: %s", preview_fleet);
    } else {
        framework::log(LogLevel::error, "ownership", "Station ownership filter unavailable: a required hook was rejected");
    }
}
