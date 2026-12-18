#pragma once
#include "shop_catalog.hpp"

struct MLApi;

void initialize_station_preview(const MLApi& api, bool ownership_save_ready);
bool station_hides_placed_vehicle(uintptr_t site, std::string_view id);
EquipmentKind station_equipment_kind(std::string_view catalog_id);
bool station_equipment_dispatchable(std::string_view catalog_id);

inline std::string_view authored_vehicle_model(std::string_view placed_id) {
    if (station_equipment_kind(placed_id) == EquipmentKind::vehicle) return placed_id;
    const auto suffix = placed_id.find_last_of('_');
    if (suffix == placed_id.npos || suffix + 1 == placed_id.size() ||
        placed_id.substr(suffix + 1).find_first_not_of("0123456789") != placed_id.npos) return {};
    const auto model = placed_id.substr(0, suffix);
    return station_equipment_kind(model) == EquipmentKind::vehicle ? model : std::string_view{};
}

inline std::string_view authored_vehicle_attachment(std::string_view model, std::string_view selection) {
    if (selection == "none") return {};
    // The editor can omit the default bucket from the recipe.
    if (model == "large_loader" && (selection.empty() || selection == "bucket")) return "large_bucket";
    if (model == "excavator") {
        if (selection.empty() || selection == "bucket") return "excavator_bucket";
        if (selection == "planing") return "planing_bucket";
        if (selection == "rock") return "rock_bucket";
    }
    return selection;
}
