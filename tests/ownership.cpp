#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#include <thread>
#include "../ownership.cpp"
#include "../ownership_api.cpp"
#include "../vehicle_entry.cpp"

namespace {
using Rows = std::set<std::string>;
std::map<uintptr_t, Rows> saved_rows;
bool block_insert;
std::vector<std::string> stock_applied;
std::vector<std::string> stock_collected;
bool stock_collect_ok = true;

uintptr_t find_for_test(uintptr_t set, const char* text, size_t size) {
    const auto& rows = saved_rows[set];
    const auto found = rows.find(std::string(text, size));
    return found == rows.end() ? set + tree_header_offset : reinterpret_cast<uintptr_t>(&*found);
}

void insert_for_test(uintptr_t set, const NativeString* key) {
    if (!block_insert) saved_rows[set].emplace(key->data, key->size);
}

void append_for_test(uintptr_t address, const NativeString* item) {
    auto& range = *reinterpret_cast<NativeRange*>(address);
    const auto old_bytes = range.end - range.first;
    if (range.end == range.capacity) {
        const auto bytes = 2 * old_bytes + sizeof(NativeString);
        const auto memory = reinterpret_cast<uintptr_t>(std::realloc(reinterpret_cast<void*>(range.first), bytes));
        assert(memory);
        range = {memory, memory + old_bytes, memory + bytes};
    }
    auto* data = new char[item->size + 1]{};
    std::memcpy(data, item->data, item->size);
    *reinterpret_cast<NativeString*>(range.end) = {data, item->size, {}};
    range.end += sizeof(NativeString);
}

void destroy_string_for_test(uintptr_t row) { delete[] reinterpret_cast<NativeString*>(row)->data; }
void delete_for_test(uintptr_t allocation, size_t) { std::free(reinterpret_cast<void*>(allocation)); }

std::vector<std::string> strings_in(NativeRange range) {
    std::vector<std::string> values;
    for (auto row = range.first; row < range.end; row += sizeof(NativeString)) {
        const auto& value = *reinterpret_cast<const NativeString*>(row);
        values.emplace_back(value.data, value.size);
    }
    return values;
}

struct Site {
    alignas(double) std::array<unsigned char, online_offset + 8> buffer{};
    uintptr_t address() { return reinterpret_cast<uintptr_t>(buffer.data()); }
    uintptr_t set() { return address() + native_owned_offset; }
    double& balance() { return *reinterpret_cast<double*>(address() + money_offset); }
    template<class T> T& at(uintptr_t offset) { return *reinterpret_cast<T*>(address() + offset); }
};

void apply_stock(uintptr_t site, uintptr_t state, uintptr_t, float, uintptr_t) {
    assert(vehicle_entry_session(site) == nullptr);
    stock_applied = strings_in(*reinterpret_cast<const NativeRange*>(state + loaded_strings_offset));
    for (const auto& value : stock_applied) saved_rows[site + native_owned_offset].insert(value);
}

bool collect_stock(uintptr_t, uintptr_t, uintptr_t state) {
    if (!stock_collect_ok) return false;
    for (const auto& key : stock_collected) {
        const NativeString row{key.data(), key.size(), {}};
        append_for_test(state + collected_strings_offset, &row);
    }
    return true;
}

void load_save(Site& site, const std::vector<std::string>& records) {
    OwnedRange rows;
    for (const auto& text : records) rows.append({text.data(), text.size(), {}});
    alignas(uintptr_t) std::array<uint8_t, loaded_strings_offset + sizeof(NativeRange)> state{};
    auto address = reinterpret_cast<uintptr_t>(state.data());
    auto& range = *reinterpret_cast<NativeRange*>(address + loaded_strings_offset);
    range = rows.range;
    apply_saved(site.address(), address, 0, 0, 0);
    assert(range.first == rows.range.first && range.end == rows.range.end && range.capacity == rows.range.capacity);
}

template<size_t index>
std::vector<std::string> save(Site& site, bool expect_success = true) {
    alignas(uintptr_t) std::array<uint8_t, collected_strings_offset + sizeof(NativeRange)> state{};
    auto address = reinterpret_cast<uintptr_t>(state.data());
    assert(collect_saved<index>(site.address(), 0, address) == expect_success);
    OwnedRange result;
    result.range = *reinterpret_cast<const NativeRange*>(address + collected_strings_offset);
    return strings_in(result.range);
}

int world_transitions;
int denial_toasts;
int exit_calls;
int passenger_seat = -1;
size_t seated = SIZE_MAX;

void native_drive(uintptr_t, size_t index) {
    seated = index;
    ++world_transitions;
}

void native_board(uintptr_t site, size_t index, int seat) {
    passenger_seat = seat;
    native_drive(site, index);
}

void native_timed(uintptr_t site) {
    const auto index = *reinterpret_cast<int32_t*>(site + entry::entry_target_offset);
    if (index >= 0) native_drive(site, static_cast<size_t>(index));
    else ++world_transitions;
}

void native_exit() {
    seated = SIZE_MAX;
    passenger_seat = -1;
    ++exit_calls;
}

void verify_vehicle_entry(const PVOwnershipApi& ownership) {
    Site world, other;
    const auto site = world.address();
    world.balance() = 10000;
    load_save(world, {});
    const auto initial_save = save<0>(world);
    const char* shared_instance_name = "Same display name";
    std::array<uintptr_t, 2> machine{0, reinterpret_cast<uintptr_t>(shared_instance_name)};
    constexpr std::array<entry::ModelId, 5> ids{{{"dozer", 5}, {"cat285xe", 8}, {"loaded_tractor", 14},
                                               {"unlisted_vehicle", 16}, {"bucket", 6}}};
    std::array<uintptr_t, ids.size()> objects{}, metadata{};
    for (size_t i = 0; i < ids.size(); ++i) {
        objects[i] = reinterpret_cast<uintptr_t>(machine.data());
        metadata[i] = reinterpret_cast<uintptr_t>(&ids[i]);
    }
    world.at<uintptr_t>(entry::world_machines_offset) = reinterpret_cast<uintptr_t>(objects.data());
    world.at<uintptr_t>(entry::world_machines_end_offset) = reinterpret_cast<uintptr_t>(objects.data() + objects.size());
    world.at<uintptr_t>(entry::world_model_data_offset) = reinterpret_cast<uintptr_t>(metadata.data());
    world.at<uintptr_t>(entry::world_model_data_end_offset) = reinterpret_cast<uintptr_t>(metadata.data() + metadata.size());

    MLApi fixture_api{};
    fixture_api.Toast = [](const char* text) { assert(std::strstr(text, "access")); ++denial_toasts; };
    entry::loader = &fixture_api;
    for (auto& original : entry::original_driver) original = reinterpret_cast<void*>(&native_drive);
    const auto native_candidate = +[](uintptr_t, size_t index) { return index < 3; };
    for (auto& original : entry::original_candidate) original = reinterpret_cast<void*>(native_candidate);
    entry::original_passenger = reinterpret_cast<void*>(&native_board);
    entry::original_timed_entry = reinterpret_cast<void*>(&native_timed);
    entry::installed = true;

    const auto* access = PVGetVehicleAccessApi(PV_VEHICLE_ACCESS_API_V1);
    assert(access && access->size == sizeof(*access) && access->version == PV_VEHICLE_ACCESS_API_V1);
    assert(!PVGetVehicleAccessApi(0) && !PVGetVehicleAccessApi(2));
    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    assert(!gameplay_session_token(site));
    observe_vehicle_entry_site(site);
    const auto session_before_reload = gameplay_session_token(site);
    assert(session_before_reload && !gameplay_session_token(other.address()));
    assert(access->get_access(other.address(), "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    std::thread off_thread([&] { assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE); });
    off_thread.join();

    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_DENIED);
    assert(access->get_access(site, "bucket") == PV_VEHICLE_ACCESS_UNKNOWN_MODEL);
    assert(access->get_access(site, nullptr) == PV_VEHICLE_ACCESS_UNKNOWN_MODEL);
    assert(access->set_access(site, "dozer", -1) == PV_VEHICLE_ACCESS_UNAVAILABLE);
    entry::enter_driver<0>(site, 0);
    entry::enter_driver<1>(site, 0);
    entry::enter_driver<2>(site, 0);
    entry::enter_driver<3>(site, 0);
    entry::enter_passenger(site, 0, 3);
    assert(!entry::cycle_candidate<0>(site, 0) && !entry::cycle_candidate<1>(site, 0) &&
           !entry::cycle_candidate<2>(site, 0));
    assert(!world_transitions && seated == SIZE_MAX && denial_toasts == 1);

    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_VEHICLE_ACCESS_ALLOWED);
    assert(ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(access->get_access(site, "loaded_tractor") == PV_VEHICLE_ACCESS_DENIED);
    assert(save<0>(world) == initial_save && world.balance() == 10000);
    assert(entry::cycle_candidate<2>(site, 1) && !entry::cycle_candidate<2>(site, 3));
    entry::enter_driver<0>(site, 2);
    entry::enter_passenger(site, 1, 2);
    assert(world_transitions == 1 && seated == 1 && passenger_seat == 2);

    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FORCE_DENY) == PV_VEHICLE_ACCESS_DENIED);
    assert(seated == 1 && passenger_seat == 2);
    native_exit();
    entry::enter_passenger(site, 1, 2);
    assert(seated == SIZE_MAX && world_transitions == 1 && exit_calls == 1);
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_VEHICLE_ACCESS_DENIED);
    assert(ownership.set_owned(site, "dozer", 1) == PV_OWNERSHIP_OWNED);
    entry::enter_driver<3>(site, 0);
    assert(seated == 0 && world_transitions == 2);
    assert(access->set_access(site, "dozer", PV_VEHICLE_ACCESS_FORCE_DENY) == PV_VEHICLE_ACCESS_DENIED);
    assert(ownership.get_owned(site, "dozer") == PV_OWNERSHIP_OWNED);
    native_exit();

    auto& remaining = world.at<int32_t>(entry::entry_ticks_offset);
    auto& target = world.at<int32_t>(entry::entry_target_offset);
    remaining = 1;
    target = 0;
    entry::advance_timed_entry(site);
    assert(!remaining && target == -1 && seated == SIZE_MAX && world_transitions == 2);
    assert(access->set_access(site, "dozer", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_VEHICLE_ACCESS_ALLOWED);
    remaining = 1;
    target = 0;
    entry::advance_timed_entry(site);
    assert(seated == 0 && world_transitions == 3);
    target = -1;
    entry::advance_timed_entry(site);
    assert(world_transitions == 4);

    entry::enter_driver<0>(site, 3);
    assert(seated == 3 && vehicle_entry_session(site)->reported_unknown_model);
    entry::enter_driver<0>(other.address(), 0);
    assert(seated == 0 && world_transitions == 6);
    world.buffer[online_offset] = 1;
    assert(!gameplay_session_token(site));
    assert(access->get_access(site, "loaded_tractor") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    entry::enter_driver<0>(site, 2);
    assert(seated == 2 && world_transitions == 7);
    world.buffer[online_offset] = 0;
    ready = false;
    assert(gameplay_session_token(site) == session_before_reload);
    entry::enter_driver<0>(site, 1);
    assert(seated == 1 && world_transitions == 8);
    enable_ownership();
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_VEHICLE_ACCESS_ALLOWED);

    load_save(world, save<0>(world));
    assert(!gameplay_session_token(site));
    assert(access->get_access(site, "cat285xe") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    observe_vehicle_entry_site(site);
    assert(gameplay_session_token(site) && gameplay_session_token(site) != session_before_reload);
    assert(access->get_access(site, "cat285xe") == PV_VEHICLE_ACCESS_DENIED);
    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_ALLOWED);
    auto* prior = std::exchange(session, nullptr);
    assert(!gameplay_session_token(site));
    entry::enter_driver<0>(site, 1);
    assert(world_transitions == 9 && access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    session = prior;
    entry::installed = false;
    std::puts("Local vehicle entry, passenger boarding, cycle filtering, and session access passed.");
}
} // namespace

