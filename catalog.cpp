#define NOMINMAX
#include <windows.h>
#include "catalog.hpp"
#include "framework/station_catalog.hpp"
#include "vendor/toml.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace fs = std::filesystem;
static constexpr std::uintmax_t max_map_pricing_bytes = 1024 * 1024;

static toml::table read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open " + path.u8string());
    return toml::parse(input, path.u8string());
}

static toml::table read_optional(const fs::path& path, std::vector<std::string>& warnings) {
    try {
        if (!path.empty() && fs::is_regular_file(path)) return read(path);
    } catch (const std::exception& e) {
        warnings.push_back(path.u8string() + ": " + e.what());
    }
    return {};
}

static std::vector<AuthoredStarter> authored_starters(const toml::table& definition) {
    const auto* recipe = definition["recipe"].as_array();
    if (!recipe) return {};
    std::map<std::string, std::string, std::less<>> starters;
    for (const auto& operation : *recipe) {
        const auto* row = operation.as_table();
        if (!row) continue;
        const auto tool = (*row)["tool"].value_or<std::string_view>("");
        const auto machine = (*row)["machine"].value_or<std::string_view>("");
        if (!framework::valid_station_item_id(machine)) continue;
        if (tool == "spawn" && (*row)["own"].value_or<std::string_view>("") == "owned") {
            starters.insert_or_assign(std::string(machine), (*row)["attachment"].value_or<std::string>(""));
        } else if (tool == "spawn_delete" || tool == "spawn") {
            const auto starter = starters.find(machine);
            if (starter != starters.end()) starters.erase(starter);
        }
    }
    std::vector<AuthoredStarter> result;
    result.reserve(starters.size());
    for (auto& [machine, attachment] : starters) result.push_back({machine, std::move(attachment)});
    return result;
}

std::vector<AuthoredStarter> read_authored_starters(const fs::path& map) {
    return authored_starters(read(map));
}

std::vector<AuthoredStarter> parse_authored_starters(std::string_view text) {
    return authored_starters(toml::parse(text));
}

static std::optional<int> exact_price(toml::node_view<const toml::node> value, std::string_view source,
                                      const std::string& key, std::vector<std::string>& warnings) {
    if (!value) return {};
    if (const auto number = value.value_exact<int64_t>();
        number && *number > 0 && *number <= std::numeric_limits<int>::max())
        return static_cast<int>(*number);
    warnings.push_back(std::string(source) + ": invalid price for " + key + " (expected a positive integer)");
    return {};
}

static PriceOverrides read_price_fields(const toml::table& settings, const fs::path& path,
                                         std::vector<std::string>& warnings) {
    PriceOverrides fields{};
    const auto* table = settings["tuning"].as_table();
    if (!table) {
        if (settings.contains("tuning")) warnings.push_back(path.u8string() + ": invalid [tuning] table");
        return fields;
    }
    for (const auto& [key, value] : *table) {
        const auto field = std::find_if(price_fields.begin(), price_fields.end(),
            [&](const PriceField& entry) { return key.str() == entry.key; });
        if (field == price_fields.end()) {
            warnings.push_back(path.u8string() + ": unknown price tuning control " + std::string(key.str()));
            continue;
        }
        const size_t i = field - price_fields.begin();
        const auto number = value.is_number() ? value.value<double>() : std::nullopt;
        if (number && valid_price_control(i, *number)) fields[i] = *number;
        else warnings.push_back(path.u8string() + ": invalid value for " + std::string(key.str()) + "; using fallback");
    }
    return fields;
}

GlobalPricing read_global_pricing(const fs::path& path, std::vector<std::string>& warnings) {
    const auto settings = read_optional(path, warnings);
    GlobalPricing global{read_price_fields(settings, path, warnings)};
    if (const auto mode = settings["mode"]) {
        const auto parsed = parse_pricing_mode(mode.value_or(std::string_view{}));
        if (parsed) global.mode = *parsed;
        else warnings.push_back(path.u8string() + ": invalid mode; using map first, global fallback");
    }
    return global;
}

void create_default_global_pricing(const fs::path& path) {
    fs::create_directories(path.parent_path());
    const auto status = fs::symlink_status(path);
    if (fs::is_directory(status)) throw std::runtime_error("tuning.toml is a directory");
    if (fs::exists(status)) return;

    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << "# Paid Vehicles player-wide pricing\n"
         << "# Modes: \"" << map_first_global_mode << "\", \"" << global_only_mode
         << "\", \"" << map_first_defaults_mode << "\"\n"
         << "mode = \"" << map_first_global_mode << "\"\n\n"
         << "# Overall multiplier: " << price_fields.front().minimum << " to " << price_tuning_maximum
         << "; other weights: 0 to " << price_tuning_maximum << ".\n"
         << "[tuning]\n";
    const PriceTuning defaults;
    for (size_t i = 0; i < price_fields.size(); ++i)
        text << price_fields[i].key << " = " << toml::value{defaults.values[i]} << '\n';
    const auto content = text.str();

    auto temp = path;
    temp += ".tmp-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64());
    const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(), std::system_category(), "Cannot create temporary tuning file");
    const DWORD size = static_cast<DWORD>(content.size());
    DWORD written = 0;
    DWORD error = ERROR_SUCCESS;
    if (!WriteFile(file, content.data(), size, &written, nullptr)) error = GetLastError();
    else if (written != size) error = ERROR_WRITE_FAULT;
    if (!CloseHandle(file) && error == ERROR_SUCCESS) error = GetLastError();
    if (error == ERROR_SUCCESS) {
        // Publish only the complete file. A concurrent writer may have already created the destination.
        if (MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) return;
        error = GetLastError();
        if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS) error = ERROR_SUCCESS;
    }
    DeleteFileW(temp.c_str());
    if (error != ERROR_SUCCESS)
        throw std::system_error(error, std::system_category(), "Cannot publish default tuning file");
}

