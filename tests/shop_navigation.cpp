#include <cassert>
#include <cstdlib>
#include <map>
#include "../shop.cpp"

const Catalog& refresh_price_catalog() {
    static const Catalog quotes{
        {{"tool_pack", "workshop_bucket", "Mod bucket", "test", "bucket", 6500}},
        {}, {{"trailer", 17500}}
    };
    return quotes;
}

static bool purchasing_enabled;
static std::map<std::string, int, std::less<>> purchases;
static int purchase_calls;
bool ownership_active(uintptr_t site) { return purchasing_enabled && site != 0; }
bool owns_vehicle(uintptr_t, std::string_view id) { return purchases.count(id) != 0; }
std::optional<double> vehicle_balance(uintptr_t) { return 120000; }
PurchaseResult buy_vehicle(uintptr_t site, std::string_view id, int price) {
    assert(site == 1);
    if (id == "dozer") assert(price == 100000);
    else if (id == "bucket") assert(price == 3000);
    else if (id == "trailer") assert(price == 15000);
    else assert(false);
    assert(purchases.emplace(std::string(id), price).second);
    ++purchase_calls;
    return PurchaseResult::bought;
}
bool initialize_ownership(const MLApi&) { return false; }
void enable_ownership() {}

namespace {
StationRow rows[]{
    {"dozer", "Crawler dozer", 0, 0x100},
    {"feeder", "Track feeder", 0, 0x100},
    {"new_stock_model", nullptr, 0, 0x100},
    {"bucket", "Bucket", 0, 0x101},
    {"tiltrotator", "Tiltrotator", 0, 0x001},
    {"trailer", "Tipping trailer", 0, 0x102},
    {"forward_station", "Forward Station", 0, 0x002},
    {"pipe", "Creek pipe", 0, 0x103},
    {"workshop_model", "Workshop model", 0, 0x100},
    {"workshop_bucket", "Mod bucket", 0, 0x101},
    {"workshop_trailer", "Mod trailer", 0, 0x102},
};
unsigned char boards[2][0x82]{};
int thumbnails;
std::vector<std::string> visible_thumbnails;

void* read_catalog(StationCatalog* catalog) {
    *catalog = {rows, std::size(rows)};
    return catalog;
}

void* test_alloc(size_t bytes, void*) { return std::malloc(bytes); }
void test_free(void* memory, void*) { std::free(memory); }

int test_imgui(MLImGui* gui) {
    gui->context = ImGui::GetCurrentContext();
    gui->alloc = &test_alloc;
    gui->free = &test_free;
    gui->font_bold = gui->font_regular = ImGui::GetFont();
    return 1;
}

void draw_thumbnail(uintptr_t, ImDrawList*, const char* id, uint64_t packed_min, uint64_t packed_max, float, int) {
    const auto min = unpack(packed_min);
    const auto max = unpack(packed_max);
    assert(min.x < max.x && min.y < max.y);
    ++thumbnails;
    visible_thumbnails.emplace_back(id);
}

uint8_t stock_card_category(const char*, size_t) { return 1; }
int stock_offer_match(const char*, const char*, size_t) { return 0; }
bool stock_tab_pressed(const char*, uint64_t, uint8_t*, int) { return true; }
void stock_tab_text(void*, int, uint64_t, const char*, float, ImU32) {}
const char* stock_translate(const char* text) { return text; }

void draw_frame(int board, ImVec2 mouse, bool down, bool expect_custom, bool show_tabs = true,
                int native_switch = -1) {
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(mouse.x, mouse.y);
    io.AddMouseButtonEvent(0, down);
    ImGui::NewFrame();
    begin_vehicle_shop(1, 1, reinterpret_cast<uintptr_t>(boards[board]));
    assert((native_card_category("pipe", 4) == 0xff) == expect_custom);
    assert((native_offer_match("pipe", "pipe", 4) != 0) == expect_custom);
    if (native_switch >= 0) {
        uint8_t hovered{};
        native_tab("Machines", 0, &hovered, 0);
        boards[board][0x81] = static_cast<unsigned char>(native_switch);
        assert((native_card_category("pipe", 4) == 0xff) == (native_switch == 0 && purchasing_enabled));
    }
    if (show_tabs) {
        tab_text(nullptr, 1, pack({580, 125}), translate_tab("ATTACHMENTS"), 0, 0);
        tab_text(nullptr, 1, pack({755, 125}), "MACHINES", 0, 0);
    }
    frame.paper = {{45, 95}, {540, 855}};
    frame.footer = {1430, 870};
    frame.has_paper = frame.has_footer = true;
    visible_thumbnails.clear();
    end_vehicle_shop();
    ImGui::Render();
}
} // namespace

