#include "package/paid_vehicles/paid_vehicles_api.h"
#include "ownership.hpp"
#include "station.hpp"
#include "../framework/session_log.hpp"
#include <cstring>

namespace {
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

constexpr PVOwnershipApi ownership_api{PV_OWNERSHIP_API_V1, sizeof(PVOwnershipApi), &get_owned, &set_owned};
} // namespace

extern "C" __declspec(dllexport) const PVOwnershipApi* PVGetOwnershipApi(uint32_t version) {
    return version == PV_OWNERSHIP_API_V1 ? &ownership_api : nullptr;
}
