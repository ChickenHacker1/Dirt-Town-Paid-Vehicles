#pragma once
#include "shop_catalog.hpp"

struct MLApi;

void initialize_station_preview(const MLApi& api);
EquipmentKind station_equipment_kind(std::string_view catalog_id);
