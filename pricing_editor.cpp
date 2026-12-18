#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include "modloader.h"
#include "pricing_editor.hpp"
#include "native_build.hpp"
#include "native_site.hpp"
#include "shop_catalog.hpp"
#include "station.hpp"
#include "framework/session_log.hpp"
#include "framework/gui/gui.hpp"
#include "framework/gui/editor.hpp"
#include "framework/release_features.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

#pragma comment(lib, "ole32.lib")

namespace {
namespace fs = std::filesystem;
namespace editor_ui = framework::gui::editor;
using framework::LogLevel;
constexpr char mod_id[] = "paid_vehicles";
constexpr uint32_t editor_toolbar_call = 0xACA8CF;
constexpr uint32_t editor_toolbar_rva = 0xAACF50;
constexpr uint32_t toolbar_insert_call = 0xAAE0B2;
constexpr uint32_t same_line_rva = 0x17D0140;
constexpr uint32_t editor_input_call = 0x98C739;
constexpr uint32_t editor_input_rva = 0x93A1A0;
constexpr uint32_t editor_button_rva = 0x1303770;
constexpr uint32_t push_editor_style_rva = 0x12FF8E0;
constexpr uint32_t pop_editor_style_rva = 0x12FF920;
constexpr uint32_t editor_imgui_context_rva = 0x21B18E8;
constexpr char component_heading[] = "Component";
constexpr char set_heading[] = "Set";
constexpr char value_heading[] = "Map value";
constexpr char fallback_label[] = "Player fallback";

using Toolbar = bool (*)(uintptr_t, uintptr_t, uintptr_t, float);
using SameLine = void (*)(float, float);
using Button = bool (*)(const char*, int, bool, float, uintptr_t, int);
using Input = bool (*)(uint32_t*, uintptr_t, uintptr_t, uintptr_t);
const MLApi* loader;
framework::ReadStationCatalog preview_station;
size_t preview_stock_count;
StationEquipmentAvailability preview_equipment_available;
bool installed;
void* original_toolbar;
void* original_same_line;
void* original_input;
Button stock_button;
void (*push_editor_style)();
void (*pop_editor_style)();
thread_local bool drawing_toolbar;

struct PricePreview {
    std::optional<EditorPricing> source;
    std::optional<PriceTuning> tuning;
    EquipmentPriceRules rules;
    std::vector<EquipmentOffer> offers;
    std::string selected_id;
    char filter[128]{};
    bool unavailable = false;
};

struct LinkableMap {
    fs::path filename;
    std::string name, group;
};

struct PricingEditor {
    fs::path filename, local_map;
    uintptr_t site = 0;
    int frame = -1;
    bool open = false;
    MapPricing loaded;
    MapPricing draft;
    std::string status;
    PricePreview preview;
    std::vector<LinkableMap> maps;
    std::optional<size_t> link_target;
};
PricingEditor editor;

struct EditorStyle {
    EditorStyle() { push_editor_style(); }
    ~EditorStyle() { pop_editor_style(); }
};

std::vector<LinkableMap> linkable_maps(const fs::path& map) {
    std::vector<LinkableMap> maps;
    const auto root = pricing_site::local_root();
    const auto sites = map.parent_path().parent_path();
    for (const auto& folder : fs::directory_iterator(sites)) {
        auto path = folder.path() / folder.path().filename();
        path += L".toml";
        path = pricing_site::local_map(path, root);
        if (path.empty() || path == map || path.parent_path().parent_path() != sites) continue;
        std::vector<std::string> warnings;
        const auto pricing = read_map_pricing(map_pricing_path(path), warnings);
        if (pricing.editable) maps.push_back({path, path.stem().u8string(), pricing.ownership_group});
    }
    std::sort(maps.begin(), maps.end(), [](const LinkableMap& a, const LinkableMap& b) { return a.name < b.name; });
    return maps;
}

void open_editor() {
    const auto map = pricing_site::local_map(editor.filename, pricing_site::local_root());
    if (map.empty() || map != editor.local_map) return;
    std::vector<std::string> warnings;
    editor.loaded = read_map_pricing(map_pricing_path(map), warnings);
    editor.draft = editor.loaded;
    editor.preview = {};
    if constexpr (framework::release_features::linked_maps) {
        editor.maps = linkable_maps(map);
        editor.link_target.reset();
    }
    editor.status = editor.loaded.editable ? std::string{} : "This map's pricing file could not be read.";
    for (const auto& message : warnings) framework::log(LogLevel::warning, "pricing editor", "%s", message.c_str());
    editor.open = true;
}

std::string new_ownership_group() {
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) throw std::runtime_error("Unable to create an ownership group ID");
    constexpr char hex[] = "0123456789abcdef";
    std::string id;
    id.reserve(32);
    const auto* bytes = reinterpret_cast<const uint8_t*>(&guid);
    for (size_t i = 0; i < sizeof guid; ++i) {
        id.push_back(hex[bytes[i] >> 4]);
        id.push_back(hex[bytes[i] & 0xf]);
    }
    return id;
}

