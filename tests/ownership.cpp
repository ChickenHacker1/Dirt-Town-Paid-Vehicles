#include <cassert>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <thread>
#include "../ownership.cpp"
#include "../ownership_api.cpp"
#include "../vehicle_entry.cpp"

namespace {
using Rows = std::set<std::string>;
std::map<uintptr_t, Rows> saved_rows;
struct TestGroupNode {
    uintptr_t tree;
    uintptr_t padding[3]{};
    NativeString row{};
    std::string value;
};
static_assert(offsetof(TestGroupNode, row) == node_string_offset);
std::map<uintptr_t, std::vector<std::unique_ptr<TestGroupNode>>> group_rows;
bool block_insert;
std::vector<std::string> stock_applied;
std::vector<std::string> stock_collected;
bool stock_collect_ok = true;

bool is_profile_record(std::string_view key) {
    return key.substr(0, profile_prefix.size()) == profile_prefix ||
           key.substr(0, group_prefix.size()) == group_prefix ||
           key.substr(0, deployment_prefix.size()) == deployment_prefix ||
           key.substr(0, sale_prefix.size()) == sale_prefix;
}

uintptr_t find_for_test(uintptr_t set, const char* text, size_t size) {
    const std::string_view key(text, size);
    if (is_profile_record(key)) {
        for (const auto& node : group_rows[set])
            if (node->value == key) return reinterpret_cast<uintptr_t>(node.get());
        return set + tree_header_offset;
    }
    const auto& rows = saved_rows[set];
    const auto found = rows.find(std::string(text, size));
    return found == rows.end() ? set + tree_header_offset : reinterpret_cast<uintptr_t>(&*found);
}

void update_test_tree(uintptr_t set) {
    const auto& nodes = group_rows[set];
    *reinterpret_cast<uintptr_t*>(set + tree_first_offset) = nodes.empty() ? 0 : reinterpret_cast<uintptr_t>(nodes.front().get());
    *reinterpret_cast<uintptr_t*>(set + tree_last_offset) = nodes.empty() ? 0 : reinterpret_cast<uintptr_t>(nodes.back().get());
}

void insert_for_test(uintptr_t set, const NativeString* key) {
    if (block_insert) return;
    const std::string_view value(key->data, key->size);
    if (!is_profile_record(value)) {
        saved_rows[set].emplace(value);
        return;
    }
    auto node = std::make_unique<TestGroupNode>();
    node->tree = set;
    node->value = value;
    node->row = {node->value.data(), node->value.size(), {}};
    auto& nodes = group_rows[set];
    const auto position = std::lower_bound(nodes.begin(), nodes.end(), value,
        [](const auto& existing, std::string_view key) { return existing->value < key; });
    assert(position == nodes.end() || (*position)->value != value);
    nodes.insert(position, std::move(node));
    ++*reinterpret_cast<size_t*>(set + tree_size_offset);
    update_test_tree(set);
}

uintptr_t test_group_neighbor(uintptr_t address, int direction) {
    const auto* node = reinterpret_cast<const TestGroupNode*>(address);
    const auto& others = group_rows[node->tree];
    const auto position = std::find_if(others.begin(), others.end(), [node](const auto& other) { return other.get() == node; });
    assert(position != others.end());
    return reinterpret_cast<uintptr_t>((position + direction)->get());
}

uintptr_t unlink_for_test(uintptr_t address, uintptr_t header) {
    const auto set = header - tree_header_offset;
    auto& nodes = group_rows[set];
    const auto found = std::find_if(nodes.begin(), nodes.end(), [address](const auto& node) {
        return reinterpret_cast<uintptr_t>(node.get()) == address;
    });
    assert(found != nodes.end());
    nodes.erase(found);
    update_test_tree(set);
    return reinterpret_cast<uintptr_t>(std::calloc(1, class_node_size));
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
    std::string filename;
    uintptr_t address() { return reinterpret_cast<uintptr_t>(buffer.data()); }
    uintptr_t set() { return address() + native_owned_offset; }
    ~Site() {
        saved_rows.erase(set());
        group_rows.erase(set());
    }
    double& balance() { return *reinterpret_cast<double*>(address() + money_offset); }
    template<class T> T& at(uintptr_t offset) { return *reinterpret_cast<T*>(address() + offset); }
    void set_map(const std::filesystem::path& path) {
        filename = path.u8string();
        at<NativeString>(pricing_site::filename_offset) = {filename.c_str(), filename.size(), {}};
    }
};

void copy_profile(Site& from, Site& to) {
    saved_rows[to.set()] = saved_rows[from.set()];
    group_rows[to.set()].clear();
    to.at<size_t>(native_owned_offset + tree_size_offset) = 0;
    update_test_tree(to.set());
    for (const auto& node : group_rows[from.set()]) insert_for_test(to.set(), &node->row);
}

constexpr uintptr_t fixture_spawned = 0x15850;
constexpr uintptr_t fixture_owners = 0x15868;
bool block_stale_removal;

struct FleetRoster {
    struct Model {
        native_machines::ModelId id;
        uint8_t rest[native_machines::placed_owned_offset - sizeof(id)]{};
        uint8_t starts_owned{};
    };
    static_assert(offsetof(Model, starts_owned) == native_machines::placed_owned_offset);
    Model cat{{"cat285xe", 8}}, dozer{{"dozer", 5}};
    std::array<uintptr_t, 4> placed{};
    std::array<uintptr_t, 4> models{reinterpret_cast<uintptr_t>(&cat), reinterpret_cast<uintptr_t>(&cat),
                                   reinterpret_cast<uintptr_t>(&cat), reinterpret_cast<uintptr_t>(&dozer)};
    uint8_t spawned[4]{1, 0, 1, 1};
    uint8_t owners[4]{0, 0, 1, 0};

