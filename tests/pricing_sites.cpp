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
const auto engine_index = static_cast<size_t>(PriceControl::engine_power);
constexpr StationRow preview_rows[]{{"medium_loader", "Medium loader", 0, 0x100},
                                    {"trailer", "Trailer", 0, 0x102},
                                    {"powered", "Powered vehicle", 0, 0x100},
                                    {"preview_bucket", "Fixture bucket", 0, 0x101}};
StationCatalog fixture_preview_catalog{preview_rows, std::size(preview_rows)};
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
void* fixture_equipment(StationCatalog* catalog) {
    *catalog = fixture_preview_catalog;
    return catalog;
}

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

ImGuiWindow& pricing_body(ImGuiWindow& panel) {
    const auto id = panel.GetID("##pricing_body");
    for (auto* child : panel.DC.ChildWindows)
        if (child->ChildId == id) return *child;
    std::abort();
}

ImGuiTable* panel_table(ImGuiWindow& panel, std::string_view first_column) {
    const auto& body = pricing_body(panel);
    auto& tables = ImGui::GetCurrentContext()->Tables;
    for (int i = 0; i < tables.GetMapSize(); ++i) {
        auto* table = tables.TryGetMapData(i);
        if (table && table->LastFrameActive == ImGui::GetFrameCount() && table->OuterWindow == &body &&
            first_column == ImGui::TableGetColumnName(table, 0)) return table;
    }
    return nullptr;
}

ImGuiTable& pricing_table(ImGuiWindow& panel) {
    auto* table = panel_table(panel, component_heading);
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
    editor.draft.fields[scale_index] = 1.23457;
    editor.draft.fields[static_cast<size_t>(PriceControl::engine_power)] = 1.2345e-250;
    fixture_frame(site);
    const auto& default_table = pricing_table(panel);
    assert(default_table.InnerWindow == &pricing_body(panel));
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
        assert(table.InnerWindow == &pricing_body(panel));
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
    assert(table.InnerWindow != &pricing_body(panel) && table.InnerWindow->ScrollMax.x > 0.f);
    ImGui::SetScrollX(table.InnerWindow, table.InnerWindow->ScrollMax.x);
    fixture_frame(site);
    verify_value_column(pricing_table(panel));
    editor_font_pixels = 13.f;
    io.DisplaySize = display;
    editor.draft = {};
}

int preview_price(std::string_view id) {
    const auto& offers = editor.preview.offers;
    const auto found = std::find_if(offers.begin(), offers.end(), [id](const auto& offer) { return offer.id == id; });
    assert(found != offers.end());
    return found->price;
}

void verify_price_preview(uintptr_t site, ImGuiWindow& panel) {
    editor.draft.fields[scale_index] = 2.0;
    editor.draft.fields[engine_index] = 0.0;
    ImGui::SetWindowSize(&panel, {950.f, 620.f});
    fixture_frame(site);
    auto* quotes = panel_table(panel, "Equipment");
    assert(quotes && quotes->OuterRect.Min.x >= pricing_table(panel).OuterRect.Max.x);
    assert(editor.preview.offers.size() == std::size(preview_rows));
    assert(preview_price("medium_loader") == 104000 && preview_price("powered") == 20000);
    assert(preview_price("preview_bucket") == 777 && preview_price("trailer") == 30000);

    editor.draft.fields[engine_index] = 1.0;
    fixture_frame(site);
    assert(preview_price("powered") == 22400 && preview_price("preview_bucket") == 777);
    editor.draft.equipment.exact.insert_or_assign("preview_bucket", 555);
    editor.draft.equipment.exact.insert_or_assign("medium_loader", 22000);
    fixture_frame(site);
    assert(preview_price("preview_bucket") == 555 && preview_price("medium_loader") == 22000);
    editor.draft.equipment.honor_external = false;
    editor.draft.equipment.exact.erase("preview_bucket");
    fixture_frame(site);
    assert(preview_price("preview_bucket") != 777 && preview_price("medium_loader") == 22000);
    assert(scale(site) == 1.5);
    assert(!fs::exists(map_pricing_path(editor.local_map)));

    strcpy_s(editor.preview.filter, "absent equipment");
    fixture_frame(site);
    assert(!panel_table(panel, "Equipment"));
    strcpy_s(editor.preview.filter, "bucket");
    fixture_frame(site);
    assert(panel_table(panel, "Equipment"));
    editor.preview.filter[0] = '\0';

    editor.draft.fields[scale_index] = 0.0;
    fixture_frame(site);
    assert(panel_table(panel, "Equipment"));
    assert(preview_price("powered") == 0 && preview_price("medium_loader") == 22000);
    editor.draft.fields[scale_index] = -1.0;
    fixture_frame(site);
    assert(!panel_table(panel, "Equipment"));
    editor.draft = {};
}

