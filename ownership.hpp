#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

struct MLApi;
struct Catalog;

enum class PurchaseResult {
    bought, owned, insufficient_funds, unavailable
};

enum class VehicleSaleResult {
    ready, sold, unowned, despawn_blocked, station_busy, unavailable
};

constexpr double vehicle_sale_value(int price) { return price * 0.75; }

bool initialize_ownership(const MLApi& api);
void initialize_vehicle_market(const MLApi& api, const Catalog& (*prices)(uintptr_t));
void enable_ownership();
bool ownership_enabled();
uint64_t gameplay_session_token(uintptr_t site);
bool ownership_active(uintptr_t site);
bool owns_vehicle(uintptr_t site, std::string_view catalog_id);
void track_linked_vehicles(uintptr_t site) noexcept;
bool stale_linked_vehicle(uintptr_t site, size_t slot);
bool set_vehicle_owned(uintptr_t site, std::string_view catalog_id, bool owned);
std::optional<double> vehicle_balance(uintptr_t site);
PurchaseResult buy_vehicle(uintptr_t site, std::string_view catalog_id, int price);
VehicleSaleResult vehicle_sale_status(uintptr_t site, std::string_view catalog_id, int price);
VehicleSaleResult sell_vehicle(uintptr_t site, std::string_view catalog_id, int price);
