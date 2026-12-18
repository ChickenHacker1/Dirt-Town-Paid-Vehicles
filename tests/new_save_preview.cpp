#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include "../new_save.cpp"

bool vehicle_save_settings_available() { return true; }
bool station_equipment_dispatchable(std::string_view id) {
    return id != "bandvagn" && id != "unreleased_attachment" && id != "unreleased_trailer";
}

namespace {
constexpr StationRow rows[] = {
    {"hauler", "Articulated hauler", 0, 0x100},
    {"dozer", "Crawler dozer", 0, 0x100},
    {"bandvagn", "Tracked carrier", 0, 0x100},
    {"large_loader", "Large wheel loader", 0, 0x100},
    {"truck", "Pickup truck", 0, 0x100},
    {"bucket", "Bucket", 0, 0x101},
    {"large_bucket", "Large bucket", 0, 0x101},
    {"trailer", "Trailer", 0, 0x102},
    {"unreleased_attachment", "Unreleased attachment", 0, 0x101},
    {"unreleased_trailer", "Unreleased trailer", 0, 0x102},
    {"example_workshop_machine", "Workshop machine", 0, 0x102},
    {"example_workshop_vehicle", "A Workshop hauler", 0, 0x100},
    {"example_workshop_attachment", "Workshop tool", 0, 0x101},
};
} // namespace

EquipmentKind station_equipment_kind(std::string_view id) {
    for (const auto& row : rows)
        if (id == row.name) return station_row_kind(row.kind);
    return EquipmentKind::none;
}

namespace {
std::map<std::string, std::string> prices;
std::vector<std::string> picker_rows;
std::map<std::string, bool, std::less<>> picker_checked;
std::map<std::string, bool, std::less<>> picker_edits;
std::string main_multiplier;
std::string preview_message;
const char* edit_multiplier = nullptr;
int pane = 0;
int pricing_loads = 0;
bool show_starting = false;
const char* edit_filter = nullptr;
VehicleDraft* launching = nullptr;
std::string virtual_recipe;
std::string virtual_path;
int file_releases = 0;

constexpr DTNewSaveWidgets widgets{
    sizeof(DTNewSaveWidgets),
    +[](const char* text) {
        if (pane == 2) preview_message = text;
        if (pane == 3 && std::find(starting_group_labels.begin(), starting_group_labels.end(), std::string_view(text)) !=
                         starting_group_labels.end()) picker_rows.emplace_back(text);
    },
    +[](const char* label, int32_t* checked) -> int32_t {
        if (pane != 3) return 0;
        const std::string_view prefix = "###starting_";
        const std::string_view row(label);
        const auto id = row.substr(row.find(prefix) + prefix.size());
        picker_rows.emplace_back(id);
        picker_checked.insert_or_assign(std::string(id), *checked != 0);
        const auto edit = picker_edits.find(id);
        if (edit == picker_edits.end() || (*checked != 0) == edit->second) return 0;
        *checked = edit->second;
        return 1;
    },
    +[](const char* label, char* value, size_t capacity, uint32_t) -> int32_t {
        if (pane == 3 && edit_filter && std::strcmp(label, "Filter equipment") == 0) {
            strcpy_s(value, capacity, edit_filter);
            return 1;
        }
        if (std::strcmp(label, price_fields[scale].label) != 0) return 0;
        if (pane == 0) main_multiplier = value;
        if (pane != 1 || !edit_multiplier) return 0;
        strcpy_s(value, capacity, edit_multiplier);
        return 1;
    },
    nullptr,
    +[](const char*) {},
    +[](const char* button, const char*) -> int32_t {
        if (!show_starting || std::strcmp(button, "Starting equipment") != 0) return 0;
        pane = 3;
        return 1;
    },
    +[] { pane = 0; },
    +[](const char*, const char*) -> int32_t {
        if (show_starting) return 0;
        pane = 1;
        return 1;
    },
    +[] { assert(pane == 1); pane = 2; },
    +[] {},
    +[](const char* label, const char* value) { assert(pane == 2); prices.emplace(label, value); }
};

void verify_bundled_starters(const std::filesystem::path& extracted_maps) {
    read_site_file = +[](const NativeSiteText* path, NativeSiteText* result) {
        assert(std::string_view(path->data, path->size) == virtual_path);
        assert(result->data == result->local && result->size == 0);
        result->data = virtual_recipe.data();
        result->size = virtual_recipe.size();
        return true;
    };
    release_site_file = +[](NativeSiteText* text) {
        assert(text->data == virtual_recipe.data());
        ++file_releases;
    };
    edit_filter = nullptr;
    for (const std::string_view site : {"valley", "flower_hill"}) {
        const auto relative = std::filesystem::u8path(site) / (std::string(site) + ".toml");
        const auto map = std::filesystem::absolute("build/virtual/sites" / relative);
        assert(!std::filesystem::exists(map));
        virtual_path = map.generic_u8string();
        if (extracted_maps.empty()) {
            virtual_recipe = "recipe = [ { tool = 'spawn', machine = 'dozer', own = 'owned' },"
                             "{ tool = 'spawn', machine = 'hauler', own = 'owned' },"
                             "{ tool = 'spawn', machine = 'large_loader_2', own = 'owned' },"
                             "{ tool = 'spawn', machine = 'truck', own = '" +
                             std::string(site == "valley" ? "owned" : "unowned") + "' } ]";
        } else {
            std::ifstream asset(extracted_maps / "sites" / relative, std::ios::binary);
            assert(asset);
            virtual_recipe.assign(std::istreambuf_iterator<char>(asset), {});
        }

        std::unique_ptr<VehicleDraft> draft(static_cast<VehicleDraft*>(begin_vehicles(map.c_str())));
        assert(draft && draw_vehicles(draft.get(), &widgets));
        assert(draft->starting_picker && !draft->starting_picker->defaults_unavailable);
        assert(picker_checked.at("dozer") && picker_checked.at("hauler") && picker_checked.at("large_loader"));
        assert(picker_checked.at("large_bucket") && picker_checked.at("truck") == (site == "valley"));
        assert(draft->starting_overrides.empty());
    }
    assert(file_releases == 2);
    std::puts("Bundled Valley and Flower Hill recipes preselect their map-owned starting equipment.");
}
} // namespace