EquipmentKind station_equipment_kind(std::string_view id) {
    if (id == "dozer" || id == "cat285xe" || id == "loaded_tractor") return EquipmentKind::vehicle;
    if (id == "bucket") return EquipmentKind::attachment;
    if (id == "trailer") return EquipmentKind::trailer;
    return EquipmentKind::none;
}

int main() {
    find_native = &find_for_test;
    insert_native = &insert_for_test;
    append_native = append_for_test;
    destroy_native_string = destroy_string_for_test;
    delete_native = delete_for_test;
    original_apply = reinterpret_cast<void*>(&apply_stock);
    original_collect[0] = original_collect[1] = reinterpret_cast<void*>(&collect_stock);
    enable_ownership();
    Session current;
    session = &current;

    const std::string leaked = "paid_vehicles:1:dozer";
    const std::string parcel = "land_ownership:profile1:30:2:1";
    const std::string mission = "dynamic_missions:2:9:accepted";
    const std::string payout = "dynamic_missions:2:9:payout:6500";
    Site original;
    saved_rows[original.set()] = {"dozer", "bucket", "trailer", leaked, parcel};
    original.balance() = 50000;
    assert(!owns_vehicle(original.address(), "dozer"));
    assert(buy_vehicle(original.address(), "dozer", 100000) == PurchaseResult::insufficient_funds);
    assert(original.balance() == 50000);

    assert(buy_vehicle(original.address(), "cat285xe", 25812) == PurchaseResult::bought);
    assert(original.balance() == 24188);
    assert(saved_rows[original.set()].count("cat285xe") == 1);
    assert(!saved_rows[original.set()].count("paid_vehicles:1:cat285xe"));
    assert(buy_vehicle(original.address(), "cat285xe", 25812) == PurchaseResult::owned);
    assert(original.balance() == 24188);
    assert(buy_vehicle(original.address(), "bucket", 3000) == PurchaseResult::bought);
    assert(buy_vehicle(original.address(), "trailer", 15000) == PurchaseResult::bought);
    assert(original.balance() == 6188);

    stock_collected = {"cat285xe", "bucket", "trailer", leaked, parcel, mission, payout};
    auto snapshot = save<0>(original);
    assert(snapshot == save<1>(original));
    assert((snapshot == std::vector<std::string>{"cat285xe", "bucket", "trailer", parcel, mission, payout,
        "paid_vehicles:1:bucket", "paid_vehicles:1:cat285xe", "paid_vehicles:1:trailer"}));
    assert(saved_rows[original.set()].count(leaked) && saved_rows[original.set()].count(parcel));
    stock_collect_ok = false;
    assert(save<1>(original, false).empty());
    stock_collect_ok = true;

    Site reloaded;
    reloaded.balance() = original.balance();
    load_save(reloaded, snapshot);
    assert((stock_applied == std::vector<std::string>{"cat285xe", "bucket", "trailer", parcel, mission, payout}));
    assert(owns_vehicle(reloaded.address(), "cat285xe"));
    assert(!owns_vehicle(reloaded.address(), "dozer"));
    assert(owns_vehicle(reloaded.address(), "bucket"));
    assert(owns_vehicle(reloaded.address(), "trailer"));
    assert(reloaded.balance() == 6188);

    Site another_save;
    another_save.balance() = 30000;
    load_save(another_save, {"dozer", parcel, mission, payout});
    assert(!owns_vehicle(another_save.address(), "cat285xe"));
    assert(!owns_vehicle(another_save.address(), "bucket"));
    assert(!owns_vehicle(another_save.address(), "trailer"));
    block_insert = true;
    assert(buy_vehicle(another_save.address(), "cat285xe", 25812) == PurchaseResult::unavailable);
    assert(another_save.balance() == 30000);
    block_insert = false;
    another_save.buffer[online_offset] = 1;
    assert(buy_vehicle(another_save.address(), "cat285xe", 25812) == PurchaseResult::unavailable);
    assert(another_save.balance() == 30000);

    assert(PVGetOwnershipApi(0) == nullptr && PVGetOwnershipApi(2) == nullptr);
    const auto* api = PVGetOwnershipApi(PV_OWNERSHIP_API_V1);
    assert(api && api->version == PV_OWNERSHIP_API_V1 && api->size == sizeof(*api));
    assert(api->get_owned(0, "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    assert(api->get_owned(another_save.address(), "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    assert(api->set_owned(another_save.address(), "dozer", 1) == PV_OWNERSHIP_UNAVAILABLE);
    load_save(reloaded, snapshot);
    assert(api->get_owned(reloaded.address(), "pipe") == PV_OWNERSHIP_UNKNOWN_ITEM);
    assert(api->get_owned(reloaded.address(), nullptr) == PV_OWNERSHIP_UNKNOWN_ITEM);

    const auto saved_balance = reloaded.balance();
    assert(api->get_owned(reloaded.address(), "dozer") == PV_OWNERSHIP_UNOWNED);
    assert(api->set_owned(reloaded.address(), "dozer", 1) == PV_OWNERSHIP_OWNED);
    assert(api->set_owned(reloaded.address(), "dozer", 1) == PV_OWNERSHIP_OWNED);
    assert(api->set_owned(reloaded.address(), "bucket", 0) == PV_OWNERSHIP_UNOWNED);
    assert(api->set_owned(reloaded.address(), "bucket", 0) == PV_OWNERSHIP_UNOWNED);
    assert(saved_rows[reloaded.set()].count("bucket") == 1);
    assert(reloaded.balance() == saved_balance);

    load_save(original, save<0>(reloaded));
    assert(api->get_owned(original.address(), "dozer") == PV_OWNERSHIP_OWNED);
    assert(api->get_owned(original.address(), "bucket") == PV_OWNERSHIP_UNOWNED);
    assert(api->get_owned(original.address(), "trailer") == PV_OWNERSHIP_OWNED);
    assert(api->set_owned(original.address(), "bucket", 1) == PV_OWNERSHIP_OWNED);

    static Catalog prices{{{"test", "cat285xe", "Loader", "test", "loader", 25812}},
                          {}, {{"vanilla/truck", 6200}}};
    read_station = [](StationCatalog* catalog) -> void* {
        static const StationRow rows[]{
            {"dozer", nullptr, 0, 0x100}, {"truck", nullptr, 0, 0x100},
            {"bucket", nullptr, 0, 0x101}, {"feeder", nullptr, 0, 0x100},
            {"cat285xe", nullptr, 0, 0x100}
        };
        *catalog = {rows, std::size(rows)};
        return catalog;
    };
    read_prices = [](uintptr_t site) -> const Catalog& {
        assert(site);
        return prices;
    };
    stock_count = 4;
    struct Access { int price; bool owned, affordable, stock; };
    std::map<std::string, Access> offers;
    const auto visit = [](const PVVehicleOffer* offer, void* user) {
        static_cast<std::map<std::string, Access>*>(user)->emplace(offer->item_id,
            Access{offer->price, offer->owned != 0, offer->affordable != 0, offer->stock != 0});
    };
    assert(api->visit_vehicles(original.address(), visit, &offers) == PV_VISIT_OK);
    assert(offers.size() == 4 && !offers.count("bucket"));
    assert(offers.at("dozer").owned && !offers.at("dozer").affordable && offers.at("dozer").stock);
    assert(offers.at("cat285xe").owned && !offers.at("cat285xe").stock);
    assert(offers.at("truck").price == 6200 && !offers.at("truck").affordable);
    original.balance() = 6200;
    offers.clear();
    assert(api->visit_vehicles(original.address(), visit, &offers) == PV_VISIT_OK);
    assert(!offers.at("truck").owned && offers.at("truck").affordable && original.balance() == 6200);
    original.balance() = 70000;
    offers.clear();
    assert(api->visit_vehicles(original.address(), visit, &offers) == PV_VISIT_OK);
    assert(offers.at("feeder").price == 70000 && offers.at("feeder").affordable);
    prices.tuning.values[static_cast<size_t>(PriceControl::scale)] = 1.5;
    ++prices.revision;
    prices.entries.front().price = 38718;
    offers.clear();
    assert(api->visit_vehicles(original.address(), visit, &offers) == PV_VISIT_OK);
    assert(offers.at("feeder").price == 105000 && !offers.at("feeder").affordable);
    assert(offers.at("truck").price == 6200 && offers.at("truck").affordable);
    assert(offers.at("cat285xe").price == 38718 && offers.at("cat285xe").owned);
    assert(api->visit_vehicles(another_save.address(), visit, &offers) == PV_OWNERSHIP_UNAVAILABLE);
    load_save(original, {"paid_vehicles:1:invalid/id"});
    assert(api->get_owned(original.address(), "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    save<0>(original, false);
    verify_vehicle_entry(*api);
}
