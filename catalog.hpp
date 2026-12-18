#pragma once
#include "pricing.hpp"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

struct Quote {
    std::string mod, item, name, basis, category;
    int price;
    std::string default_attachment{};
};
struct Catalog {
    std::vector<Quote> entries;
    std::vector<std::string> warnings;
    std::map<std::string, int> prices;
    PriceTuning tuning;
    uint64_t revision = 0;
    bool available = true;
    EquipmentPriceRules equipment_prices;
};
struct VehicleMeasurement {
    std::string_view category;
    double size;
};

struct AuthoredStarter {
    std::string machine;
    std::string attachment;
};

std::vector<AuthoredStarter> read_authored_starters(const std::filesystem::path& map);
std::vector<AuthoredStarter> parse_authored_starters(std::string_view text);

std::optional<VehicleMeasurement> stock_vehicle_measurement(std::string_view id);
std::map<std::string, VehicleMeasurement, std::less<>> read_vehicle_measurements(
    const std::filesystem::path& mods, const std::set<std::string, std::less<>>& loaded_ids);

class EquipmentPricing {
public:
    EquipmentPricing(const std::vector<std::filesystem::path>& roots, const std::filesystem::path& prices,
                     const std::filesystem::path& player_prices);
    Catalog quote(const PriceTuning& tuning, const EquipmentPriceRules& equipment = {}) const;

private:
    struct Definitions;
    std::shared_ptr<const Definitions> definitions_;
};

Catalog scan(const std::vector<std::filesystem::path>& roots,
             const std::filesystem::path& prices,
             const std::filesystem::path& player_prices = {},
             const PriceTuning& tuning = {}, const EquipmentPriceRules& equipment = {});
GlobalPricing read_global_pricing(const std::filesystem::path& path, std::vector<std::string>& warnings);
void create_default_global_pricing(const std::filesystem::path& path);
MapPricing read_map_pricing(const std::filesystem::path& path, std::vector<std::string>& warnings);
std::filesystem::path map_pricing_path(std::filesystem::path native_map);
void save_map_pricing(const std::filesystem::path& path, const MapPricing& pricing);