extern "C" __declspec(dllexport) const DTNewSaveRuntime* DTGetNewSaveRuntime(uint32_t version) {
    static constexpr DTNewSaveRuntime runtime{DT_NEW_SAVE_RUNTIME_V1, sizeof(DTNewSaveRuntime), nullptr,
        +[](const char* id) -> void* { return std::string_view(id) == "paid_vehicles" ? launching : nullptr; }};
    return version == runtime.version ? &runtime : nullptr;
}

int main(int argc, char** argv) {
    read_preview_pricing = +[](const std::filesystem::path&) {
        ++pricing_loads;
        return EditorPricing{EquipmentPricing({}, "package/paid_vehicles/prices.toml", {}), {}};
    };
    read_station_catalog = +[](StationCatalog* catalog) -> void* {
        *catalog = {rows, std::size(rows)};
        return catalog;
    };
    station_stock_rows = std::size(rows) - 3;
    std::unique_ptr<VehicleDraft> draft(static_cast<VehicleDraft*>(begin_vehicles(L"")));
    assert(draft);
    draft->equipment_rules.exact.emplace("trailer", 9000);

    edit_multiplier = "0.5";
    assert(draw_vehicles(draft.get(), &widgets));
    assert(main_multiplier == "1" && draft->selection->tuning.values[scale] == 0.5);
    assert(prices.size() == 10 && prices.at("Crawler dozer") == "$50,000");
    assert(prices.at("Bucket") == "$1,500" && prices.at("Trailer") == "$9,000");
    assert(prices.at("Workshop machine") == "$7,500");

    prices.clear();
    edit_multiplier = "0";
    assert(draw_vehicles(draft.get(), &widgets));
    assert(main_multiplier == "0.5" && draft->selection->tuning.values[scale] == 0);
    assert(prices.at("Crawler dozer") == "$0" && prices.at("Trailer") == "$9,000");

    prices.clear();
    edit_multiplier = "";
    assert(!draw_vehicles(draft.get(), &widgets));
    assert(prices.empty() && preview_message == "Enter valid price weights to see the preview.");
    assert(pricing_loads == 1);
    std::puts("New-save preview uses draft weights, available equipment, and fixed Shop prices.");

    const auto map = std::filesystem::absolute("build/new-save-picker-" + std::to_string(GetCurrentProcessId()) + ".toml");
    {
        std::ofstream file(map);
        file << "recipe = [{ tool = 'spawn', machine = 'large_loader_2', own = 'owned' }]\n";
        assert(file);
    }
    draft.reset(static_cast<VehicleDraft*>(begin_vehicles(map.c_str())));
    assert(draft);
    show_starting = true;
    assert(draw_vehicles(draft.get(), &widgets));
    assert((picker_rows == std::vector<std::string>{"Vanilla vehicles", "hauler", "dozer", "large_loader", "truck",
        "Modded vehicles", "example_workshop_vehicle", "Attachments", "bucket", "large_bucket",
        "example_workshop_attachment", "Trailers", "trailer", "example_workshop_machine"}));
    assert(picker_checked.at("large_loader") && picker_checked.at("large_bucket"));
    assert(!picker_checked.at("dozer") && !picker_checked.at("example_workshop_attachment") && !picker_checked.at("trailer"));
    picker_edits = {{"large_loader", false}, {"large_bucket", true}, {"example_workshop_vehicle", true},
                    {"example_workshop_attachment", true}, {"trailer", true}};
    assert(draw_vehicles(draft.get(), &widgets));
    assert(!picker_checked.at("large_bucket"));
    picker_rows.clear();
    picker_edits.clear();
    edit_filter = "WORKSHOP";
    assert(draw_vehicles(draft.get(), &widgets));
    assert((picker_rows == std::vector<std::string>{"Modded vehicles", "example_workshop_vehicle",
        "Attachments", "example_workshop_attachment", "Trailers", "example_workshop_machine"}));
    launching = draft.get();
    const auto launch = take_new_save_vehicle_settings();
    assert(launch && launch->starting_equipment == (std::map<std::string, bool, std::less<>>{
        {"large_loader", false}, {"large_bucket", true}, {"example_workshop_vehicle", true},
        {"example_workshop_attachment", true}, {"trailer", true}}));
    assert(!take_new_save_vehicle_settings());
    launching = nullptr;
    std::filesystem::remove(map);
    std::puts("Starting equipment picker puts vanilla vehicles first and preserves vehicle, attachment, and trailer edits.");
    verify_bundled_starters(argc > 1 ? std::filesystem::u8path(argv[1]) : std::filesystem::path{});
}