void verify_price_preview_resize(uintptr_t site, ImGuiWindow& panel) {
    constexpr size_t additional_count = 50;
    std::array<std::string, additional_count> additional_ids;
    std::array<StationRow, std::size(preview_rows) + additional_count> equipment;
    std::copy(std::begin(preview_rows), std::end(preview_rows), equipment.begin());
    for (size_t i = 0; i < additional_ids.size(); ++i) {
        additional_ids[i] = "equipment_" + std::to_string(i);
        equipment[std::size(preview_rows) + i] = {additional_ids[i].c_str(), nullptr, 0, 0x100};
    }
    fixture_preview_catalog = {equipment.data(), equipment.size()};
    editor.preview.tuning.reset();
    const auto original_size = panel.Size;
    ImGui::SetWindowPos(&panel, {35.f, 53.f});

    for (const float width : {520.f, 950.f}) {
        const auto resize = [&](float height) {
            ImGui::SetWindowSize(&panel, {width, height});
            fixture_frame(site);
            fixture_frame(site);
            const auto* preview = panel_table(panel, "Equipment");
            assert(preview && editor.preview.offers.size() == equipment.size());
            const auto& settings = pricing_table(panel);
            if (width == 520.f) assert(preview->OuterRect.Min.y >= settings.OuterRect.Max.y);
            else assert(preview->OuterRect.Min.x >= settings.OuterRect.Max.x);
            return preview;
        };

        // Start above the preview's minimum height so the full resize delta is visible.
        constexpr float compact_window_height = 700.f;
        const auto* compact = resize(compact_window_height);
        const float compact_height = compact->OuterRect.GetHeight();
        const float compact_scroll = compact->InnerWindow->ScrollMax.y;
        const auto* expanded = resize(compact_window_height + 140.f);
        assert(expanded->OuterRect.GetHeight() > compact_height + 125.f);
        const auto& body = pricing_body(panel);
        assert(expanded->OuterRect.Max.y >= body.InnerRect.Max.y - body.WindowPadding.y - 3.f);
        assert(expanded->OuterRect.Max.y <= body.InnerRect.Max.y - body.WindowPadding.y + 1.f);
        assert(expanded->InnerWindow->ScrollMax.y > 0.f && expanded->InnerWindow->ScrollMax.y < compact_scroll);
        const auto* restored = resize(compact_window_height);
        assert(restored->OuterRect.GetHeight() == compact_height);
    }

    ImGui::SetWindowSize(&panel, {520.f, 360.f});
    fixture_frame(site);
    fixture_frame(site);
    auto& body = pricing_body(panel);
    assert(body.ScrollMax.y > 0.f && panel.ScrollMax.y == 0.f);
    ImGui::SetScrollY(&body, body.ScrollMax.y);
    fixture_frame(site);
    const auto* scrolled = panel_table(panel, "Equipment");
    assert(scrolled && scrolled->OuterRect.GetHeight() >= 3.f * editor_font_pixels);
    assert(scrolled->InnerWindow->ScrollMax.y > 0.f);

    fixture_preview_catalog = {preview_rows, std::size(preview_rows)};
    editor.preview.tuning.reset();
    ImGui::SetScrollY(&body, 0.f);
    ImGui::SetWindowSize(&panel, original_size);
}