void save_map_link(const fs::path& map, MapPricing draft, const LinkableMap& target) {
    const auto peer = pricing_site::local_map(target.filename, pricing_site::local_root());
    if (peer.empty() || peer == map || peer.parent_path().parent_path() != map.parent_path().parent_path())
        throw std::runtime_error("The selected map is no longer available in this profile");
    const auto peer_file = map_pricing_path(peer);
    std::vector<std::string> warnings;
    const auto previous = read_map_pricing(peer_file, warnings);
    if (!previous.editable || previous.ownership_group != target.group ||
        (!previous.ownership_group.empty() && !draft.ownership_group.empty() &&
         previous.ownership_group != draft.ownership_group))
        throw std::runtime_error("The selected map's group changed. Reopen Pricing to refresh the list");

    if (draft.ownership_group.empty())
        draft.ownership_group = previous.ownership_group.empty() ? new_ownership_group() : previous.ownership_group;
    auto linked = previous;
    linked.map_only_ownership = true;
    linked.ownership_group = draft.ownership_group;
    if (linked == previous) {
        save_map_pricing(map_pricing_path(map), draft);
        return;
    }

    const bool peer_file_existed = fs::exists(peer_file);
    save_map_pricing(peer_file, linked);
    try {
        save_map_pricing(map_pricing_path(map), draft);
    } catch (...) {
        // The other map can still be linked on retry if another edit prevents rollback.
        if (read_map_pricing(peer_file, warnings) == linked) {
            if (peer_file_existed) save_map_pricing(peer_file, previous);
            else fs::remove(peer_file);
        }
        throw;
    }
}

void save_editor() {
    const auto map = pricing_site::local_map(editor.filename, pricing_site::local_root());
    if (map.empty() || map != editor.local_map) throw std::runtime_error("The editable site changed");
    const auto sidecar = map_pricing_path(map);
    std::vector<std::string> warnings;
    const auto latest = read_map_pricing(sidecar, warnings);
    if (!(latest == editor.loaded)) {
        editor.status = "Map pricing changed on disk. Close and reopen Pricing to load it again.";
        return;
    }
    if (framework::release_features::linked_maps && editor.link_target && editor.draft.map_only_ownership)
        save_map_link(map, editor.draft, editor.maps.at(*editor.link_target));
    else save_map_pricing(sidecar, editor.draft);
    editor.open = false;
}

void draw_ownership_group() {
    auto& group = editor.draft.ownership_group;
    if (ImGui::Checkbox("Map-only ownership", &editor.draft.map_only_ownership) && !editor.draft.map_only_ownership) {
        group.clear();
        editor.link_target.reset();
    }
    if (!editor.draft.map_only_ownership) return;

    if (!group.empty()) {
        std::string members;
        for (const auto& map : editor.maps) {
            if (map.group != group) continue;
            if (!members.empty()) members += ", ";
            members += map.name;
        }
        if (members.empty()) ImGui::TextUnformatted("This map is in an ownership group.");
        else ImGui::TextWrapped("Shares ownership with %s.", members.c_str());
        if (ImGui::SmallButton("Leave group")) {
            group.clear();
            editor.link_target.reset();
        }
    }

    const auto preview = editor.link_target ? editor.maps[*editor.link_target].name.c_str() : "Choose a map to link";
    ImGui::SetNextItemWidth(-FLT_MIN);
    {
        framework::gui::Dropdown maps("##ownership_link", preview);
        if (maps) {
            for (size_t i = 0; i < editor.maps.size(); ++i) {
                const auto& map = editor.maps[i];
                if (!group.empty() && !map.group.empty()) continue;
                const auto label = map.group.empty() ? map.name : map.name + " (join group)";
                ImGui::PushID(static_cast<int>(i));
                if (maps.option(label.c_str(), editor.link_target == i)) editor.link_target = i;
                ImGui::PopID();
            }
        }
    }
    if (editor.link_target) {
        ImGui::TextWrapped("Saving links both maps and enables map-only ownership on the selected map.");
        if (ImGui::SmallButton("Clear link selection")) editor.link_target.reset();
    } else if (group.empty()) {
        ImGui::TextWrapped("Link maps to share one fleet.");
    }
}

