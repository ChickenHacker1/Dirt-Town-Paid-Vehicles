#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "new_save.hpp"
#include "catalog.hpp"
#include "native_site.hpp"
#include "ownership.hpp"
#include "pricing_editor.hpp"
#include "station.hpp"
#include "modloader.h"
#include "framework/gui/new_save_client.hpp"
#include "framework/session_log.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <stdexcept>
#include <utility>

namespace {
namespace panel = framework::gui::new_save;
constexpr char mod_id[] = "paid_vehicles";
constexpr std::string_view legacy_record_version = "1:";
constexpr std::string_view resale_record_version = "2:";
constexpr size_t scale = static_cast<size_t>(PriceControl::scale);

// Use the reader called by native site loading. The loader can detour its
// entry point for file overrides, so verify the call site instead.
constexpr uint32_t read_site_file_rva = 0x1336D80;
constexpr uint32_t read_site_file_call_rva = 0x928D5B;
constexpr uint32_t release_site_file_rva = 0x1BC7B70;
constexpr uint8_t read_site_file_call[]{0xE8, 0x20, 0xE0, 0xA0, 0x00, 0x84, 0xC0, 0x0F, 0x85};
constexpr uint8_t release_site_file_prologue[]{0x48, 0x8B, 0x01, 0x48, 0x83, 0xC1, 0x10, 0x48, 0x39, 0xC8};

struct NativeSiteText {
    const char* data;
    size_t size;
    union {
        char local[16];
        size_t capacity;
    };
};
static_assert(sizeof(NativeSiteText) == 0x20 && offsetof(NativeSiteText, local) == 0x10);
bool (*read_site_file)(const NativeSiteText*, NativeSiteText*);
void (*release_site_file)(NativeSiteText*);

constexpr std::array<const char*, price_fields.size()> tooltips{{
    "0 makes calculated Shop prices free. 0.5 halves them, and 1 uses the base price. Fixed prices still apply.",
    "Controls how much hauler cargo capacity affects its calculated price.",
    "Controls how much the fitted bucket's size affects a loader or excavator price.",
    "Controls how much the blade's working area affects a dozer price.",
    "Controls how much body mass affects a dozer price.",
    "Controls how much engine power affects the equipment price.",
    "Controls how much peak engine torque affects road vehicle prices.",
    "Controls how much track pushing force affects a dozer price.",
    "Controls how much the number of forward gears affects the price.",
    "Controls how much the number of reverse gears affects the price.",
    "Controls how much the number of selectable hydrostatic ranges affects the price.",
    "Controls how much a separate bucket's capacity affects its price.",
    "Controls how much a standalone tool's working width affects its price.",
    "Controls how much a standalone bucket or tool's mass affects its price.",
}};

using Number = std::array<char, 64>;
std::filesystem::path global_tuning_path;
EditorPricing (*read_preview_pricing)(const std::filesystem::path&);
framework::ReadStationCatalog read_station_catalog;
size_t station_stock_rows;

Number format_number(double weight) {
    Number text{};
    const auto result = std::to_chars(text.data(), text.data() + text.size() - 1, weight);
    if (result.ec != std::errc{}) throw std::runtime_error("Could not format a price weight");
    return text;
}

std::optional<double> parse_weight(size_t field, std::string_view text) {
    if (text.empty()) return {};
    double weight = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, weight);
    if (result.ec != std::errc{} || result.ptr != end || !valid_price_control(field, weight)) return {};
    return weight;
}

std::optional<int> parse_resale_percentage(std::string_view text) {
    if (text.empty()) return {};
    int percentage = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, percentage);
    if (result.ec != std::errc{} || result.ptr != end || !valid_resale_percentage(percentage)) return {};
    return percentage;
}

struct StartingItem {
    std::string id;
    std::string name;
    std::string checkbox;
};

enum StartingGroup { vanilla_vehicles, modded_vehicles, attachments, trailers };
constexpr std::array starting_group_labels{"Vanilla vehicles", "Modded vehicles", "Attachments", "Trailers"};

struct StartingPicker {
    std::array<std::vector<StartingItem>, starting_group_labels.size()> groups;
    std::set<std::string, std::less<>> map_vehicles;
    std::multimap<std::string, std::string, std::less<>> map_attachments;
    bool defaults_unavailable = false;
};

