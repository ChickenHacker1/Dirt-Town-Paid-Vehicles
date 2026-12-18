#pragma once

#include <windows.h>
#include <tlhelp32.h>

#include "gui.hpp"
#include "new_save_api.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace framework::gui::new_save {
inline void* find_local_launch_draft(const char* section_id);

namespace detail {
namespace fs = std::filesystem;
constexpr unsigned new_action = 1;
constexpr size_t path_stride = 0x28;

// The native register command carries an action, row, and optional string data.
struct Command {
    unsigned action;
    unsigned padding;
    size_t row;
    uint64_t extra;
    char* text;
    size_t text_size;
    char storage[16];
    uint64_t detail;
};
static_assert(sizeof(Command) == 0x40 && offsetof(Command, row) == 8);
using Menu = Command* (*)(Command*, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using Resolve = Command* (*)(Command*, uintptr_t, Command*);
struct NativeChoices { uintptr_t data; size_t size; };
using SaveWarning = int (*)(const char*, void*, void*, NativeChoices*, void*);
using Run = int (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                    uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

struct Contribution { const DTNewSaveProvider* provider; void* state; };
struct Draft {
    size_t row;
    fs::path map;
    std::vector<Contribution> sections;
    bool site_changed = false;
};

inline const MLApi* loader;
inline const char* runtime_id;
inline constexpr char legacy_bridge_id[] = "0_dirt_town_shared_gui";
inline void* original_menu;
inline void* original_resolve[2];
inline void* original_save_warning;
inline void* original_run;
inline bool installed;
inline thread_local uintptr_t register_paths;
inline thread_local uintptr_t register_board;
inline thread_local std::optional<Draft> draft;
inline thread_local std::optional<Draft> approved;
inline thread_local const Draft* launching;

struct Section {
    const DTNewSaveProvider* provider;
    int32_t priority;
};
inline std::vector<Section> registered;
inline bool discovery_complete;

inline int32_t register_section(const DTNewSaveProvider* provider, int32_t priority) {
    if (!provider || provider->version != DT_NEW_SAVE_V1 || provider->size < sizeof(DTNewSaveProvider) ||
        !provider->module_id || !*provider->module_id || !provider->title ||
        !provider->begin || !provider->draw || !provider->destroy || discovery_complete)
        return 0;
    const auto duplicate = std::find_if(registered.begin(), registered.end(), [&](const Section& section) {
        return std::strcmp(section.provider->module_id, provider->module_id) == 0;
    });
    if (duplicate != registered.end()) return duplicate->provider == provider && duplicate->priority == priority;
    try {
        registered.push_back({provider, priority});
        return 1;
    } catch (const std::exception& error) {
        if (loader && loader->Log) loader->Log(runtime_id, error.what());
        return 0;
    }
}

inline constexpr DTNewSaveRuntime runtime{
    DT_NEW_SAVE_RUNTIME_V1, sizeof(DTNewSaveRuntime), &register_section, &find_local_launch_draft
};

inline void sort_sections() {
    std::sort(registered.begin(), registered.end(), [](const Section& a, const Section& b) {
        if (a.priority != b.priority) return a.priority < b.priority;
        return std::strcmp(a.provider->module_id, b.provider->module_id) < 0;
    });
}

inline void discover_sections() {
    struct Snapshot {
        HANDLE handle;
        ~Snapshot() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    } snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId())};
    if (snapshot.handle == INVALID_HANDLE_VALUE) return;
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    if (!Module32FirstW(snapshot.handle, &module)) return;
    do {
        const auto add = reinterpret_cast<DTRegisterNewSaveSettingsFn>(
            GetProcAddress(module.hModule, "DTRegisterNewSaveSettings"));
        if (add) {
            add(&runtime);
            continue;
        }
        const auto get = reinterpret_cast<DTGetNewSaveProviderFn>(GetProcAddress(module.hModule, "DTGetNewSaveProvider"));
        const auto* provider = get ? get(DT_NEW_SAVE_V1) : nullptr;
        if (provider && provider->version == DT_NEW_SAVE_V1 && provider->size >= sizeof(DTNewSaveProvider) &&
            provider->module_id && std::strcmp(provider->module_id, legacy_bridge_id) != 0)
            register_section(provider, 1000);
    } while (Module32NextW(snapshot.handle, &module));
    sort_sections();
    discovery_complete = true;
}

inline bool read(uintptr_t address, void* dest, size_t size) {
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), dest, size, &copied) &&
           copied == size;
}

