#include <cassert>
#include <fstream>
#include "../mod.cpp"
#include "../pricing_editor.cpp"

namespace {
struct TestSite {
    alignas(uintptr_t) std::array<uint8_t, pricing_site::filename_offset + 0x20> storage{};
    std::string filename;

    uintptr_t address() const { return reinterpret_cast<uintptr_t>(storage.data()); }
    void set(const fs::path& path) {
        filename = path.u8string();
        struct NativeString { const char* data; size_t size; };
        const NativeString native{filename.c_str(), filename.size()};
        std::memcpy(storage.data() + pricing_site::filename_offset, &native, sizeof native);
    }
};

void write_file(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file << text;
    assert(file);
}

double scale(uintptr_t site) {
    return current_price_catalog(site).tuning.value(PriceControl::scale);
}

const auto scale_index = static_cast<size_t>(PriceControl::scale);
int buttons_drawn;
bool click_pricing;
ImFont* editor_font;
float editor_font_pixels = 13.f;
float fallback_text_width;
float widest_label_width;
float numeric_text_width;

void* fixture_alloc(size_t size, void*) { return std::malloc(size); }
void fixture_free(void* data, void*) { std::free(data); }
int fixture_imgui(MLImGui* gui) {
    gui->context = ImGui::GetCurrentContext();
    gui->alloc = &fixture_alloc;
    gui->free = &fixture_free;
    return 1;
}
bool fixture_button(const char* title, int, bool, float, uintptr_t, int) {
    assert(std::string_view(title) == "Pricing");
    ++buttons_drawn;
    ImGui::Button(title);
    return std::exchange(click_pricing, false);
}
bool fixture_toolbar(uintptr_t, uintptr_t, uintptr_t, float) {
    ImGui::Begin("Native toolbar fixture");
    ImGui::Button("Mission");
    insert_pricing(0.f, 6.f);
    ImGui::Button("Stock next action");
    ImGui::End();
    return false;
}
bool fixture_input(uint32_t*, uintptr_t, uintptr_t, uintptr_t) { return false; }

void fixture_frame(uintptr_t site, bool click = false) {
    click_pricing = click;
    ImGui::NewFrame();
    assert(!draw_toolbar(site, 0, 1, 0.f));
    ImGui::Render();
}

void push_fixture_editor_style() {
    ImGui::PushFont(editor_font, editor_font_pixels);
    fallback_text_width = ImGui::CalcTextSize("Player fallback").x;
    numeric_text_width = ImGui::CalcTextSize("-9.9999e-308").x + 2.f * ImGui::GetStyle().FramePadding.x;
    widest_label_width = ImGui::CalcTextSize("Component").x;
    for (const auto& field : price_fields)
        widest_label_width = std::max(widest_label_width, ImGui::CalcTextSize(field.label).x);
}

ImGuiTable& pricing_table(ImGuiWindow& panel) {
    auto* table = ImGui::TableFindByID(panel.GetID("##map_weights"));
    assert(table && table->ColumnsCount == 3);
    return *table;
}

void verify_value_column(const ImGuiTable& table) {
    const auto& value = table.Columns[2];
    assert(value.WorkMinX >= value.ClipRect.Min.x);
    assert(value.WorkMinX + fallback_text_width <= value.ClipRect.Max.x);
    assert(value.WorkMaxX - value.WorkMinX >= numeric_text_width);
    assert(value.ContentMaxXUnfrozen <= value.ClipRect.Max.x);
    assert(value.ContentMaxXUnfrozen >= value.WorkMinX + numeric_text_width);
    assert(value.ContentMaxXHeadersIdeal <= value.ClipRect.Max.x);
}

void verify_pricing_layout(uintptr_t site, ImGuiWindow& panel) {
    editor.draft[scale_index] = 1.23457;
    editor.draft[static_cast<size_t>(PriceControl::engine_power)] = 1.2345e-250;
    fixture_frame(site);
    const auto& default_table = pricing_table(panel);
    assert(default_table.InnerWindow == &panel);
    verify_value_column(default_table);
    ImGui::SetWindowPos(&panel, {35.f, 53.f});
    for (const float pixels : {13.f, 20.f, 26.f}) {
        // The first two use the reported window bounds. At 26 px this font
        // needs a wider panel to display every column without scrolling.
        ImGui::SetWindowSize(&panel, {pixels == 26.f ? 840.f : 648.f, 605.f});
        editor_font_pixels = pixels;
        fixture_frame(site);
        fixture_frame(site);
        const auto& table = pricing_table(panel);
        assert(table.InnerWindow == &panel);
        verify_value_column(table);
        const auto& component = table.Columns[0];
        assert(component.WorkMinX + widest_label_width <= component.ClipRect.Max.x);
        for (int col = 0; col < table.ColumnsCount; ++col)
            assert(table.Columns[col].ContentMaxXHeadersIdeal <= table.Columns[col].ClipRect.Max.x);
    }

    auto& io = ImGui::GetIO();
    const auto display = io.DisplaySize;
    io.DisplaySize = {380.f, 620.f};
    ImGui::SetWindowPos(&panel, {8.f, 8.f});
    fixture_frame(site);
    fixture_frame(site);
    auto& table = pricing_table(panel);
    assert(panel.Pos.x + panel.Size.x <= io.DisplaySize.x);
    assert(table.InnerWindow != &panel && table.InnerWindow->ScrollMax.x > 0.f);
    ImGui::SetScrollX(table.InnerWindow, table.InnerWindow->ScrollMax.x);
    fixture_frame(site);
    verify_value_column(pricing_table(panel));
    editor_font_pixels = 13.f;
    io.DisplaySize = display;
    editor.draft = {};
}
} // namespace

