#pragma once

#include <imgui.h>
#include <imgui_internal.h>
#include "dropdown.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace framework::gui {

struct PaperTypography {
    ImFont* regular = nullptr;
    ImFont* bold = nullptr;
    float scale = 0.0f;
};

namespace paper {
inline constexpr ImU32 ink = IM_COL32(48, 38, 29, 255);
inline constexpr ImU32 muted = IM_COL32(110, 91, 71, 255);
inline constexpr ImU32 sheet = IM_COL32(242, 226, 188, 255);
inline constexpr ImU32 inset = IM_COL32(234, 214, 174, 255);
inline constexpr ImU32 rule = IM_COL32(142, 116, 83, 255);
inline constexpr ImU32 outline = IM_COL32(108, 84, 56, 255);
inline constexpr ImU32 button_border = IM_COL32(52, 42, 31, 255);
inline constexpr ImU32 button = IM_COL32(246, 230, 194, 255);
inline constexpr ImU32 hover = IM_COL32(232, 206, 157, 255);
inline constexpr ImU32 pressed = IM_COL32(219, 186, 132, 255);
inline constexpr ImU32 dropdown_field = IM_COL32(235, 217, 177, 255);
inline constexpr ImU32 dropdown_hover = IM_COL32(227, 207, 164, 255);
inline constexpr ImU32 dropdown_selected = IM_COL32(232, 213, 170, 255);
inline constexpr ImU32 dropdown_row_hover = IM_COL32(222, 201, 155, 255);
inline constexpr ImU32 dropdown_row_pressed = IM_COL32(207, 183, 135, 255);
inline constexpr ImU32 dropdown_scrollbar = IM_COL32(217, 197, 151, 255);
inline constexpr ImU32 primary = IM_COL32(224, 192, 137, 255);
inline constexpr ImU32 red = IM_COL32(148, 49, 37, 255);
inline constexpr ImU32 green = IM_COL32(41, 99, 50, 255);
inline constexpr ImU32 backing = IM_COL32(100, 70, 46, 255);
inline constexpr ImU32 metal = IM_COL32(179, 166, 134, 255);
inline constexpr ImU32 metal_light = IM_COL32(220, 209, 175, 255);
}

inline float paper_scale(PaperTypography type = {}) {
    const float scale = type.scale > 0.0f && std::isfinite(type.scale) ? type.scale : ImGui::GetFontSize() / 16.0f;
    return std::clamp(scale, 0.65f, 4.0f);
}

enum class PaperSpacing { standard, host };

// Apply only around the contents of a mod-owned window or popup.
class PaperStyle {
public:
    explicit PaperStyle(PaperTypography type = {}, PaperSpacing spacing = PaperSpacing::standard)
        : has_font_(type.regular != nullptr), standard_spacing_(spacing == PaperSpacing::standard) {
        // Borrowing the game's font atlas skips this DLL's atlas builder, but
        // wrapped text still uses the classifier tables in this copy of ImGui.
        ImTextInitClassifiers();
        const float scale = paper_scale(type);
        const float border = std::max(1.0f, std::round(scale));
        for (const auto& color : colors) ImGui::PushStyleColor(color.slot, color.value);
        if (standard_spacing_) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * scale, 12.0f * scale));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(9.0f * scale, 5.0f * scale));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(9.0f * scale, 6.0f * scale));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 2.0f * scale);
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 2.0f * scale);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 2.0f * scale);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f * scale);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, border);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, border);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, border);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, border);
        if (has_font_) ImGui::PushFont(type.regular, 0.0f);
    }

    ~PaperStyle() {
        if (has_font_) ImGui::PopFont();
        ImGui::PopStyleVar(standard_spacing_ ? 11 : 4);
        ImGui::PopStyleColor(static_cast<int>(sizeof colors / sizeof *colors));
    }

    PaperStyle(const PaperStyle&) = delete;
    PaperStyle& operator=(const PaperStyle&) = delete;