    explicit FleetRoster(Site& site) {
        using namespace native_machines;
        site.at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(placed.data());
        site.at<uintptr_t>(world_machines_end_offset) = reinterpret_cast<uintptr_t>(placed.data() + placed.size());
        site.at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(models.data());
        site.at<uintptr_t>(world_model_data_end_offset) = reinterpret_cast<uintptr_t>(models.data() + models.size());
        site.at<const uint8_t*>(fixture_spawned) = spawned;
        site.at<const uint8_t*>(fixture_owners) = owners;
        site.at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    }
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

void load_save(Site& site, const std::vector<std::string>& records, bool finish_profile = true) {
    OwnedRange rows;
    for (const auto& text : records) rows.append({text.data(), text.size(), {}});
    alignas(uintptr_t) std::array<uint8_t, loaded_strings_offset + sizeof(NativeRange)> state{};
    auto address = reinterpret_cast<uintptr_t>(state.data());
    auto& range = *reinterpret_cast<NativeRange*>(address + loaded_strings_offset);
    range = rows.range;
    apply_saved(site.address(), address, 0, 0, 0);
    assert(range.first == rows.range.first && range.end == rows.range.end && range.capacity == rows.range.capacity);
    if (finish_profile) finish_ownership_profile(1);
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
bool refuse_native_driver;

void native_drive(uintptr_t site, size_t index) {
    if (refuse_native_driver) return;
    *reinterpret_cast<int32_t*>(site + entry::controlled_machine_offset) = static_cast<int32_t>(index);
    *reinterpret_cast<int32_t*>(site + entry::control_mode_offset) = 2;
    seated = index;
    ++world_transitions;
}

void native_board(uintptr_t, size_t index, int seat) {
    passenger_seat = seat;
    seated = index;
    ++world_transitions;
}

void native_timed(uintptr_t site) {
    const auto index = *reinterpret_cast<int32_t*>(site + entry::entry_target_offset);
    if (index >= 0) native_drive(site, static_cast<size_t>(index));
    else ++world_transitions;
}

void native_exit(uintptr_t site) {
    *reinterpret_cast<int32_t*>(site + entry::controlled_machine_offset) = -1;
    *reinterpret_cast<int32_t*>(site + entry::control_mode_offset) = 0;
    seated = SIZE_MAX;
    passenger_seat = -1;
    ++exit_calls;
}

void verify_default_delivery_equipment() {
    static Catalog catalog;
    catalog.entries = {
        {"tool_pack", "workshop_loader", "Loader", "test", "loader", 1, "workshop_bucket"},
        {"tool_pack", "empty_loader", "Empty loader", "test", "loader", 1, "none"},
        {"tool_pack", "ambiguous", "Loader", "test", "loader", 1, "workshop_bucket"},
        {"other_pack", "ambiguous", "Loader", "test", "loader", 1, "other_bucket"},
    };
    entry::equipment_catalog = +[](uintptr_t) -> const Catalog& { return catalog; };
    assert(entry::default_attachment(0, "large_loader") == "large_bucket");
    assert(entry::default_attachment(0, "excavator") == "excavator_bucket");
    assert(entry::default_attachment(0, "workshop_loader") == "workshop_bucket");
    assert(entry::default_attachment(0, "empty_loader").empty());
    assert(entry::default_attachment(0, "ambiguous").empty());
    assert(entry::default_attachment(0, "hauler").empty());
    assert(entry::default_attachment(0, "dozer").empty());
    entry::equipment_catalog = nullptr;
}

void verify_vehicle_entry(const PVOwnershipApi& ownership) {
    verify_default_delivery_equipment();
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
    fixture_api.MachineName = [](uintptr_t machine, char* name, int capacity) {
        const auto text = reinterpret_cast<const char*>(reinterpret_cast<const uintptr_t*>(machine)[1]);
        return strcpy_s(name, static_cast<size_t>(capacity), text) == 0 ? 1 : 0;
    };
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

    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_ALLOWED);
    assert(ownership.get_owned(site, "dozer") == PV_OWNERSHIP_UNOWNED);
    vehicle_entry_session(site)->restrict_unowned = true;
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

    const auto* placed = PVGetPlacedVehicleApi(PV_PLACED_VEHICLE_API_V1);
    assert(placed && placed->version == PV_PLACED_VEHICLE_API_V1 && placed->size == sizeof(*placed));
    assert(!PVGetPlacedVehicleApi(0) && placed->available(site) && !placed->available(other.address()));
    std::array<uintptr_t, 2> loaned{0, reinterpret_cast<uintptr_t>("mission_cat")};
    std::array<uintptr_t, 2> ordinary{0, reinterpret_cast<uintptr_t>("ordinary_cat")};
    objects[1] = reinterpret_cast<uintptr_t>(loaned.data());
    objects[2] = reinterpret_cast<uintptr_t>(ordinary.data());
    metadata[2] = metadata[1];
    world.at<int>(entry::terrain_rect_offset + 8) = 128;
    world.at<int>(entry::terrain_rect_offset + 12) = 128;
    world.at<float>(entry::terrain_cell_size_offset) = 1.f;
    assert(placed->validate(site, "cat285xe", "mission_cat", 0, 0.f, 0.f, 0.f) == PV_PLACED_VEHICLE_OK);
    assert(placed->validate(site, "cat285xe", "mission_cat", 1, -1.f, 0.f, 0.f) == PV_PLACED_VEHICLE_INVALID);
    assert(placed->spawn(site, "cat285xe", "mission_cat", 48.f, 88.f, 0.f) == PV_PLACED_VEHICLE_OK);
    assert(placed->spawn(site, "dozer", "mission_cat", 48.f, 88.f, 0.f) == PV_PLACED_VEHICLE_INVALID);
    assert(placed->set_access(site, "cat285xe", "missing_cat", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_PLACED_VEHICLE_MISSING);
    assert(placed->set_access(site, "cat285xe", "mission_cat", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_PLACED_VEHICLE_OK);
    assert(entry::cycle_candidate<2>(site, 1) && !entry::cycle_candidate<2>(site, 2));
    assert(ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(placed->set_access(site, "cat285xe", "mission_cat", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_PLACED_VEHICLE_OK);
    assert(!entry::cycle_candidate<2>(site, 1) && !entry::cycle_candidate<2>(site, 2));
    objects[1] = objects[2] = reinterpret_cast<uintptr_t>(machine.data());
    metadata[2] = reinterpret_cast<uintptr_t>(&ids[2]);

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
    native_exit(site);
    entry::enter_passenger(site, 1, 2);
    assert(seated == SIZE_MAX && world_transitions == 1 && exit_calls == 1);
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_VEHICLE_ACCESS_DENIED);
    assert(ownership.set_owned(site, "dozer", 1) == PV_OWNERSHIP_OWNED);
    entry::enter_driver<3>(site, 0);
    assert(seated == 0 && world_transitions == 2);
    assert(access->set_access(site, "dozer", PV_VEHICLE_ACCESS_FORCE_DENY) == PV_VEHICLE_ACCESS_DENIED);
    assert(ownership.get_owned(site, "dozer") == PV_OWNERSHIP_OWNED);
    native_exit(site);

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
    assert(access->get_access(site, "cat285xe") == PV_VEHICLE_ACCESS_ALLOWED);
    assert(access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_ALLOWED);
    assert(ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    objects[1] = reinterpret_cast<uintptr_t>(loaned.data());
    native_exit(site);

    assert(entry::cycle_candidate<0>(site, 1));
    entry::enter_passenger(site, 1, 2);
    assert(seated == 1 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    native_exit(site);
    refuse_native_driver = true;
    entry::enter_driver<0>(site, 1);
    refuse_native_driver = false;
    assert(seated == SIZE_MAX && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FORCE_DENY) == PV_VEHICLE_ACCESS_DENIED);
    entry::enter_driver<0>(site, 1);
    assert(seated == SIZE_MAX);
    assert(placed->set_access(site, "cat285xe", "mission_cat", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_PLACED_VEHICLE_OK);
    entry::enter_driver<0>(site, 1);
    assert(seated == 1 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    native_exit(site);
    assert(placed->set_access(site, "cat285xe", "mission_cat", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_PLACED_VEHICLE_OK);
    assert(access->set_access(site, "cat285xe", PV_VEHICLE_ACCESS_FOLLOW_OWNERSHIP) == PV_VEHICLE_ACCESS_ALLOWED);
    entry::enter_driver<0>(site, 1);
    assert(seated == 1 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_OWNED);
    assert(world.balance() == 10000);
    load_save(world, save<0>(world));
    assert(ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_OWNED);
    observe_vehicle_entry_site(site);
    native_exit(site);
    remaining = 1;
    target = 2;
    entry::advance_timed_entry(site);
    assert(seated == 2 && ownership.get_owned(site, "loaded_tractor") == PV_OWNERSHIP_OWNED);

    auto* prior = std::exchange(session, nullptr);
    assert(!gameplay_session_token(site));
    const int before = world_transitions;
    entry::enter_driver<0>(site, 1);
    assert(world_transitions == before + 1 && access->get_access(site, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    session = prior;
    entry::installed = false;
    std::puts("Local vehicle entry, passenger boarding, cycle filtering, and session access passed.");
}

void verify_vehicle_sale(const PVOwnershipApi& ownership) {
    using namespace native_machines;
    constexpr int price = 25813;
    constexpr auto owned_record = "paid_vehicles:1:cat285xe";
    Site world;
    const auto site = world.address();
    world.balance() = 100;
    load_save(world, {owned_record, "paid_vehicles:1:bucket"});
    assert(sell_equipment(site, "unknown", 3000) == EquipmentSaleResult::unavailable);
    assert(sell_equipment(site, "cat285xe", -1) == EquipmentSaleResult::unavailable);
    world.at<uint8_t>(online_offset) = 1;
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::unavailable);
    world.at<uint8_t>(online_offset) = 0;
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::station_busy);

    world.at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    const ModelId model{"cat285xe", 8}, attachment{"bucket", 6};
    const std::array<uintptr_t, 3> metadata{reinterpret_cast<uintptr_t>(&model),
        reinterpret_cast<uintptr_t>(&attachment), reinterpret_cast<uintptr_t>(&model)};
    std::array<uintptr_t, 3> objects{1, 2, 3};
    world.at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(objects.data());
    world.at<uintptr_t>(world_machines_end_offset) = reinterpret_cast<uintptr_t>(objects.data() + objects.size());
    world.at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(metadata.data());
    world.at<uintptr_t>(world_model_data_end_offset) = reinterpret_cast<uintptr_t>(metadata.data() + metadata.size());
    world.at<uint32_t>(local_player_offset) = 3;
    station_return_refusal = [](uintptr_t, uint32_t player, uint32_t slot) -> const char* {
        assert(player == 3 && (slot == 0 || slot == 2));
        return slot == 2 ? "Vehicle occupied" : nullptr;
    };
    remove_sold_vehicle = [](uintptr_t, uint32_t) { assert(false); return false; };
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::despawn_blocked);
    assert((objects == std::array<uintptr_t, 3>{1, 2, 3}));
    assert(world.balance() == 100 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_OWNED);

    station_return_refusal = [](uintptr_t, uint32_t, uint32_t) -> const char* { return nullptr; };
    remove_sold_vehicle = [](uintptr_t, uint32_t) { return true; };
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::despawn_blocked);
    assert(world.balance() == 100 && ownership.get_owned(site, "cat285xe") == PV_OWNERSHIP_OWNED);
    remove_sold_vehicle = [](uintptr_t world, uint32_t slot) {
        auto* slots = reinterpret_cast<uintptr_t*>(roster(world).first);
        assert(slot != 1 && slots[slot] != 0);
        slots[slot] = 0;
        return true;
    };
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::sold);
    assert((objects == std::array<uintptr_t, 3>{0, 2, 0}));
    assert(sell_equipment(site, "cat285xe", price) == EquipmentSaleResult::unowned);
    station_return_refusal = nullptr;
    remove_sold_vehicle = nullptr;
    assert(world.balance() == 19459.75);
    assert(ownership.get_owned(site, "bucket") == PV_OWNERSHIP_OWNED);

    const auto snapshot = save<1>(world);
    assert(std::find(snapshot.begin(), snapshot.end(), owned_record) == snapshot.end());
    Site reloaded;
    reloaded.balance() = world.balance();
    copy_profile(world, reloaded);
    load_save(reloaded, snapshot);
    assert(ownership.get_owned(reloaded.address(), "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(reloaded.balance() == 19459.75);
    reloaded.balance() += 10000;
    assert(buy_vehicle(reloaded.address(), "cat285xe", price) == PurchaseResult::bought);
    assert(ownership.get_owned(reloaded.address(), "cat285xe") == PV_OWNERSHIP_OWNED);
    std::puts("Vehicle sale proceeds, automatic despawn, blocked despawn, duplicate prevention, and ownership reload passed.");
}

void verify_depot_sales() {
    using namespace native_machines;
    auto world = std::make_unique<Site>();
    const auto site = world->address();
    SaveVehicleSettings settings;
    settings.resale_percentage = 40;
    load_save(*world, {encode_vehicle_settings(settings), "paid_vehicles:1:bucket", "paid_vehicles:1:trailer"});
    world->at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    const ModelId fitted[]{{"large_loader", 12}, {"bucket", 6}};
    const ModelId hitched[]{{"truck", 5}, {"trailer", 7}};
    const ModelId host[]{{"large_loader", 12}, {}};
    const std::array<uintptr_t, 3> metadata{reinterpret_cast<uintptr_t>(fitted),
        reinterpret_cast<uintptr_t>(hitched), reinterpret_cast<uintptr_t>(host)};
    std::array<uintptr_t, 3> objects{1, 2, 3};
    world->at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(objects.data());
    world->at<uintptr_t>(world_machines_end_offset) = reinterpret_cast<uintptr_t>(objects.data() + objects.size());
    world->at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(metadata.data());
    world->at<uintptr_t>(world_model_data_end_offset) = reinterpret_cast<uintptr_t>(metadata.data() + metadata.size());
    read_deployed_model = [](uintptr_t site, size_t slot) { return models(site).at(slot) + sizeof(ModelId); };
    remove_sold_vehicle = [](uintptr_t, uint32_t) { assert(false); return false; };

    assert(sell_equipment(site, "bucket", 3011) == EquipmentSaleResult::return_required);
    assert(sell_equipment(site, "trailer", 15025) == EquipmentSaleResult::return_required);
    assert(world->balance() == 0 && owns_vehicle(site, "bucket") && owns_vehicle(site, "trailer"));
    assert((objects == std::array<uintptr_t, 3>{1, 2, 3}));

    objects[0] = 0;
    assert(sell_equipment(site, "bucket", 3011) == EquipmentSaleResult::sold);
    assert(world->balance() == 1204.40 && !owns_vehicle(site, "bucket") && owns_vehicle(site, "trailer"));
    objects[1] = 0;
    assert(sell_equipment(site, "trailer", 15025) == EquipmentSaleResult::sold);
    assert(world->balance() == 7214.40 && objects[2] == 3);
    assert(sell_equipment(site, "trailer", 15025) == EquipmentSaleResult::unowned);
    const auto snapshot = save<0>(*world);
    load_save(*world, snapshot);
    assert(!owns_vehicle(site, "bucket") && !owns_vehicle(site, "trailer"));
    read_deployed_model = nullptr;
    remove_sold_vehicle = nullptr;
    std::puts("Attachment and trailer sales use the saved rate and require all deployed copies back at the depot.");
}

void verify_starting_fleet(const std::filesystem::path& map = {}) {
    using namespace native_machines;
    struct Placement {
        ModelId model;
        std::array<uint8_t, placed_attachment_choice_offset - sizeof(ModelId)> before_choice{};
        ModelId choice{};
        std::array<uint8_t, placed_attachment_model_offset - placed_attachment_choice_offset - sizeof(ModelId)> before_attachment{};
        ModelId attachment{};
        std::array<uint8_t, placed_owned_offset - placed_attachment_model_offset - sizeof(ModelId)> settings{};
        uint8_t owned;

        Placement(ModelId model_id, uint8_t starts_owned, ModelId fitted = {})
            : model(model_id), attachment(fitted), owned(starts_owned) {}
    };
    static_assert(offsetof(Placement, choice) == placed_attachment_choice_offset);
    static_assert(offsetof(Placement, attachment) == placed_attachment_model_offset);
    static_assert(offsetof(Placement, owned) == placed_owned_offset);
    const std::array<Placement, 5> placements{{
        {{"cat285xe", 8}, 1, {"rock_bucket", 11}}, {{"cat285xe", 8}, 1}, {{"dozer", 5}, 0},
        {{"bucket", 6}, 1}, {{"loaded_tractor", 14}, 1}
    }};
    // The final slot is no longer placed, even though it has metadata.
    std::array<uintptr_t, placements.size()> machines{1, 2, 3, 4, 0}, metadata{};
    for (size_t i = 0; i < placements.size(); ++i) metadata[i] = reinterpret_cast<uintptr_t>(&placements[i]);

    Site world;
    world.set_map(map);
    world.balance() = 100;
    const auto site = world.address();
    world.at<uintptr_t>(world_machines_offset) = reinterpret_cast<uintptr_t>(machines.data());
    world.at<uintptr_t>(world_machines_end_offset) = reinterpret_cast<uintptr_t>(machines.data() + machines.size());
    world.at<uintptr_t>(world_model_data_offset) = reinterpret_cast<uintptr_t>(metadata.data());
    world.at<uintptr_t>(world_model_data_end_offset) = reinterpret_cast<uintptr_t>(metadata.data() + metadata.size());
    original_site_load = reinterpret_cast<void*>(+[](uintptr_t active, uintptr_t fixture, uintptr_t resume, uintptr_t) {
        auto& world = *reinterpret_cast<Site*>(fixture);
        assert(active == world.address());
        if (resume) load_save(world, *reinterpret_cast<const std::vector<std::string>*>(resume));
    });

    *session = {};
    load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), 0, 0);
    finish_ownership_profile(1);
    assert(owns_vehicle(site, "cat285xe") && world.balance() == 100);
    assert(owns_vehicle(site, "rock_bucket") && !owns_vehicle(site, "planing_bucket"));
    assert(!owns_vehicle(site, "dozer") && !owns_vehicle(site, "bucket") && !owns_vehicle(site, "loaded_tractor"));
    const auto snapshot = save<0>(world);
    const auto starter_prefix = map.empty() ? prefix : map_prefix;
    assert(std::count_if(snapshot.begin(), snapshot.end(), [starter_prefix](const std::string& record) {
        return record.compare(0, starter_prefix.size(), starter_prefix) == 0;
    }) == (map.empty() ? 0 : 2));
    if (map.empty()) {
        assert(profile_ownership(site, "cat285xe") == ProfileOwnership::owned);
        assert(profile_ownership(site, "rock_bucket") == ProfileOwnership::owned);
    }
    load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&snapshot), 0);
    assert(owns_vehicle(site, "cat285xe"));

    world.at<uint64_t>(dispatch_targets_offset) = UINT64_MAX;
    machines[0] = machines[1] = 0;
    assert(sell_equipment(site, "cat285xe", 1000) == EquipmentSaleResult::sold && world.balance() == 850);
    const auto sold_save = save<1>(world);
    // The base map still marks this vehicle Owned when the next save is loaded.
    machines[0] = 1;
    load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&sold_save), 0);
    assert(!owns_vehicle(site, "cat285xe") && owns_vehicle(site, "rock_bucket") && world.balance() == 850);
    if (map.empty()) {
        *session = {};
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), 0, 0);
        finish_ownership_profile(1);
        assert(!owns_vehicle(site, "cat285xe"));