int wmain() {
    wchar_t executable[MAX_PATH]{};
    const auto n = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    assert(n && n < MAX_PATH);
    const auto fixture = fs::path(executable).parent_path();
    const auto profile = fixture / (L"profiles-" + std::to_wstring(GetCurrentProcessId())) / L"Dirt Town";
    const auto map_a = profile / L"123/sites/Valley/Valley.toml";
    const auto map_b = profile / L"123/sites/Quarry/Quarry.toml";
    assert(SetEnvironmentVariableW(L"APPDATA", profile.parent_path().c_str()));
    write_file(map_a, "name = 'Valley'\n");
    write_file(map_b, "name = 'Quarry'\n");
    write_file(fixture / "prices.toml", "[prices]\nvehicle = 10000\n");
    const auto global = fixture / "mod_configs/paid_vehicles/tuning.toml";
    write_file(global, "[tuning]\nscale = 1.5\nengine_power = 2\n");
    PriceOverrides initial{};
    initial[scale_index] = 2.0;
    save_map_pricing(map_pricing_path(map_a), initial);

    module = GetModuleHandleW(nullptr);
    TestSite site;
    site.set(map_a);
    assert(pricing_site::local_map(map_a, profile) == fs::canonical(map_a));
    assert(pricing_site::local_map(map_a, profile / "other").empty());
    const StationRow equipment[]{{"medium_loader", nullptr, 0, 0x100}};
    const auto& first = current_price_catalog(site.address());
    assert(first.available && first.tuning.value(PriceControl::scale) == 2.0);
    assert(shop_offers({equipment, 1}, 1, first).front().price == 104000);
    const auto revision_a = first.revision;
    site.set(map_b);  // A reused game allocation still refers to a different map.
    const auto& second = current_price_catalog(site.address());
    assert(second.revision > revision_a && second.tuning.value(PriceControl::scale) == 1.5);
    assert(shop_offers({equipment, 1}, 1, second).front().price == 78000);

    PriceOverrides quarry{};
    quarry[scale_index] = 0.75;
    save_map_pricing(map_pricing_path(map_b), quarry);
    assert(scale(site.address()) == 0.75);
    write_file(global, "mode = 'global only'\n[tuning]\nscale = 3.0\n");
    assert(scale(site.address()) == 3.0);
    write_file(global, "mode = 'map first, built-in defaults fallback'\n[tuning]\nengine_power = 9\n");
    assert(scale(site.address()) == 0.75);
    assert(current_price_catalog(site.address()).tuning.value(PriceControl::engine_power) == 1);
    write_file(global, "[tuning]\nscale = 1.5\nengine_power = 2\n");
    site.set(map_a);
    assert(scale(site.address()) == 2.0);
    assert(fs::remove(map_pricing_path(map_a)));
    assert(scale(site.address()) == 1.5);

    ImGui::SetAllocatorFunctions(fixture_alloc, fixture_free);
    auto* context = ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1440, 900};
    io.DeltaTime = 1.f / 60.f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    editor_font = io.Fonts->AddFontDefault();
    std::vector<uint8_t> image(editor_imgui_context_rva + sizeof context);
    std::memcpy(image.data() + editor_imgui_context_rva, &context, sizeof context);
    MLApi fixture_api{};
    fixture_api.game = image.data();
    fixture_api.ImGui = &fixture_imgui;
    loader = &fixture_api;
    installed = true;
    stock_button = &fixture_button;
    push_editor_style = &push_fixture_editor_style;
    pop_editor_style = &ImGui::PopFont;
    original_toolbar = reinterpret_cast<void*>(&fixture_toolbar);
    original_same_line = reinterpret_cast<void*>(static_cast<SameLine>(&ImGui::SameLine));
    original_input = reinterpret_cast<void*>(&fixture_input);

    fixture_frame(site.address(), true);
    assert(buttons_drawn == 1 && editor.open && editor.draft == PriceOverrides{});
    auto* panel = ImGui::FindWindowByName("Pricing###paid_vehicles_editor_pricing");
    assert(panel);
    verify_pricing_layout(site.address(), *panel);
    uint32_t mouse = 0x401;
    assert(!filter_editor_input(&mouse, 0, 0, 0) && mouse == 0);
    editor.draft[scale_index] = 4.0;
    save_editor();
    assert(!editor.open && scale(site.address()) == 4.0);
    std::vector<std::string> warnings;
    const auto author_file = read_map_pricing(map_pricing_path(map_a), warnings);
    assert(author_file.fields[scale_index] == 4.0 && !author_file.fields[static_cast<size_t>(PriceControl::engine_power)]);
    assert(read_global_pricing(global, warnings).fields[scale_index] == 1.5);
    assert(warnings.empty());

    fixture_frame(site.address(), true);
    assert(editor.open && editor.draft[scale_index] == 4.0);
    editor.draft[scale_index] = 8.0;
    fixture_frame(site.address(), true);
    assert(!editor.open && scale(site.address()) == 4.0);
    mouse = 0x401;
    assert(!filter_editor_input(&mouse, 0, 0, 0) && mouse == 0x401);

    fixture_frame(site.address(), true);
    site.set(map_b);
    fixture_frame(site.address());
    assert(!editor.open && scale(site.address()) == 0.75);
    const auto previous_draws = buttons_drawn;
    site.set(fixture / "missing" / "missing.toml");
    fixture_frame(site.address(), true);
    assert(buttons_drawn == previous_draws && !editor.open);
    ImGui::DestroyContext();
    std::puts("Pricing editor layout, two-map cache, clean authoring, fallback modes, and terrain input passed.");
}