fs::path map_pricing_path(fs::path native_map) {
    if (!native_map.empty()) native_map.replace_extension(L".paid-vehicles.toml");
    return native_map;
}

MapPricing read_map_pricing(const fs::path& path, std::vector<std::string>& warnings) {
    if (path.empty()) return {};
    try {
        const auto status = fs::symlink_status(path);
        if (!fs::exists(status)) return {};
        if (!fs::is_regular_file(status) || fs::file_size(path) > max_map_pricing_bytes)
            throw std::runtime_error("Expected a regular map pricing file no larger than 1 MB");
        const auto settings = read(path);
        if (settings["version"].value_exact<int64_t>().value_or(0) != 1)
            throw std::runtime_error("Unsupported map pricing version");
        if (settings.contains("tuning") && !settings["tuning"].is_table())
            throw std::runtime_error("Invalid map [tuning] table");
        const auto ownership = settings["map_only_ownership"];
        if (ownership && !ownership.is_boolean())
            throw std::runtime_error("map_only_ownership must be true or false");
        const auto restrict_entry = settings["restrict_unowned_vehicle_access"];
        if (restrict_entry && !restrict_entry.is_boolean())
            throw std::runtime_error("restrict_unowned_vehicle_access must be true or false");
        const auto external = settings["honor_external_prices"];
        if (external && !external.is_boolean())
            throw std::runtime_error("honor_external_prices must be true or false");

        MapPricing result{read_price_fields(settings, path, warnings), true, ownership.value_or(false)};
        result.restrict_unowned_vehicle_access = restrict_entry.value_or(false);
        if (const auto resale = settings["resale_percentage"]) {
            const auto value = resale.value_exact<int64_t>();
            if (value && valid_resale_percentage(*value)) result.resale_percentage = static_cast<int>(*value);
            else warnings.push_back(path.u8string() + ": resale_percentage must be a whole number from 0 to 100");
        }
        if (const auto group = settings["ownership_group"]) {
            const auto id = group.value_exact<std::string>();
            if (!id || !valid_ownership_group(*id) || !result.map_only_ownership)
                throw std::runtime_error("Invalid ownership_group for map-only ownership");
            result.ownership_group = *id;
        }
        result.equipment.honor_external = external.value_or(true);
        const auto* prices = settings["equipment_prices"].as_table();
        if (!prices && settings.contains("equipment_prices")) throw std::runtime_error("Invalid [equipment_prices] table");
        if (prices) {
            for (const auto& [id, value] : *prices) {
                const std::string key(id.str());
                if (!framework::valid_station_item_id(key)) {
                    warnings.push_back(path.u8string() + ": invalid catalog item ID " + key);
                    continue;
                }
                if (const auto price = exact_price(toml::node_view{value}, path.u8string(), key, warnings))
                    result.equipment.exact.emplace(key, *price);
            }
        }
        return result;
    } catch (const std::exception& error) {
        warnings.push_back(path.u8string() + ": " + error.what());
        return {{}, false};
    }
}

void save_map_pricing(const fs::path& path, const MapPricing& pricing) {
    if (!valid_resale_percentage(pricing.resale_percentage))
        throw std::runtime_error("Resale percentage must be a whole number from 0 to 100");
    if (!pricing.ownership_group.empty() &&
        (!pricing.map_only_ownership || !valid_ownership_group(pricing.ownership_group)))
        throw std::runtime_error("Invalid ownership group");
    const auto& values = pricing.fields;
    for (size_t i = 0; i < price_fields.size(); ++i)
        if (values[i] && !valid_price_control(i, *values[i]))
            throw std::runtime_error("Invalid price tuning value for " + std::string(price_fields[i].label));
    for (const auto& [id, price] : pricing.equipment.exact)
        if (!framework::valid_station_item_id(id) || price <= 0)
            throw std::runtime_error("Invalid map price for " + id);
    if (path.empty() || !fs::is_directory(path.parent_path()))
        throw std::runtime_error("Open a saved local site before editing prices");
    const auto status = fs::symlink_status(path);
    if (fs::exists(status) && !fs::is_regular_file(status))
        throw std::runtime_error("The map pricing file is not a regular file");
    auto temp = path;
    temp += ".tmp-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64());
    try {
        std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
        stream.exceptions(std::ios::badbit | std::ios::failbit);
        stream.imbue(std::locale::classic());
        stream << "version = 1\n";
        if (pricing.map_only_ownership) stream << "map_only_ownership = true\n";
        if (pricing.restrict_unowned_vehicle_access) stream << "restrict_unowned_vehicle_access = true\n";
        if (pricing.resale_percentage != default_resale_percentage)
            stream << "resale_percentage = " << pricing.resale_percentage << '\n';
        if (!pricing.ownership_group.empty()) stream << "ownership_group = \"" << pricing.ownership_group << "\"\n";
        if (!pricing.equipment.honor_external) stream << "honor_external_prices = false\n";
        stream << "\n[tuning]\n" << std::setprecision(std::numeric_limits<double>::max_digits10);
        for (size_t i = 0; i < price_fields.size(); ++i)
            if (values[i]) stream << price_fields[i].key << " = " << *values[i] << '\n';
        if (!pricing.equipment.exact.empty()) {
            stream << "\n[equipment_prices]\n";
            for (const auto& [id, price] : pricing.equipment.exact) stream << id << " = " << price << '\n';
        }
        stream.close();
        if (fs::file_size(temp) > max_map_pricing_bytes) throw std::runtime_error("Map pricing exceeds 1 MB");
        fs::rename(temp, path);
    } catch (...) {
        std::error_code error;
        fs::remove(temp, error);
        throw;
    }
}