struct WeightTableLayout {
    float set_width;
    float value_width;
    float width;
    float scroll_height;
};

WeightTableLayout measure_weights_table() {
    const auto& style = ImGui::GetStyle();
    const float frame_height = ImGui::GetFrameHeight();
    float label_width = ImGui::CalcTextSize(component_heading).x;
    for (const auto& field : price_fields)
        label_width = std::max(label_width, ImGui::CalcTextSize(field.label).x);
    const float set_width = std::ceil(std::max(ImGui::CalcTextSize(set_heading).x, frame_height));
    // Allow the numeric field's padding and caret, including scientific notation while editing.
    const float input_width = ImGui::CalcTextSize("-9.9999e-308").x + 2.f * style.FramePadding.x + 1.f;
    const float value_width = std::ceil(std::max({ImGui::CalcTextSize(value_heading).x,
        ImGui::CalcTextSize(fallback_label).x, input_width}));

    // Fixed widths exclude cell padding. Keep the natural width in the scrollable area
    // when the window is too narrow, so no column has to truncate its contents.
    const float width = std::ceil(label_width + set_width + value_width + 6.f * style.CellPadding.x);
    const float scroll_height = std::ceil((price_fields.size() + 1) * (frame_height + 2.f * style.CellPadding.y) +
                                          style.ScrollbarSize);
    return {set_width, value_width, width, scroll_height};
}

