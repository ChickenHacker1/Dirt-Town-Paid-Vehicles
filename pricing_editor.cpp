#define NOMINMAX
#include <windows.h>
#include "modloader.h"
#include "catalog.hpp"
#include "native_build.hpp"
#include "native_site.hpp"
#include "framework/session_log.hpp"
#include "framework/gui/gui.hpp"
#include "framework/gui/editor.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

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
bool installed;
void* original_toolbar;
void* original_same_line;
void* original_input;
Button stock_button;
void (*push_editor_style)();
void (*pop_editor_style)();
thread_local bool drawing_toolbar;

struct PricingEditor {
    fs::path filename, local_map;
    uintptr_t site = 0;
    int frame = -1;
    bool open = false;
    MapPricing loaded;
    PriceOverrides draft{};
    std::string status;
};
PricingEditor editor;

struct EditorStyle {
    EditorStyle() { push_editor_style(); }
    ~EditorStyle() { pop_editor_style(); }
};

void open_editor() {
    const auto map = pricing_site::local_map(editor.filename, pricing_site::local_root());
    if (map.empty() || map != editor.local_map) return;
    std::vector<std::string> warnings;
    editor.loaded = read_map_pricing(map_pricing_path(map), warnings);
    editor.draft = editor.loaded.fields;
    editor.status = editor.loaded.editable ? std::string{} : "This map's pricing file could not be read.";
    for (const auto& message : warnings) framework::log(LogLevel::warning, "pricing editor", "%s", message.c_str());
    editor.open = true;
}

void save_editor() {
    const auto map = pricing_site::local_map(editor.filename, pricing_site::local_root());
    if (map.empty() || map != editor.local_map) throw std::runtime_error("The editable site changed");
    const auto sidecar = map_pricing_path(map);
    std::vector<std::string> warnings;
    const auto latest = read_map_pricing(sidecar, warnings);
    if (!latest.editable || latest.fields != editor.loaded.fields) {
        editor.status = "Map pricing changed on disk. Close and reopen Pricing to load it again.";
        return;
    }
    save_map_pricing(sidecar, editor.draft);
    editor.open = false;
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

void same_line_if_button_fits(const char* label, float right_edge) {
    const auto& style = ImGui::GetStyle();
    const float width = ImGui::CalcTextSize(label).x + 2.f * style.FramePadding.x;
    if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right_edge) ImGui::SameLine();
}

void draw_editor() {
    const EditorStyle editor_style;
    const auto table = measure_weights_table();
    const auto& style = ImGui::GetStyle();
    const float table_window_width = table.width + 2.f * style.WindowPadding.x + style.ScrollbarSize;
    const float initial_width_em = std::max(32.f, std::ceil(table_window_width) / ImGui::GetFontSize());
    const editor_ui::PanelLayout layout{{2.f, 3.f}, {initial_width_em, 26.f}, {17.f, 15.f}, true};
    const editor_ui::FloatingPanel panel("Pricing###paid_vehicles_editor_pricing", editor.open, layout,
                                         editor_ui::PanelAppearance::host);
    if (!panel) return;
    ImGui::TextWrapped("Set this map's price weights. Unchecked fields follow the player's pricing mode.");
    ImGui::TextWrapped("1 keeps the usual influence. 0 uses the reference. Above 1 amplifies the difference.");

    bool valid = true;
    ImGui::BeginDisabled(!editor.loaded.editable);
    if (begin_weights_table(table)) {
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < price_fields.size(); ++i) {
            auto& field = editor.draft[i];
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
                valid &= valid_price_control(i, *field);
            } else {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", fallback_label);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (!valid) ImGui::TextWrapped("Enter weights from 0 to 10 and an overall multiplier from 0.01 to 10.");
    if (!editor.status.empty()) ImGui::TextWrapped("%s", editor.status.c_str());
    const float right_edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    ImGui::BeginDisabled(!valid);
    const bool save = ImGui::Button("Save map pricing");
    ImGui::EndDisabled();
    constexpr char clear_label[] = "Clear map values";
    same_line_if_button_fits(clear_label, right_edge);
    if (ImGui::Button(clear_label)) editor.draft = {};
    ImGui::EndDisabled();
    constexpr char cancel_label[] = "Cancel";
    same_line_if_button_fits(cancel_label, right_edge);
    if (ImGui::Button(cancel_label)) editor.open = false;
    if (save) {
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