static toml::node_view<const toml::node> blade_face(const toml::table& item) {
    if (auto bodies = item["body"].as_array()) {
        for (auto& body : *bodies) {
            auto face = toml::node_view{body}["cut"]["face"];
            if (face.is_table()) return face;
        }
    }
    return {};
}

static std::string category(const toml::table& item) {
    if (item.contains("hooks")) return item.contains("bucket") ? "bucket" : "attachment";
    if (item.contains("container")) return "hauler";
    if (item.contains("bracket")) return "loader";
    if (item.contains("deck")) return "carrier";
    bool has_boom = false, has_stick = false, has_bucket = false, has_blade = false;
    if (auto bodies = item["body"].as_array()) {
        for (auto& body : *bodies) {
            auto b = toml::node_view{body};
            const auto name = b["name"].value_or(std::string_view{});
            has_boom |= name == "boom";
            has_stick |= name == "stick";
            has_bucket |= name == "bucket";
            has_blade |= name == "blade" && b["cut"].is_table();
        }
    }
    if (has_boom && has_stick) return "excavator";
    if (has_bucket) return "loader";
    if (item.contains("track_pair") && (has_blade || blade_face(item))) return "dozer";
    return "vehicle";
}

static std::string vehicle_category(std::string category, std::string name) {
    if (category != "vehicle") return category;
    for (char& c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (name.find("excavator") != name.npos) return "excavator";
    if (name.find("roller") != name.npos || name.find("compactor") != name.npos) return "roller";
    return category;
}

// Estimate cargo space using the bed's cross-section and the declared
// crown above its rails. Treat the heap as triangular and omit sloped ends.
static double bed_size(const toml::table& item) {
    const auto containers = item["container"].as_array();
    const auto bodies = item["body"].as_array();
    if (!containers || containers->size() != 1 || !bodies) return 0;
    auto bed = (*containers)[0].as_table();
    if (!bed) return 0;
    const auto bed_id = (*bed)["body"].value<std::string>();
    if (!bed_id) return 0;
    for (auto& body : *bodies) {
        auto b = toml::node_view{body};
        if (b["name"].value<std::string>() != bed_id) continue;
        auto shapes = b["shape"].as_array();
        if (!shapes) return 0;
        for (auto& shape : *shapes) {
            auto h = toml::node_view{shape}["hopper"];
            if (!h) continue;
            const double missing = std::numeric_limits<double>::quiet_NaN();
        double floor = h["floor_half_width"].value_or(missing);
        double rail = h["rail_half_width"].value_or(missing);
        double floor_y = h["floor_y"].value_or(missing);
        double depth = h["rail_y"].value_or(missing) - floor_y;
            double length = std::abs(h["lip_z"].value_or(missing) - h["front_z"].value_or(missing));
        if (floor > 0 && rail > 0 && depth > 0 && length > 0) {
            double slope_height = h["knee_y"].value_or(floor_y + depth) - floor_y;
            slope_height = std::isfinite(slope_height) ? std::clamp(slope_height, 0.0, depth) : depth;
            double crown = (*bed)["crown"].value_or(0.0);
            crown = std::isfinite(crown) && crown > 0 ? crown : 0;
            return ((floor + rail) * slope_height + 2 * rail * (depth - slope_height) +
                    rail * crown) * length;
        }
        }
    }
    return 0;
}

static double positive_number(toml::node_view<const toml::node> field) {
    const double number = field.value_or(0.0);
    return std::isfinite(number) && number > 0 ? number : 0;
}

static constexpr double crawler_power = 150000;
static constexpr double loader_power = 194000;
static constexpr double hauler_power = 170000;
static constexpr double excavator_power = 299000;
static constexpr double pickup_torque = 650;
static constexpr double loader_bucket_envelope = 2 * 1.3599 * 1.457 * 0.88;
static constexpr double excavator_bucket_envelope = 1.397 * (1.7176 - 0.0226) * (1.0675 + 0.2486);
static constexpr double large_loader_bucket_volume = 2 * 1.5111 * (1.3633 + 0.1389) * 0.88;
static constexpr double crawler_blade_width = 4.08;
static constexpr double articulated_hauler_volume = ((0.70 + 1.30) * (1.28 - 0.65) +
    2 * 1.30 * (1.56 - 1.28) + 1.30 * 1.02) * (7.55 - 2.77);

static double weighted_ratio(double ratio, double weight) {
    if (weight == 0) return 1;
    if (weight == 1) return ratio;
    return std::max(0.0, 1 + weight * (ratio - 1));
}

static double engine_multiplier(const toml::table& item, std::string_view category, const PriceTuning& tuning) {
    // The dozer formula already has a separate engine contribution.
    if (category == "dozer") return 1;

    const auto road = item["road_drive"][0];
    if (road) {
        // Road drives declare peak torque in lieu of engine power.
        const double torque = road["engine_torque"] ? positive_number(road["engine_torque"]) : 800;
        return torque > 0 ? 0.88 + 0.12 * weighted_ratio(std::sqrt(torque / pickup_torque),
                                                       tuning.value(PriceControl::road_torque)) : 1;
    }
    const double power = positive_number(item["engine"][0]["power"]);
    if (power <= 0) return 1;

    double reference = crawler_power;
    if (category == "loader") reference = loader_power;
    if (category == "hauler") reference = hauler_power;
    if (category == "excavator") reference = excavator_power;
    return 0.88 + 0.12 * weighted_ratio(std::sqrt(power / reference), tuning.value(PriceControl::engine_power));
}

static int gear_count(toml::node_view<const toml::node> ratios, bool reverse = false) {
    if (!ratios) return 1;  // Native mechanical drives default to one ratio.
    const auto values = ratios.as_array();
    if (!values) return 0;
    int count = 0;
    for (const auto& value : *values) {
        const auto ratio = value.value<double>();
        if (ratio && std::isfinite(*ratio) && (reverse ? *ratio < 0 : *ratio > 0)) ++count;
    }
    return count;
}

static int hydrostatic_ranges(const toml::table& item) {
    const auto share = item["hydrostatic_drive"][0]["range"]["share"];
    if (!share) return 1;
    if (positive_number(share) > 0) return 1;
    const auto signal = share.value<std::string_view>();
    const auto controls = item["control"].as_array();
    if (!signal || !controls) return 0;
    for (auto& control : *controls) {
        const auto row = toml::node_view{control};
        if (row["kind"].value_or(std::string_view{}) != "select") continue;
        const auto name = row["name"].value_or(std::string{});
        if (name.empty() || *signal != name + ".value") continue;
        return gear_count(row["positions"]);
    }
    return 0;
}

static double transmission_multiplier(const toml::table& item, std::string_view category, const PriceTuning& tuning) {
    if (item["hydrostatic_drive"][0]) {
        const int ranges = hydrostatic_ranges(item);
        // The stock excavator uses two ranges. The crawler uses three.
        const int baseline = category == "excavator" ? 2 : 3;
        return ranges > 0 ? 1 + 0.015 * (ranges - baseline) * tuning.value(PriceControl::hydrostatic_ranges) : 1;
    }

    const auto road = item["road_drive"][0];
    const auto drive = road ? road : item["wheel_drive"][0];
    if (!drive) return 1;
    const int forward = gear_count(drive["gear_ratios"]);
    const int baseline = road ? 3 : 4;
    double multiplier = forward > 0 ? 1 + 0.02 * (forward - baseline) * tuning.value(PriceControl::forward_gears) : 1;
    // The road drive only uses the first reverse ratio.
    if (!road) {
        const int reverse = gear_count(drive["reverse_ratios"], true);
        if (reverse > 0) multiplier += 0.01 * (reverse - 1) * tuning.value(PriceControl::reverse_gears);
    }
    return multiplier;
}

static double body_mass(const toml::table& item) {
    const auto bodies = item["body"].as_array();
    if (!bodies) return 0;
    double total = 0;
    for (const auto& body : *bodies) {
        double mass = positive_number(toml::node_view{body}["mass"]);
        if (mass == 0) return 0;
        total += mass;
    }
    return total;
}

static double dozer_price_multiplier(const toml::table& item, const PriceTuning& tuning) {
    // Reference measurements from the official crawler dozer example.
    constexpr double reference_area = crawler_blade_width * 1.263;
    constexpr double reference_mass = 19170;
    constexpr double reference_rimpull = 390000;

    const auto blade = blade_face(item);
    const double area = positive_number(blade["width"]) * positive_number(blade["height"]);
    const double mass = body_mass(item);
    const double power = positive_number(item["engine"][0]["power"]);
    const double rimpull = positive_number(item["hydrostatic_drive"][0]["rimpull"]);

    const double area_ratio = area > 0 && std::isfinite(area) ? area / reference_area : 1;
    const double mass_ratio = mass > 0 && std::isfinite(mass) ? mass / reference_mass : 1;
    const double power_ratio = power > 0 ? power / crawler_power : 1;
    const double rimpull_ratio = rimpull > 0 ? rimpull / reference_rimpull : 1;
    // Power and stall force share one contribution. Missing measurements keep
    // their share at the reference, while known differences still affect price.
    return 0.25 + 0.30 * weighted_ratio(area_ratio, tuning.value(PriceControl::blade_area)) +
        0.25 * weighted_ratio(mass_ratio, tuning.value(PriceControl::machine_mass)) +
        0.10 * weighted_ratio(power_ratio, tuning.value(PriceControl::engine_power)) +
        0.10 * weighted_ratio(rimpull_ratio, tuning.value(PriceControl::track_push));
}

static double plated_bucket_depth(const toml::array& shapes) {
    constexpr double degrees_to_radians = 3.14159265358979323846 / 180;
    double front = -std::numeric_limits<double>::infinity();
    double back = -front;
    for (const auto& row : shapes) {
        const auto plate = toml::node_view{row};
        if (!plate["grains"].value_or(false)) continue;
        const auto half_height = positive_number(plate["box"][1]);
        const auto half_depth = positive_number(plate["box"][2]);
        const auto center = plate["at"][2].value<double>();
        if (!center || !std::isfinite(*center) || half_height <= 0 || half_depth <= 0) continue;
        const auto rotation = plate["rot_deg"];
        if (rotation[1].value_or(0.0) != 0 || rotation[2].value_or(0.0) != 0) continue;
        const double pitch = rotation[0].value_or(0.0) * degrees_to_radians;
        if (!std::isfinite(pitch)) continue;
        const double depth = std::abs(std::sin(pitch)) * half_height +
                             std::abs(std::cos(pitch)) * half_depth;
        front = std::max(front, *center + depth);
        back = std::min(back, *center - depth);
    }
    return std::isfinite(front) && std::isfinite(back) ? front - back : 0;
}

// Compare the working envelopes of buckets. Width times depth times height
// is a size proxy and does not model the volume the curved bucket can hold.
static double bucket_size(const toml::table& item) {
    const auto bucket = item["bucket"];
    const double declared = 2 * positive_number(bucket["half_width"]) *
                            positive_number(bucket["depth"]) * positive_number(bucket["wall_height"]);
    if (std::isfinite(declared) && declared > 0) return declared;

    const auto bodies = item["body"].as_array();
    if (!bodies) return 0;
    for (const auto& row : *bodies) {
        const auto body = toml::node_view{row};
        if (!item["hooks"] && body["name"].value_or(std::string_view{}) != "bucket") continue;
        const auto shapes = body["shape"].as_array();
        if (!shapes) continue;

        const double face_height = positive_number(body["cut"]["face"]["height"]);
        double largest = 0;
        for (const auto& shape_row : *shapes) {
            const auto shape = toml::node_view{shape_row};
            const auto points = shape["profile"].as_array();
            if (!points || points->size() < 2) continue;

            double depth_min = std::numeric_limits<double>::infinity();
            double depth_max = -depth_min;
            double height_min = depth_min;
            double height_max = depth_max;
            for (size_t i = 0; i < points->size(); ++i) {
                const auto point = shape["profile"][i];
                const auto height = point[0].value<double>();
                const auto depth = point[1].value<double>();
                if (!height || !depth || !std::isfinite(*height) || !std::isfinite(*depth)) continue;
                height_min = std::min(height_min, *height);
                height_max = std::max(height_max, *height);
                depth_min = std::min(depth_min, *depth);
                depth_max = std::max(depth_max, *depth);
            }
            const double height = face_height > 0 ? face_height : height_max - height_min;
            const double depth = depth_max - depth_min;
            const double size = positive_number(shape["width"]) * height * depth;
            if (height > 0 && depth > 0 && std::isfinite(size)) largest = std::max(largest, size);
        }
        if (largest > 0) return largest;
        const double width = positive_number(body["cut"]["face"]["width"]);
        if (width > 0 && face_height > 0) {
            const double size = width * face_height * plated_bucket_depth(*shapes);
            if (std::isfinite(size) && size > 0) return size;
        }
    }
    return 0;
}

// Approximate the load as a box with a triangular heap across its width.
static double estimated_bucket_capacity(const toml::table& item) {
    const auto bucket = item["bucket"];
    const double missing = std::numeric_limits<double>::quiet_NaN();
    const double clear_width = 2 * positive_number(bucket["load_half_width"]);
    const double clear_depth = bucket["lip_z"].value_or(missing) - bucket["back_z"].value_or(missing);
    const double height = positive_number(bucket["wall_height"]);
    const double heap = positive_number(bucket["heap"]);
    if (clear_width > 0 && clear_depth > 0 && std::isfinite(clear_depth) && height > 0)
        return clear_width * clear_depth * (height + 0.5 * heap);

    const double width = 2 * positive_number(bucket["half_width"]);
    const double depth = positive_number(bucket["depth"]);
    if (width > 0 && depth > 0 && height > 0) {
        // The kit's cutting width is nine tenths of the typical clear width.
        return width / 0.9 * depth * (height + 0.5 * heap);
    }
    return bucket_size(item);
}

static double tool_width(const toml::table& item) {
    const double cutting_width = positive_number(blade_face(item)["width"]);
    if (cutting_width > 0) return cutting_width;

    const auto shapes = item["body"][0]["shape"].as_array();
    if (!shapes) return 0;
    double left = std::numeric_limits<double>::infinity();
    double right = -left;
    for (const auto& row : *shapes) {
        const auto shape = toml::node_view{row};
        // Pitch preserves width. Fall back to mass if the full span is unavailable.
        if (shape["rot_deg"][1].value_or(0.0) != 0 || shape["rot_deg"][2].value_or(0.0) != 0) continue;
        const double box_half_width = positive_number(shape["box"][0]);
        const double half_width = box_half_width > 0 ? box_half_width : 0.5 * positive_number(shape["width"]);
        const double center = shape["at"][0].value_or(0.0);
        if (half_width <= 0 || !std::isfinite(center)) continue;
        left = std::min(left, center - half_width);
        right = std::max(right, center + half_width);
    }
    return std::isfinite(left) && std::isfinite(right) ? right - left : 0;
}

static double attachment_multiplier(const toml::table& item, bool bucket, std::string& basis,
                                    const PriceTuning& tuning) {
    // Stock large loader bucket and pallet forks, including the forks' two tines.
    const double mass = body_mass(item);
    const bool has_mass = mass > 0 && std::isfinite(mass);
    const double mass_scale = has_mass ? weighted_ratio(std::sqrt(mass / (bucket ? 1670 : 550)),
                                                        tuning.value(PriceControl::tool_mass)) : 1;
    const double size = bucket ? estimated_bucket_capacity(item) : tool_width(item);
    if (size > 0 && std::isfinite(size)) {
        const double size_scale = weighted_ratio(
            std::pow(size / (bucket ? large_loader_bucket_volume : 1.9), bucket ? 0.75 : 0.5),
            tuning.value(bucket ? PriceControl::bucket_size : PriceControl::tool_width));
        basis += bucket ? " (estimated capacity" : " (working width";
        basis += has_mass ? " and mass)" : ")";
        if (!has_mass) return 0.2 + 0.8 * size_scale;
        return bucket ? 0.2 + 0.6 * size_scale + 0.2 * mass_scale
                      : 0.25 + 0.30 * size_scale + 0.45 * mass_scale;
    }
    if (has_mass) {
        basis += " (mass)";
        return 0.25 + 0.75 * mass_scale;
    }
    return 1;
}

static fs::path item_file(toml::node_view<const toml::node> row) {
    auto file = fs::u8path(row["file"].value_or(std::string{}));
    if (file.empty() || file.has_root_path() || file.has_parent_path() || file.extension() != ".toml")
        throw std::runtime_error("Invalid item entry");
    return file;
}

static double fitted_bucket_size(const toml::table& vehicle, const fs::path& folder,
                                 const toml::array& items, double (*measure)(const toml::table&) = bucket_size) {
    const double fixed_bucket = measure(vehicle);
    if (fixed_bucket > 0) return fixed_bucket;

    const auto attached = vehicle["bracket"]["start"].value<std::string_view>();
    if (!attached || attached->empty()) return 0;
    for (const auto& row : items) {
        const auto entry = toml::node_view{row};
        if (entry["id"].value<std::string_view>() != attached) continue;
        const auto tool = read(folder / item_file(entry));
        return tool["hooks"] ? measure(tool) : 0;
    }
    return 0;
}

std::optional<VehicleMeasurement> stock_vehicle_measurement(std::string_view id) {
    if (id == "dozer") return VehicleMeasurement{"dozer", crawler_blade_width};
    if (id == "hauler") return VehicleMeasurement{"hauler", articulated_hauler_volume};
    if (id == "large_loader") return VehicleMeasurement{"loader", large_loader_bucket_volume};
    if (id == "excavator") return VehicleMeasurement{"excavator", excavator_bucket_envelope};
    return std::nullopt;
}

std::map<std::string, VehicleMeasurement, std::less<>> read_vehicle_measurements(
    const fs::path& mods, const std::set<std::string, std::less<>>& loaded_ids) {
    std::map<std::string, VehicleMeasurement, std::less<>> measured;
    if (loaded_ids.empty()) return measured;

    std::set<fs::path> visited;
    std::set<std::string, std::less<>> seen_ids, ambiguous;
    std::error_code error;
    for (fs::directory_iterator folder(mods, error), end; !error && folder != end; folder.increment(error)) {
        try {
            const auto path = folder->path();
            const auto manifest_path = path / "mod.toml";
            if (!fs::is_regular_file(manifest_path) || !visited.insert(fs::canonical(path)).second) continue;
            const auto manifest = read(manifest_path);
            if (manifest["format"].value_or(0) != 2) continue;
            const auto* items = manifest["item"].as_array();
            if (!items) continue;
            for (const auto& row : *items) {
                const auto entry = toml::node_view{row};
                const auto id = entry["id"].value_or(std::string{});
                if (!loaded_ids.count(id)) continue;
                if (!seen_ids.insert(id).second) {
                    ambiguous.insert(id);
                    continue;
                }
                try {
                    const auto vehicle = read(path / item_file(entry));
                    if (!vehicle["seat"]) continue;
                    const auto group = category(vehicle);
                    double size = 0.0;
                    if (group == "dozer") {
                        size = positive_number(blade_face(vehicle)["width"]);
                        if (size > 0) measured.emplace(id, VehicleMeasurement{"dozer", size});
                    } else if (group == "hauler") {
                        size = bed_size(vehicle);
                        if (std::isfinite(size) && size > 0) measured.emplace(id, VehicleMeasurement{"hauler", size});
                    } else if (group == "loader" || group == "excavator") {
                        size = fitted_bucket_size(vehicle, path, *items, estimated_bucket_capacity);
                        if (std::isfinite(size) && size > 0)
                            measured.emplace(id, VehicleMeasurement{group == "loader" ? "loader" : "excavator", size});
                    }
                } catch (const std::exception&) {
                    // A missing or unsupported definition cannot confirm a match.
                }
            }
        } catch (const std::exception&) {
            // Ignore unrelated directories or invalid manifests.
        }
    }
    for (const auto& id : ambiguous) measured.erase(id);
    return measured;
}

struct ItemPricing {
    std::string mod, id, name, kind, external_basis;
    int baseline;
    std::optional<int> reference_price, external_price;
    double fitted_size;
    toml::table item;
};

struct ModPricing {
    std::string id;
    std::vector<ItemPricing> items;
};

struct EquipmentPricing::Definitions {
    std::map<std::string, int> prices;
    std::vector<std::string> warnings;
    std::vector<ItemPricing> items;
};

static toml::table read_manifest_prices(const std::string& text, const fs::path& path,
                                        std::vector<std::string>& warnings) {
    // The in-game Workshop publisher keeps the manifest but skips unreferenced files.
    constexpr std::string_view prefix = "# paid-vehicles:";
    std::istringstream lines(text);
    if (text.compare(0, 3, "\xef\xbb\xbf") == 0) lines.seekg(3);
    std::string prices;
    for (std::string line; std::getline(lines, line);) {
        const auto start = line.find_first_not_of(" \t");
        if (start == line.npos || line.compare(start, prefix.size(), prefix) != 0) continue;
        prices.append(line, start + prefix.size(), line.npos);
        prices.push_back('\n');
    }
    if (prices.empty()) return {};
    try {
        return toml::parse(prices, path.u8string());
    } catch (const std::exception& e) {
        warnings.push_back(path.u8string() + ": invalid Paid Vehicles price comments: " + e.what());
        return {};
    }
}

static ModPricing read_mod(const fs::path& folder, const toml::table& settings,
                           const toml::table& player_prices, std::vector<std::string>& warnings) {
    const auto manifest_path = folder / "mod.toml";
    std::ifstream input(manifest_path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open mod.toml");
    const std::string manifest_text{std::istreambuf_iterator<char>(input), {}};
    const auto manifest = toml::parse(manifest_text, manifest_path.u8string());
    if (manifest["format"].value_or(0) != 2) return {};
    auto mod = manifest["id"].value_or(std::string{});
    auto items = manifest["item"].as_array();
    if (mod.empty() || !items) throw std::runtime_error("Incomplete format 2 manifest");
    const auto sidecar_path = folder / "paid-vehicles.toml";
    const auto sidecar = read_optional(sidecar_path, warnings);
    const auto manifest_prices = read_manifest_prices(manifest_text, manifest_path, warnings);
    std::vector<ItemPricing> equipment;
    for (auto& row : *items) {
        auto entry = toml::node_view{row};
        auto id = entry["id"].value_or(std::string{});
        if (id.empty()) throw std::runtime_error("Invalid item entry");
        auto item = read(folder / item_file(entry));
        if (!item.contains("seat") && !item.contains("hooks")) continue;
        auto kind = category(item);
        std::string external_basis;
        const auto price_key = mod + "/" + id;
        auto fixed_price = exact_price(player_prices["overrides"][mod][id], "Player prices.toml", price_key, warnings);
        if (!fixed_price)
            fixed_price = exact_price(settings["overrides"][mod][id], "Packaged prices.toml", price_key, warnings);
        if (fixed_price) {
            external_basis = "player override";
        } else {
            fixed_price = exact_price(sidecar["prices"][id], sidecar_path.u8string(), price_key, warnings);
            if (!fixed_price) fixed_price = exact_price(manifest_prices[id], manifest_path.u8string(), price_key, warnings);
            if (fixed_price) external_basis = "author price";
        }

        auto price = settings["prices"][kind].value<int>();
        if (!price && kind == "bucket") price = 4500;
        if (!price && kind == "attachment") price = 5000;
        if (!price && kind == "excavator") price = 120000;
        std::optional<int> reference_price;
        if (kind == "excavator" || kind == "dozer" || kind == "loader") {
            reference_price = settings["vanilla"][kind == "loader" ? "large_loader" : kind].value<int>();
            if (reference_price && *reference_price <= 0) reference_price.reset();
        }
        if (!fixed_price && !reference_price && price.value_or(0) <= 0)
            throw std::runtime_error("Invalid price for " + id);
        double fitted = 0;
        if (kind == "loader" || kind == "excavator") {
            try {
                fitted = fitted_bucket_size(item, folder, *items);
            } catch (const std::exception&) {
                if (!fixed_price) throw;
            }
        }
        auto name = item["name"].value_or(id);
        equipment.push_back({mod, std::move(id), std::move(name), std::move(kind), std::move(external_basis),
                             price.value_or(0), reference_price, fixed_price, fitted, std::move(item)});
    }
    return {std::move(mod), std::move(equipment)};
}

static std::optional<Quote> price_item(const ItemPricing& definition, const PriceTuning& tuning,
                                       const EquipmentPriceRules& rules) {
    const auto& item = definition.item;
    const auto& kind = definition.kind;
    const auto group = vehicle_category(kind, definition.name);
    const auto default_attachment = item["bracket"]["start"].value_or(std::string{});
    if (const auto price = rules.price(definition.id))
        return Quote{definition.mod, definition.id, definition.name, "map price", group, *price, default_attachment};
    if (rules.honor_external && definition.external_price)
        return Quote{definition.mod, definition.id, definition.name, definition.external_basis, group,
                     *definition.external_price, default_attachment};

    std::string basis = kind;
    int price = rules.honor_external ? definition.reference_price.value_or(definition.baseline) : definition.baseline;
    if (price <= 0) return {};
    if (basis == "hauler") {
        const double size = bed_size(item);
        if (std::isfinite(size) && size > 0) {
            // Same measurements from the official articulated hauler example.
            // Half the reference price covers the vehicle, half scales with its bed.
            const auto weight = tuning.value(PriceControl::cargo_space);
            // Keep the legacy order of operations at weight 1.
            const auto multiplier = weight == 1 ? 0.5 + 0.5 * size / articulated_hauler_volume :
                0.5 + 0.5 * weighted_ratio(size / articulated_hauler_volume, weight);
            price = scale_price(price, multiplier);
            basis = "hauler (bed size)";
        }
    } else if (basis == "dozer") {
        price = scale_price(price, dozer_price_multiplier(item, tuning));
        basis = "dozer (blade, mass, drive)";
    } else if (basis == "bucket" || basis == "attachment") {
        price = scale_price(price, attachment_multiplier(item, kind == "bucket", basis, tuning));
    } else if (definition.fitted_size > 0) {
        // The loader numbers come from the kit. The excavator numbers
        // are the stock bucket's width and profile bounds from data.pack.
        const bool excavator = kind == "excavator";
        const double envelope = excavator ? excavator_bucket_envelope : loader_bucket_envelope;
        const double factor = std::pow(definition.fitted_size / envelope, 0.75);
        const double weighted = weighted_ratio(factor, tuning.value(PriceControl::fitted_bucket));
        price = scale_price(price, excavator ? 0.5 + 0.5 * weighted : weighted);
        basis += " (bucket size)";
    }
    if (item["seat"]) {
        const double drivetrain = engine_multiplier(item, kind, tuning) * transmission_multiplier(item, kind, tuning);
        if (drivetrain != 1) {
            price = scale_price(price, drivetrain);
            basis += " + drivetrain";
        }
    }
    return Quote{definition.mod, definition.id, definition.name, std::move(basis), group, automatic_price(price, tuning),
                 default_attachment};
}

EquipmentPricing::EquipmentPricing(const std::vector<fs::path>& roots, const fs::path& prices,
                                   const fs::path& player_price_file) {
    auto definitions = std::make_shared<Definitions>();
    auto& result = *definitions;
    const auto settings = read(prices);
    const auto player_prices = read_optional(player_price_file, result.warnings);
    if (const auto* table = settings["prices"].as_table()) {
        for (auto& [key, value] : *table) {
            auto price = value.value<int>();
            if (price && *price > 0) result.prices.emplace(key.str(), *price);
        }
    }
    const auto add_stock_prices = [&](const toml::table& data, const char* source) {
        if (const auto* table = data["vanilla"].as_table())
            for (const auto& [id, value] : *table) {
                const auto key = "vanilla/" + std::string(id.str());
                if (const auto price = exact_price(toml::node_view{value}, source, key, result.warnings))
                    result.prices.insert_or_assign(key, *price);
            }
    };
    add_stock_prices(settings, "Packaged prices.toml");
    add_stock_prices(player_prices, "Player prices.toml");
    std::map<std::pair<std::string, std::string>, std::vector<ItemPricing>> candidates;
    std::set<fs::path> scanned;
    std::set<std::string> earlier_mods;
    for (auto& root : roots) {
        if (!fs::is_directory(root)) continue;
        std::set<std::string> root_mods;
        for (auto& folder : fs::directory_iterator(root)) {
            if (!fs::is_regular_file(folder.path() / "mod.toml")) continue;
            try {
                // A profile can link to an existing Workshop folder. Read that
                // definition once when both paths reach the same directory.
                if (!scanned.insert(fs::canonical(folder.path())).second) continue;
                std::vector<std::string> mod_warnings;
                auto mod = read_mod(folder.path(), settings, player_prices, mod_warnings);
                if (mod.id.empty() || earlier_mods.count(mod.id)) continue;
                result.warnings.insert(result.warnings.end(), std::make_move_iterator(mod_warnings.begin()),
                                       std::make_move_iterator(mod_warnings.end()));
                root_mods.insert(std::move(mod.id));
                for (auto& item : mod.items)
                    candidates[{item.mod, item.id}].push_back(std::move(item));
            } catch (const std::exception& e) {
                result.warnings.push_back(folder.path().u8string() + ": " + e.what());
            }
        }
        // The game's local mod directory has priority over its Workshop copies.
        earlier_mods.merge(root_mods);
    }
    for (auto& [id, matches] : candidates) {
        if (matches.size() == 1) result.items.push_back(std::move(matches.front()));
        else result.warnings.push_back("Ambiguous definition: " + id.first + "/" + id.second);
    }
    definitions_ = std::move(definitions);
}

Catalog EquipmentPricing::quote(const PriceTuning& tuning, const EquipmentPriceRules& equipment) const {
    Catalog result;
    result.tuning = tuning;
    result.prices = definitions_->prices;
    result.warnings = definitions_->warnings;
    result.equipment_prices = equipment;
    result.entries.reserve(definitions_->items.size());
    for (const auto& item : definitions_->items)
        if (auto quote = price_item(item, tuning, equipment)) result.entries.push_back(std::move(*quote));
    return result;
}

Catalog scan(const std::vector<fs::path>& roots, const fs::path& prices, const fs::path& player_price_file,
             const PriceTuning& tuning, const EquipmentPriceRules& equipment) {
    return EquipmentPricing(roots, prices, player_price_file).quote(tuning, equipment);
}