struct VehicleDraft {
    int32_t isolate = 0;
    int32_t allow_unowned = 1;
    int32_t show_weights = 0;
    std::array<Number, price_fields.size()> weights;
    Number resale_percentage;
    std::optional<SaveVehicleSettings> selection;
    std::filesystem::path map;
    EquipmentPriceRules equipment_rules;
    std::optional<EditorPricing> preview_source;
    std::optional<PriceTuning> preview_tuning;
    std::vector<EquipmentOffer> preview_offers;
    bool preview_unavailable = false;
    std::optional<StartingPicker> starting_picker;
    std::map<std::string, bool, std::less<>> starting_overrides;
    std::array<char, 128> starting_filter{};
};

void* begin_vehicles(const wchar_t* filename) {
    if (!vehicle_save_settings_available()) return nullptr;
    try {
        std::vector<std::string> warnings;
        auto map = read_map_pricing(pricing_site::site_pricing_path(filename), warnings);
        const auto global = read_global_pricing(global_tuning_path, warnings);
        for (const auto& warning : warnings)
            framework::log(framework::LogLevel::warning, "new save", "%s", warning.c_str());
        const auto tuning = resolve_price_tuning(global, map.fields);
        auto draft = std::make_unique<VehicleDraft>();
        draft->isolate = map.map_only_ownership;
        draft->allow_unowned = !map.restrict_unowned_vehicle_access;
        draft->resale_percentage = format_number(map.resale_percentage);
        draft->map = filename;
        draft->equipment_rules = std::move(map.equipment);
        for (size_t i = 0; i < draft->weights.size(); ++i)
            draft->weights[i] = format_number(tuning.values[i]);
        return draft.release();
    } catch (const std::exception& error) {
        framework::log(framework::LogLevel::error, "new save", "Could not read vehicle defaults: %s", error.what());
        return nullptr;
    }
}

void describe(const DTNewSaveWidgets& ui, const char* text) {
    if (ui.size >= offsetof(DTNewSaveWidgets, tooltip) + sizeof(ui.tooltip) && ui.tooltip) ui.tooltip(text);
    else ui.text(text);
}

void draw_weight(const DTNewSaveWidgets& ui, VehicleDraft& draft, size_t field) {
    auto& value = draft.weights[field];
    ui.text_field(price_fields[field].label, value.data(), value.size(), DT_NEW_SAVE_TEXT_NUMBER);
    describe(ui, tooltips[field]);
}

StationCatalog new_save_catalog() {
    if (!read_station_catalog || !station_stock_rows) throw std::runtime_error("Equipment catalog unavailable");
    StationCatalog station{};
    read_station_catalog(&station);
    if (!station.rows || station.count < station_stock_rows || station.count > 4096)
        throw std::runtime_error("Equipment catalog unavailable");
    return station;
}

std::vector<AuthoredStarter> read_picker_starters(const std::filesystem::path& map) {
    if (std::filesystem::is_regular_file(map)) return read_authored_starters(map);
    if (!map.is_absolute() || !read_site_file || !release_site_file)
        throw std::runtime_error("Site recipe unavailable");

    const auto name = map.generic_u8string();
    NativeSiteText path{name.data(), name.size(), {}};
    path.capacity = name.size();
    struct SiteRecipe {
        NativeSiteText text{};
        SiteRecipe() { text.data = text.local; }
        ~SiteRecipe() { release_site_file(&text); }
    } recipe;
    if (!read_site_file(&path, &recipe.text) || !recipe.text.data || !recipe.text.size)
        throw std::runtime_error("Could not read site recipe");
    return parse_authored_starters({recipe.text.data, recipe.text.size});
}

StartingPicker load_starting_picker(const std::filesystem::path& map) {
    StartingPicker picker;
    try {
        for (const auto& starter : read_picker_starters(map)) {
            const auto id = authored_vehicle_model(starter.machine);
            if (id.empty()) continue;
            picker.map_vehicles.emplace(id);
            const auto attachment = authored_vehicle_attachment(id, starter.attachment);
            if (!attachment.empty()) picker.map_attachments.emplace(attachment, id);
        }
    } catch (const std::exception& error) {
        picker.defaults_unavailable = true;
        framework::log(framework::LogLevel::warning, "new save", "Could not read starting equipment: %s", error.what());
    }

    const auto station = new_save_catalog();
    std::set<std::string_view> seen;
    for (size_t i = 0; i < station.count; ++i) {
        const auto& row = station.rows[i];
        const auto kind = station_row_kind(row.kind);
        if (kind == EquipmentKind::none || !row.name ||
            !framework::valid_station_item_id(row.name) || !station_equipment_dispatchable(row.name) ||
            !seen.emplace(row.name).second) continue;
        auto group = i < station_stock_rows ? vanilla_vehicles : modded_vehicles;
        if (kind == EquipmentKind::attachment) group = attachments;
        if (kind == EquipmentKind::trailer) group = trailers;
        const std::string name = row.label && *row.label ? row.label : row.name;
        picker.groups[group].push_back({row.name, name, name + "###starting_" + row.name});
    }
    for (auto& group : picker.groups) {
        std::sort(group.begin(), group.end(), [](const StartingItem& a, const StartingItem& b) {
            return a.name != b.name ? a.name < b.name : a.id < b.id;
        });
    }
    return picker;
}