private:
    struct Color { ImGuiCol slot; ImU32 value; };
    static constexpr Color colors[]{
        {ImGuiCol_Text, paper::ink}, {ImGuiCol_TextDisabled, paper::muted},
        {ImGuiCol_WindowBg, paper::sheet}, {ImGuiCol_ChildBg, paper::inset}, {ImGuiCol_PopupBg, paper::sheet},
        {ImGuiCol_Border, paper::outline}, {ImGuiCol_BorderShadow, 0},
        {ImGuiCol_TitleBg, paper::inset}, {ImGuiCol_TitleBgActive, paper::sheet}, {ImGuiCol_TitleBgCollapsed, paper::inset},
        {ImGuiCol_FrameBg, paper::button}, {ImGuiCol_FrameBgHovered, paper::hover}, {ImGuiCol_FrameBgActive, paper::pressed},
        {ImGuiCol_Button, paper::button}, {ImGuiCol_ButtonHovered, paper::hover}, {ImGuiCol_ButtonActive, paper::pressed},
        {ImGuiCol_Header, paper::primary}, {ImGuiCol_HeaderHovered, paper::hover}, {ImGuiCol_HeaderActive, paper::pressed},
        {ImGuiCol_Separator, paper::rule}, {ImGuiCol_CheckMark, paper::ink}, {ImGuiCol_NavCursor, paper::outline},
        {ImGuiCol_ScrollbarBg, paper::inset}, {ImGuiCol_ScrollbarGrab, paper::rule},
        {ImGuiCol_ScrollbarGrabHovered, paper::outline}, {ImGuiCol_ScrollbarGrabActive, paper::ink},
        {ImGuiCol_ResizeGrip, IM_COL32(120, 94, 65, 55)}, {ImGuiCol_ResizeGripHovered, paper::rule},
        {ImGuiCol_ResizeGripActive, paper::outline}, {ImGuiCol_TextSelectedBg, IM_COL32(179, 140, 87, 105)},
        {ImGuiCol_ModalWindowDimBg, IM_COL32(37, 28, 19, 121)},
    };
    bool has_font_;
    bool standard_spacing_;
};

template<class Content>
inline void paper_item_tooltip(PaperTypography type, Content content) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) return;
    const PaperStyle style(type);
    if (ImGui::BeginTooltip()) {
        content();
        ImGui::EndTooltip();
    }
}

enum class PaperAction { normal, primary };

inline bool paper_text_field(const char* label, char* buffer, size_t capacity, ImGuiInputTextFlags flags = 0) {
    ImGui::TextUnformatted(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool changed = ImGui::InputText("##value", buffer, capacity, flags);
    ImGui::PopID();
    return changed;
}

namespace detail {
struct PaperButtonMetrics { float gap, stroke; };

inline PaperButtonMetrics paper_button_metrics() {
    const float scale = paper_scale();
    return {std::max(1.0f, scale), std::max(1.5f, 2.0f * scale)};
}
}

inline float paper_button_outset() {
    const auto metrics = detail::paper_button_metrics();
    return std::ceil(metrics.gap + metrics.stroke * 1.5f + 1.0f);
}

inline bool paper_button(const char* label, ImVec2 size = {}, PaperAction action = PaperAction::normal) {
    const bool dark = action == PaperAction::primary;
    const auto metrics = detail::paper_button_metrics();
    // Keep ImGui's layout, hit testing, and navigation. Paint the button once
    // the widget has resolved its current active state.
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, 0);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, 0);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, 0);
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(2);

    if (!ImGui::IsItemVisible()) return clicked;
    const bool held = ImGui::IsItemActive();
    const ImRect bounds{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    auto* draw = ImGui::GetWindowDrawList();
    if (dark) draw->AddRectFilled(bounds.Min, bounds.Max, ImGui::GetColorU32(held ? paper::red : paper::ink));
    const bool keyline = held && dark;
    const auto frame = keyline ? paper::sheet : (held ? paper::red : paper::button_border);
    const float inner_stroke = keyline ? std::max(1.0f, metrics.stroke * 0.5f) : metrics.stroke;
    draw->AddRect(bounds.Min, bounds.Max, ImGui::GetColorU32(frame), 0.0f, inner_stroke);
    const auto& style = ImGui::GetStyle();
    const auto pad = style.FramePadding;
    ImGui::PushStyleColor(ImGuiCol_Text, dark ? paper::sheet : held ? paper::red : paper::ink);
    ImGui::RenderTextClippedEx(draw, {bounds.Min.x + pad.x, bounds.Min.y + pad.y},
        {bounds.Max.x - pad.x, bounds.Max.y - pad.y}, label, ImGui::FindRenderedTextEnd(label),
        nullptr, style.ButtonTextAlign, &bounds);
    ImGui::PopStyleColor();

    if (held || ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride)) {
        ImRect outer = bounds;
        outer.Expand(metrics.gap + metrics.stroke);
        draw->AddRect(outer.Min, outer.Max, ImGui::GetColorU32(paper::red), 0.0f, metrics.stroke);
    }
    return clicked;
}

