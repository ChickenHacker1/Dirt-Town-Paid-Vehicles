#pragma once

#include "pricing.hpp"
#include <filesystem>
#include <map>

struct MLApi;
struct EditorPricing;

struct SaveVehicleSettings {
    bool isolate = false;
    bool allow_unowned = true;
    PriceTuning tuning;
    std::optional<int> resale_percentage{};
};

struct NewSaveVehicleSelection {
    SaveVehicleSettings settings;
    std::map<std::string, bool, std::less<>> starting_equipment;
};

inline constexpr std::string_view vehicle_settings_prefix = "paid_vehicles:settings:";

std::string encode_vehicle_settings(const SaveVehicleSettings& settings);
std::optional<SaveVehicleSettings> decode_vehicle_settings(std::string_view record);
void configure_vehicle_new_save(const MLApi& api, const std::filesystem::path& global_tuning,
                                EditorPricing (*read_pricing)(const std::filesystem::path&));
std::optional<NewSaveVehicleSelection> take_new_save_vehicle_settings();