        *session = {};
        session->fresh_settings = true;
        session->save_settings = SaveVehicleSettings{true, false};
        session->starting_equipment = {{"cat285xe", false}, {"dozer", true}, {"large_loader", true},
                                       {"bucket", true}, {"trailer", true}, {"bandvagn", true}};
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&snapshot), 0);
        assert(owns_vehicle(site, "dozer") && owns_vehicle(site, "large_loader"));
        assert(!owns_vehicle(site, "cat285xe") && !owns_vehicle(site, "rock_bucket"));
        assert(owns_vehicle(site, "bucket") && owns_vehicle(site, "trailer") && !owns_vehicle(site, "bandvagn"));
        assert(world.balance() == 850);
        const auto chosen = save<0>(world);
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&chosen), 0);
        assert(owns_vehicle(site, "dozer") && owns_vehicle(site, "large_loader"));
        assert(owns_vehicle(site, "bucket") && owns_vehicle(site, "trailer"));
        assert(sell_equipment(site, "large_loader", 1000) == EquipmentSaleResult::sold);
        const auto previous_reader = read_deployed_model;
        read_deployed_model = +[](uintptr_t site, size_t slot) { return models(site).at(slot); };
        assert(sell_equipment(site, "trailer", 1000) == EquipmentSaleResult::sold);
        read_deployed_model = previous_reader;
        const auto after_sale = save<1>(world);
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&after_sale), 0);
        assert(!owns_vehicle(site, "large_loader") && owns_vehicle(site, "dozer") && !owns_vehicle(site, "trailer"));

        *session = {};
        session->fresh_settings = true;
        session->save_settings = SaveVehicleSettings{true, false};
        session->starting_equipment = {{"rock_bucket", false}};
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&snapshot), 0);
        assert(owns_vehicle(site, "cat285xe") && !owns_vehicle(site, "rock_bucket"));

        *session = {};
        session->fresh_settings = true;
        session->save_settings = SaveVehicleSettings{false, true};
        session->starting_equipment = {{"cat285xe", false}, {"dozer", true}, {"trailer", true}};
        load_site_with_starting_fleet(site, reinterpret_cast<uintptr_t>(&world), reinterpret_cast<uintptr_t>(&snapshot), 0);
        assert(profile_ownership(site, "dozer") == ProfileOwnership::owned);
        assert(profile_ownership(site, "rock_bucket") == ProfileOwnership::owned);
        assert(profile_ownership(site, "trailer") == ProfileOwnership::owned);
        assert(profile_ownership(site, "large_loader") == ProfileOwnership::missing);
        std::puts("Selected starters grant once and honor the new save's isolated or shared fleet.");
    }
    std::puts(map.empty() ? "Editor-owned starter vehicle grant and save/sale lifecycle passed."
                          : "Editor-owned starter vehicles use the map-only fleet.");
}

