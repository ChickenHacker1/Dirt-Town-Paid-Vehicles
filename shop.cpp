#define NOMINMAX
#include <windows.h>
#include "modloader.h"
#include "shop.hpp"
#include "station.hpp"
#include "ownership.hpp"
#include "native_machines.hpp"
#include "framework/gui/forward_station.hpp"
#include "framework/session_log.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <optional>
#include <utility>

const Catalog& refresh_price_catalog(uintptr_t site);
const Catalog& current_price_catalog(uintptr_t site);

namespace {
using framework::LogLevel;
using framework::gui::Rect;
namespace station_ui = framework::gui::station;
constexpr char mod_id[] = "paid_vehicles";
constexpr ImU32 ink = IM_COL32(43, 38, 28, 255);
constexpr ImU32 muted = IM_COL32(101, 89, 67, 255);
constexpr ImU32 sheet = IM_COL32(244, 242, 237, 255);
constexpr ImU32 rule = IM_COL32(190, 183, 167, 255);

struct Category {
    const char* key;
    const char* label;
};

constexpr Category categories[] = {
    {"", "All"}, {"hauler", "Haulers"}, {"dozer", "Dozers"}, {"excavator", "Excavators"},
    {"roller", "Rollers"}, {"loader", "Loaders"}, {"carrier", "Carriers"}, {"vehicle", "Other"}
};

struct ShopSection {
    EquipmentKind kind;
    const char* tab;
    const char* heading;
    const char* buy;
};

constexpr ShopSection sections[] = {
    {EquipmentKind::vehicle, "VEHICLES", "THE SHOP  /  VEHICLES", "Buy one vehicle"},
    {EquipmentKind::trailer, "TRAILERS", "THE SHOP  /  TRAILERS", "Buy one trailer"},
    {EquipmentKind::attachment, "ATTACHMENTS", "THE SHOP  /  ATTACHMENTS", "Buy one attachment"},
};

struct NativeSelection {
    const char* data;
    size_t size;
    char storage[16];
};
static_assert(sizeof(NativeSelection) == 0x20);

struct ShopFrame {
    uintptr_t ui, site, board;
    ImVec2 first_tab, last_tab;
    char last_tab_label[96];
    Rect paper;
    ImVec2 footer;
    unsigned tabs;
    bool has_paper, has_footer, has_attachments_tab;
    const NativeSelection* station_selection;
    bool has_sale_action, sale_confirmed;
};

using NativeText = void (*)(void*, int, uint64_t, const char*, float, ImU32);
using NativeRect = void (*)(void*, const ImVec2*, const ImVec2*, ImU32, float, int);
using NativeGradient = void (*)(void*, const ImVec2*, const ImVec2*, ImU32, ImU32, ImU32, ImU32);
using NativeButton = bool (*)(const char*, uint64_t, uint8_t*, int);
using NativeThumbnail = void (*)(uintptr_t, ImDrawList*, const char*, uint64_t, uint64_t, float, int);
static_assert(ImDrawFlags_RoundCornersTop == 0x30);
using NativeCardCategory = uint8_t (*)(const char*, size_t);
using NativeCompare = int (*)(const char*, const char*, size_t);
using NativeTranslate = const char* (*)(const char*);
using NativeMeasure = uint64_t (*)(int, const char*, float);
using NativeSelectionCopy = void (*)(NativeSelection*, const char*);
using NativeStationAction = bool (*)(const char*, const char*, int, int, uint64_t, uint64_t,
                                    int, uintptr_t, int, uint16_t, const char*);
using NativeStationSlot = int32_t (*)(uintptr_t, uint32_t, const NativeSelection*);

const MLApi* loader;
ReadStationCatalog read_station;
size_t stock_rows;
NativeThumbnail thumbnail;
NativeMeasure measure_caption;
void* original_text;
void* original_footer;
void* original_paper;
void* original_tab;
void* original_card_category;
void* original_offer_match;
void* original_translate_tab;
void* original_selection_copy;
void* original_despawn_button;
NativeStationSlot station_slot;
std::atomic<bool> ready{false};
ShopFrame frame{};
uintptr_t last_site;
EquipmentKind active;
EquipmentKind displayed;
size_t active_category;
std::string selected;
bool confirming_purchase;
bool confirming_sale;
bool reset_scroll;
const char* purchase_message;
std::vector<EquipmentOffer> offers;
uint64_t displayed_revision;

struct StationSale {
    uintptr_t site, board;
    EquipmentOffer offer;
    int frame_number;
};
std::optional<StationSale> station_sale;

ImVec2 unpack(uint64_t packed) {
    ImVec2 point;
    std::memcpy(&point, &packed, sizeof(point));
    return point;
}

uint64_t pack(ImVec2 point) {
    uint64_t packed;
    std::memcpy(&packed, &point, sizeof(point));
    return packed;
}

float tab_width(const char* caption) { return unpack(measure_caption(1, caption, 0)).x; }

void tab_text(void* draw, int font, uint64_t position, const char* text, float wrap, ImU32 color) {
    if (frame.board) {
        if (!frame.tabs) frame.first_tab = unpack(position);
        frame.last_tab = unpack(position);
        strncpy_s(frame.last_tab_label, text, _TRUNCATE);
        ++frame.tabs;
    }
    reinterpret_cast<NativeText>(original_text)(draw, font, position, text, wrap, color);
}

void footer_rect(void* draw, const ImVec2* a, const ImVec2* b, ImU32 color, float rounding, int flags) {
    if (frame.board) {
        frame.has_footer = true;
        frame.footer = {b->x, a->y};
    }
    reinterpret_cast<NativeRect>(original_footer)(draw, a, b, color, rounding, flags);
}

void paper_rect(void* draw, const ImVec2* a, const ImVec2* b, ImU32 ul, ImU32 ur, ImU32 br, ImU32 bl) {
    if (frame.board) {
        frame.has_paper = true;
        frame.paper = {*a, *b};
    }
    reinterpret_cast<NativeGradient>(original_paper)(draw, a, b, ul, ur, br, bl);
}

bool native_tab(const char* id, uint64_t size, uint8_t* hovered, int flags) {
    bool pressed = reinterpret_cast<NativeButton>(original_tab)(id, size, hovered, flags);
    if (frame.board && pressed) {
        active = EquipmentKind::none;
        displayed = EquipmentKind::none;
    }
    return pressed;
}

const char* translate_tab(const char* text) {
    if (frame.board && std::strcmp(text, "ATTACHMENTS") == 0) frame.has_attachments_tab = true;
    return reinterpret_cast<NativeTranslate>(original_translate_tab)(text);
}

constexpr uintptr_t shop_open_offset = 0x80;
constexpr uintptr_t native_category_offset = 0x81;

bool native_shop_open() {
    return frame.board && *reinterpret_cast<const uint8_t*>(frame.board + shop_open_offset);
}

void copy_station_selection(NativeSelection* selection, const char* key) {
    reinterpret_cast<NativeSelectionCopy>(original_selection_copy)(selection, key);
    if (frame.board) frame.station_selection = selection;
}

std::string_view selected_station_equipment() {
    const auto* key = frame.station_selection;
    if (!key || !key->data || !key->size || key->size > framework::station_item_id_limit) return {};
    const std::string_view id(key->data, key->size);
    if (station_equipment_kind(id) != EquipmentKind::none) return id;
    if (!station_slot) return {};
    const auto slot = station_slot(frame.site, native_machines::local_player(frame.site), key);
    if (slot < 0 || !native_machines::roster(frame.site).at(slot)) return {};
    const auto model = deployed_equipment_model(frame.site, static_cast<size_t>(slot));
    return station_equipment_kind(model) != EquipmentKind::none ? model : std::string_view{};
}

EquipmentKind current_section() {
    if (!native_shop_open()) return EquipmentKind::none;
    if (active == EquipmentKind::vehicle) return active;
    if (!ownership_active(frame.site)) return EquipmentKind::none;
    if (active != EquipmentKind::none) return active;
    const auto native_category = *reinterpret_cast<const uint8_t*>(frame.board + native_category_offset);
    return native_category == 0 ? EquipmentKind::attachment : EquipmentKind::none;
}

bool uses_paid_shop(const char* item, size_t length) {
    return native_shop_open() && ownership_active(frame.site) &&
           station_equipment_kind(std::string_view(item, length)) != EquipmentKind::none;
}

uint8_t native_card_category(const char* item, size_t length) {
    // The Shop still needs its native offer list to decide which tabs to draw.
    // This call is only used to match an offer to the card grid's active tab.
    if (current_section() != EquipmentKind::none || uses_paid_shop(item, length)) return 0xff;
    return reinterpret_cast<NativeCardCategory>(original_card_category)(item, length);
}

int native_offer_match(const char* offer, const char* selection, size_t length) {
    // Skip the native purchase details while our own quote panel is visible.
    if (current_section() != EquipmentKind::none || uses_paid_shop(offer, length)) return 1;
    return reinterpret_cast<NativeCompare>(original_offer_match)(offer, selection, length);
}

void select_offer(std::string_view id) {
    selected = id;
    confirming_purchase = false;
    confirming_sale = false;
    purchase_message = nullptr;
}

bool shop_offer_visible(const EquipmentOffer& offer) {
    return offer.dispatchable || owns_vehicle(frame.site, offer.id);
}

bool price_still_current(const EquipmentOffer& item) {
    StationCatalog station{};
    read_station(&station);
    const auto latest = shop_offers(station, stock_rows, refresh_price_catalog(frame.site), &station_equipment_dispatchable);
    return std::any_of(latest.begin(), latest.end(), [&](const EquipmentOffer& offer) {
        return offer.id == item.id && offer.kind == item.kind && offer.price == item.price &&
               offer.dispatchable == item.dispatchable;
    });
}

const char* sale_block_reason(EquipmentSaleResult status) {
    switch (status) {
    case EquipmentSaleResult::ready:
    case EquipmentSaleResult::sold: return nullptr;
    case EquipmentSaleResult::despawn_blocked: return "The Forward Station cannot despawn this vehicle right now.";
    case EquipmentSaleResult::return_required: return "Return this equipment to the depot before selling it.";
    case EquipmentSaleResult::station_busy: return "Wait for the Forward Station operation to finish.";
    case EquipmentSaleResult::unowned: return "You no longer own this item.";
    case EquipmentSaleResult::unavailable: return "Sale unavailable.";
    }
    return "Sale unavailable.";
}

const char* sell_caption(EquipmentKind kind) {
    switch (kind) {
    case EquipmentKind::attachment: return "Sell attachment";
    case EquipmentKind::trailer: return "Sell trailer";
    default: return "Sell vehicle";
    }
}

std::string resale_price(int price, int percentage) {
    const auto cents = vehicle_sale_cents(price, percentage);
    return format_shop_price(static_cast<int>(cents / 100), static_cast<int>(cents % 100));
}

void complete_sale(const EquipmentOffer& item) {
    if (!price_still_current(item)) {
        loader->Toast("Quote updated. Review the current resale value.");
        return;
    }
    const auto result = sale_block_reason(sell_equipment(frame.site, item.id, item.price));
    loader->Toast(result ? result : "Sale complete.");
    if (!result && !item.dispatchable && selected == item.id) select_offer({});
}

float station_scale(const MLImGui& gui) {
    return gui.scale > 0.f && std::isfinite(gui.scale) ? gui.scale :
        std::clamp(ImGui::GetIO().DisplaySize.y / 1080.0f, 0.6f, 4.0f);
}

void draw_station_sale(std::string_view id, EquipmentKind kind, Rect bounds, ImFont& font, float scale) {
    const int frame_number = ImGui::GetFrameCount();
    if (station_sale && (station_sale->site != frame.site || station_sale->board != frame.board ||
                         station_sale->offer.id != id ||
                         station_sale->frame_number < frame_number - 1)) station_sale.reset();
    if (station_sale) station_sale->frame_number = frame_number;
    const station_ui::Overlay overlay("##paid_vehicles_station_sale", bounds);
    if (!overlay) return;
    frame.has_sale_action = true;
    const auto caption = station_sale
        ? "Sell for " + resale_price(station_sale->offer.price, vehicle_resale_percentage(frame.site)) : sell_caption(kind);
    const float label_width = framework::gui::text_size(font, 12.5f * scale, caption.c_str()).x;
    const float caption_pixels = 12.5f * scale * std::min(1.0f,
        (bounds.max.x - bounds.min.x - 8.f * scale) / std::max(1.f, label_width));
    const station_ui::BoxedTab sale{font, scale, caption_pixels};
    if (sale.draw("##sell_station_equipment", caption.c_str(), bounds, station_sale.has_value())) {
        if (station_sale) {
            frame.sale_confirmed = true;
        } else {
            StationCatalog catalog{};
            read_station(&catalog);
            const auto current = shop_offers(catalog, stock_rows, refresh_price_catalog(frame.site),
                                             &station_equipment_dispatchable);
            const auto item = std::find_if(current.begin(), current.end(), [id, kind](const EquipmentOffer& offer) {
                return offer.id == id && offer.kind == kind;
            });
            const auto reason = item == current.end() ? "Sale unavailable." :
                sale_block_reason(equipment_sale_status(frame.site, id, item->price));
            if (reason) loader->Toast(reason);
            else station_sale = StationSale{frame.site, frame.board, *item, frame_number};
        }
    }
    if (station_sale && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", kind == EquipmentKind::vehicle
            ? "Confirm sale. The Forward Station will despawn deployed copies."
            : "Confirm sale. This removes the item from your fleet.");
}

bool station_despawn_button(const char* id, const char* caption, int font, int flags, uint64_t packed_pos,
                            uint64_t packed_size, int disabled, uintptr_t detail, int style,
                            uint16_t options, const char* reason) {
    const auto native = reinterpret_cast<NativeStationAction>(original_despawn_button);
    const auto model = frame.board && !native_shop_open() && ownership_active(frame.site) ?
        selected_station_equipment() : std::string_view{};
    if (model.empty() || !owns_vehicle(frame.site, model))
        return native(id, caption, font, flags, packed_pos, packed_size, disabled, detail, style, options, reason);
    const auto gui = framework::gui::capture(*loader);
    const framework::gui::FrameScope gui_frame(gui);
    if (!gui_frame || !gui.font_bold)
        return native(id, caption, font, flags, packed_pos, packed_size, disabled, detail, style, options, reason);

    const float scale = station_scale(gui);
    const auto pos = unpack(packed_pos);
    auto size = unpack(packed_size);
    const float gap = 7.f * scale;
    const float sale_width = (size.x - gap) * .46f;
    if (sale_width < 54.f * scale || size.y < 14.f * scale)
        return native(id, caption, font, flags, packed_pos, packed_size, disabled, detail, style, options, reason);
    const Rect sale{{pos.x + size.x - sale_width, pos.y}, {pos.x + size.x, pos.y + size.y}};
    size.x -= sale_width + gap;
    const bool activated = native(id, caption, font, flags, packed_pos, pack(size), disabled, detail, style, options, reason);
    if (!activated) {
        try {
            draw_station_sale(model, station_equipment_kind(model), sale, *static_cast<ImFont*>(gui.font_bold), scale);
        } catch (const std::exception& e) {
            framework::log(LogLevel::error, "shop", "Unable to draw Station sale: %s", e.what());
        }
    }
    return activated;
}

bool checkout_button(const char* id, const char* label, const char* confirm_label, bool confirming,
                     bool enabled, ImFont& bold, float s, ImVec2& position, float width) {
    const station_ui::BoxedTab tab{bold, s, 0.f, true};
    width = std::min(width, 172 * s);
    const float height = std::max({27 * s, tab.minimum_height(label, width),
                                  tab.minimum_height(confirm_label, width)});
    const Rect button{position, {position.x + width, position.y + height}};
    position.y += height + 6 * s;
    return tab.draw(id, confirming ? confirm_label : label, button, confirming, enabled);
}

void draw_sale(const EquipmentOffer& item, ImFont& body, ImFont& bold, float s, ImVec2 a, float width) {
    const auto reason = sale_block_reason(equipment_sale_status(frame.site, item.id, item.price));
    if (reason) confirming_sale = false;
    if (checkout_button("##sell", sell_caption(item.kind), "Confirm sale", confirming_sale, !reason, bold, s, a, width)) {
        if (!confirming_sale) {
            confirming_sale = true;
        } else {
            confirming_sale = false;
            complete_sale(item);
        }
    }
    const char* confirmation = item.kind == EquipmentKind::vehicle
        ? "Selling removes this model from your fleet and despawns deployed copies."
        : "Selling removes this item from your fleet.";
    const auto text = reason ? reason : confirming_sale ? confirmation : nullptr;
    if (text) ImGui::GetWindowDrawList()->AddText(&body, 12 * s, a, muted, text, nullptr, width);
}

void draw_left(const ShopSection& section, ImFont* body, ImFont* bold, float s, float right) {
    auto a = frame.paper.min;
    auto b = frame.paper.max;
    b.x = right;
    if (b.x <= a.x + 50 * s || b.y <= a.y) return;
    const station_ui::Overlay paper("##paid_vehicles_quote", {a, b});
    if (!paper) return;
    auto& dl = *ImGui::GetWindowDrawList();
    dl.AddRectFilled(a, b, IM_COL32(243, 239, 226, 255));
    dl.AddRect(a, b, rule);
    dl.PushClipRect(a, b, true);
    a.x += 16 * s;
    a.y += 14 * s;
    dl.AddText(bold, 10 * s, a, muted, section.heading);
    a.y += 15 * s;
    dl.AddLine(a, {b.x - 16 * s, a.y}, rule, s);
    a.y += 16 * s;
    auto item = std::find_if(offers.begin(), offers.end(),
        [&](const EquipmentOffer& offer) {
            return offer.kind == section.kind && offer.id == selected && shop_offer_visible(offer);
        });
    if (item == offers.end()) {
        dl.AddText(body, 13 * s, a, ink, "Select an item to view its quote.", nullptr, b.x - a.x - 16 * s);
    } else {
        dl.AddText(bold, 17 * s, a, ink, item->name.c_str(), nullptr, b.x - a.x - 16 * s);
        a.y += 41 * s;
        const bool owned = owns_vehicle(frame.site, item->id);
        const bool selling = owned;
        const int percentage = vehicle_resale_percentage(frame.site);
        const auto quote = selling ? "Resale value (" + std::to_string(percentage) + "%)   " +
                                        resale_price(item->price, percentage)
                                   : "Quoted price   " + format_shop_price(item->price);
        const float width = b.x - a.x - 16 * s;
        dl.AddText(body, 14 * s, a, ink, quote.c_str(), nullptr, selling ? width : 0.f);
        a.y += 24 * s;
        if (selling) a.y += std::max(0.f, framework::gui::text_size(*body, 14 * s, quote.c_str(), width).y - 14 * s);
        if (!selling) confirming_sale = false;
        if (owned) confirming_purchase = false;
        if (!item->dispatchable) {
            const char* notice = "This item is unavailable to dispatch in this game build.";
            dl.AddText(body, 12 * s, a, muted, notice, nullptr, width);
            a.y += framework::gui::text_size(*body, 12 * s, notice, width).y + 8 * s;
        }
        if (!ownership_active(frame.site)) {
            dl.AddText(body, 12 * s, a, muted, "Purchase preview. Ownership requires an enabled single-player site.",
                       nullptr, width);
        } else if (selling) {
            draw_sale(*item, *body, *bold, s, a, width);
        } else {
            const auto funds = vehicle_balance(frame.site);
            const bool affordable = funds && can_afford_vehicle(*funds, item->price);
            if (checkout_button("##buy", section.buy, "Confirm purchase", confirming_purchase, affordable, *bold, s, a, width)) {
                if (!confirming_purchase) {
                    confirming_purchase = true;
                } else if (!price_still_current(*item)) {
                    confirming_purchase = false;
                    loader->Toast("Quote updated. Review the current price.");
                } else {
                    switch (buy_vehicle(frame.site, item->id, item->price)) {
                    case PurchaseResult::bought:
                        loader->Toast("Purchase complete. Ready to dispatch.");
                        break;
                    case PurchaseResult::owned: break;
                    case PurchaseResult::insufficient_funds: purchase_message = "Insufficient funds."; break;
                    case PurchaseResult::unavailable: purchase_message = "Purchase unavailable."; break;
                    }
                    confirming_purchase = false;
                }
            }
            const auto text = purchase_message ? purchase_message : !affordable ? "Insufficient funds." :
                confirming_purchase ? "One unit for this save, available to dispatch after purchase." : nullptr;
            if (text) dl.AddText(body, 12 * s, a, muted, text, nullptr, b.x - a.x - 16 * s);
        }
    }
    dl.PopClipRect();
}

void draw_offers(EquipmentKind kind, ImFont* bold, float s, Rect area) {
    std::vector<const EquipmentOffer*> shown;
    for (const auto& offer : offers)
        if (offer.kind == kind && (active_category == 0 || offer.category == categories[active_category].key) &&
            shop_offer_visible(offer))
            shown.push_back(&offer);

    ImGui::SetCursorScreenPos(area.min);
    if (reset_scroll) ImGui::SetNextWindowScroll({0, 0});
    reset_scroll = false;
    const bool visible = ImGui::BeginChild("##equipment", {area.max.x - area.min.x, area.max.y - area.min.y},
                                          ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    if (visible) {
        auto& dl = *ImGui::GetWindowDrawList();
        const auto start = ImGui::GetCursorScreenPos();
        if (shown.empty()) {
            dl.AddText(bold, 13 * s, start, muted, "No items available.");
        } else {
            const float gap = 12 * s;
            const float width = ImGui::GetContentRegionAvail().x;
            const int cols = std::clamp(static_cast<int>((width + gap) / (160 * s)), 1, 4);
            const float card_width = (width - (cols - 1) * gap) / cols;
            const float image_height = std::min(card_width * .53f, 126 * s);
            const float card_height = image_height + 30 * s;
            const station_ui::EquipmentCard card{*bold, s};
            for (size_t i = 0; i < shown.size(); ++i) {
                const auto& offer = *shown[i];
                const ImVec2 a{start.x + (i % cols) * (card_width + gap),
                               start.y + (i / cols) * (card_height + gap)};
                const ImVec2 b{a.x + card_width, a.y + card_height};
                const auto state = card.interact(offer.id.c_str(), {a, b});
                if (state.activated && selected != offer.id) select_offer(offer.id);
                if (!ImGui::IsItemVisible()) continue;
                const auto price = !offer.dispatchable ? "Unavailable" :
                    owns_vehicle(frame.site, offer.id) ? "Owned" : format_shop_price(offer.price);
                card.paint({a, b}, image_height, offer.name.c_str(), price.c_str(), state, selected == offer.id,
                    [&](ImDrawList& draw, Rect image, float rounding, ImDrawFlags corners) {
                        thumbnail(frame.ui, &draw, offer.id.c_str(), pack(image.min), pack(image.max), rounding, corners);
                    });
            }
        }
    }
    ImGui::EndChild();
}

float draw_categories(EquipmentKind kind, const station_ui::Tabs& tabs, float left, float right, float y) {
    if (kind != EquipmentKind::vehicle) return y;
    struct FilterTab { size_t category; ImVec2 caption; Rect bounds; station_ui::Tabs::State state; };
    FilterTab filters[std::size(categories)]{};
    size_t count = 0;
    const float s = tabs.scale;
    const float first_caption_x = left + 5 * s;
    ImVec2 caption{first_caption_x, y + 3 * s};
    for (size_t i = 0; i < std::size(categories); ++i) {
        const auto& category = categories[i];
        if (i && std::none_of(offers.begin(), offers.end(),
                [&](const EquipmentOffer& offer) { return offer.kind == kind && offer.category == category.key; })) continue;
        auto bounds = tabs.bounds(caption, category.label);
        if (bounds.max.x > right && caption.x > first_caption_x) {
            caption = {first_caption_x, caption.y + 25 * s};
            bounds = tabs.bounds(caption, category.label);
        }
        bounds.max.x = std::min(bounds.max.x, right);
        const auto state = tabs.interact(category.label, bounds);
        filters[count++] = {i, caption, bounds, state};
        if (state.activated && active_category != i) {
            active_category = i;
            select_offer({});
            reset_scroll = true;
        }
        caption.x = tabs.after(caption, category.label);
    }
    const float bottom = caption.y + 25 * s;
    auto& dl = *ImGui::GetWindowDrawList();
    dl.PushClipRect({left, y}, {right, bottom}, true);
    for (size_t i = 0; i < count; ++i) {
        const auto& filter = filters[i];
        tabs.paint(categories[filter.category].label, filter.caption, filter.bounds, filter.state,
                   active_category == filter.category, station_ui::shop_tab_palette);
    }
    dl.PopClipRect();
    return bottom;
}

void draw_extra_tabs(const station_ui::Tabs& tabs, ImVec2 first, bool paid) {
    struct ExtraTab { const ShopSection* section; ImVec2 position; Rect bounds; };
    ExtraTab extra_tabs[std::size(sections)]{};
    size_t count = 0;
    auto tab = first;
    for (const auto& section : sections) {
        if (section.kind != EquipmentKind::vehicle &&
            (!paid || (section.kind == EquipmentKind::attachment && frame.has_attachments_tab))) continue;
        const auto bounds = tabs.bounds(tab, section.tab);
        if (bounds.max.x >= frame.footer.x - 10 * tabs.scale) {
            if (active == section.kind) active = EquipmentKind::none;
            break;
        }
        extra_tabs[count++] = {&section, tab, bounds};
        tab.x = tabs.after(tab, section.tab);
    }
    if (!count) return;
    const station_ui::Overlay strip("##paid_vehicles_tabs", {extra_tabs[0].bounds.min, extra_tabs[count - 1].bounds.max});
    if (!strip) return;
    station_ui::Tabs::State states[std::size(sections)]{};
    for (size_t i = 0; i < count; ++i) {
        const auto& extra = extra_tabs[i];
        states[i] = tabs.interact(extra.section->tab, extra.bounds);
        if (states[i].activated) active = extra.section->kind;
    }
    for (size_t i = 0; i < count; ++i) {
        const auto& extra = extra_tabs[i];
        tabs.paint(extra.section->tab, extra.position, extra.bounds, states[i],
                   current_section() == extra.section->kind, station_ui::shop_tab_palette);
    }
}

void render_shop() {
    const auto gui = framework::gui::capture(*loader);
    const framework::gui::FrameScope gui_frame(gui);
    if (!gui_frame || !gui.font_regular || !gui.font_bold) return;
    auto* bold = static_cast<ImFont*>(gui.font_bold);
    auto* body = static_cast<ImFont*>(gui.font_regular);
    const float s = station_scale(gui);
    const float caption_size = measure_caption ? unpack(measure_caption(1, frame.last_tab_label, 0)).y : 0.f;
    const station_ui::Tabs tabs{*bold, s, measure_caption ? &tab_width : nullptr, caption_size};
    const ImVec2 first_extra{tabs.after(frame.last_tab, frame.last_tab_label), frame.last_tab.y};
    draw_extra_tabs(tabs, first_extra, ownership_active(frame.site));

    const auto kind = current_section();
    if (kind == EquipmentKind::none) {
        displayed = EquipmentKind::none;
        return;
    }
    const bool switched_section = displayed != kind;
    const auto& prices = switched_section ? refresh_price_catalog(frame.site) : current_price_catalog(frame.site);
    if (switched_section || displayed_revision != prices.revision) {
        StationCatalog station{};
        read_station(&station);
        offers = shop_offers(station, stock_rows, prices, &station_equipment_dispatchable);
        displayed_revision = prices.revision;
        displayed = kind;
        const bool has_selection = std::any_of(offers.begin(), offers.end(), [&](const EquipmentOffer& offer) {
            return offer.kind == kind && offer.id == selected && shop_offer_visible(offer);
        });
        confirming_purchase = false;
        confirming_sale = false;
        purchase_message = nullptr;
        if (switched_section) {
            active_category = 0;
            reset_scroll = true;
        }
        if (switched_section || !has_selection) select_offer({});
    }
    const float left = frame.first_tab.x;
    const float right = frame.footer.x - 22 * s;
    const float bottom = frame.footer.y - 15 * s;
    const float top = first_extra.y + 22 * s;
    if (right <= left + 60 * s || bottom <= top + 55 * s) return;

    // Cover only the stock active-category indicator in the native tab strip.
    if (active != EquipmentKind::none)
        ImGui::GetForegroundDrawList()->AddRectFilled({left - 3 * s, first_extra.y + 14 * s},
            {first_extra.x - 5 * s, first_extra.y + 17 * s}, sheet);

    const Rect body_bounds{{left - 6 * s, top - 3 * s}, {right + 8 * s, bottom + 3 * s}};
    {
        const station_ui::Overlay grid("##paid_vehicles_grid", body_bounds);
        if (grid) {
            auto& dl = *ImGui::GetWindowDrawList();
            dl.AddRectFilled(body_bounds.min, body_bounds.max, sheet);
            const float y = draw_categories(kind, tabs, left, right, top);
            dl.AddLine({left, y}, {right, y}, rule, s);
            if (y + 9 * s < bottom)
                draw_offers(kind, bold, s, {{left, y + 9 * s}, {right, bottom}});
        }
    }
    if (frame.has_paper) {
        const auto section = std::find_if(std::begin(sections), std::end(sections),
            [kind](const ShopSection& section) { return section.kind == kind; });
        draw_left(*section, body, bold, s, left - 24 * s);
    }
}

}  // namespace

bool initialize_vehicle_shop(const MLApi& api, ReadStationCatalog read_catalog, size_t stock_count) {
    loader = &api;
    read_station = read_catalog;
    stock_rows = stock_count;
    constexpr unsigned char image_prologue[]{0x55, 0x57, 0x56, 0x53, 0x48, 0x81, 0xec, 0x18, 0x01, 0x00, 0x00};
    constexpr unsigned char measure_prologue[]{0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x89, 0xD3, 0x89, 0xCA};
    constexpr uint32_t image_rva = 0x12E7990;
    constexpr uint32_t measure_rva = 0x12DE190;
    constexpr uint32_t station_slot_rva = 0xCF67B0;
    constexpr uint8_t station_slot_prologue[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x55,0x57,0x56,0x53};
    if (std::memcmp(api.game + image_rva, image_prologue, sizeof image_prologue) != 0 ||
        std::memcmp(api.game + measure_rva, measure_prologue, sizeof measure_prologue) != 0) {
        framework::log(LogLevel::error, "shop", "Native thumbnail or Station typography entry point changed");
        return false;
    }
    thumbnail = reinterpret_cast<NativeThumbnail>(api.game + image_rva);
    measure_caption = reinterpret_cast<NativeMeasure>(api.game + measure_rva);
    if (std::memcmp(api.game + station_slot_rva, station_slot_prologue, sizeof station_slot_prologue) == 0)
        station_slot = reinterpret_cast<NativeStationSlot>(api.game + station_slot_rva);
    ready = api.HookCall(mod_id, 0x12F607C, 0x12DE1F0, reinterpret_cast<void*>(&tab_text), &original_text) &&
            api.HookCall(mod_id, 0x12F3F8C, 0x182A260, reinterpret_cast<void*>(&footer_rect), &original_footer) &&
            api.HookCall(mod_id, 0x12F6156, 0x182A3D0, reinterpret_cast<void*>(&paper_rect), &original_paper) &&
            api.HookCall(mod_id, 0x12F5F37, 0x13418B0, reinterpret_cast<void*>(&translate_tab), &original_translate_tab) &&
            api.HookCall(mod_id, 0x12F5FEA, 0x1303430, reinterpret_cast<void*>(&native_tab), &original_tab) &&
            api.HookCall(mod_id, 0x12F57FD, 0x12E1EE0, reinterpret_cast<void*>(&native_card_category), &original_card_category) &&
            api.HookCall(mod_id, 0x12F398C, 0x1956D38, reinterpret_cast<void*>(&native_offer_match), &original_offer_match);
    if (ready)
        framework::log(LogLevel::info, "shop", "Shop hooks installed (%zu stock catalog rows)", stock_rows);
    else framework::log(LogLevel::error, "shop", "Shop unavailable: a required hook was rejected");
    if (ready && (!station_slot ||
        !api.HookCall(mod_id, 0x12F7A44, 0x12E1E40, reinterpret_cast<void*>(&copy_station_selection), &original_selection_copy) ||
        !api.HookCall(mod_id, 0x12FAAF6, 0x12E1210, reinterpret_cast<void*>(&station_despawn_button), &original_despawn_button)))
        framework::log(LogLevel::error, "shop", "Forward Station equipment sale hooks unavailable");
    return ready;
}

void begin_vehicle_shop(uintptr_t ui, uintptr_t site, uintptr_t board) {
    if (!ready) return;
    frame = {ui, site, board};
    if (site != last_site) active = displayed = EquipmentKind::none;
    last_site = site;
}

int end_vehicle_shop(int native_result) {
    if (!frame.has_sale_action || native_shop_open()) station_sale.reset();
    if (frame.sale_confirmed && station_sale) {
        const auto sale = std::exchange(station_sale, std::nullopt);
        try {
            complete_sale(sale->offer);
        } catch (const std::exception& e) {
            framework::log(LogLevel::error, "shop", "Unable to complete Station sale: %s", e.what());
        }
    }
    if (native_shop_open() && frame.tabs && frame.has_footer) {
        try {
            render_shop();
        } catch (const std::exception& e) {
            active = displayed = EquipmentKind::none;
            framework::log(LogLevel::error, "shop", "Unable to draw the Shop: %s", e.what());
        }
    } else if (!native_shop_open()) {
        active = displayed = EquipmentKind::none;
    }
    frame = {};
    return native_result;
}
