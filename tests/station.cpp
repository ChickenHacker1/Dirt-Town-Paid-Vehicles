#include <array>
#include <cassert>
#include <set>
#include "../station.cpp"

namespace {
const StationRow station_rows[] {
    {"dozer", "Crawler dozer", 0, 0x100},
    {"bucket", "Loader bucket", 0, 0x101},
    {"tiltrotator", "Tiltrotator", 0, 0x001},
    {"trailer", "Tipping trailer", 0, 0x102},
    {"forward_station", "Forward Station", 0, 0x002},
    {"pipe", "Pipe", 0, 0x103},
};
std::set<std::string_view> purchased;
bool paid = true;
int fulfilled;
int denied;

void* test_catalog(StationCatalog* result) {
    *result = {station_rows, std::size(station_rows)};
    return result;
}

bool can_dispatch(std::string_view item) {
    const VisibilityKey key{item.size(), item.data()};
    return visible_row<0>(&key) && visible_row<1>(&key);
}

bool can_order(std::string_view item, std::string_view option = {}) {
    const NativeOrder request{{item.data(), item.size()}, {}, {option.data(), option.size()}};
    const int previous_fulfilled = fulfilled;
    const int previous_denied = denied;
    authorize_station_order(dispatch_site, &request);
    assert(fulfilled - previous_fulfilled + denied - previous_denied == 1);
    return fulfilled > previous_fulfilled;
}
} // namespace

bool ownership_active(uintptr_t site) {
    return paid && site && !*reinterpret_cast<const uint8_t*>(site + online_offset);
}
bool owns_vehicle(uintptr_t, std::string_view id) { return purchased.count(id) != 0; }
bool initialize_ownership(const MLApi&) { return true; }
void enable_ownership() {}
void begin_vehicle_shop(uintptr_t, uintptr_t, uintptr_t) {}
int end_vehicle_shop(int result) { return result; }
bool initialize_vehicle_shop(const MLApi&, ReadStationCatalog, size_t) { return true; }
bool initialize_vehicle_cleanup(const MLApi&) { return true; }

int main() {
    std::array<uint8_t, online_offset + 1> site{};
    MLApi api{};
    api.Toast = [](const char*) { ++denied; };
    loader = &api;
    read_catalog = &test_catalog;
    enabled = true;
    dispatch_site = reinterpret_cast<uintptr_t>(site.data());
    original_visibility[0] = original_visibility[1] =
        reinterpret_cast<void*>(static_cast<Visibility>([](const VisibilityKey*) { return true; }));
    original_order = reinterpret_cast<void*>(static_cast<Order>([](uintptr_t, const NativeOrder*) { ++fulfilled; }));

    for (const auto* id : {"dozer", "bucket", "tiltrotator", "trailer"}) {
        assert(!can_dispatch(id) && !can_order(id));
    }
    assert(station_hides_placed_vehicle(dispatch_site, "dozer"));
    for (const auto* id : {"bucket", "trailer", "forward_station", "pipe", "unknown"})
        assert(!station_hides_placed_vehicle(dispatch_site, id));
    assert(can_dispatch("forward_station") && can_dispatch("pipe"));
    assert(can_order("forward_station") && can_order("pipe"));

    purchased.insert("dozer");
    assert(can_dispatch("dozer") && can_order("dozer"));
    assert(!station_hides_placed_vehicle(dispatch_site, "dozer"));
    assert(!can_order("dozer", "bucket"));
    assert(!can_order("dozer", "tiltrotator"));
    assert(!can_order("dozer", "trailer"));
    for (const auto* id : {"bucket", "tiltrotator", "trailer"}) {
        purchased.insert(id);
        assert(can_dispatch(id) && can_order(id) && can_order("dozer", id));
    }

    purchased.clear();
    site[online_offset] = 1;
    assert(can_dispatch("bucket") && can_dispatch("trailer") && can_order("dozer", "bucket"));
    site[online_offset] = 0;
    paid = false;
    assert(!can_dispatch("dozer") && can_dispatch("bucket") && can_dispatch("trailer"));
    assert(!station_hides_placed_vehicle(dispatch_site, "dozer"));
}