inline void paper_heading(const char* label, PaperTypography type = {}, float emphasis = 1.24f) {
    ImGui::PushFont(type.bold, ImGui::GetStyle().FontSizeBase * emphasis);
    ImGui::TextUnformatted(label);
    ImGui::PopFont();
}

inline void paper_rule() {
    const auto p = ImGui::GetCursorScreenPos();
    const float width = std::max(0.0f, ImGui::GetContentRegionAvail().x);
    ImGui::Dummy({width, 1.0f});
    ImGui::GetWindowDrawList()->AddLine({p.x, p.y + 0.5f}, {p.x + width, p.y + 0.5f},
                                       ImGui::GetColorU32(paper::rule));
}

inline bool paper_close(float size) {
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    const bool clicked = ImGui::Button("##close", {size, size});
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    if (!ImGui::IsItemVisible()) return clicked;

    const bool emphasized = ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride) || ImGui::IsItemActive() ||
        (ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible);
    const auto min = ImGui::GetItemRectMin();
    const auto max = ImGui::GetItemRectMax();
    const float x = (min.x + max.x) * 0.5f;
    const float y = (min.y + max.y) * 0.5f;
    const float radius = size * 0.22f;
    auto& draw = *ImGui::GetWindowDrawList();
    const auto ink = ImGui::GetColorU32(paper::red);
    const float thickness = std::max(1.5f, size * 0.09f) * (emphasized ? 1.4f : 1.0f);
    draw.AddLine({x - radius, y - radius}, {x + radius, y + radius}, ink, thickness);
    draw.AddLine({x - radius, y + radius}, {x + radius, y - radius}, ink, thickness);
    ImGui::SetItemTooltip("Close");
    return clicked;
}

// Use an ImGui ID for the field and submit its options in order while open.
class PaperDropdown {
    class Style {
    public:
        explicit Style(ImFont* mono) {
            font_ = mono ? mono : host_mono();
            if (font_) ImGui::PushFont(font_, 0.0f);
            const float scale = paper_scale();
            stroke_ = std::max(1.0f, std::round(scale));
            const float popup_padding_y = std::max(4.0f * scale, ImGui::GetStyle().FramePadding.y);
            for (const auto& color : colors) ImGui::PushStyleColor(color.slot, color.value);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, stroke_);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableRounding, 0.0f);
            ImGui::PushStyleVarY(ImGuiStyleVar_WindowPadding, popup_padding_y);
        }

        ~Style() {
            ImGui::PopStyleVar(6);
            ImGui::PopStyleColor(static_cast<int>(sizeof colors / sizeof *colors));
            if (font_) ImGui::PopFont();
        }

        float stroke() const { return stroke_; }

    private:
        static ImFont* host_mono() {
            const auto* atlas = ImGui::GetIO().Fonts;
            if (!atlas) return nullptr;
            for (auto* font : atlas->Fonts) {
                if (font && std::string_view(font->GetDebugName()).find("CourierPrime-Regular") == 0) return font;
            }
            return nullptr;
        }

        struct Color { ImGuiCol slot; ImU32 value; };
        static constexpr Color colors[]{
            {ImGuiCol_Text, paper::ink}, {ImGuiCol_FrameBg, paper::dropdown_field},
            {ImGuiCol_FrameBgHovered, paper::dropdown_hover}, {ImGuiCol_Button, paper::dropdown_field},
            {ImGuiCol_ButtonHovered, paper::dropdown_hover}, {ImGuiCol_Border, paper::button_border},
            {ImGuiCol_BorderShadow, 0}, {ImGuiCol_PopupBg, paper::sheet},
            {ImGuiCol_Header, paper::dropdown_selected}, {ImGuiCol_HeaderHovered, paper::dropdown_row_hover},
            {ImGuiCol_HeaderActive, paper::dropdown_row_pressed}, {ImGuiCol_NavCursor, paper::outline},
            {ImGuiCol_ScrollbarBg, paper::sheet}, {ImGuiCol_ScrollbarGrab, paper::dropdown_scrollbar},
            {ImGuiCol_ScrollbarGrabHovered, paper::dropdown_scrollbar}, {ImGuiCol_ScrollbarGrabActive, paper::rule},
        };

        ImFont* font_;
        float stroke_;
    };

