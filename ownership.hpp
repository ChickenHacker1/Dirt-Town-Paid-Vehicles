#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

struct MLApi;
struct Catalog;

enum class PurchaseResult {
    bought, owned, insufficient_funds, unavailable
};

bool initialize_ownership(const MLApi& api);
void initialize_vehicle_market(const MLApi& api, const Catalog& (*prices)(uintptr_t));
void enable_ownership();
uint64_t gameplay_session_token(uintptr_t site);
bool ownership_active(uintptr_t site);
bool owns_vehicle(uintptr_t site, std::string_view catalog_id);
bool set_vehicle_owned(uintptr_t site, std::string_view catalog_id, bool owned);
std::optional<double> vehicle_balance(uintptr_t site);
PurchaseResult buy_vehicle(uintptr_t site, std::string_view catalog_id, int price);
