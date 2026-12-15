#define NOMINMAX
#include <windows.h>
#include <modloader.h>

#include "register_runs.hpp"
#include "catalog.hpp"
#include "linked_runs.hpp"
#include "native_site.hpp"
#include "framework/gui/paper.hpp"
#include "framework/session_log.hpp"
#include "framework/site_register.hpp"

#include <cmath>
#include <map>

namespace {
namespace fs = std::filesystem;
namespace gui = framework::gui;
namespace site_register = framework::site_register;
namespace native = framework::site_register::detail;
constexpr char mod_id[] = "paid_vehicles";
constexpr uintptr_t site_stride = 0xD0;
constexpr uintptr_t save_stride = 0xA8;
constexpr uintptr_t selected_site_offset = 0x118;
constexpr uintptr_t saves_site_offset = 0x120;
constexpr uintptr_t site_saves_offset = 0xA0;

struct Command {
    unsigned action;
    unsigned padding;
    size_t site;
    size_t save;
    char* text;
    size_t text_size;
    char storage[16];
    uint64_t detail;
};
static_assert(sizeof(Command) == 0x40);

using Menu = Command* (*)(Command*, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using Saves = Command* (*)(Command*, uintptr_t);

const MLApi* loader;
void* original_menu;
void* original_saves;
void* original_save_text[2];
bool installed;
uintptr_t register_paths;
bool picker_open;

struct SaveSlot {
    std::optional<linked_runs::Run> run;
    fs::file_time_type modified{};
};
struct SaveCache { SaveSlot slot; uint64_t checked_at; };
std::map<fs::path, SaveCache> save_cache;
const std::vector<SaveSlot>* drawing_saves;
size_t next_save;

fs::path selected_map(uintptr_t paths, size_t index) {
    return pricing_site::local_map(site_register::map_at(paths, index), pricing_site::local_root());
}

int selected_site(uintptr_t board, uintptr_t offset) {
    int selected = -1;
    native::read(board + offset, &selected, sizeof(selected));
    return selected;
}

std::string map_group(const fs::path& map) {
    return site_register::keys_for(map).vehicles;
}

fs::path save_path(uintptr_t save, const fs::path& folder) {
    struct Path { const char* text; size_t size; } path{};
    if (!native::read(save, &path, sizeof(path)) || !path.size || path.size > 32767) return {};
    std::string text(path.size, '\0');
    if (!native::read(reinterpret_cast<uintptr_t>(path.text), text.data(), text.size()) || text.find('\0') != text.npos)
        return {};
    auto file = fs::u8path(text);
    if (file.extension().empty()) file += L".save";
    if (_wcsicmp(file.extension().c_str(), L".save") != 0) return {};
    if (file.is_relative() && !file.has_root_path()) {
        if (file.has_parent_path() && _wcsicmp(file.parent_path().c_str(), L"saves") != 0) return {};
        file = folder / file.filename();
    }
    if (_wcsicmp(file.lexically_normal().parent_path().c_str(), folder.c_str()) != 0) return {};
    std::error_code error;
    return fs::is_regular_file(fs::symlink_status(file, error)) ? file : fs::path{};
}

SaveSlot slot_for(const fs::path& file, uint64_t now) {
    if (file.empty()) return {};
    const auto cached = save_cache.find(file);
    if (cached != save_cache.end() && now - cached->second.checked_at < 1000) return cached->second.slot;
    std::error_code error;
    const auto modified = fs::last_write_time(file, error);
    if (error) return {};
    SaveSlot slot = cached != save_cache.end() && cached->second.slot.modified == modified ? cached->second.slot :
        SaveSlot{linked_runs::saved_run(file), modified};
    save_cache.insert_or_assign(file, SaveCache{slot, now});
    return slot;
}

std::vector<SaveSlot> save_slots(uintptr_t board, int index, const fs::path& map) {
    native::PathRange sites{}, saves{};
    if (index < 0 || !native::read(board, &sites, sizeof(sites)) || sites.end < sites.first ||
        static_cast<size_t>(index) >= (sites.end - sites.first) / site_stride ||
        !native::read(sites.first + index * site_stride + site_saves_offset, &saves, sizeof(saves)) ||
        saves.end < saves.first || (saves.end - saves.first) % save_stride != 0) return {};
    const auto folder = map.parent_path().parent_path().parent_path() / L"saves";
    const auto now = GetTickCount64();
    std::vector<SaveSlot> result;
    result.reserve((saves.end - saves.first) / save_stride);
    for (auto save = saves.first; save < saves.end; save += save_stride)
        result.push_back(slot_for(save_path(save, folder), now));
    return result;
}

Command* draw_saves(Command* result, uintptr_t board) {
    const auto next = reinterpret_cast<Saves>(original_saves);
    if (!installed || !register_paths) return next(result, board);
    const auto captured = gui::capture(*loader);
    const gui::FrameScope frame(captured);
    if (!frame) return next(result, board);
    std::vector<SaveSlot> slots;
    try {
        const auto index = selected_site(board, saves_site_offset);
        const auto map = index < 0 ? fs::path{} : selected_map(register_paths, index);
        if (!map_group(map).empty()) slots = save_slots(board, index, map);
    } catch (const std::exception&) {
        return next(result, board);
    }
    drawing_saves = &slots;
    next_save = 0;
    struct Finish { ~Finish() { drawing_saves = nullptr; } } finish;
    return next(result, board);
}

template<size_t layout>
void save_text(ImDrawList* draw, ImFont* font, float pixels, const ImVec2* pos, ImU32 color,
               const char* text, const char* end, float wrap, const ImVec4* clip) {
    reinterpret_cast<native::DrawText>(original_save_text[layout])(draw, font, pixels, pos, color, text, end, wrap, clip);
    if (!drawing_saves || next_save >= drawing_saves->size()) return;
    const auto& slot = (*drawing_saves)[next_save++];
    if (!slot.run || !font || !pos || !text) return;
    try {
        const std::string_view name = end ? std::string_view(text, end - text) : std::string_view(text);
        gui::site_register::run_badge(*draw, *font, pixels, *pos, name,
                                      draw->GetClipRectMax().x - pixels * 7.f, slot.run->number);
    } catch (const std::exception&) {}
}

bool linked_saves_button(const site_register::ListLayout& layout, gui::PaperTypography type) {
    const auto& viewport = *ImGui::GetMainViewport();
    const float scale = gui::paper_scale(type);
    const float height = 44.f * scale;
    if (layout.last_row_bottom <= 0) return false;
    float y = layout.last_row_bottom + 6.f * scale;
    float x = layout.left - 10.f * scale;
    if (y + height > std::min(layout.bottom, viewport.WorkPos.y + viewport.WorkSize.y)) {
        x = std::max(viewport.WorkPos.x, layout.left - 178.f * scale);
        y = layout.top + 10.f * scale;
    }
    ImGui::SetNextWindowPos({x, y});
    ImGui::SetNextWindowSize({170.f * scale, height});
    const gui::PaperWindow window("##linked_saves_button", ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoFocusOnAppearing, type);
    return window && gui::paper_button("Linked saves");
}

void draw_picker(Command& out, int index, uintptr_t board, const fs::path& map, std::string_view group,
                 gui::PaperTypography type) {
    const float scale = gui::paper_scale(type);
    const gui::PaperDialog dialog("##linked_saves_host", "##linked_saves_picker", "Linked saves", 405.f * scale, type);
    if (!dialog) return;
    if (dialog.close_requested() || ImGui::IsKeyPressed(ImGuiKey_Escape) || group.empty()) {
        dialog.close();
        picker_open = false;
        return;
    }
    const auto label = map.stem().u8string();
    const auto position = ImGui::GetCursorScreenPos();
    const float right = position.x + ImGui::GetContentRegionAvail().x;
    ImGui::TextUnformatted(label.c_str());
    gui::site_register::group_badges(*ImGui::GetWindowDrawList(), *ImGui::GetFont(), ImGui::GetFontSize(),
                                    position, label, right, site_register::numbers_for(map));
    const auto runs = linked_runs::list(map, group);
    if (runs.empty()) {
        ImGui::TextWrapped("Choose New on any linked map to start a run.");
        return;
    }
    const auto slots = save_slots(board, index, map);
    const float row_height = ImGui::GetFrameHeightWithSpacing();
    const float height = std::min((static_cast<float>(runs.size()) + 1) * row_height, 270.f * scale);
    const gui::PaperCard list("##linked_save_entries", {0, height});
    if (!list) return;
    for (auto run = runs.rbegin(); run != runs.rend(); ++run) {
        std::optional<size_t> recent;
        for (size_t i = 0; i < slots.size(); ++i) {
            const auto& slot = slots[i];
            if (slot.run && slot.run->group == group && slot.run->id == run->id &&
                (!recent || slots[*recent].modified < slot.modified)) recent = i;
        }
        ImGui::PushID(run->id.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::Text("Run %u", run->number);
        ImGui::SameLine(std::max(75.f * scale, ImGui::GetContentRegionAvail().x * .55f));
        const bool open = gui::paper_button(recent ? "Continue" : "Start here");
        ImGui::PopID();
        if (!open) continue;
        if (!recent) linked_runs::select_pending(map, *run);
        out.site = static_cast<size_t>(index);
        out.save = recent.value_or(0);
        out.detail = 0;
        out.text_size = 0;
        out.text[0] = '\0';
        out.action = recent ? 4 : 1;
        dialog.close();
        picker_open = false;
        break;
    }
}

Command* draw_menu(Command* out, uintptr_t renderer, uintptr_t paths, uintptr_t board,
                   uintptr_t a, uintptr_t b, uintptr_t c) {
    linked_runs::clear_pending();
    register_paths = paths;
    struct Finish { ~Finish() { register_paths = 0; } } finish;
    auto* result = reinterpret_cast<Menu>(original_menu)(out, renderer, paths, board, a, b, c);
    if (!installed || !result || out->action) return result;
    const auto captured = gui::capture(*loader);
    const gui::FrameScope frame(captured);
    if (!frame) return result;
    const auto layout = site_register::list_layout();
    if (!picker_open && layout.frame != ImGui::GetFrameCount()) return result;
    try {
        const auto index = selected_site(board, selected_site_offset);
        const auto map = index < 0 ? fs::path{} : selected_map(paths, index);
        const auto group = map_group(map);
        const auto type = gui::paper_typography(captured);
        if (!picker_open && !group.empty()) picker_open = linked_saves_button(layout, type);
        if (picker_open) draw_picker(*out, index, board, map, group, type);
    } catch (const std::exception& error) {
        picker_open = false;
        framework::log(framework::LogLevel::warning, "linked saves", "%s", error.what());
    }
    return result;
}
} // namespace

bool initialize_linked_save_register(const MLApi& api) {
    loader = &api;
    installed = api.HookCall(mod_id, 0x8EB689, 0x1294410, reinterpret_cast<void*>(&draw_menu), &original_menu) &&
        api.HookCall(mod_id, 0x1296867, 0x12846C0, reinterpret_cast<void*>(&draw_saves), &original_saves) &&
        api.HookCall(mod_id, 0x128552A, 0x183F930, reinterpret_cast<void*>(&save_text<0>), &original_save_text[0]) &&
        api.HookCall(mod_id, 0x1285E1D, 0x183F930, reinterpret_cast<void*>(&save_text<1>), &original_save_text[1]);
    return installed;
}
