#pragma once

#include "catalog.hpp"

struct MLApi;

struct EditorPricing {
    EquipmentPricing equipment;
    GlobalPricing global;
};

EditorPricing load_editor_pricing(const std::filesystem::path& map);
bool initialize_pricing_editor(const MLApi& api);