int main() {
    MLApi api{};
    api.ImGui = test_imgui;
    api.Toast = [](const char*) {};
    loader = &api;
    ready = true;
    thumbnail = draw_thumbnail;
    read_station = read_catalog;
    stock_rows = 8;
    original_card_category = reinterpret_cast<void*>(&stock_card_category);
    original_offer_match = reinterpret_cast<void*>(&stock_offer_match);
    original_tab = reinterpret_cast<void*>(&stock_tab_pressed);
    original_text = reinterpret_cast<void*>(&stock_tab_text);
    original_translate_tab = reinterpret_cast<void*>(&stock_translate);
    boards[0][0x80] = boards[1][0x80] = 1;
    boards[0][0x81] = boards[1][0x81] = 1;

    ImGui::SetAllocatorFunctions(test_alloc, test_free);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1440, 900};
    io.DeltaTime = 1.0f / 60.0f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    auto* font = io.Fonts->AddFontDefault();

    draw_frame(0, {100, 100}, false, false);
    const float scale = 900.0f / 1080.0f;
    const float last_caption = width(font, 12.5f * scale, "MACHINES");
    draw_frame(0, {755 + last_caption + 26 * scale, 130}, true, false);
    assert(active == EquipmentKind::vehicle && thumbnails == 4);
    assert(std::any_of(offers.begin(), offers.end(), [](const EquipmentOffer& offer) {
        return offer.id == "new_stock_model" && offer.name == "new_stock_model" && offer.price > 0;
    }));

    draw_frame(1, {100, 100}, false, true);
    assert(active == EquipmentKind::vehicle && thumbnails == 8);
    draw_frame(0, {100, 100}, false, true, false);
    assert(active == EquipmentKind::vehicle && thumbnails == 8);
    draw_frame(0, {100, 100}, false, true);
    assert(active == EquipmentKind::vehicle && thumbnails == 12);

    draw_frame(0, {100, 100}, false, true, true, 1);
    assert(active == EquipmentKind::none && thumbnails == 12);

    purchasing_enabled = true;
    draw_frame(0, {755 + last_caption + 26 * scale, 130}, true, false);
    draw_frame(0, {620, 230}, false, true);
    draw_frame(0, {620, 230}, true, true);
    assert(selected == "dozer");
    draw_frame(0, {100, 195}, false, true);
    draw_frame(0, {100, 195}, true, true);
    assert(confirming_purchase && purchase_calls == 0);
    draw_frame(0, {100, 195}, false, true);
    draw_frame(0, {100, 195}, true, true);
    assert(!confirming_purchase && purchase_calls == 1 && purchases.count("dozer"));
    draw_frame(0, {100, 195}, false, true);
    draw_frame(0, {100, 195}, true, true);
    assert(purchase_calls == 1);

    draw_frame(0, {100, 100}, false, true, true, 0);
    assert(active == EquipmentKind::none && displayed == EquipmentKind::attachment && selected.empty());
    assert((visible_thumbnails == std::vector<std::string>{"bucket", "workshop_bucket", "tiltrotator"}));
    assert(std::any_of(offers.begin(), offers.end(), [](const EquipmentOffer& offer) {
        return offer.id == "workshop_bucket" && offer.price == 6500;
    }));
    draw_frame(0, {620, 210}, true, true);
    assert(selected == "bucket");
    draw_frame(0, {100, 195}, false, true);
    draw_frame(0, {100, 195}, true, true);
    draw_frame(0, {100, 195}, false, true);
    draw_frame(0, {100, 195}, true, true);
    assert(purchase_calls == 2 && purchases.count("bucket"));

    const float trailer_x = 755 + last_caption + width(font, 12.5f * scale, "VEHICLES") + 49 * scale;
    draw_frame(0, {trailer_x, 130}, false, true);
    draw_frame(0, {trailer_x, 130}, true, true);
    assert(active == EquipmentKind::trailer && displayed == EquipmentKind::trailer && selected.empty());
    assert((visible_thumbnails == std::vector<std::string>{"workshop_trailer", "trailer"}));
    assert(std::any_of(offers.begin(), offers.end(), [](const EquipmentOffer& offer) {
        return offer.id == "workshop_trailer" && offer.price == 17500;
    }));
    draw_frame(0, {940, 210}, false, true);
    draw_frame(0, {940, 210}, true, true);
    assert(selected == "trailer");
    draw_frame(0, {100, 195}, false, true);
    draw_frame(0, {100, 195}, true, true);
    draw_frame(0, {100, 195}, false, true);
    draw_frame(0, {100, 195}, true, true);
    assert(purchase_calls == 3 && purchases.count("trailer"));

    draw_frame(0, {100, 100}, false, true, true, 2);
    assert(visible_thumbnails.empty());
    ImGui::DestroyContext();
}
