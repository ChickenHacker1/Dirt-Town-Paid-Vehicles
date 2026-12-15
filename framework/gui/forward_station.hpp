#pragma once

#include "gui.hpp"

namespace framework::gui::station {

// A Station sheet supplies screen-space anchors. Keep overlays tight so the
// game's neighboring windows and controls retain their input regions.
class Overlay {
public:
    Overlay(const char* id, Rect bounds, ImGuiWindowFlags extra_flags = 0) {
        ImGui::SetNextWindowPos(bounds.min);
        ImGui::SetNextWindowSize({bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        visible_ = ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                               ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBackground |
                               ImGuiWindowFlags_NoFocusOnAppearing | extra_flags);
        ImGui::PopStyleVar();
        if (visible_) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    }
    ~Overlay() { ImGui::End(); }
    explicit operator bool() const { return visible_; }
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

private:
    bool visible_;
};

struct Control {
    bool activated, hovered, held, focused;
};

inline Control control(const char* id, Rect bounds) {
    auto& context = *ImGui::GetCurrentContext();
    const bool local_keyboard = !(context.IO.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard);
    const ImGuiID widget = ImGui::GetID(id);
    const ImGuiID saved_activation = context.NavActivateDownId;
    ImGui::SetCursorScreenPos(bounds.min);
    if (local_keyboard) {
        context.NextItemData.ItemFlagsSet |= ImGuiItemFlags_Inputable;
        if (context.NavActivateId == widget && (context.NavActivateFlags & ImGuiActivateFlags_FromTabbing))
            context.NavActivateDownId = 0;
    }
    bool activated = ImGui::InvisibleButton(id, {bounds.max.x - bounds.min.x, bounds.max.y - bounds.min.y},
                                            ImGuiButtonFlags_EnableNav);
    if (local_keyboard) context.NavActivateDownId = saved_activation;
    const bool focused = ImGui::IsItemFocused();
    if (local_keyboard && focused && !(context.LastItemData.ItemFlags & ImGuiItemFlags_Disabled)) {
        for (const auto key : {ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space}) {
            if (ImGui::IsKeyPressed(key, ImGuiInputFlags_None, widget)) {
                ImGui::SetKeyOwner(key, widget, ImGuiInputFlags_LockUntilRelease);
                activated = true;
                break;
            }
        }
    }
    return {activated, ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride),
            ImGui::IsItemActive(), focused};
}

struct TabPalette {
    ImU32 ink, muted, underline;
};

inline constexpr TabPalette shop_tab_palette{
    IM_COL32(43, 38, 28, 255), IM_COL32(101, 89, 67, 255), IM_COL32(17, 155, 136, 255)};
inline constexpr TabPalette dispatch_tab_palette{
    shop_tab_palette.ink, shop_tab_palette.muted, IM_COL32(232, 100, 30, 255)};

namespace detail {
struct NavigationState {
    bool activated, hovered, keyboard_focused;
};

inline NavigationState navigation_control(const char* id, Rect area) {
    const auto widget = ImGui::GetID(id);
    // A mouse click can assign ImGui's navigation ID. The Station painters
    // draw a focus cue only when the player is using navigation.
    ImGui::PushStyleColor(ImGuiCol_NavCursor, IM_COL32(0, 0, 0, 0));
    const auto item = control(id, area);
    ImGui::PopStyleColor();

    const auto& context = *ImGui::GetCurrentContext();
    auto& storage = *ImGui::GetStateStorage();
    const auto key = ImHashStr("##station_keyboard", 0, widget);
    const bool had_tab_focus = storage.GetBool(key);
    const bool tabbed_here = item.focused && context.NavActivateId == widget &&
                             (context.NavActivateFlags & ImGuiActivateFlags_FromTabbing);
    const bool pointer_used = ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                              context.IO.MouseDelta.x != 0.f || context.IO.MouseDelta.y != 0.f;
    const bool tab_focus = tabbed_here || (had_tab_focus && item.focused && !pointer_used);
    if (tab_focus != had_tab_focus) storage.SetBool(key, tab_focus);
    const bool nav_visible = context.NavCursorVisible && context.NavHighlightItemUnderNav;
    return {item.activated, item.hovered, item.focused && (nav_visible || tab_focus)};
}
}  // namespace detail

struct BoxedTab {
    ImFont& font;
    float scale;
    float caption_pixels = 0.f;
    bool wrap_caption = false;

    float minimum_height(const char* caption, float width) const {
        return text_size(font, pixels(), caption, wrap_width(width)).y + 10.f * scale;
    }