template<class Char>
inline std::basic_string<Char> read_string(uintptr_t address) {
    struct String { const Char* data; size_t size; } str{};
    if (!read(address, &str, sizeof str) || !str.size || str.size > 32767) return {};
    std::basic_string<Char> value(str.size, Char{});
    if (!read(reinterpret_cast<uintptr_t>(str.data), value.data(), value.size() * sizeof(Char)) ||
        value.find(Char{}) != value.npos) return {};
    return value;
}

inline fs::path map_at(size_t row) {
    struct Range { uintptr_t first, end; } range{};
    if (!read(register_paths, &range, sizeof range) || !range.first || range.end < range.first ||
        (range.end - range.first) % path_stride || row >= (range.end - range.first) / path_stride) return {};
    return fs::path(read_string<wchar_t>(range.first + row * path_stride)).lexically_normal();
}

inline bool same_map(const fs::path& a, const fs::path& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

inline void discard(std::optional<Draft>& selection) {
    if (!selection) return;
    for (const auto& section : selection->sections) section.provider->destroy(section.state);
    selection.reset();
}

inline void begin_draft(size_t row) {
    discard(approved);
    try {
        auto map = map_at(row);
        if (!map.is_absolute() || _wcsicmp(map.extension().c_str(), L".toml") != 0) return;
        draft.emplace(Draft{row, std::move(map), {}});
        draft->sections.reserve(registered.size());
        for (const auto& section : registered) {
            const auto* provider = section.provider;
            if (auto* state = provider->begin(draft->map.c_str())) draft->sections.push_back({provider, state});
        }
        if (draft->sections.empty()) draft.reset();
    } catch (const std::exception& error) {
        discard(draft);
        if (loader->Log) loader->Log(runtime_id, error.what());
    }
}

inline thread_local std::optional<PaperSettingsBody> detail_body;
struct DetailPanes {
    float height;
    bool second = false;
};
inline thread_local std::optional<DetailPanes> detail_panes;
inline thread_local bool detail_handles_escape;

inline void begin_detail_pane(const char* id, float height) {
    const float padding = paper_button_outset() + 1.f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {padding, padding});
    ImGui::BeginChild(id, {0, height}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened);
    ImGui::PopStyleVar();
}

inline int32_t begin_settings_window(const char* button, const char* title, bool split) {
    if (detail_body || detail_panes) return 0;
    const auto name = std::string(title) + "###dt_new_save_detail_" + std::to_string(ImGui::GetID(button));
    if (paper_button(button)) ImGui::OpenPopup(name.c_str());
    if (!ImGui::IsPopupOpen(name.c_str())) return 0;
    detail_handles_escape = true;
    const auto& viewport = *ImGui::GetMainViewport();
    const float width = split ? 740.f * paper_scale() : ImGui::GetWindowWidth();
    const float width_limit = viewport.WorkSize.x * (split ? 0.93f : 0.9f);
    ImGui::SetNextWindowSize({std::min(width_limit, width), 0}, ImGuiCond_Always);
    if (!ImGui::BeginPopupModal(name.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize))
        return 0;
    if (split) {
        if (!ImGui::BeginTable("##detail_panes", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings |
                                                     ImGuiTableFlags_BordersInnerV)) {
            ImGui::EndPopup();
            return 0;
        }
        detail_panes = DetailPanes{viewport.WorkSize.y * 0.66f};
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        begin_detail_pane("##detail_first", detail_panes->height);
    } else detail_body.emplace("##details", viewport.WorkSize.y * 0.58f, paper_button_outset() + 1.f);
    return 1;
}

inline void next_settings_pane() {
    if (!detail_panes || detail_panes->second) return;
    ImGui::EndChild();
    ImGui::TableSetColumnIndex(1);
    detail_panes->second = true;
    begin_detail_pane("##detail_second", detail_panes->height);
}