void verify_save_vehicle_settings() {
    Site site;
    const auto world = site.address();
    site.balance() = 0;
    SaveVehicleSettings settings{true, false};
    settings.tuning.values[static_cast<size_t>(PriceControl::scale)] = 0;
    settings.tuning.values[static_cast<size_t>(PriceControl::engine_power)] = 0;
    const auto legacy_record = encode_vehicle_settings(settings);
    const auto legacy = decode_vehicle_settings(legacy_record);
    assert(legacy && !legacy->resale_percentage);
    settings.resale_percentage = 33;
    const auto record = encode_vehicle_settings(settings);
    assert(decode_vehicle_settings(record)->resale_percentage == 33);
    assert(!decode_vehicle_settings(record + ":1"));
    auto invalid_resale = record;
    const auto resale_at = vehicle_settings_prefix.size() + std::string_view("2:1:0:").size();
    invalid_resale.replace(resale_at, 2, "101");
    assert(!decode_vehicle_settings(invalid_resale));
    assert(!decode_vehicle_settings(record.substr(0, record.rfind(':'))));
    assert(!decode_vehicle_settings(std::string(vehicle_settings_prefix) + "2:1:0:1"));

    session->fresh_settings = true;
    session->save_settings = settings;
    load_save(site, {encode_vehicle_settings({}), "paid_vehicles:2:73617665:dozer"});
    assert(saved_price_tuning(world)->values == settings.tuning.values && !owns_vehicle(world, "dozer"));
    session->fresh_settings = false;

    load_save(site, {record});
    assert(std::find(stock_applied.begin(), stock_applied.end(), record) == stock_applied.end());
    assert(saved_price_tuning(world) && saved_price_tuning(world)->values == settings.tuning.values);
    observe_vehicle_entry_site(world);
    assert(vehicle_resale_percentage(world) == 33);
    assert(vehicle_entry_session(world)->restrict_unowned);
    const int free_price = automatic_price(500, *saved_price_tuning(world));
    assert(free_price == 0 && buy_vehicle(world, "dozer", free_price) == PurchaseResult::bought);
    assert(site.balance() == 0);
    const auto snapshot = save<0>(site);
    assert(snapshot == save<1>(site));
    assert(std::count(snapshot.begin(), snapshot.end(), record) == 1);

    // A second save for the same map uses its own terrain fleet.
    load_save(site, {record});
    assert(!owns_vehicle(world, "dozer"));
    load_save(site, snapshot);
    assert(owns_vehicle(world, "dozer"));
    assert(saved_price_tuning(world)->values == settings.tuning.values);
    assert(vehicle_resale_percentage(world) == 33);
    site.at<uint64_t>(native_machines::dispatch_targets_offset) = UINT64_MAX;
    assert(sell_equipment(world, "dozer", 25813) == EquipmentSaleResult::sold);
    assert(site.balance() == 8518.29);

    load_save(site, {legacy_record});
    assert(ownership_active(world) && vehicle_resale_percentage(world) == default_resale_percentage);
    load_save(site, {});
    assert(!saved_price_tuning(world) && !owns_vehicle(world, "dozer"));
    observe_vehicle_entry_site(world);
    assert(!vehicle_entry_session(world)->restrict_unowned);
    load_save(site, {record, record});
    assert(!ownership_active(world) && !saved_price_tuning(world));
    save<0>(site, false);
    std::puts("New save fleet, access and pricing choices persist without leaking into other saves or the native profile.");
}

