#pragma once

#include "shop_catalog.hpp"

struct MLApi;
using framework::ReadStationCatalog;

bool initialize_vehicle_shop(const MLApi& api, ReadStationCatalog read_catalog, size_t stock_count);
void begin_vehicle_shop(uintptr_t ui, uintptr_t site, uintptr_t board);
int end_vehicle_shop(int native_result = 0);
