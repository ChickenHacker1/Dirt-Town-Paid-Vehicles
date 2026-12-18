#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>

enum class PriceControl : size_t {
    scale, cargo_space, fitted_bucket, blade_area, machine_mass, engine_power, road_torque,
    track_push, forward_gears, reverse_gears, hydrostatic_ranges, bucket_size, tool_width, tool_mass, count
};

struct PriceField { const char* key; const char* label; double minimum; };
inline constexpr double price_tuning_maximum = 10.0;
inline constexpr int default_resale_percentage = 75;

inline constexpr bool valid_resale_percentage(int64_t value) {
    return value >= 0 && value <= 100;
}

inline constexpr std::array<PriceField, static_cast<size_t>(PriceControl::count)> price_fields{{
    {"scale", "Overall price multiplier", 0},
    {"cargo_space", "Hauler cargo space", 0},
    {"fitted_bucket", "Fitted loader / excavator bucket", 0},
    {"blade_area", "Dozer blade area", 0},
    {"machine_mass", "Dozer body mass", 0},
    {"engine_power", "Engine power", 0},
    {"road_torque", "Road engine torque", 0},
    {"track_push", "Dozer track push", 0},
    {"forward_gears", "Forward gears", 0},
    {"reverse_gears", "Reverse gears", 0},
    {"hydrostatic_ranges", "Hydrostatic ranges", 0},
    {"bucket_size", "Standalone bucket size", 0},
    {"tool_width", "Standalone tool width", 0},
    {"tool_mass", "Standalone bucket / tool mass", 0},
}};

inline bool valid_price_control(size_t field, double value) {
    return std::isfinite(value) && value >= price_fields[field].minimum && value <= price_tuning_maximum;
}

struct PriceTuning {
    std::array<double, price_fields.size()> values;

    PriceTuning() { values.fill(1); }
    double value(PriceControl control) const {
        const auto i = static_cast<size_t>(control);
        return valid_price_control(i, values[i]) ? values[i] : 1.0;
    }
};

using PriceOverrides = std::array<std::optional<double>, price_fields.size()>;

enum class PricingMode { map_first_global, global_only, map_first_defaults };

inline constexpr std::string_view map_first_global_mode = "map first, global fallback";
inline constexpr std::string_view global_only_mode = "global only";
inline constexpr std::string_view map_first_defaults_mode = "map first, built-in defaults fallback";

inline std::optional<PricingMode> parse_pricing_mode(std::string_view mode) {
    if (mode == map_first_global_mode) return PricingMode::map_first_global;
    if (mode == global_only_mode) return PricingMode::global_only;
    if (mode == map_first_defaults_mode) return PricingMode::map_first_defaults;
    return {};
}

struct GlobalPricing {
    PriceOverrides fields{};
    PricingMode mode = PricingMode::map_first_global;
};

struct EquipmentPriceRules {
    bool honor_external = true;
    std::map<std::string, int, std::less<>> exact;

    std::optional<int> price(std::string_view id) const {
        const auto found = exact.find(id);
        if (found == exact.end()) return {};
        return found->second;
    }

    bool operator==(const EquipmentPriceRules& other) const {
        return honor_external == other.honor_external && exact == other.exact;
    }
};

inline bool valid_ownership_group(std::string_view group) {
    return group.size() == 32 && group.find_first_not_of("0123456789abcdef") == group.npos;
}

struct MapPricing {
    PriceOverrides fields{};
    bool editable = true;
    bool map_only_ownership = false;
    EquipmentPriceRules equipment;
    std::string ownership_group;
    bool restrict_unowned_vehicle_access = false;
    int resale_percentage = default_resale_percentage;

    bool operator==(const MapPricing& other) const {
        return fields == other.fields && editable == other.editable &&
               map_only_ownership == other.map_only_ownership && equipment == other.equipment &&
               ownership_group == other.ownership_group &&
               restrict_unowned_vehicle_access == other.restrict_unowned_vehicle_access &&
               resale_percentage == other.resale_percentage;
    }
};

inline PriceTuning resolve_price_tuning(const GlobalPricing& global, const PriceOverrides& map = {}) {
    PriceTuning tuning;
    for (size_t i = 0; i < price_fields.size(); ++i) {
        if (global.mode != PricingMode::global_only && map[i] && valid_price_control(i, *map[i]))
            tuning.values[i] = *map[i];
        else if (global.mode != PricingMode::map_first_defaults && global.fields[i] &&
                 valid_price_control(i, *global.fields[i]))
            tuning.values[i] = *global.fields[i];
    }
    return tuning;
}

inline int scale_price(int base, double multiplier) {
    const auto price = std::round(base * multiplier);
    return static_cast<int>(std::clamp(std::isnan(price) ? static_cast<double>(base) : price, 1.0,
                                       static_cast<double>((std::numeric_limits<int>::max)())));
}

inline int automatic_price(int legacy_price, const PriceTuning& tuning) {
    const auto scale = tuning.value(PriceControl::scale);
    return scale == 0 ? 0 : scale_price(legacy_price, scale);
}
