#ifndef DIRT_TOWN_SHARED_GUI_HPP
#define DIRT_TOWN_SHARED_GUI_HPP

#include <modloader.h>
#include <imgui.h>
#include <imgui_internal.h>

#include "paper.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace framework::gui {

inline PaperTypography paper_typography(const MLImGui& frame) {
    return {static_cast<ImFont*>(frame.font_regular), static_cast<ImFont*>(frame.font_bold), frame.scale};
}

namespace detail {
inline bool game_is(const MLApi& loader, const char* id) {
    return loader.version >= 3 && loader.game && loader.game_id && std::strcmp(loader.game_id, id) == 0;
}

inline MLImGui capture_native(const MLApi& loader) {
    const bool current = game_is(loader, "25c710534b58");
    if (!current && !game_is(loader, "3c3449b46d64")) return {};
    const uint32_t context_rva = current ? 0x21B18E8 : 0x21B08E8;
    const uint32_t allocator_rva = current ? 0x1C35558 : 0x1C34538;
    const uint32_t free_rva = current ? 0x1C35550 : 0x1C34530;
    const uint32_t allocator_user_rva = current ? 0x21B1960 : 0x21B0960;
    auto* context = *reinterpret_cast<ImGuiContext* const*>(loader.game + context_rva);
    if (!context || !context->WithinFrameScope || !context->IO.Fonts) return {};
    MLImGui gui{};
    gui.context = context;
    gui.alloc = *reinterpret_cast<const ImGuiMemAllocFunc*>(loader.game + allocator_rva);
    gui.free = *reinterpret_cast<const ImGuiMemFreeFunc*>(loader.game + free_rva);
    gui.user = *reinterpret_cast<void* const*>(loader.game + allocator_user_rva);
    gui.scale = std::clamp(context->IO.DisplaySize.y / 1080.f, 0.6f, 4.f);
    for (auto* font : context->IO.Fonts->Fonts) {
        if (!font || font->Sources.empty()) continue;
        const std::string_view name = font->Sources[0]->Name;
        if (name.compare(0, 14, "Roboto-Regular") == 0) gui.font_regular = font;
        if (name.compare(0, 11, "Roboto-Bold") == 0) gui.font_bold = font;
        if (name.compare(0, 12, "Roboto-Black") == 0) gui.font_black = font;
        if (name.compare(0, 20, "CourierPrime-Regular") == 0) gui.font_mono = font;
        if (name.compare(0, 17, "CourierPrime-Bold") == 0) gui.font_mono_bold = font;
    }
    if (!gui.font_regular) gui.font_regular = context->IO.FontDefault;
    if (!gui.font_regular && !context->IO.Fonts->Fonts.empty()) gui.font_regular = context->IO.Fonts->Fonts[0];
    if (!gui.font_bold) gui.font_bold = gui.font_regular;
    return gui;
}

using FrameCallback = void (*)(uintptr_t site);
using DrawHud = void (*)(uintptr_t renderer, uintptr_t site);
inline FrameCallback native_frame_callback;
inline void* native_hud_draw;

inline void draw_native_frame(uintptr_t renderer, uintptr_t site) {
    reinterpret_cast<DrawHud>(native_hud_draw)(renderer, site);
    native_frame_callback(site);
}
}  // namespace detail

// A module can register one frame callback. The retail fallback runs from the
// single-player HUD draw call and uses the loader's normal hook chaining.
inline bool subscribe_frame(const MLApi& loader, const char* id, detail::FrameCallback callback) {
    if (detail::game_is(loader, "3c3449b46d64") && !loader.engine) {
        if (!loader.HookCall || detail::native_frame_callback) return false;
        detail::native_frame_callback = callback;
        if (loader.HookCall(id, 0x912296, 0xCE8CC0, reinterpret_cast<void*>(&detail::draw_native_frame),
                            &detail::native_hud_draw)) return true;
        detail::native_frame_callback = nullptr;
        return false;
    }
    return loader.Subscribe && loader.Subscribe(id, ML_FRAME, reinterpret_cast<void*>(callback));
}

// Capture the loader's frame data on the render thread. ImGui allocations
// made by this DLL against the game's context must use the game's allocator.
inline MLImGui capture(const MLApi& loader) {
    MLImGui gui{};
    if (!loader.ImGui || !loader.ImGui(&gui)) gui = detail::capture_native(loader);
    if (!gui.context || !gui.alloc || !gui.free) return {};
    ImGui::SetAllocatorFunctions(gui.alloc, gui.free, gui.user);
    return gui;
}