void verify_map_ownership(const PVOwnershipApi& ownership) {
    namespace fs = std::filesystem;
    wchar_t executable[MAX_PATH]{};
    const auto length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    assert(length && length < MAX_PATH);
    const auto profile_root = fs::path(executable).parent_path() / (L"ownership-maps-" + std::to_wstring(GetCurrentProcessId()));
    const auto sites = profile_root / L"Dirt Town/123/sites";
    assert(SetEnvironmentVariableW(L"APPDATA", profile_root.c_str()));
    const auto make_map = [&](const wchar_t* name, bool map_only) {
        const auto map = sites / name / fs::path(name).replace_extension(L".toml");
        fs::create_directories(map.parent_path());
        std::ofstream(map) << "name = 'Ownership fixture'\n";
        MapPricing pricing;
        pricing.map_only_ownership = map_only;
        save_map_pricing(map_pricing_path(map), pricing);
        return map;
    };
    const auto valley = make_map(L"Valley", true);
    const auto quarry = make_map(L"Quarry", true);
    const auto ridge = make_map(L"Ridge", true);
    const auto ordinary = make_map(L"Ordinary", false);
    const auto other_ordinary = make_map(L"Another ordinary map", false);
    MapPricing restricted;
    restricted.map_only_ownership = true;
    restricted.restrict_unowned_vehicle_access = true;
    restricted.resale_percentage = 40;
    save_map_pricing(map_pricing_path(valley), restricted);

    Site site;
    const auto active = site.address();
    site.balance() = 30000;
    site.set_map(valley);
    load_save(site, {"dozer", "paid_vehicles:1:dozer"});
    observe_vehicle_entry_site(active);
    assert(vehicle_entry_session(active)->restrict_unowned);
    assert(vehicle_resale_percentage(active) == 40);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_UNOWNED);
    assert(buy_vehicle(active, "cat285xe", 25000) == PurchaseResult::bought);
    assert(site.balance() == 5000);
    const auto valley_save = save<0>(site);
    load_save(site, valley_save);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_OWNED);
    assert(std::none_of(stock_applied.begin(), stock_applied.end(), paid_record));

    site.set_map(quarry);
    load_save(site, valley_save);
    observe_vehicle_entry_site(active);
    assert(!vehicle_entry_session(active)->restrict_unowned);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_UNOWNED);
    assert(ownership.set_owned(active, "loaded_tractor", 1) == PV_OWNERSHIP_OWNED);
    const auto quarry_save = save<1>(site);

    site.set_map(ordinary);
    load_save(site, quarry_save);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_OWNED);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    assert(ownership.get_owned(active, "loaded_tractor") == PV_OWNERSHIP_UNOWNED);
    assert(buy_vehicle(active, "large_loader", 1000) == PurchaseResult::bought);
    auto other_world = std::make_unique<Site>();
    other_world->set_map(other_ordinary);
    copy_profile(site, *other_world);
    load_save(*other_world, {});
    const auto other = other_world->address();
    assert(owns_vehicle(other, "large_loader") && owns_vehicle(other, "dozer"));
    assert(!owns_vehicle(other, "cat285xe") && !owns_vehicle(other, "loaded_tractor"));
    assert(buy_vehicle(other, "large_loader", 1000) == PurchaseResult::owned);
    other_world->at<uint64_t>(native_machines::dispatch_targets_offset) = UINT64_MAX;
    assert(sell_equipment(other, "large_loader", 1000) == EquipmentSaleResult::sold);
    copy_profile(*other_world, site);
    auto older_ordinary_save = quarry_save;
    older_ordinary_save.push_back("paid_vehicles:1:large_loader");
    load_save(site, older_ordinary_save);
    assert(!owns_vehicle(active, "large_loader") && owns_vehicle(active, "dozer"));
    std::puts("Ordinary sites share purchases and sales without importing map-only or retired equipment.");

    site.set_map(valley);
    save_map_pricing(map_pricing_path(valley), {});
    load_save(site, quarry_save);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_OWNED);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_UNOWNED);
    const auto disabled_save = save<0>(site);
    MapPricing isolated;
    isolated.map_only_ownership = true;
    save_map_pricing(map_pricing_path(valley), isolated);
    load_save(site, disabled_save);
    assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_OWNED);
    assert(ownership.get_owned(active, "loaded_tractor") == PV_OWNERSHIP_UNOWNED);
    assert(ownership.get_owned(active, "dozer") == PV_OWNERSHIP_UNOWNED);
    std::puts("Map-only ownership, save transfer, legacy ownership, and toggle reload passed.");
    verify_starting_fleet(valley);

    isolated.ownership_group = "0123456789abcdef0123456789abcdef";
    save_map_pricing(map_pricing_path(valley), isolated);
    save_map_pricing(map_pricing_path(quarry), isolated);
    save_map_pricing(map_pricing_path(ridge), isolated);
    if constexpr (!framework::release_features::linked_maps) {
        const std::string old_run = "paid_vehicles:run1:" + isolated.ownership_group +
                                    ":11111111111111111111111111111111:1";
        const std::string old_deployment = "paid_vehicles:deployed1:" + isolated.ownership_group + ":cat285xe:2";
        auto old_save = valley_save;
        old_save.insert(old_save.end(), {old_run, old_deployment});
        load_save(site, old_save);
        assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_OWNED);
        assert(session->group.empty() && !session->run);
        assert(std::none_of(stock_applied.begin(), stock_applied.end(), paid_record));
        const auto updated = save<0>(site);
        assert(std::count(updated.begin(), updated.end(), old_run) == 1);
        assert(std::count(updated.begin(), updated.end(), old_deployment) == 1);
        site.set_map(quarry);
        load_save(site, updated);
        assert(ownership.get_owned(active, "cat285xe") == PV_OWNERSHIP_UNOWNED);
        assert(session->group.empty() && !session->run);
        std::puts("Legacy linked metadata survives saving and each map uses its own terrain fleet.");
        return;
    }
    next_node = +[](uintptr_t node) { return test_group_neighbor(node, 1); };
    previous_node = +[](uintptr_t node) { return test_group_neighbor(node, -1); };
    unlink_node = &unlink_for_test;
    is_saved_spawn = [](uintptr_t site, size_t slot) {
        return (*reinterpret_cast<const uint8_t* const*>(site + fixture_spawned))[slot] != 0;
    };
    vehicle_player = [](uintptr_t site, size_t slot) -> int32_t {
        return (*reinterpret_cast<const uint8_t* const*>(site + fixture_owners))[slot];
    };
    original_finish_profile = reinterpret_cast<void*>(+[](uintptr_t path) { return path; });

    Site linked_a, linked_b, reloaded;
    linked_a.set_map(valley);
    linked_a.balance() = 10000;
    load_save(linked_a, valley_save, false);
    assert(!ownership_active(linked_a.address()));
    finish_ownership_profile(1);
    assert(owns_vehicle(linked_a.address(), "cat285xe"));
    assert(!owns_vehicle(linked_a.address(), "dozer")); // The legacy ordinary fleet stays separate.
    assert(buy_vehicle(linked_a.address(), "dozer", 4000) == PurchaseResult::bought);
    assert(linked_a.balance() == 6000);
    FleetRoster roster_a(linked_a);
    roster_a.placed = {1, 0, 0, 0};
    track_linked_vehicles(linked_a.address());
    assert(session->deployments.at("cat285xe").map == *session->scope);
    auto saved_a = save<0>(linked_a);
    assert(std::any_of(saved_a.begin(), saved_a.end(), [](std::string_view row) {
        return row.substr(0, snapshot_prefix.size()) == snapshot_prefix;
    }));

    // The native profile carries both class records and credits between independent terrain saves.
    const auto carry_profile = [](Site& from, Site& to) {
        copy_profile(from, to);
        to.balance() = from.balance();
        finish_ownership_profile(1);
    };
    linked_b.set_map(quarry);
    load_save(linked_b, {});
    carry_profile(linked_a, linked_b);
    assert(owns_vehicle(linked_b.address(), "cat285xe") && owns_vehicle(linked_b.address(), "dozer"));
    assert(linked_b.balance() == 6000);
    assert(buy_vehicle(linked_b.address(), "dozer", 4000) == PurchaseResult::owned);
    FleetRoster roster_b(linked_b);
    track_linked_vehicles(linked_b.address());
    assert(session->deployments.at("cat285xe").map != *session->scope);
    roster_b.placed[0] = 2;
    linked_b.at<uint64_t>(native_machines::dispatch_targets_offset) = 0;
    track_linked_vehicles(linked_b.address());
    assert(session->deployments.at("cat285xe").map != *session->scope);
    linked_b.at<uint64_t>(native_machines::dispatch_targets_offset) = UINT64_MAX;
    track_linked_vehicles(linked_b.address());
    assert(session->deployments.at("cat285xe").map == *session->scope);
    assert(session->deployments.at("cat285xe").revision == 2);
    const auto saved_b = save<0>(linked_b);

    reloaded.set_map(valley);
    FleetRoster old_roster(reloaded);
    old_roster.placed = {3, 4, 5, 0};
    load_save(reloaded, saved_a);
    carry_profile(linked_b, reloaded);
    block_stale_removal = true;
    track_linked_vehicles(reloaded.address());
    assert(stale_linked_vehicle(reloaded.address(), 0) && old_roster.placed[0] == 3);
    block_stale_removal = false;
    session->next_cleanup_attempt = 0;
    track_linked_vehicles(reloaded.address());
    assert((old_roster.placed == std::array<uintptr_t, 4>{0, 4, 5, 0}));
    const auto depot_balance = linked_b.balance();
    load_save(linked_b, saved_b);
    finish_ownership_profile(1);
    track_linked_vehicles(linked_b.address());
    assert(roster_b.placed[0] == 2 && !stale_linked_vehicle(linked_b.address(), 0));
    station_return_refusal = [](uintptr_t, uint32_t, uint32_t) -> const char* { return nullptr; };
    remove_sold_vehicle = [](uintptr_t site, uint32_t slot) {
        reinterpret_cast<uintptr_t*>(native_machines::roster(site).first)[slot] = 0;
        return true;
    };
    assert(sell_equipment(linked_b.address(), "cat285xe", 4000) == EquipmentSaleResult::sold);
    assert(!roster_b.placed[0] && linked_b.balance() == depot_balance + 3000);
    assert(sell_equipment(linked_b.address(), "cat285xe", 4000) == EquipmentSaleResult::unowned);

    const auto stale = profile_record("cat285xe", true);
    stock_collected.push_back(stale);
    const auto saved_on_b = save<0>(linked_b);
    assert(std::find(saved_on_b.begin(), saved_on_b.end(), stale) == saved_on_b.end());
    stock_collected.pop_back();
    auto old_terrain = saved_a;
    old_terrain.push_back(stale);
    old_roster.placed[0] = 3;
    load_save(reloaded, old_terrain);
    assert(std::none_of(stock_applied.begin(), stock_applied.end(), paid_record));
    carry_profile(linked_b, reloaded);
    assert(!owns_vehicle(reloaded.address(), "cat285xe"));
    assert(owns_vehicle(reloaded.address(), "dozer") && reloaded.balance() == 9000);
    track_linked_vehicles(reloaded.address());
    assert((old_roster.placed == std::array<uintptr_t, 4>{0, 4, 5, 0}));

    Site old_ridge;
    old_ridge.set_map(ridge);
    FleetRoster ridge_roster(old_ridge);
    ridge_roster.placed = {6, 7, 8, 9};
    load_save(old_ridge, {});
    carry_profile(reloaded, old_ridge);
    assert(buy_vehicle(old_ridge.address(), "cat285xe", 4000) == PurchaseResult::bought);
    track_linked_vehicles(old_ridge.address());
    assert((ridge_roster.placed == std::array<uintptr_t, 4>{0, 7, 8, 9}));
    assert(owns_vehicle(old_ridge.address(), "cat285xe") && old_ridge.balance() == 5000);

    Site outsider;
    outsider.set_map(ordinary);
    load_save(outsider, {});
    carry_profile(reloaded, outsider);
    assert(!owns_vehicle(outsider.address(), "dozer"));
    std::puts("Linked deployments transfer between maps and sold vehicles are removed from old saves after repurchase.");

    // Start on an empty member without loading the map that defines the starters.
    isolated.ownership_group = "9a23456789abcdef0123456789abcdef";
    save_map_pricing(map_pricing_path(valley), isolated);
    save_map_pricing(map_pricing_path(quarry), isolated);
    std::ofstream(quarry) << R"(recipe = [
      { tool = "spawn", machine = "large_loader", own = "owned" },
      { tool = "spawn", machine = "large_loader_2", own = "owned", attachment = "loader_rock_bucket" },
      { tool = "spawn", machine = "large_loader_3", own = "owned", attachment = "loader_planing_bucket" },
      { tool = "spawn", machine = "large_loader_3", own = "owned", attachment = "none" },
      { tool = "spawn", machine = "large_loader_4", own = "owned", attachment = "loader_planing_bucket" },
      { tool = "spawn_delete", machine = "large_loader_4" },
      { tool = "spawn", machine = "excavator", own = "unowned", attachment = "planing" },
    ])";
    Site empty;
    empty.set_map(valley);
    empty.balance() = 900;
    load_save(empty, {});
    finish_ownership_profile(1);
    assert(owns_vehicle(empty.address(), "large_loader"));
    assert(owns_vehicle(empty.address(), "large_bucket") && owns_vehicle(empty.address(), "loader_rock_bucket"));
    assert(!owns_vehicle(empty.address(), "loader_planing_bucket") && !owns_vehicle(empty.address(), "planing_bucket"));
    assert(empty.balance() == 900);

    auto legacy = std::make_unique<Site>();
    legacy->set_map(valley);
    load_save(*legacy, {});
    const auto old_loader = std::string(group_prefix) + isolated.ownership_group + ":large_loader:1";
    const NativeString old_record{old_loader.data(), old_loader.size(), {}};
    insert_for_test(legacy->set(), &old_record);
    finish_ownership_profile(1);
    assert(owns_vehicle(legacy->address(), "large_bucket") && owns_vehicle(legacy->address(), "loader_rock_bucket"));

    load_save(empty, {});
    finish_ownership_profile(1);
    assert(set_vehicle_owned(empty.address(), "loader_rock_bucket", false));
    const auto empty_snapshot = save<0>(empty);
    load_save(empty, empty_snapshot);
    finish_ownership_profile(1);
    assert(owns_vehicle(empty.address(), "large_bucket") && !owns_vehicle(empty.address(), "loader_rock_bucket"));
    std::puts("Linked starter grants include the configured attachment and honor explicit revocations.");

    std::ofstream(valley) << R"(recipe = [{ tool = "spawn", machine = "dozer", own = "owned" }])";
    std::ofstream(quarry) << R"(recipe = [
      { tool = "spawn", machine = "dozer", own = "owned" },
      { tool = "spawn", machine = "cat285xe", own = "owned" },
    ])";
    auto starter_site_a = std::make_unique<Site>();
    auto starter_site_b = std::make_unique<Site>();
    auto& starter_a = *starter_site_a;
    auto& starter_b = *starter_site_b;
    starter_a.set_map(valley);
    starter_b.set_map(quarry);
    FleetRoster starter_roster_a(starter_a), starter_roster_b(starter_b);
    auto starter_dozer_b = starter_roster_b.dozer;
    starter_dozer_b.starts_owned = starter_roster_a.dozer.starts_owned = starter_roster_b.cat.starts_owned = 1;
    starter_roster_b.models[1] = reinterpret_cast<uintptr_t>(&starter_roster_b.dozer);
    starter_roster_b.models[3] = reinterpret_cast<uintptr_t>(&starter_dozer_b);
    starter_roster_a.placed[3] = 1;
    starter_roster_b.placed = {0, 2, 3, 4};
    starter_roster_a.spawned[3] = starter_roster_b.spawned[2] = starter_roster_b.spawned[3] = 0;

    load_save(starter_b, {});
    finish_ownership_profile(1);
    track_linked_vehicles(starter_b.address());
    assert(owns_vehicle(starter_b.address(), "dozer") && owns_vehicle(starter_b.address(), "cat285xe"));
    assert((starter_roster_b.placed == std::array<uintptr_t, 4>{0, 2, 3, 4}));
    const auto pre_sale = save<0>(starter_b);

    load_save(starter_a, {});
    carry_profile(starter_b, starter_a);
    assert(sell_equipment(starter_a.address(), "dozer", 4000) == EquipmentSaleResult::sold);
    assert(!starter_roster_a.placed[3] && starter_a.balance() == 3000);
    assert(sell_equipment(starter_a.address(), "dozer", 4000) == EquipmentSaleResult::unowned);
    const auto sale = std::string(sale_prefix) + isolated.ownership_group + ":dozer";
    assert(class_node(starter_a.set(), sale.data(), sale.size()));
    stock_collected.push_back(sale);
    const auto after_sale = save<0>(starter_a);
    assert(std::find(after_sale.begin(), after_sale.end(), sale) == after_sale.end());
    stock_collected.pop_back();

    // A repurchase and a new dispatch replace the deployment while the other map is unloaded.
    track_linked_vehicles(starter_a.address());
    assert(buy_vehicle(starter_a.address(), "dozer", 2000) == PurchaseResult::bought);
    starter_roster_a.models[0] = reinterpret_cast<uintptr_t>(&starter_roster_a.dozer);
    starter_roster_a.placed[0] = 5;
    track_linked_vehicles(starter_a.address());
    assert(session->deployments.at("dozer").map == *session->scope);
    assert(starter_roster_a.placed[0] == 5);

    load_save(starter_b, pre_sale);
    carry_profile(starter_a, starter_b);
    assert(owns_vehicle(starter_b.address(), "dozer"));
    block_stale_removal = true;
    track_linked_vehicles(starter_b.address());
    assert(stale_linked_vehicle(starter_b.address(), 3) && starter_roster_b.placed[3] == 4);
    block_stale_removal = false;
    session->next_cleanup_attempt = 0;
    track_linked_vehicles(starter_b.address());
    assert((starter_roster_b.placed == std::array<uintptr_t, 4>{0, 2, 3, 0}));
    assert(starter_b.balance() == 1000);
    std::puts("A linked sale clears duplicate starter placements after reload, including after repurchase and dispatch.");

    if constexpr (framework::release_features::linked_maps) {
        const auto run_one = linked_runs::create(valley, isolated.ownership_group);
        const auto run_two = linked_runs::create(quarry, isolated.ownership_group);
        assert(run_one.number == 1 && run_two.number == 2 && run_one.id != run_two.id);
        const auto runs = linked_runs::list(quarry, isolated.ownership_group);
        assert(runs.size() == 2 && runs.front().id == run_one.id);
        linked_runs::select_pending(quarry, runs.front());
        const auto opened = linked_runs::take_pending(quarry, isolated.ownership_group);
        assert(opened && opened->id == run_one.id);
        assert(!linked_runs::take_pending(quarry, isolated.ownership_group));

        load_save(starter_a, {linked_runs::encode(run_one)});
        carry_profile(starter_b, starter_a);
        assert(sell_equipment(starter_a.address(), "dozer", 4000) == EquipmentSaleResult::sold);
        const auto run_one_save = save<0>(starter_a);
        assert(std::count(run_one_save.begin(), run_one_save.end(), linked_runs::encode(run_one)) == 1);
        assert(std::none_of(stock_applied.begin(), stock_applied.end(), paid_record));
        load_save(starter_b, {linked_runs::encode(run_two)});
        carry_profile(starter_a, starter_b);
        assert(owns_vehicle(starter_b.address(), "dozer"));
        load_save(starter_b, run_one_save);
        finish_ownership_profile(1);
        assert(!owns_vehicle(starter_b.address(), "dozer"));

        const auto synthetic_save = profile_root / L"run-marker.save";
        const auto marker = linked_runs::encode(run_one);
        std::ofstream output(synthetic_save, std::ios::binary);
        output << "DIGSAVEG" << std::string(32, '\0') << static_cast<char>(marker.size()) << marker;
        output.close();
        const auto read_run = linked_runs::saved_run(synthetic_save);
        assert(read_run && read_run->id == run_one.id && read_run->number == run_one.number);
        std::puts("Linked run IDs persist across saves and keep ownership and sales separate between runs.");
    }
}
} // namespace

