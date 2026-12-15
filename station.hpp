#pragma once
#include "shop_catalog.hpp"

struct MLApi;

void initialize_station_preview(const MLApi& api, bool ownership_save_ready);
bool station_hides_placed_vehicle(uintptr_t site, std::string_view id);
EquipmentKind station_equipment_kind(std::string_view catalog_id);
