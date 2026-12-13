#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

struct MLApi;

enum class PurchaseResult {
    bought, owned, insufficient_funds, unavailable
};

bool initialize_ownership(const MLApi& api);
void enable_ownership();
bool ownership_active(uintptr_t site);
bool owns_vehicle(uintptr_t site, std::string_view catalog_id);
bool set_vehicle_owned(uintptr_t site, std::string_view catalog_id, bool owned);
std::optional<double> vehicle_balance(uintptr_t site);
PurchaseResult buy_vehicle(uintptr_t site, std::string_view catalog_id, int price);
