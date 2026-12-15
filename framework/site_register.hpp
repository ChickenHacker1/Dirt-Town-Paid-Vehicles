#pragma once

#include <windows.h>
#include <modloader.h>
#include "gui/site_register.hpp"
#include <filesystem>
#include <map>
#include <utility>
#include <vector>

namespace framework::site_register {
namespace fs = std::filesystem;
using gui::site_register::Groups;

struct GroupKeys {
    std::string cash;
    std::string vehicles;
};

using ReadGroups = GroupKeys (*)(const fs::path&);
using ShowGroups = bool (*)();

struct ListLayout {
    int frame = -1;
    float left = 0;
    float last_row_bottom = 0;
    float top = 0;
    float bottom = 0;
};

namespace detail {
constexpr size_t path_stride = 0x28;
using Register = void* (*)(void*, uintptr_t, uintptr_t);
using DrawText = void (*)(ImDrawList*, ImFont*, float, const ImVec2*, ImU32, const char*,
                          const char*, float, const ImVec4*);

inline const MLApi* loader;
inline ReadGroups read_groups;
inline ShowGroups show_groups;
inline void* original_register;
inline void* original_row_text[2];
inline bool installed;

inline bool read(uintptr_t address, void* dest, size_t size) {
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), dest, size, &copied) &&
           copied == size;
}

struct PathString { const wchar_t* data; size_t size; };
struct PathRange { uintptr_t first, end; };

inline fs::path row_path(PathRange paths, size_t index) {
    if (index >= (paths.end - paths.first) / path_stride) return {};
    PathString value{};
    if (!read(paths.first + index * path_stride, &value, sizeof(value)) || !value.size || value.size > 32767)
        return {};
    std::wstring path(value.size, L'\0');
    if (!read(reinterpret_cast<uintptr_t>(value.data), path.data(), path.size() * sizeof(wchar_t)) ||
        path.find(L'\0') != path.npos) return {};
    return fs::path(std::move(path));
}

inline PathRange path_range(uintptr_t paths) {
    PathRange range{};
    if (!read(paths, &range, sizeof(range)) || range.end < range.first ||
        (range.end - range.first) % path_stride || (range.end - range.first) / path_stride > 4096) return {};
    return range;
}

struct CachedGroups { GroupKeys keys; Groups groups; uint64_t read_at; };
inline std::map<fs::path, CachedGroups> cached;
inline std::map<std::string, unsigned, std::less<>> cash_numbers, vehicle_numbers;
inline const std::vector<Groups>* drawing;
inline size_t next_row;
inline ListLayout layout;

inline unsigned number(std::map<std::string, unsigned, std::less<>>& numbers, const std::string& key) {
    if (key.empty()) return 0;
    return numbers.try_emplace(key, static_cast<unsigned>(numbers.size() + 1)).first->second;
}

inline const CachedGroups& groups_for(const fs::path& path, uint64_t now) {
    static const CachedGroups empty{};
    if (path.empty() || !read_groups) return empty;
    const auto found = cached.find(path);
    if (found != cached.end() && now - found->second.read_at < 1000) return found->second;
    auto keys = read_groups(path);
    const Groups groups{number(cash_numbers, keys.cash), number(vehicle_numbers, keys.vehicles)};
    return cached.insert_or_assign(path, CachedGroups{std::move(keys), groups, now}).first->second;
}

inline void* draw_register(void* result, uintptr_t paths, uintptr_t board) {
    const auto native = reinterpret_cast<Register>(original_register);
    if (!installed || !show_groups()) return native(result, paths, board);
    const auto captured = gui::capture(*loader);
    const gui::FrameScope frame(captured);
    if (!frame) return native(result, paths, board);

    std::vector<Groups> groups;
    try {
        const auto range = path_range(paths);
        const size_t count = (range.end - range.first) / path_stride;
        const auto now = GetTickCount64();
        groups.reserve(count);
        for (size_t i = 0; i < count; ++i) groups.push_back(groups_for(row_path(range, i), now).groups);
    } catch (const std::exception&) {
        return native(result, paths, board);
    }
    drawing = &groups;
    next_row = 0;
    layout = {ImGui::GetFrameCount()};
    struct Finish { ~Finish() { drawing = nullptr; } } finish;
    return native(result, paths, board);
}

template<size_t layout>
void row_text(ImDrawList* list, ImFont* font, float pixels, const ImVec2* pos, ImU32 color,
              const char* text, const char* end, float wrap, const ImVec4* clip) {
    reinterpret_cast<DrawText>(original_row_text[layout])(list, font, pixels, pos, color, text, end, wrap, clip);
    if (!drawing || next_row >= drawing->size()) return;
    const auto groups = (*drawing)[next_row++];
    if (pos && pos->y < list->GetClipRectMax().y && pos->y + pixels >= list->GetClipRectMin().y) {
        detail::layout.left = pos->x;
        detail::layout.last_row_bottom = pos->y + pixels;
        detail::layout.top = list->GetClipRectMin().y;
        detail::layout.bottom = list->GetClipRectMax().y;
    }
    if ((!groups.cash && !groups.vehicles) || !font || !pos || !text) return;
    const float right = list->GetClipRectMax().x - pixels * 4.5f;
    const std::string_view name = end ? std::string_view(text, end - text) : std::string_view(text);
    try {
        gui::site_register::group_badges(*list, *font, pixels, *pos, name, right, groups);
    } catch (const std::exception&) {}
}
} // namespace detail

inline bool initialize(const MLApi& api, const char* id, ReadGroups read_groups, ShowGroups show_groups) {
    using namespace detail;
    loader = &api;
    detail::read_groups = read_groups;
    detail::show_groups = show_groups;
    installed = api.HookCall(id, 0x1297E3F, 0x1280CF0, reinterpret_cast<void*>(&draw_register), &original_register) &&
        api.HookCall(id, 0x1281D03, 0x183F930, reinterpret_cast<void*>(&row_text<0>), &original_row_text[0]) &&
        api.HookCall(id, 0x12824D0, 0x183F930, reinterpret_cast<void*>(&row_text<1>), &original_row_text[1]);
    return installed;
}

inline bool available() { return detail::installed; }
inline ListLayout list_layout() { return detail::layout; }
inline fs::path map_at(uintptr_t paths, size_t index) { return detail::row_path(detail::path_range(paths), index); }
inline Groups numbers_for(const fs::path& path) { return detail::groups_for(path, GetTickCount64()).groups; }
inline GroupKeys keys_for(const fs::path& path) { return detail::groups_for(path, GetTickCount64()).keys; }
} // namespace framework::site_register