bool matches_starting_filter(std::string_view value, std::string_view filter) {
    return filter.empty() || std::search(value.begin(), value.end(), filter.begin(), filter.end(),
        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) != value.end();
}

bool starts_owned_by_default(const StartingPicker& picker, const VehicleDraft& draft,
                             StartingGroup group, std::string_view id) {
    if (group != attachments) return picker.map_vehicles.count(id) != 0;
    const auto [first, last] = picker.map_attachments.equal_range(id);
    return std::any_of(first, last, [&](const auto& entry) {
        const auto vehicle = draft.starting_overrides.find(entry.second);
        return vehicle == draft.starting_overrides.end() || vehicle->second;
    });
}

void draw_starting_picker(const DTNewSaveWidgets& ui, VehicleDraft& draft) {
    if (!draft.starting_picker) {
        try {
            draft.starting_picker = load_starting_picker(draft.map);
        } catch (const std::exception& error) {
            draft.starting_picker.emplace();
            framework::log(framework::LogLevel::warning, "new save", "Starting equipment unavailable: %s", error.what());
        }
    }
    const auto& picker = *draft.starting_picker;
    if (std::all_of(picker.groups.begin(), picker.groups.end(), [](const auto& group) { return group.empty(); })) {
        ui.text("No equipment available to select.");
        return;
    }
    ui.text("Checked equipment starts owned for free and can be dispatched from the Forward Station.");
    if (!draft.isolate) ui.text("Starting equipment is added to your shared profile fleet.");
    if (picker.defaults_unavailable) ui.text("The map's starting equipment could not be read.");
    ui.text_field("Filter equipment", draft.starting_filter.data(), draft.starting_filter.size(), 0);
    const std::string_view filter = draft.starting_filter.data();
    const bool can_separate = ui.size >= offsetof(DTNewSaveWidgets, separator) + sizeof(ui.separator) && ui.separator;
    bool found = false;
    for (size_t group = 0; group < picker.groups.size(); ++group) {
        bool heading = false;
        for (const auto& item : picker.groups[group]) {
            if (!matches_starting_filter(item.name, filter) && !matches_starting_filter(item.id, filter)) continue;
            if (!heading) {
                if (can_separate) ui.separator();
                ui.text(starting_group_labels[group]);
                heading = found = true;
            }
            const auto automatic = starts_owned_by_default(picker, draft, static_cast<StartingGroup>(group), item.id);
            const auto override = draft.starting_overrides.find(item.id);
            int32_t checked = override != draft.starting_overrides.end() ? override->second : automatic;
            if (!ui.checkbox(item.checkbox.c_str(), &checked)) continue;
            if ((checked != 0) == automatic) draft.starting_overrides.erase(item.id);
            else draft.starting_overrides.insert_or_assign(item.id, checked != 0);
        }
    }
    if (!found) ui.text("No matching equipment.");
}

void update_preview(VehicleDraft& draft, const PriceTuning& tuning) {
    if (draft.preview_unavailable || (draft.preview_tuning && draft.preview_tuning->values == tuning.values)) return;
    try {
        if (!read_preview_pricing) throw std::runtime_error("Equipment pricing unavailable");
        if (!draft.preview_source) draft.preview_source = read_preview_pricing(draft.map);
        const auto quotes = draft.preview_source->equipment.quote(tuning, draft.equipment_rules);
        draft.preview_offers = shop_offers(new_save_catalog(), station_stock_rows, quotes, &station_equipment_dispatchable);
        draft.preview_offers.erase(std::remove_if(draft.preview_offers.begin(), draft.preview_offers.end(),
            [](const EquipmentOffer& offer) { return !offer.dispatchable; }), draft.preview_offers.end());
        draft.preview_tuning = tuning;
    } catch (const std::exception& error) {
        draft.preview_unavailable = true;
        framework::log(framework::LogLevel::warning, "new save", "Price preview unavailable: %s", error.what());
    }
}

