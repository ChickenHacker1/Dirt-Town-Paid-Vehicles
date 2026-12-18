#pragma once

#include "framework/station_catalog.hpp"
#include "catalog.hpp"
#include <string_view>

using framework::StationCatalog;
using framework::StationRow;

enum class EquipmentKind { none, vehicle, attachment, trailer };

EquipmentKind station_row_kind(uint16_t native_kind);

struct EquipmentOffer {
    std::string id;
    std::string name;
    std::string category;
    int price;
    EquipmentKind kind;
    bool stock = false;
    bool dispatchable = true;
};

using StationEquipmentAvailability = bool (*)(std::string_view);
std::vector<EquipmentOffer> shop_offers(StationCatalog station, size_t stock_count, const Catalog& quotes,
                                       StationEquipmentAvailability equipment_available = nullptr);
std::string format_shop_price(int value, int cents = 0);