EquipmentKind station_equipment_kind(std::string_view id) {
    if (id == "dozer" || id == "cat285xe" || id == "loaded_tractor" ||
        id == "large_loader" || id == "excavator" || id == "bandvagn") return EquipmentKind::vehicle;
    if (id == "bucket" || id == "large_bucket" || id == "rock_bucket" || id == "planing_bucket" ||
        id == "loader_rock_bucket" || id == "loader_planing_bucket") return EquipmentKind::attachment;
    if (id == "trailer") return EquipmentKind::trailer;
    return EquipmentKind::none;
}

bool station_equipment_dispatchable(std::string_view id) {
    return id != "bandvagn" && id != "unreleased_attachment" && id != "unreleased_trailer";
}

bool remove_stale_linked_vehicle(uintptr_t site, uint32_t slot) {
    if (block_stale_removal) return false;
    reinterpret_cast<uintptr_t*>(native_machines::roster(site).first)[slot] = 0;
    return true;
}

int main() {
    find_native = &find_for_test;
    insert_native = &insert_for_test;
    append_native = append_for_test;
    destroy_native_string = destroy_string_for_test;
    delete_native = delete_for_test;
    next_node = +[](uintptr_t node) { return test_group_neighbor(node, 1); };
    previous_node = +[](uintptr_t node) { return test_group_neighbor(node, -1); };
    unlink_node = &unlink_for_test;
    original_finish_profile = reinterpret_cast<void*>(+[](uintptr_t path) { return path; });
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
    finish_ownership_profile(1);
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

    stock_collected = {"cat285xe", "bucket", "trailer", leaked, parcel, mission, payout, profile_record("cat285xe", true)};
    auto snapshot = save<0>(original);
    assert(snapshot == save<1>(original));
    assert((snapshot == std::vector<std::string>{"cat285xe", "bucket", "trailer", parcel, mission, payout}));
    assert(saved_rows[original.set()].count(leaked) && saved_rows[original.set()].count(parcel));
    stock_collect_ok = false;
    assert(save<1>(original, false).empty());
    stock_collect_ok = true;

    Site reloaded;
    reloaded.balance() = original.balance();
    copy_profile(original, reloaded);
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

    copy_profile(reloaded, original);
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
            {"cat285xe", nullptr, 0, 0x100}, {"bandvagn", nullptr, 0, 0x100}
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
    assert(offers.size() == 4 && !offers.count("bucket") && !offers.count("bandvagn"));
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
    for (const auto* id : {"bandvagn", "unreleased_attachment", "unreleased_trailer"}) {
        assert(buy_vehicle(original.address(), id, 34000) == PurchaseResult::unavailable);
        assert(original.balance() == 70000 && !owns_vehicle(original.address(), id));
    }
    assert(api->visit_vehicles(another_save.address(), visit, &offers) == PV_OWNERSHIP_UNAVAILABLE);
    load_save(original, {"paid_vehicles:1:invalid/id"});
    assert(api->get_owned(original.address(), "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    save<0>(original, false);
    auto previous_purchase = std::make_unique<Site>();
    load_save(*previous_purchase, {"paid_vehicles:1:bandvagn"});
    previous_purchase->at<uint64_t>(native_machines::dispatch_targets_offset) = UINT64_MAX;
    assert(sell_equipment(previous_purchase->address(), "bandvagn", 34000) == EquipmentSaleResult::sold);
    assert(previous_purchase->balance() == 25500 && !owns_vehicle(previous_purchase->address(), "bandvagn"));
    verify_vehicle_entry(*api);
    verify_vehicle_sale(*api);
    verify_depot_sales();
    verify_starting_fleet();
    verify_save_vehicle_settings();
    verify_map_ownership(*api);
}
