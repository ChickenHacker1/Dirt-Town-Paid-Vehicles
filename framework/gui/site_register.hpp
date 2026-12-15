#pragma once

#include "gui.hpp"
#include <algorithm>
#include <string>

namespace framework::gui::site_register {

struct Groups {
    unsigned cash = 0;
    unsigned vehicles = 0;
};

inline void truck(ImDrawList& draw, ImVec2 pos, float height, ImU32 ink) {
    const auto point = [&](float x, float y) { return ImVec2{pos.x + x * height, pos.y + y * height}; };
    draw.AddRectFilled(point(0, .18f), point(.76f, .72f), ink, .06f * height);
    const ImVec2 cab[]{point(.81f, .32f), point(1.03f, .32f), point(1.23f, .54f),
                       point(1.23f, .72f), point(.81f, .72f)};
    draw.AddConvexPolyFilled(cab, 5, ink);
    draw.AddCircleFilled(point(.25f, .79f), .13f * height, ink);
    draw.AddCircleFilled(point(1.02f, .79f), .13f * height, ink);
}

// The text begins after the native site name. Reserve the rightmost column for the saved date.
inline void group_badges(ImDrawList& draw, ImFont& font, float pixels, ImVec2 name_pos,
                         std::string_view name, float right, Groups groups) {
    if ((!groups.cash && !groups.vehicles) || pixels <= 0) return;
    constexpr ImU32 black = IM_COL32(23, 21, 17, 255);
    const float size = pixels * .79f;
    const float gap = pixels * .62f;
    const std::string cash = groups.cash ? "$-" + std::to_string(groups.cash) : std::string{};
    const std::string vehicles = groups.vehicles ? "-" + std::to_string(groups.vehicles) : std::string{};
    const float cash_width = cash.empty() ? 0.f : text_size(font, size, cash).x;
    const float vehicle_width = vehicles.empty() ? 0.f : 1.30f * size + text_size(font, size, vehicles).x;
    float x = name_pos.x + text_size(font, pixels, name).x + gap;
    const float y = name_pos.y + (pixels - size) * .5f;
    if (x + cash_width + vehicle_width + (cash_width && vehicle_width ? gap : 0.f) > right) return;
    if (cash_width) {
        draw.AddText(&font, size, {x, y}, black, cash.c_str());
        x += cash_width + gap;
    }
    if (vehicle_width) {
        truck(draw, {x, y}, size, black);
        draw.AddText(&font, size, {x + 1.30f * size, y}, black, vehicles.c_str());
    }
}

inline void run_badge(ImDrawList& draw, ImFont& font, float pixels, ImVec2 name_pos,
                      std::string_view name, float right, unsigned run) {
    if (!run || pixels <= 0) return;
    constexpr ImU32 black = IM_COL32(23, 21, 17, 255);
    const auto label = "Run " + std::to_string(run);
    const float size = pixels * .79f;
    const float x = name_pos.x + text_size(font, pixels, name).x + pixels * .62f;
    if (x + text_size(font, size, label).x <= right)
        draw.AddText(&font, size, {x, name_pos.y + (pixels - size) * .5f}, black, label.c_str());
}

} // namespace framework::gui::site_register