public:
    PaperDropdown(const char* id, const char* preview, ImFont* mono = nullptr)
        : style_(mono), dropdown_(id, preview, paper::red) {}

    ~PaperDropdown() {
        if (selected_visible_ && !row_held_) {
            ImGui::GetWindowDrawList()->AddRect(selected_.Min, selected_.Max,
                ImGui::GetColorU32(paper::red), 0.0f, style_.stroke());
        }
    }

    explicit operator bool() const { return static_cast<bool>(dropdown_); }

    bool option(const char* label, bool selected) {
        if (selected) ImGui::PushStyleColor(ImGuiCol_HeaderHovered, paper::dropdown_selected);
        const bool chosen = dropdown_.option(label, selected);
        if (selected) ImGui::PopStyleColor();
        row_held_ |= ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                     ImGui::GetCurrentContext()->ActiveIdSource == ImGuiInputSource_Mouse;
        if (selected) {
            selected_visible_ = ImGui::IsItemVisible();
            selected_ = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
            selected_.Expand(-style_.stroke());
        }
        return chosen;
    }

private:
    Style style_;
    Dropdown dropdown_;
    bool row_held_ = false;
    bool selected_visible_ = false;
    ImRect selected_;
};

inline bool paper_choice_field(const char* label, const char* const* options, size_t count, size_t& selected) {
    ImGui::TextUnformatted(label);
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool changed = false;
    {
        PaperDropdown dropdown("##value", selected < count ? options[selected] : "");
        if (dropdown) {
            for (size_t i = 0; i < count; ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (dropdown.option(options[i], i == selected)) {
                    changed = selected != i;
                    selected = i;
                }
                ImGui::PopID();
            }
        }
    }
    ImGui::PopID();
    return changed;
}

class PaperSettingsBody {
public:
    PaperSettingsBody(const char* id, float max_height, float padding = 0.f) {
        ImGui::SetNextWindowSizeConstraints({0, 0}, {FLT_MAX, max_height});
        auto flags = ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize | ImGuiChildFlags_NavFlattened;
        if (padding > 0.f) flags |= ImGuiChildFlags_AlwaysUseWindowPadding;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {padding, padding});
        ImGui::BeginChild(id, {0, 0}, flags);
        ImGui::PopStyleVar();
    }
    ~PaperSettingsBody() { ImGui::EndChild(); }
    PaperSettingsBody(const PaperSettingsBody&) = delete;
    PaperSettingsBody& operator=(const PaperSettingsBody&) = delete;
};

class PaperWindow {
public:
    PaperWindow(const char* id, ImGuiWindowFlags flags = ImGuiWindowFlags_None, PaperTypography type = {})
        : style_(type), visible_(ImGui::Begin(id, nullptr, flags)) {}
    ~PaperWindow() { ImGui::End(); }
    explicit operator bool() const { return visible_; }
private:
    PaperStyle style_;
    bool visible_;
};