void click_footer(uintptr_t site, ImGuiWindow& panel, bool save, bool enabled = true) {
    fixture_frame(site);
    const auto& style = ImGui::GetStyle();
    const float height = editor_font_pixels + 2.f * style.FramePadding.y;
    const float x = save ? panel.InnerRect.Min.x + panel.WindowPadding.x + 10.f :
                           panel.InnerRect.Max.x - panel.WindowPadding.x - 10.f;
    const float y = panel.InnerRect.Max.y - panel.WindowPadding.y - height * 0.5f;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    fixture_frame(site);
    if (enabled)
        assert(ImGui::GetCurrentContext()->HoveredId == panel.GetID(save ? "Save" : "Cancel"));
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    fixture_frame(site);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    fixture_frame(site);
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
    const auto map_c = profile / L"123/sites/Depot/Depot.toml";
    assert(SetEnvironmentVariableW(L"APPDATA", profile.parent_path().c_str()));
    write_file(map_a, "name = 'Valley'\n");
    write_file(map_b, "name = 'Quarry'\n");
    write_file(map_c, "name = 'Depot'\n");
    write_file(fixture / "prices.toml", "[prices]\nvehicle = 10000\n");
    const auto global = fixture / "mod_configs/paid_vehicles/tuning.toml";
    write_file(global, "[tuning]\nscale = 1.5\nengine_power = 2\n");
    const auto pack = profile / L"123/mods/preview_pack";
    write_file(pack / "mod.toml", "format = 2\nid = 'preview_pack'\n# paid-vehicles: preview_bucket = 777\n"
                                     "[[item]]\nid = 'powered'\nfile = 'powered.toml'\n"
                                     "[[item]]\nid = 'preview_bucket'\nfile = 'preview_bucket.toml'\n"
                                     "[[item]]\nid = 'inactive'\nfile = 'inactive.toml'\n");
    write_file(pack / "powered.toml", "[[seat]]\n[[engine]]\npower = 600000\n");
    write_file(pack / "preview_bucket.toml", "[hooks]\n[bucket]\nhalf_width = 2\n");
    write_file(pack / "inactive.toml", "[[seat]]\n");
    MapPricing initial;
    initial.fields[scale_index] = 2.0;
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

    MapPricing quarry;
    quarry.fields[scale_index] = 0.75;
    quarry.equipment.exact.emplace("trailer", 4125);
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
    preview_station = &fixture_equipment;
    preview_stock_count = 2;
    installed = true;
    stock_button = &fixture_button;
    push_editor_style = &push_fixture_editor_style;
    pop_editor_style = &ImGui::PopFont;
    original_toolbar = reinterpret_cast<void*>(&fixture_toolbar);
    original_same_line = reinterpret_cast<void*>(static_cast<SameLine>(&ImGui::SameLine));
    original_input = reinterpret_cast<void*>(&fixture_input);

    fixture_frame(site.address(), true);
    assert(buttons_drawn == 1 && editor.open && editor.draft.fields == PriceOverrides{} && !editor.draft.map_only_ownership);
    assert(!editor.draft.restrict_unowned_vehicle_access);
    auto* panel = ImGui::FindWindowByName("Pricing###paid_vehicles_editor_pricing");
    assert(panel);
    verify_pricing_layout(site.address(), *panel);
    verify_price_preview(site.address(), *panel);
    verify_price_preview_resize(site.address(), *panel);
    ImGui::SetWindowSize(panel, {520.f, 360.f});
    editor.draft.fields[scale_index] = -1.0;
    click_footer(site.address(), *panel, true, false);
    assert(editor.open && !fs::exists(map_pricing_path(map_a)));
    uint32_t mouse = 0x401;
    assert(!filter_editor_input(&mouse, 0, 0, 0) && mouse == 0);
    editor.draft.fields[scale_index] = 4.0;
    editor.draft.resale_percentage = 101;
    click_footer(site.address(), *panel, true, false);
    assert(editor.open && !fs::exists(map_pricing_path(map_a)));
    editor.draft.resale_percentage = 42;
    editor.draft.map_only_ownership = true;
    editor.draft.restrict_unowned_vehicle_access = true;
    editor.draft.equipment.honor_external = false;
    editor.draft.equipment.exact.emplace("preview_bucket", 800);
    click_footer(site.address(), *panel, true);
    assert(!editor.open && scale(site.address()) == 4.0);
    std::vector<std::string> warnings;
    const auto author_file = read_map_pricing(map_pricing_path(map_a), warnings);
    assert(author_file.fields[scale_index] == 4.0 && !author_file.fields[static_cast<size_t>(PriceControl::engine_power)]);
    assert(author_file.map_only_ownership && author_file.restrict_unowned_vehicle_access);
    assert(author_file.resale_percentage == 42);
    assert(!author_file.equipment.honor_external && author_file.equipment.price("preview_bucket") == 800);
    const auto gameplay_quotes = shop_offers({preview_rows, std::size(preview_rows)}, 2, current_price_catalog(site.address()));
    assert(std::any_of(gameplay_quotes.begin(), gameplay_quotes.end(), [](const auto& offer) {
        return offer.id == "preview_bucket" && offer.price == 800;
    }));
    assert(read_global_pricing(global, warnings).fields[scale_index] == 1.5);
    assert(warnings.empty());

    fixture_frame(site.address(), true);
    assert(editor.open && editor.draft.fields[scale_index] == 4.0 && editor.draft.map_only_ownership);
    assert(editor.draft.restrict_unowned_vehicle_access);
    assert(editor.draft.resale_percentage == 42);
    auto external_edit = author_file;
    external_edit.equipment.exact.insert_or_assign("preview_bucket", 900);
    save_map_pricing(map_pricing_path(map_a), external_edit);
    save_editor();
    assert(editor.open && !editor.status.empty());
    assert(read_map_pricing(map_pricing_path(map_a), warnings).equipment.price("preview_bucket") == 900);
    editor.draft.fields[scale_index] = 8.0;
    click_footer(site.address(), *panel, false);
    assert(!editor.open && scale(site.address()) == 4.0);
    mouse = 0x401;
    assert(!filter_editor_input(&mouse, 0, 0, 0) && mouse == 0x401);

    fixture_frame(site.address(), true);
    site.set(map_b);
    fixture_frame(site.address());
    assert(!editor.open && scale(site.address()) == 0.75);
    write_file(global, "mode = 'global only'\n[tuning]\nscale = 3.0\n");
    fixture_frame(site.address(), true);
    assert(editor.preview.source->global.mode == PricingMode::global_only);
    assert(preview_price("medium_loader") == 39000 && scale(site.address()) == 3.0);
    assert(preview_price("trailer") == 4125 && current_price_catalog(site.address()).equipment_prices.price("trailer") == 4125);
    if constexpr (!framework::release_features::linked_maps) {
        const auto valley_before = read_map_pricing(map_pricing_path(map_a), warnings);
        assert(editor.open && editor.maps.empty() && !editor.link_target);
        editor.draft.map_only_ownership = true;
        editor.link_target = 0;
        save_editor();
        const auto quarry = read_map_pricing(map_pricing_path(map_b), warnings);
        assert(!editor.open && quarry.map_only_ownership && quarry.ownership_group.empty());
        assert(quarry.equipment.price("trailer") == 4125);
        assert(read_map_pricing(map_pricing_path(map_a), warnings) == valley_before);
        const auto previous_draws = buttons_drawn;
        site.set(fixture / "missing" / "missing.toml");
        fixture_frame(site.address(), true);
        assert(buttons_drawn == previous_draws && !editor.open);
        ImGui::DestroyContext();
        std::puts("Pricing editor preview, price overrides, viewport input, and single-map ownership passed.");
        return 0;
    }
    const auto select_link = [&](std::string_view name) {
        const auto target = std::find_if(editor.maps.begin(), editor.maps.end(), [&](const auto& map) { return map.name == name; });
        assert(target != editor.maps.end());
        editor.draft.map_only_ownership = true;
        editor.link_target = static_cast<size_t>(target - editor.maps.begin());
        save_editor();
        assert(!editor.open);
    };
    assert(editor.open);
    select_link("Valley");
    const auto valley_link = read_map_pricing(map_pricing_path(map_a), warnings);
    const auto quarry_link = read_map_pricing(map_pricing_path(map_b), warnings);
    assert(valid_ownership_group(valley_link.ownership_group) && quarry_link.ownership_group == valley_link.ownership_group);
    assert(valley_link.map_only_ownership && quarry_link.map_only_ownership);
    assert(valley_link.equipment.price("preview_bucket") == 900 && quarry_link.equipment.price("trailer") == 4125);

    site.set(map_c);
    fixture_frame(site.address(), true);
    select_link("Quarry");
    assert(read_map_pricing(map_pricing_path(map_c), warnings).ownership_group == quarry_link.ownership_group);
    fixture_frame(site.address(), true);
    editor.draft.ownership_group.clear();
    save_editor();
    const auto depot = read_map_pricing(map_pricing_path(map_c), warnings);
    assert(depot.map_only_ownership && depot.ownership_group.empty());
    assert(read_map_pricing(map_pricing_path(map_b), warnings) == quarry_link);
    const auto previous_draws = buttons_drawn;
    site.set(fixture / "missing" / "missing.toml");
    fixture_frame(site.address(), true);
    assert(buttons_drawn == previous_draws && !editor.open);
    ImGui::DestroyContext();
    std::puts("Pricing editor layout, responsive preview, live draft quotes, map ownership, and terrain input passed.");
}