    bool draw(const char* id, const char* caption, Rect area, bool selected, bool enabled = true) const {
        ImGui::BeginDisabled(!enabled);
        const auto state = detail::navigation_control(id, area);
        ImGui::EndDisabled();
        constexpr ImU32 ink = IM_COL32(42, 35, 24, 255);
        constexpr ImU32 gold = IM_COL32(205, 182, 128, 255);
        constexpr ImU32 orange = IM_COL32(232, 100, 30, 255);
        constexpr ImU32 red = IM_COL32(179, 58, 43, 255);
        constexpr ImU32 disabled_face = IM_COL32(220, 216, 202, 255);
        constexpr ImU32 disabled_ink = IM_COL32(102, 94, 76, 255);
        const bool highlighted = enabled && (state.hovered || state.keyboard_focused);
        const float stroke = std::max(1.f, (highlighted ? 2.8f : 2.f) * scale);
        const float inset = stroke * .5f;
        auto& draw = *ImGui::GetWindowDrawList();
        if (enabled && !selected) {
            const float shadow = 2.f * scale;
            draw.AddRectFilled({area.min.x + shadow, area.min.y + shadow},
                               {area.max.x + shadow, area.max.y + shadow}, ink);
        }
        const ImU32 caption_color = enabled ? ink : disabled_ink;
        draw.AddRectFilled(area.min, area.max, enabled ? (selected ? orange : gold) : disabled_face);
        draw.AddRect({area.min.x + inset, area.min.y + inset}, {area.max.x - inset, area.max.y - inset},
                     highlighted ? red : caption_color, 0.f, stroke);
        const float wrap = wrap_width(area.max.x - area.min.x);
        const auto label = text_size(font, pixels(), caption, wrap);
        const ImVec2 pos{(area.min.x + area.max.x - label.x) * .5f,
                         (area.min.y + area.max.y - label.y) * .5f};
        const ImVec4 clip{area.min.x, area.min.y, area.max.x, area.max.y};
        draw.AddText(&font, pixels(), pos, caption_color, caption, nullptr, wrap, &clip);
        return enabled && state.activated;
    }

private:
    float pixels() const { return caption_pixels > 0.f ? caption_pixels : 12.5f * scale; }
    float wrap_width(float width) const { return wrap_caption ? std::max(1.f, width - 12.f * scale) : 0.f; }
};

struct Tabs {
    using State = detail::NavigationState;

    ImFont& font;
    float scale;
    float (*measure)(const char*) = nullptr;
    float native_caption_size = 0.f;

    float caption_size() const { return native_caption_size > 0.f ? native_caption_size : 12.5f * scale; }

    float after(ImVec2 caption, const char* label) const {
        return caption.x + width(label) + 23 * scale;
    }

    Rect bounds(ImVec2 caption, const char* label) const {
        return {{caption.x - 5 * scale, caption.y - 3 * scale},
                {caption.x + width(label) + 5 * scale, caption.y + 19 * scale}};
    }

    State interact(const char* label, Rect area) const { return detail::navigation_control(label, area); }

    void paint(const char* label, ImVec2 caption, Rect area, State state, bool selected, TabPalette palette) const {
        auto& draw = *ImGui::GetWindowDrawList();
        draw.AddText(&font, caption_size(), caption, selected || state.hovered ? palette.ink : palette.muted, label);
        if (selected)
            draw.AddRectFilled({caption.x, caption.y + 14 * scale},
                               {area.max.x - 5 * scale, caption.y + 17 * scale}, palette.underline);
        if (state.keyboard_focused) draw.AddRect(area.min, area.max, palette.underline);
    }

private:
    float width(const char* label) const {
        return measure ? measure(label) : text_size(font, caption_size(), label).x;
    }
};

struct EquipmentCard {
    using State = detail::NavigationState;

    ImFont& font;
    float scale;

    State interact(const char* id, Rect area) const { return detail::navigation_control(id, area); }

    template<class DrawThumbnail>
    void paint(Rect area, float image_height, const char* title, const char* price, State state, bool selected,
               DrawThumbnail&& thumbnail) const {
        constexpr ImU32 ink = IM_COL32(43, 38, 28, 255);
        constexpr ImU32 teal = IM_COL32(22, 160, 138, 255);
        constexpr ImU32 pale_teal = IM_COL32(228, 244, 241, 255);
        const float rounding = 4.f * scale;
        const bool highlighted = state.hovered || state.keyboard_focused;
        const auto a = area.min;
        const auto b = area.max;
        const ImVec2 image_end{b.x, a.y + image_height};
        auto& draw = *ImGui::GetWindowDrawList();
        draw.AddRectFilled({a.x, a.y + 2.f * scale}, {b.x, b.y + 2.f * scale},
                           IM_COL32(0, 0, 0, 45), rounding);
        draw.AddRectFilled(a, b, IM_COL32_WHITE, rounding);
        if (highlighted)
            draw.AddRectFilled({a.x, image_end.y}, b, pale_teal, rounding, ImDrawFlags_RoundCornersBottom);
        thumbnail(draw, Rect{a, image_end}, rounding, ImDrawFlags_RoundCornersTop);

        const float badge = text_size(font, 12.f * scale, price).x + 12.f * scale;
        draw.AddRectFilled({b.x - badge - 5.f * scale, a.y + 5.f * scale},
                           {b.x - 5.f * scale, a.y + 24.f * scale},
                           IM_COL32(244, 229, 182, 255), 2.f * scale);
        draw.AddText(&font, 12.f * scale, {b.x - badge + scale, a.y + 8.f * scale}, ink, price);

        draw.PushClipRect({a.x, image_end.y}, b, true);
        draw.AddText(&font, 13.f * scale, {a.x + 7.f * scale, image_end.y + 6.f * scale},
                     selected ? teal : ink, title);
        draw.PopClipRect();
        if (selected) {
            const float stroke = std::max(1.f, 2.5f * scale);
            const float inset = stroke * .5f;
            draw.AddRect({a.x + inset, a.y + inset}, {b.x - inset, b.y - inset},
                         teal, rounding - inset, stroke);
        }
    }
};

}  // namespace framework::gui::station