class FrameScope {
public:
    explicit FrameScope(const MLImGui& gui)
        : previous_(ImGui::GetCurrentContext()), context_(static_cast<ImGuiContext*>(gui.context)) {
        if (context_ && !context_->WithinFrameScope) context_ = nullptr;
        if (context_) ImGui::SetCurrentContext(context_);
    }

    ~FrameScope() {
        if (context_) ImGui::SetCurrentContext(previous_);
    }

    FrameScope(const FrameScope&) = delete;
    FrameScope& operator=(const FrameScope&) = delete;

    explicit operator bool() const { return context_ != nullptr; }
    bool has_window() const { return context_ && context_->CurrentWindow; }

private:
    ImGuiContext* previous_;
    ImGuiContext* context_;
};

struct Rect {
    ImVec2 min;
    ImVec2 max;

    bool contains(ImVec2 point) const {
        return point.x >= min.x && point.x < max.x && point.y >= min.y && point.y < max.y;
    }
};

inline ImVec2 text_size(ImFont& font, float pixels, std::string_view text, float wrap_width = 0.f) {
    if (text.empty()) return {};
    return font.CalcTextSizeA(pixels, FLT_MAX, wrap_width, text.data(), text.data() + text.size());
}

// Place widgets inside the current native window with module-local IDs.
// Read height() after drawing to tell the host how much vertical space to reserve.
class InlineRegion {
public:
    InlineRegion(const char* id, ImVec2 origin)
        : previous_cursor_(ImGui::GetCursorScreenPos()), origin_(origin) {
        ImGui::SetCursorScreenPos(origin_);
        ImGui::PushID(id);
    }

    ~InlineRegion() {
        ImGui::PopID();
        ImGui::SetCursorScreenPos(previous_cursor_);
    }

    InlineRegion(const InlineRegion&) = delete;
    InlineRegion& operator=(const InlineRegion&) = delete;

    float height() const { return ImGui::GetCursorScreenPos().y - origin_.y; }

private:
    ImVec2 previous_cursor_;
    ImVec2 origin_;
};

enum class HudCorner { top_left, top_right, bottom_left, bottom_right };

struct HudLabelStyle {
    float font_size = 14.f;
    ImVec2 padding{9.f, 6.f};
    ImVec2 margin{12.f, 12.f};
    ImVec2 shadow_offset{2.f, 3.f};
    ImU32 background = IM_COL32(238, 223, 166, 255);
    ImU32 ink = IM_COL32(42, 33, 20, 255);
    ImU32 shadow = IM_COL32(32, 25, 15, 80);
};

// Draw a passive label in the active frame. Font size and padding are scaled
// logical units. Viewport margins and the shadow offset are screen pixels.
inline void hud_label(ImFont& font, float scale, std::string_view text,
                      HudCorner corner = HudCorner::top_right, const HudLabelStyle& style = {}) {
    if (text.empty() || !std::isfinite(scale) || scale <= 0.f) return;
    auto* viewport = ImGui::GetMainViewport();
    const float pixels = style.font_size * scale;
    const ImVec2 padding{style.padding.x * scale, style.padding.y * scale};
    const ImVec2 room{viewport->Size.x - 2.f * style.margin.x, viewport->Size.y - 2.f * style.margin.y};
    const float available_width = room.x - 2.f * padding.x;
    if (available_width <= 0.f || room.y <= 0.f || pixels <= 0.f) return;

    auto measured = text_size(font, pixels, text);
    const float wrap = measured.x > available_width ? available_width : 0.f;
    if (wrap > 0.f) measured = text_size(font, pixels, text, wrap);
    const ImVec2 size{(std::min)(room.x, measured.x + 2.f * padding.x),
                      (std::min)(room.y, measured.y + 2.f * padding.y)};
    ImVec2 min{viewport->Pos.x + style.margin.x, viewport->Pos.y + style.margin.y};
    if (corner == HudCorner::top_right || corner == HudCorner::bottom_right) min.x += room.x - size.x;
    if (corner == HudCorner::bottom_left || corner == HudCorner::bottom_right) min.y += room.y - size.y;
    const ImVec2 max{min.x + size.x, min.y + size.y};

    auto& draw = *ImGui::GetForegroundDrawList(viewport);
    draw.AddRectFilled({min.x + style.shadow_offset.x, min.y + style.shadow_offset.y},
                       {max.x + style.shadow_offset.x, max.y + style.shadow_offset.y}, style.shadow);
    draw.AddRectFilled(min, max, style.background);
    const ImVec4 clip{min.x, min.y, max.x, max.y};
    draw.AddText(&font, pixels, {min.x + padding.x, min.y + padding.y}, style.ink,
                 text.data(), text.data() + text.size(), wrap, &clip);
}

}  // namespace framework::gui

#endif