void draw_price_preview(const DTNewSaveWidgets& ui, VehicleDraft& draft, const PriceTuning& tuning, bool valid) {
    ui.text("Price preview");
    ui.separator();
    if (!valid) {
        ui.text("Enter valid price weights to see the preview.");
        return;
    }
    update_preview(draft, tuning);
    if (draft.preview_unavailable) {
        ui.text("The equipment catalog could not be loaded.");
        return;
    }
    if (draft.preview_offers.empty()) {
        ui.text("No equipment available.");
        return;
    }
    for (const auto& offer : draft.preview_offers) {
        const auto price = format_shop_price(offer.price);
        ui.label_value(offer.name.c_str(), price.c_str());
    }
}

int32_t draw_vehicles(void* state, const DTNewSaveWidgets* ui) {
    auto& draft = *static_cast<VehicleDraft*>(state);
    ui->checkbox("Isolate this save's fleet", &draft.isolate);
    describe(*ui, "Keep vehicle, attachment, and trailer ownership separate from the profile fleet.");
    ui->checkbox("Allow entry to vehicles that start on the map", &draft.allow_unowned);
    describe(*ui, "Applies to unowned vehicles already spawned when the map starts. Taking the driver's seat claims the vehicle. Turn this off to require ownership or temporary access.");
    const bool detail_window = ui->size >= offsetof(DTNewSaveWidgets, end_settings) + sizeof(ui->end_settings) &&
                               ui->begin_settings && ui->end_settings;
    if (detail_window) {
        if (ui->begin_settings("Starting equipment", "Starting equipment")) {
            draw_starting_picker(*ui, draft);
            ui->end_settings();
        } else describe(*ui, "Choose which vehicles, attachments, and trailers the new save grants for free.");
    }
    draw_weight(*ui, draft, scale);
    ui->text_field("Resale percentage", draft.resale_percentage.data(), draft.resale_percentage.size(),
                   DT_NEW_SAVE_TEXT_NUMBER);
    describe(*ui, "Percentage of the current Shop price you receive when selling a vehicle, attachment, or trailer. Enter a whole number from 0 to 100.");
    const bool split = detail_window && ui->size >= offsetof(DTNewSaveWidgets, label_value) + sizeof(ui->label_value) &&
                       ui->begin_split_settings && ui->next_settings_pane && ui->separator && ui->label_value;
    const auto open_window = split ? ui->begin_split_settings : detail_window ? ui->begin_settings : nullptr;
    if (!detail_window) ui->checkbox("Show detailed price weights", &draft.show_weights);
    const bool show_weights = open_window ? open_window("Detailed price weights", "Price influence weights") != 0
                                         : draft.show_weights != 0;
    if (!show_weights) describe(*ui, "Adjust how equipment specs affect calculated prices.");
    if (show_weights) {
        if (detail_window) draw_weight(*ui, draft, scale);
        if (split) ui->separator();
        ui->text("0 disables the influence. 1 uses the normal influence.");
        for (size_t i = scale + 1; i < draft.weights.size(); ++i) draw_weight(*ui, draft, i);
    }
    draft.selection.reset();
    SaveVehicleSettings settings{draft.isolate != 0, draft.allow_unowned != 0};
    size_t invalid_weight = price_fields.size();
    for (size_t i = 0; i < draft.weights.size(); ++i) {
        const auto weight = parse_weight(i, draft.weights[i].data());
        if (!weight) {
            invalid_weight = i;
            break;
        }
        settings.tuning.values[i] = *weight;
    }
    if (show_weights && split) {
        ui->next_settings_pane();
        draw_price_preview(*ui, draft, settings.tuning, invalid_weight == price_fields.size());
    }
    if (show_weights && detail_window) ui->end_settings();
    settings.resale_percentage = parse_resale_percentage(draft.resale_percentage.data());
    if (!settings.resale_percentage) {
        ui->text("Resale percentage must be a whole number from 0 to 100.");
        return 0;
    }
    if (invalid_weight < price_fields.size()) {
        char message[128];
        std::snprintf(message, sizeof(message), "%s must be between 0 and 10.", price_fields[invalid_weight].label);
        ui->text(message);
        return 0;
    }
    draft.selection = settings;
    return 1;
}

