#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

struct MLApi;
struct Catalog;
struct PriceTuning;

enum class PurchaseResult {
    bought, owned, insufficient_funds, unavailable
};

enum class EquipmentSaleResult {
    ready, sold, unowned, despawn_blocked, return_required, station_busy, unavailable
};

constexpr int64_t vehicle_sale_cents(int price, int percentage) {
    return static_cast<int64_t>(price) * percentage;
}
constexpr double vehicle_sale_value(int price, int percentage) {
    return vehicle_sale_cents(price, percentage) / 100.0;
}
constexpr bool can_afford_vehicle(double balance, int price) {
    return price >= 0 && (price == 0 || balance >= price);
}

bool initialize_ownership(const MLApi& api);
void initialize_vehicle_market(const MLApi& api, const Catalog& (*prices)(uintptr_t));
void enable_ownership();
bool ownership_enabled();
bool vehicle_save_settings_available();
const PriceTuning* saved_price_tuning(uintptr_t site);
uint64_t gameplay_session_token(uintptr_t site);
bool ownership_active(uintptr_t site);
bool owns_vehicle(uintptr_t site, std::string_view catalog_id);
void track_linked_vehicles(uintptr_t site) noexcept;
bool stale_linked_vehicle(uintptr_t site, size_t slot);
bool set_vehicle_owned(uintptr_t site, std::string_view catalog_id, bool owned);
std::optional<double> vehicle_balance(uintptr_t site);
int vehicle_resale_percentage(uintptr_t site);
PurchaseResult buy_vehicle(uintptr_t site, std::string_view catalog_id, int price);
std::string_view deployed_equipment_model(uintptr_t site, size_t slot);
EquipmentSaleResult equipment_sale_status(uintptr_t site, std::string_view catalog_id, int price);
EquipmentSaleResult sell_equipment(uintptr_t site, std::string_view catalog_id, int price);
