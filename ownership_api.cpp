#include "package/paid_vehicles/paid_vehicles_api.h"
#include "ownership.hpp"
#include "station.hpp"
#include "vehicle_entry.hpp"
#include "framework/session_log.hpp"
#include "modloader.h"
#include <cstring>

namespace {
framework::ReadStationCatalog read_station;
const Catalog& (*read_prices)(uintptr_t);
size_t stock_count;

std::string_view catalog_id(const char* key) {
    if (!key) return {};
    const auto length = strnlen_s(key, PV_ITEM_ID_MAX + 1);
    return length <= PV_ITEM_ID_MAX ? std::string_view(key, length) : std::string_view{};
}

int32_t get_owned(uintptr_t site, const char* key) {
    if (!ownership_active(site)) return PV_OWNERSHIP_UNAVAILABLE;
    const auto id = catalog_id(key);
    if (station_equipment_kind(id) == EquipmentKind::none) return PV_OWNERSHIP_UNKNOWN_ITEM;
    return owns_vehicle(site, id) ? PV_OWNERSHIP_OWNED : PV_OWNERSHIP_UNOWNED;
}

int32_t set_owned(uintptr_t site, const char* key, int32_t owned) {
    if ((owned != 0 && owned != 1) || !ownership_active(site)) return PV_OWNERSHIP_UNAVAILABLE;
    const auto id = catalog_id(key);
    if (station_equipment_kind(id) == EquipmentKind::none) return PV_OWNERSHIP_UNKNOWN_ITEM;
    const bool changed = owns_vehicle(site, id) != (owned != 0);
    if (!set_vehicle_owned(site, id, owned != 0)) {
        framework::log(framework::LogLevel::error, "ownership", "Unable to %s %s through the API",
                       owned ? "grant" : "revoke", key);
        return PV_OWNERSHIP_UNAVAILABLE;
    }
    if (changed)
        framework::log(framework::LogLevel::info, "ownership", "%s %s through the API",
                       owned ? "Granted" : "Revoked", key);
    return owned ? PV_OWNERSHIP_OWNED : PV_OWNERSHIP_UNOWNED;
}

int32_t visit_vehicles(uintptr_t site, PVVehicleOfferVisitor visitor, void* user) {
    const auto balance = vehicle_balance(site);
    if (!balance || !visitor || !read_station || !read_prices || !stock_count)
        return PV_OWNERSHIP_UNAVAILABLE;

    try {
        StationCatalog station{};
        read_station(&station);
        if (!station.rows || station.count < stock_count || station.count > 4096)
            return PV_OWNERSHIP_UNAVAILABLE;
        const auto& prices = read_prices(site);
        if (!prices.available) return PV_OWNERSHIP_UNAVAILABLE;
        for (const auto& vehicle : shop_offers(station, stock_count, prices, &station_equipment_dispatchable)) {
            if (vehicle.kind != EquipmentKind::vehicle || !vehicle.dispatchable ||
                !framework::valid_station_item_id(vehicle.id)) continue;
            const bool owned = owns_vehicle(site, vehicle.id);
            const PVVehicleOffer offer{vehicle.id.c_str(), vehicle.category.c_str(), vehicle.price,
                                       owned, !owned && can_afford_vehicle(*balance, vehicle.price), vehicle.stock};
            visitor(&offer, user);
        }
        return PV_VISIT_OK;
    } catch (...) {
        return PV_OWNERSHIP_UNAVAILABLE;
    }
}

constexpr PVOwnershipApi ownership_api{PV_OWNERSHIP_API_V1, sizeof(PVOwnershipApi),
                                      &get_owned, &set_owned, &visit_vehicles};
constexpr PVVehicleAccessApi access_api{PV_VEHICLE_ACCESS_API_V1, sizeof(PVVehicleAccessApi),
    [](uintptr_t site, const char* id) { return get_vehicle_entry_access(site, catalog_id(id)); },
    [](uintptr_t site, const char* id, int32_t rule) { return set_vehicle_entry_access(site, catalog_id(id), rule); }};
constexpr PVPlacedVehicleApi placed_api{PV_PLACED_VEHICLE_API_V1, sizeof(PVPlacedVehicleApi),
    &placed_vehicle_api_available, &validate_placed_vehicle, &spawn_placed_vehicle, &set_placed_vehicle_access};
} // namespace

void initialize_vehicle_market(const MLApi& api, const Catalog& (*prices)(uintptr_t)) {
    read_station = framework::station_catalog_reader(api.game);
    stock_count = framework::station_stock_count(api.game);
    read_prices = prices;
}

extern "C" __declspec(dllexport) const PVOwnershipApi* PVGetOwnershipApi(uint32_t version) {
    return version == PV_OWNERSHIP_API_V1 ? &ownership_api : nullptr;
}

extern "C" __declspec(dllexport) const PVVehicleAccessApi* PVGetVehicleAccessApi(uint32_t version) {
    return version == PV_VEHICLE_ACCESS_API_V1 ? &access_api : nullptr;
}

extern "C" __declspec(dllexport) const PVPlacedVehicleApi* PVGetPlacedVehicleApi(uint32_t version) {
    return version == PV_PLACED_VEHICLE_API_V1 ? &placed_api : nullptr;
}
