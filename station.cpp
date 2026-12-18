#include <windows.h>
#include "modloader.h"
#include "station.hpp"
#include "shop.hpp"
#include "ownership.hpp"
#include "native_build.hpp"
#include "vehicle_cleanup.hpp"
#include "framework/session_log.hpp"
#include <atomic>
#include <cstddef>
#include <cstring>
#include <string_view>

namespace {
using framework::LogLevel;
constexpr char mod_id[] = "paid_vehicles";
constexpr uint32_t visible_rva = 0x133C910;
constexpr uint8_t visible_prologue[]{0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x55, 0x57, 0x56, 0x53, 0x48, 0x83, 0xec, 0x20};
constexpr uint32_t order_rva = 0xD55010;
constexpr uint32_t dispatch_rva = 0x12F2980;
using native_build::online_offset;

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
    uint8_t option_storage[16];
    uint32_t order_flags;
    uint16_t station_flags;
};

static_assert(offsetof(NativeOrder, option) == 0x20);
static_assert(offsetof(NativeOrder, order_flags) == 0x40);
static_assert(offsetof(NativeOrder, station_flags) == 0x44);
static_assert(sizeof(NativeOrder) == 0x48);

using Visibility = bool (*)(const VisibilityKey*);
using Order = void (*)(uintptr_t, const NativeOrder*);
using Dispatch = int (*)(uintptr_t, uintptr_t, uintptr_t, uint8_t);
const MLApi* loader;
ReadStationCatalog read_catalog;
Visibility native_visibility;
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

bool dispatch_locked(uintptr_t site, const Key& key, EquipmentKind only = EquipmentKind::none) {
    if (!enabled || !site || *reinterpret_cast<const uint8_t*>(site + online_offset) ||
        !key.name || !key.length || key.length > 128) return false;
    const std::string_view id(key.name, key.length);
    const auto kind = station_equipment_kind(id);
    if (kind == EquipmentKind::none || (only != EquipmentKind::none && kind != only)) return false;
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
    const int result = end_vehicle_shop(reinterpret_cast<Dispatch>(original_dispatch)(ui, site, board, mode));
    dispatch_site = previous;
    return result;
}

void authorize_station_order(uintptr_t site, const NativeOrder* request) {
    const bool paid = ownership_active(site);
    const Key* locked = nullptr;
    if (dispatch_locked(site, request->item)) {
        locked = &request->item;
    } else if (paid && dispatch_locked(site, request->option)) {
        const auto& item = request->item;
        const auto& option = request->option;
        if (item.name && item.length && item.length <= framework::station_item_id_limit &&
            station_equipment_kind({item.name, item.length}) == EquipmentKind::vehicle &&
            station_equipment_kind({option.name, option.length}) == EquipmentKind::attachment) {
            // The native order processor skips fitting when its option key is empty.
            const NativeOrder without_attachment{item, {}, {"", 0}, {}, request->order_flags, request->station_flags};
            reinterpret_cast<Order>(original_order)(site, &without_attachment);
            if (loader->Toast) loader->Toast("Vehicle ordered without the attachment. Buy it in the Shop to fit it.");
            return;
        }
        locked = &option;
    }
    if (locked) {
        framework::log(LogLevel::info, "station", "Blocked order for %.*s (%s)",
                       static_cast<int>(locked->length), locked->name, paid ? "unowned" : "preview");
        if (loader->Toast) loader->Toast(paid ? "Buy this equipment in the Shop first."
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

bool station_equipment_dispatchable(std::string_view id) {
    if (!native_visibility || !framework::valid_station_item_id(id)) return false;
    // Use the stock eligibility check before the Paid Vehicles ownership filter.
    const VisibilityKey key{id.size(), id.data()};
    return native_visibility(&key);
}

bool station_hides_placed_vehicle(uintptr_t site, std::string_view id) {
    return ownership_active(site) && framework::valid_station_item_id(id) &&
           dispatch_locked(site, {id.data(), id.size()}, EquipmentKind::vehicle);
}

void initialize_station_preview(const MLApi& api, bool ownership_save_ready) {
    if (!native_build::supported(api)) {
        framework::log(LogLevel::warning, "station", "Forward Station integration unavailable on this game build");
        return;
    }
    if (std::memcmp(api.game + visible_rva, visible_prologue, sizeof visible_prologue) != 0) {
        framework::log(LogLevel::error, "station", "Forward Station dispatch eligibility signature changed");
        return;
    }
    native_visibility = reinterpret_cast<Visibility>(api.game + visible_rva);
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
    read_catalog = framework::station_catalog_reader(api.game);
    if (!read_catalog) {
        framework::log(LogLevel::error, "station", "Forward Station catalog entry point changed");
        return;
    }
    loader = &api;
    if (!api.HookCall(mod_id, 0x91C1C5, dispatch_rva, reinterpret_cast<void*>(&draw_dispatch), &original_dispatch)) {
        framework::log(LogLevel::error, "station", "Forward Station dispatch hook rejected");
        return;
    }
    bool shop_ready = false;
    if (shop) {
        if (const auto stock_count = framework::station_stock_count(api.game)) {
            shop_ready = initialize_vehicle_shop(api, read_catalog, stock_count);
        } else {
            framework::log(LogLevel::error, "shop", "Stock catalog layout changed");
        }
    }
    const bool paid = own && shop_ready && ownership_save_ready;
    if (!preview && !paid) return;
    if (preview) api.Setting(mod_id, "preview vehicle rows", preview_fleet, sizeof(preview_fleet));
    enabled = api.HookCall(mod_id, 0x12F33C2, visible_rva, reinterpret_cast<void*>(&visible_row<0>), &original_visibility[0]) &&
              api.HookCall(mod_id, 0x12F3532, visible_rva, reinterpret_cast<void*>(&visible_row<1>), &original_visibility[1]) &&
              api.HookCall(mod_id, 0x91D030, order_rva, reinterpret_cast<void*>(&authorize_station_order), &original_order);
    if (enabled && paid) {
        enable_ownership();
        framework::log(LogLevel::info, "ownership", "Save-backed equipment ownership enabled for single-player");
        if (!initialize_vehicle_cleanup(api))
            framework::log(LogLevel::error, "startup", "Debug vehicle cleanup bindings unavailable");
    } else if (enabled) {
        framework::log(LogLevel::info, "station", "Station preview enabled for single-player. Test fleet: %s", preview_fleet);
    } else {
        framework::log(LogLevel::error, "ownership", "Station ownership filter unavailable: a required hook was rejected");
    }
}