bool begin_weights_table(const WeightTableLayout& layout) {
    ImGuiTableFlags flags = ImGuiTableFlags_SizingStretchProp;
    ImVec2 outer_size{};
    float inner_width = 0.f;
    if (ImGui::GetContentRegionAvail().x < layout.width) {
        flags |= ImGuiTableFlags_ScrollX;
        outer_size.y = layout.scroll_height;
        inner_width = layout.width;
    }
    if (!ImGui::BeginTable("##map_weights", 3, flags, outer_size, inner_width)) return false;
    ImGui::TableSetupColumn(component_heading, ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(set_heading, ImGuiTableColumnFlags_WidthFixed, layout.set_width);
    ImGui::TableSetupColumn(value_heading, ImGuiTableColumnFlags_WidthFixed, layout.value_width);
    return true;
}

bool draw_price_settings(const WeightTableLayout& table) {
    ImGui::BeginDisabled(!editor.loaded.editable);
    if constexpr (framework::release_features::linked_maps) draw_ownership_group();
    else if (ImGui::Checkbox("Map-only ownership", &editor.draft.map_only_ownership) && !editor.draft.map_only_ownership)
        editor.draft.ownership_group.clear();
    framework::gui::editor::checkbox_with_tooltip("Restrict access to unowned vehicles",
        &editor.draft.restrict_unowned_vehicle_access,
        "Require ownership or a mission access grant to enter a placed vehicle.");
    framework::gui::editor::checkbox_with_tooltip("Honor external price overrides", &editor.draft.equipment.honor_external,
        "Apply player, packaged, and equipment author prices to items without a map price.");
    ImGui::SetNextItemWidth(7.f * ImGui::GetFontSize());
    ImGui::InputInt("Resale percentage", &editor.draft.resale_percentage, 0, 0);
    ImGui::SetItemTooltip("Percentage of the current Shop price paid back when selling a vehicle, attachment, or trailer. New saves can override this default.");
    const bool valid_resale = valid_resale_percentage(editor.draft.resale_percentage);
    if (!valid_resale) ImGui::TextWrapped("Enter a whole resale percentage from 0 to 100.");
    ImGui::EndDisabled();

    ImGui::TextWrapped("Set this map's price weights. Unchecked fields follow the player's pricing mode.");
    ImGui::TextWrapped("1 keeps the usual influence. 0 disables the influence. Above 1 amplifies the difference.");

    ImGui::BeginDisabled(!editor.loaded.editable);
    if (begin_weights_table(table)) {
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < price_fields.size(); ++i) {
            auto& field = editor.draft.fields[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(price_fields[i].label);
            ImGui::TableNextColumn();
            ImGui::PushID(price_fields[i].key);
            bool present = field.has_value();
            if (ImGui::Checkbox("##set", &present)) {
                if (present) field = 1.0;
                else field.reset();
            }
            ImGui::TableNextColumn();
            if (field) {
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::InputDouble("##value", &*field, 0.0, 0.0, "%.5g");
            } else {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", fallback_label);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    bool valid = true;
    for (size_t i = 0; i < price_fields.size(); ++i) {
        const auto& field = editor.draft.fields[i];
        valid &= !field || valid_price_control(i, *field);
    }
    if (!valid) ImGui::TextWrapped("Enter weights and an overall multiplier from 0 to 10.");
    if (!editor.status.empty()) ImGui::TextWrapped("%s", editor.status.c_str());
    if (ImGui::Button("Clear map values")) {
        editor.draft.fields = {};
        valid = true;
    }
    ImGui::EndDisabled();
    return valid && valid_resale && editor.loaded.editable;
}

void update_price_preview() {
    auto& preview = editor.preview;
    if (preview.unavailable) return;
    try {
        if (!preview.source) preview.source = load_editor_pricing(editor.local_map);
        auto global = preview.source->global;
        if (global.mode == PricingMode::global_only) global.mode = PricingMode::map_first_global;
        const auto tuning = resolve_price_tuning(global, editor.draft.fields);
        const auto& rules = editor.draft.equipment;
        if (preview.tuning && preview.tuning->values == tuning.values && preview.rules == rules) return;

        StationCatalog station{};
        if (preview_station) preview_station(&station);
        if (!station.rows || !preview_stock_count || station.count < preview_stock_count || station.count > 4096)
            throw std::runtime_error("Equipment catalog unavailable");
        preview.offers = shop_offers(station, preview_stock_count, preview.source->equipment.quote(tuning, rules),
                                     preview_equipment_available);
        preview.offers.erase(std::remove_if(preview.offers.begin(), preview.offers.end(),
            [](const EquipmentOffer& offer) { return !offer.dispatchable; }), preview.offers.end());
        preview.tuning = tuning;
        preview.rules = rules;
    } catch (const std::exception& error) {
        preview.unavailable = true;
        framework::log(LogLevel::warning, "pricing editor", "Unable to build price preview: %s", error.what());
    }
}

void draw_map_price(const EquipmentOffer& offer) {
    auto& exact = editor.draft.equipment.exact;
    const auto found = exact.find(offer.id);
    const bool has_map_price = found != exact.end();
    int amount = has_map_price ? found->second : offer.price;
    ImGui::PushID(offer.id.c_str());
    ImGui::TextWrapped("%s", offer.name.c_str());
    const float label_width = ImGui::CalcTextSize("Map price").x + ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x - label_width, 1.f, 13.f * ImGui::GetFontSize()));
    if (ImGui::InputInt("Map price", &amount, 0, 0) && amount > 0) exact.insert_or_assign(offer.id, amount);
    ImGui::SetItemTooltip("Enter a positive whole price. Map prices take priority over outside prices and weights.");
    if (has_map_price) {
        if (ImGui::SmallButton("Clear map price")) exact.erase(found);
    } else {
        ImGui::BeginDisabled(offer.price == 0);
        if (ImGui::SmallButton("Set current price")) exact.emplace(offer.id, offer.price);
        ImGui::EndDisabled();
    }
    ImGui::PopID();
}

void draw_price_preview(bool valid) {
    auto& preview = editor.preview;
    ImGui::TextUnformatted("Price preview");
    if (!valid) {
        ImGui::TextWrapped("Valid map settings are needed to preview prices.");
        return;
    }
    update_price_preview();
    if (preview.unavailable) {
        ImGui::TextWrapped("Equipment prices could not be loaded. See the mod log.");
        return;
    }
    if (preview.source->global.mode == PricingMode::global_only)
        ImGui::TextWrapped("Preview applies draft map weights. Your Global only mode uses global weights in play.");

    const auto selected = std::find_if(preview.offers.begin(), preview.offers.end(), [&](const EquipmentOffer& offer) {
        return offer.id == preview.selected_id;
    });
    if (selected != preview.offers.end()) {
        draw_map_price(*selected);
        update_price_preview();
    } else {
        ImGui::TextUnformatted("Select equipment to set a map price.");
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##equipment_filter", "Search equipment", preview.filter, sizeof preview.filter);
    std::vector<const EquipmentOffer*> shown;
    for (const auto& offer : preview.offers) {
        if (!*preview.filter || ImStristr(offer.name.c_str(), nullptr, preview.filter, nullptr) ||
            ImStristr(offer.id.c_str(), nullptr, preview.filter, nullptr)) shown.push_back(&offer);
    }
    if (shown.empty()) {
        ImGui::TextWrapped(preview.offers.empty() ? "No equipment available." : "No matching equipment.");
        return;
    }

    const auto flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH;
    // Keep a usable list when the panel is short. The panel body can scroll to it.
    const float row_height = ImGui::GetTextLineHeight() + 2.f * ImGui::GetStyle().CellPadding.y;
    const float preview_height = std::max(ImGui::GetContentRegionAvail().y, 4.f * row_height);
    if (!ImGui::BeginTable("##price_preview", 2, flags, {0.f, preview_height})) return;
    ImGui::TableSetupColumn("Equipment", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("$2,147,483,647").x);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
    ImGuiListClipper rows;
    rows.Begin(static_cast<int>(shown.size()));
    while (rows.Step()) {
        for (int i = rows.DisplayStart; i < rows.DisplayEnd; ++i) {
            const auto& offer = *shown[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(offer.id.c_str());
            if (ImGui::Selectable(offer.name.c_str(), preview.selected_id == offer.id,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap) &&
                framework::valid_station_item_id(offer.id)) preview.selected_id = offer.id;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                ImGui::SetTooltip("%s\n%s", offer.name.c_str(), offer.id.c_str());
            ImGui::PopID();
            ImGui::TableNextColumn();
            const auto price = format_shop_price(offer.price);
            const float gap = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(price.c_str()).x;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, gap));
            ImGui::TextUnformatted(price.c_str());
        }
    }
    ImGui::EndTable();
}

bool draw_pricing_body(const WeightTableLayout& table, float settings_width, float side_by_side_width) {
    if (ImGui::GetContentRegionAvail().x >= side_by_side_width &&
        ImGui::BeginTable("##pricing_layout", 2, ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("##settings", ImGuiTableColumnFlags_WidthFixed, settings_width);
        ImGui::TableSetupColumn("##preview", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();
        const bool valid = draw_price_settings(table);
        ImGui::TableNextColumn();
        draw_price_preview(valid);
        ImGui::EndTable();
        return valid;
    }
    const bool valid = draw_price_settings(table);
    ImGui::Separator();
    draw_price_preview(valid);
    return valid;
}

void draw_editor() {
    const EditorStyle editor_style;
    const auto table = measure_weights_table();
    const auto& style = ImGui::GetStyle();
    const float em = ImGui::GetFontSize();
    const float settings_width = table.width + 2.f * style.CellPadding.x;
    const float side_by_side_width = settings_width + 23.f * em + 2.f * style.CellPadding.x;
    const float initial_width = side_by_side_width + 2.f * style.WindowPadding.x + style.ScrollbarSize;
    const editor_ui::PanelLayout layout{{2.f, 3.f}, {std::ceil(initial_width) / em, 30.f}, {17.f, 15.f}, true};
    const editor_ui::FloatingPanel panel("Pricing###paid_vehicles_editor_pricing", editor.open, layout,
                                         editor_ui::PanelAppearance::host);
    if (!panel) return;

    bool can_save = false;
    {
        const editor_ui::PanelBody body("##pricing_body");
        if (body) can_save = draw_pricing_body(table, settings_width, side_by_side_width);
    }
    const auto actions = editor_ui::footer_buttons("Save", "Cancel", can_save);
    if (actions.right) editor.open = false;
    if (actions.left) {
        try {
            save_editor();
        } catch (const std::exception& error) {
            editor.status = "Unable to save map pricing. See the mod log.";
            framework::log(LogLevel::error, "pricing editor", "%s", error.what());
        }
    }
}

// The native toolbar resumes with a stock button after this SameLine. The
// previous item may be the Parcels mod's checkbox when that DLL is present.
void insert_pricing(float offset, float spacing) noexcept {
    const auto same_line = reinterpret_cast<SameLine>(original_same_line);
    same_line(offset, spacing);
    if (!installed || !drawing_toolbar || editor.local_map.empty()) return;
    try {
        if (stock_button("Pricing", 0, editor.open, 0.7f, 0, 0)) {
            if (editor.open) editor.open = false;
            else open_editor();
        }
        same_line(offset, spacing);
    } catch (const std::exception& error) {
        framework::log(LogLevel::error, "pricing editor", "%s", error.what());
        same_line(offset, spacing);
    }
}

bool draw_toolbar(uintptr_t site, uintptr_t settings, uintptr_t tools, float height) noexcept {
    const auto original = reinterpret_cast<Toolbar>(original_toolbar);
    if (!installed || !site || !tools) return original(site, settings, tools, height);
    const auto gui = framework::gui::capture(*loader);
    const framework::gui::FrameScope drawing(gui);
    if (!drawing || !drawing.has_window()) return original(site, settings, tools, height);
    const int frame = ImGui::GetFrameCount();
    try {
        auto filename = pricing_site::native_filename(site);
        if (editor.site != site || filename != editor.filename || frame > editor.frame + 1) {
            editor = {};
            editor.local_map = pricing_site::local_map(filename, pricing_site::local_root());
            editor.filename = std::move(filename);
            editor.site = site;
        }
    } catch (const std::exception& error) {
        editor = {};
        framework::log(LogLevel::warning, "pricing editor", "%s", error.what());
    }
    editor.frame = frame;
    drawing_toolbar = true;
    const bool finished = original(site, settings, tools, height);
    drawing_toolbar = false;
    if (finished) editor.open = false;
    if (editor.open) {
        try {
            draw_editor();
        } catch (const std::exception& error) {
            framework::log(LogLevel::error, "pricing editor", "%s", error.what());
        }
    }
    return finished;
}

bool filter_editor_input(uint32_t* type, uintptr_t window, uintptr_t third, uintptr_t fourth) noexcept {
    const bool handled = reinterpret_cast<Input>(original_input)(type, window, third, fourth);
    // The earlier SDL call has already forwarded these events to ImGui.
    // The editor's terrain handlers run after this call.
    if (installed && editor.open && type && *type >= 0x400 && *type <= 0x403) {
        const auto* context = *reinterpret_cast<ImGuiContext* const*>(loader->game + editor_imgui_context_rva);
        if (context && context->FrameCount == editor.frame) *type = 0;
    }
    return handled;
}
} // namespace

bool initialize_pricing_editor(const MLApi& api) {
    static_assert(IMGUI_VERSION_NUM == 19290);
    static_assert(offsetof(ImGuiContext, FrameCount) == 4);
    if (!native_build::supported(api)) return false;
    constexpr uint8_t button_prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53};
    constexpr uint8_t push_style_prologue[]{0x48,0x83,0xEC,0x28,0xE8,0xA7,0xBD,0x4B,0x00};
    constexpr uint8_t pop_style_prologue[]{0x48,0x83,0xEC,0x38,0xC5,0xF8,0x11,0x74,0x24,0x20};
    if (std::memcmp(api.game + editor_button_rva, button_prologue, sizeof button_prologue) ||
        std::memcmp(api.game + push_editor_style_rva, push_style_prologue, sizeof push_style_prologue) ||
        std::memcmp(api.game + pop_editor_style_rva, pop_style_prologue, sizeof pop_style_prologue))
        return false;

    loader = &api;
    preview_station = framework::station_catalog_reader(api.game);
    preview_stock_count = framework::station_stock_count(api.game);
    preview_equipment_available = &station_equipment_dispatchable;
    stock_button = reinterpret_cast<Button>(api.game + editor_button_rva);
    push_editor_style = reinterpret_cast<void (*)()>(api.game + push_editor_style_rva);
    pop_editor_style = reinterpret_cast<void (*)()>(api.game + pop_editor_style_rva);
    installed = api.HookCall(mod_id, editor_toolbar_call, editor_toolbar_rva,
                             reinterpret_cast<void*>(&draw_toolbar), &original_toolbar) &&
        api.HookCall(mod_id, toolbar_insert_call, same_line_rva,
                     reinterpret_cast<void*>(&insert_pricing), &original_same_line) &&
        api.HookCall(mod_id, editor_input_call, editor_input_rva,
                     reinterpret_cast<void*>(&filter_editor_input), &original_input);
    return installed;
}