// Use inside a paper window or dialog. Inherits its type and spacing.
class PaperCard {
public:
    PaperCard(const char* id, ImVec2 size, ImGuiChildFlags flags = ImGuiChildFlags_None)
        : visible_(ImGui::BeginChild(id, size, flags | ImGuiChildFlags_Borders)) {}
    ~PaperCard() { ImGui::EndChild(); }
    explicit operator bool() const { return visible_; }
    PaperCard(const PaperCard&) = delete;
    PaperCard& operator=(const PaperCard&) = delete;
private:
    bool visible_;
};

enum class PaperBacking { sheet, clipboard };

class PaperDialog {
public:
    // Invoke while the caller needs the dialog. Close it before clearing that state.
    PaperDialog(const char* host, const char* id, const char* title, float width,
                PaperTypography type = {}, PaperBacking backing = PaperBacking::sheet) : style_(type) {
        const auto& viewport = *ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport.WorkPos);
        ImGui::SetNextWindowSize({1.0f, 1.0f});
        ImGui::Begin(host, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDocking |
                     ImGuiWindowFlags_NoFocusOnAppearing);
        if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
        ImGui::SetNextWindowPos(viewport.GetWorkCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
        ImGui::SetNextWindowSize({std::max(1.0f, std::min(width, viewport.WorkSize.x - 12.0f)), 0.0f}, ImGuiCond_Always);
        const float scale = paper_scale(type);
        const bool clipboard = backing == PaperBacking::clipboard;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2((clipboard ? 24.0f : 17.0f) * scale,
                                                               (clipboard ? 25.0f : 14.0f) * scale));
        if (clipboard) ImGui::PushStyleColor(ImGuiCol_PopupBg, paper::backing);
        visible_ = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
        if (clipboard) ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        if (!visible_) return;
        if (clipboard) draw_clipboard(scale);
        const float h = std::max(ImGui::GetFrameHeight(), 22.0f * scale);
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - h;
        ImGui::AlignTextToFramePadding();
        paper_heading(title, type);
        ImGui::SameLine(right);
        close_requested_ = paper_close(h);
        paper_rule();
    }

    ~PaperDialog() {
        if (visible_) ImGui::EndPopup();
        ImGui::End();
    }

    explicit operator bool() const { return visible_; }
    bool close_requested() const { return close_requested_; }
    void close() const { ImGui::CloseCurrentPopup(); }

private:
    static void draw_clipboard(float scale) {
        const auto p = ImGui::GetWindowPos();
        const auto size = ImGui::GetWindowSize();
        if (size.y < 25.0f * scale) return;
        auto& draw = *ImGui::GetWindowDrawList();
        const auto at = [&](float x, float y) { return ImVec2{p.x + x, p.y + y}; };
        const float margin = 8.0f * scale;
        const float center = size.x * 0.5f;
        const float half_clip = 29.0f * scale;
        draw.PushClipRect(at(1.0f, 1.0f), at(size.x - 1.0f, size.y - 1.0f), false);
        draw.AddRectFilled(at(margin, margin + 1.0f), at(size.x - margin, size.y - margin), paper::sheet);
        draw.AddLine(at(margin, size.y - margin), at(size.x - margin, size.y - margin), paper::outline);
        draw.AddRectFilled(at(center - half_clip, 3.0f * scale), at(center + half_clip, 15.0f * scale),
                           paper::metal, 3.0f * scale);
        draw.AddRect(at(center - half_clip, 3.0f * scale), at(center + half_clip, 15.0f * scale),
                     paper::ink, 3.0f * scale);
        draw.AddLine(at(center - half_clip + 5.0f * scale, 6.0f * scale),
                     at(center + half_clip - 5.0f * scale, 6.0f * scale), paper::metal_light);
        draw.PopClipRect();
    }

    PaperStyle style_;
    bool visible_ = false;
    bool close_requested_ = false;
};

}