constexpr DTNewSaveProvider vehicle_provider{
    DT_NEW_SAVE_V1, sizeof(DTNewSaveProvider), mod_id, "Paid Vehicles", &begin_vehicles, &draw_vehicles,
    +[](void* draft) { delete static_cast<VehicleDraft*>(draft); }, nullptr, nullptr
};
} // namespace

std::string encode_vehicle_settings(const SaveVehicleSettings& settings) {
    auto record = std::string(vehicle_settings_prefix);
    record += settings.resale_percentage ? resale_record_version : legacy_record_version;
    record += settings.isolate ? "1:" : "0:";
    record += settings.allow_unowned ? '1' : '0';
    if (const auto percentage = settings.resale_percentage) {
        if (!valid_resale_percentage(*percentage)) throw std::runtime_error("Invalid saved resale percentage");
        record += ':';
        record += std::to_string(*percentage);
    }
    for (size_t i = 0; i < price_fields.size(); ++i) {
        const double weight = settings.tuning.values[i];
        if (!valid_price_control(i, weight)) throw std::runtime_error("Invalid saved price weight");
        record += ':';
        record += format_number(weight).data();
    }
    return record;
}

std::optional<SaveVehicleSettings> decode_vehicle_settings(std::string_view record) {
    if (record.substr(0, vehicle_settings_prefix.size()) != vehicle_settings_prefix) return {};
    record.remove_prefix(vehicle_settings_prefix.size());
    const bool has_resale = record.substr(0, resale_record_version.size()) == resale_record_version;
    if (!has_resale && record.substr(0, legacy_record_version.size()) != legacy_record_version) return {};
    record.remove_prefix(has_resale ? resale_record_version.size() : legacy_record_version.size());
    if (record.size() < 4 || record[1] != ':' || record[3] != ':' ||
        (record[0] != '0' && record[0] != '1') || (record[2] != '0' && record[2] != '1')) return {};
    SaveVehicleSettings settings{record[0] == '1', record[2] == '1'};
    record.remove_prefix(4);
    if (has_resale) {
        const auto separator = record.find(':');
        if (separator == record.npos) return {};
        settings.resale_percentage = parse_resale_percentage(record.substr(0, separator));
        if (!settings.resale_percentage) return {};
        record.remove_prefix(separator + 1);
    }
    for (size_t i = 0; i < price_fields.size(); ++i) {
        const auto separator = record.find(':');
        if ((separator == record.npos) != (i + 1 == price_fields.size())) return {};
        const auto weight = parse_weight(i, record.substr(0, separator));
        if (!weight) return {};
        settings.tuning.values[i] = *weight;
        if (separator != record.npos) record.remove_prefix(separator + 1);
    }
    return settings;
}

void configure_vehicle_new_save(const MLApi& api, const std::filesystem::path& global_tuning,
                                EditorPricing (*read_pricing)(const std::filesystem::path&)) {
    global_tuning_path = global_tuning;
    read_preview_pricing = read_pricing;
    read_station_catalog = framework::station_catalog_reader(api.game);
    station_stock_rows = framework::station_stock_count(api.game);
    if (api.game &&
        std::memcmp(api.game + read_site_file_call_rva, read_site_file_call, sizeof(read_site_file_call)) == 0 &&
        std::memcmp(api.game + release_site_file_rva, release_site_file_prologue, sizeof(release_site_file_prologue)) == 0) {
        read_site_file = reinterpret_cast<decltype(read_site_file)>(api.game + read_site_file_rva);
        release_site_file = reinterpret_cast<decltype(release_site_file)>(api.game + release_site_file_rva);
    }
}

std::optional<NewSaveVehicleSelection> take_new_save_vehicle_settings() {
    auto* draft = static_cast<VehicleDraft*>(panel::launch_settings(mod_id));
    if (!draft || !draft->selection) return {};
    return NewSaveVehicleSelection{*std::exchange(draft->selection, std::nullopt),
                                   std::move(draft->starting_overrides)};
}

extern "C" __declspec(dllexport) void DTRegisterNewSaveSettings(const DTNewSaveRuntime* runtime) {
    if (vehicle_save_settings_available()) panel::register_section(runtime, vehicle_provider, 200);
}