inline void end_settings() {
    if (detail_panes) {
        ImGui::EndChild();
        ImGui::EndTable();
        detail_panes.reset();
    } else detail_body.reset();
    paper_rule();
    if (paper_button("Done", {}, PaperAction::primary) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

inline constexpr DTNewSaveWidgets widgets{
    sizeof(DTNewSaveWidgets),
    +[](const char* text) { ImGui::TextWrapped("%s", text); },
    +[](const char* label, int32_t* checked) -> int32_t {
        bool value = *checked != 0;
        const bool changed = ImGui::Checkbox(label, &value);
        *checked = value;
        return changed;
    },
    +[](const char* label, char* value, size_t capacity, uint32_t flags) -> int32_t {
        ImGui::BeginDisabled((flags & DT_NEW_SAVE_TEXT_DISABLED) != 0);
        const bool changed = paper_text_field(label, value, capacity,
            (flags & DT_NEW_SAVE_TEXT_NUMBER) ? ImGuiInputTextFlags_CharsScientific : 0);
        ImGui::EndDisabled();
        return changed;
    },
    +[](const char* label, const char* const* options, size_t count, size_t* selected) -> int32_t {
        return count && paper_choice_field(label, options, count, *selected);
    },
    +[](const char* text) {
        if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
        const auto& viewport = *ImGui::GetWindowViewport();
        const auto padding = ImGui::GetStyle().WindowPadding;
        const float wrap = std::min(26.f * ImGui::GetFontSize(), std::max(1.f, viewport.WorkSize.x - 2.f * padding.x));
        const auto size = ImGui::CalcTextSize(text, nullptr, false, wrap);
        const float clearance = paper_button_outset();
        const float item_bottom = ImGui::GetItemRectMax().y + clearance;
        const bool below = item_bottom + size.y + 2.f * padding.y <= viewport.WorkPos.y + viewport.WorkSize.y;
        const float max_x = viewport.WorkPos.x + std::max(0.f, viewport.WorkSize.x - size.x - 2.f * padding.x);
        const float x = std::clamp(ImGui::GetMousePos().x, viewport.WorkPos.x, max_x);
        const float y = below ? item_bottom : ImGui::GetItemRectMin().y - clearance;
        ImGui::SetNextWindowPos({x, y}, ImGuiCond_Always, {0.f, below ? 0.f : 1.f});
        if (ImGui::BeginTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    },
    +[](const char* button, const char* title) -> int32_t { return begin_settings_window(button, title, false); },
    &end_settings,
    +[](const char* button, const char* title) -> int32_t { return begin_settings_window(button, title, true); },
    &next_settings_pane,
    &paper_rule,
    +[](const char* label, const char* value) {
        const float width = ImGui::GetContentRegionAvail().x;
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float value_width = ImGui::CalcTextSize(value).x;
        if (width < value_width + gap + 4.f * ImGui::GetFontSize()) {
            ImGui::TextWrapped("%s", label);
            ImGui::TextUnformatted(value);
            return;
        }
        const float offset = ImGui::GetCursorPosX() + std::max(0.f, width - value_width);
        ImGui::PushTextWrapPos(std::max(ImGui::GetCursorPosX() + 1.f, offset - gap));
        ImGui::TextUnformatted(label);
        ImGui::PopTextWrapPos();
        ImGui::SameLine(offset);
        ImGui::TextUnformatted(value);
    }
};

enum class Choice { wait, cancel, start };

inline bool draw_sections(const Draft& settings, PaperTypography type) {
    bool valid = true;
    const bool show_titles = settings.sections.size() > 1;
    for (const auto& section : settings.sections) {
        ImGui::PushID(section.provider->module_id);
        if (show_titles) {
            if (&section != &settings.sections.front()) paper_rule();
            paper_heading(section.provider->title, type, 1.05f);
        }
        valid = (section.provider->draw(section.state, &widgets) != 0) && valid;
        ImGui::PopID();
    }
    return valid;
}

inline Choice draw_settings(Draft& settings, PaperTypography type) {
    const auto& viewport = *ImGui::GetMainViewport();
    const float width = std::min(viewport.WorkSize.x * 0.9f, 410.f * paper_scale(type));
    const PaperDialog dialog("##dt_new_save_host", "##dt_new_save", "New Save Settings", width,
                             type, PaperBacking::clipboard);
    if (!dialog) return Choice::wait;
    detail_handles_escape = false;
    bool valid;
    {
        // The child clip rectangle rounds to whole pixels.
        const PaperSettingsBody body("##settings", viewport.WorkSize.y * 0.58f, paper_button_outset() + 1.f);
        valid = draw_sections(settings, type);
    }
    if (settings.site_changed) ImGui::TextWrapped("The site changed. Cancel and choose New again.");
    paper_rule();
    const bool cancel = paper_button("Cancel") || dialog.close_requested() ||
                        (!detail_handles_escape && ImGui::IsKeyPressed(ImGuiKey_Escape, false));
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    ImGui::BeginDisabled(!valid || settings.site_changed);
    const bool start = paper_button("Start New Save", {}, PaperAction::primary);
    ImGui::EndDisabled();
    if (cancel) {
        dialog.close();
        return Choice::cancel;
    }
    if (!start) return Choice::wait;
    if (!same_map(map_at(settings.row), settings.map)) {
        settings.site_changed = true;
        return Choice::wait;
    }
    dialog.close();
    return Choice::start;
}

inline void resolve_draft(Choice choice) {
    if (choice == Choice::start) approved = std::exchange(draft, std::nullopt);
    else if (choice == Choice::cancel) discard(draft);
}

inline Command* draw_menu(Command* out, uintptr_t renderer, uintptr_t paths, uintptr_t board,
                          uintptr_t a, uintptr_t b, uintptr_t c) {
    const auto menu = reinterpret_cast<Menu>(original_menu);
    if (!installed) return menu(out, renderer, paths, board, a, b, c);
    if (!discovery_complete) discover_sections();
    if (registered.empty()) return menu(out, renderer, paths, board, a, b, c);
    register_paths = paths;
    register_board = board;
    const auto result = menu(out, renderer, paths, board, a, b, c);
    register_paths = register_board = 0;
    if (out->action && out->action != new_action) {
        discard(draft);
        discard(approved);
    }
    return result;
}

// This runs inside the native register so outer hooks see the approved command once.
template<size_t index>
inline Command* resolve_action(Command* out, uintptr_t board, Command* input) {
    const auto resolve = reinterpret_cast<Resolve>(original_resolve[index]);
    if (!register_paths || (!draft && input->action != new_action)) return resolve(out, board, input);
    const auto frame = capture(*loader);
    const FrameScope scope(frame);
    if (!draft && scope) begin_draft(input->row);
    if (!draft) return resolve(out, board, input);
    const auto choice = scope ? draw_settings(*draft, paper_typography(frame)) : Choice::wait;
    input->action = 0;
    if (choice == Choice::start) {
        input->action = new_action;
        input->row = draft->row;
        input->extra = input->detail = input->text_size = 0;
        input->text[0] = '\0';
    }
    resolve_draft(choice);
    return resolve(out, board, input);
}

inline int draw_save_warning(const char* id, void* title, void* message, NativeChoices* choices, void* board_state) {
    const int action = reinterpret_cast<SaveWarning>(original_save_warning)(id, title, message, choices, board_state);
    constexpr int start_fresh = 1;
    constexpr int back = 2;
    if (!register_board || (!draft && action != start_fresh)) return action;
    const auto frame = capture(*loader);
    const FrameScope scope(frame);
    if (!draft && scope) {
        int row = -1;
        constexpr uintptr_t rejected_save_row = 0x230;
        if (read(register_board + rejected_save_row, &row, sizeof row) && row >= 0) begin_draft(row);
    }
    if (!draft) return action;
    const auto choice = scope ? draw_settings(*draft, paper_typography(frame)) : Choice::wait;
    resolve_draft(choice);
    if (choice == Choice::wait) return 0;
    return choice == Choice::start ? start_fresh : back;
}

inline int run_site(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f,
                    uintptr_t g, uintptr_t h, uintptr_t i, uintptr_t j, uintptr_t k, uintptr_t l,
                    uintptr_t m, uintptr_t n, uintptr_t o, uintptr_t p, uintptr_t q) {
    const auto run = reinterpret_cast<Run>(original_run);
    if (!approved || launching) return run(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
    auto selection = std::exchange(approved, std::nullopt);
    try {
        if (same_map(selection->map, fs::u8path(read_string<char>(c)).lexically_normal())) launching = &*selection;
    } catch (const std::exception& error) {
        if (loader->Log) loader->Log(runtime_id, error.what());
    }
    struct Release {
        std::optional<Draft>& selection;
        ~Release() { launching = nullptr; discard(selection); }
    } release{selection};
    return run(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q);
}
} // namespace detail

inline void* find_local_launch_draft(const char* module_id) {
    if (detail::launching) {
        for (const auto& section : detail::launching->sections) {
            if (std::strcmp(section.provider->module_id, module_id) == 0) return section.state;
        }
    }
    return nullptr;
}

inline bool install(const MLApi& api, const char* id) {
    using namespace detail;
    if (!framework::gui::detail::game_is(api, "25c710534b58") || !api.HookCall) return false;
    loader = &api;
    runtime_id = id;
    installed = api.HookCall(id, 0x8EB689, 0x1294410, reinterpret_cast<void*>(&draw_menu), &original_menu) &&
        api.HookCall(id, 0x1297E57, 0x127E210, reinterpret_cast<void*>(&resolve_action<0>), &original_resolve[0]) &&
        api.HookCall(id, 0x129687F, 0x127E210, reinterpret_cast<void*>(&resolve_action<1>), &original_resolve[1]) &&
        api.HookCall(id, 0x1296295, 0x12793C0, reinterpret_cast<void*>(&draw_save_warning), &original_save_warning) &&
        api.HookCall(id, 0x930614, 0x909040, reinterpret_cast<void*>(&run_site), &original_run);
    return installed;
}
} // namespace framework::gui::new_save
