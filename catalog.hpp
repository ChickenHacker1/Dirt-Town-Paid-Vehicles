#pragma once
#include "pricing.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

struct Quote {
    std::string mod, item, name, basis, category;
    int price;
};
struct Catalog {
    std::vector<Quote> entries;
    std::vector<std::string> warnings;
    std::map<std::string, int> prices;
    PriceTuning tuning;
    uint64_t revision = 0;
    bool available = true;
};
struct VehicleMeasurement {
    std::string_view category;
    double size;
};

std::optional<VehicleMeasurement> stock_vehicle_measurement(std::string_view id);
std::map<std::string, VehicleMeasurement, std::less<>> read_vehicle_measurements(
    const std::filesystem::path& mods, const std::set<std::string, std::less<>>& loaded_ids);

Catalog scan(const std::vector<std::filesystem::path>& roots,
             const std::filesystem::path& prices,
             const std::filesystem::path& player_prices = {},
             const PriceTuning& tuning = {});
GlobalPricing read_global_pricing(const std::filesystem::path& path, std::vector<std::string>& warnings);
void create_default_global_pricing(const std::filesystem::path& path);
MapPricing read_map_pricing(const std::filesystem::path& path, std::vector<std::string>& warnings);
std::filesystem::path map_pricing_path(std::filesystem::path native_map);
void save_map_pricing(const std::filesystem::path& path, const PriceOverrides& values);
