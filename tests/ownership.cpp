#include <cassert>
#include <map>
#include <set>
#include "../ownership.cpp"
#include "../ownership_api.cpp"

namespace {
using Rows = std::set<std::string>;
std::map<uintptr_t, Rows> saved_rows;
bool block_insert;

uintptr_t find_for_test(uintptr_t set, const char* text, size_t size) {
    const auto& rows = saved_rows[set];
    const auto found = rows.find(std::string(text, size));
    return found == rows.end() ? set + tree_header_offset : reinterpret_cast<uintptr_t>(&*found);
}

void insert_for_test(uintptr_t set, const NativeString* key) {
    if (!block_insert && saved_rows[set].emplace(key->data, key->size).second)
        ++*reinterpret_cast<size_t*>(set + tree_count_offset);
}

uintptr_t unlink_for_test(uintptr_t node, uintptr_t header) {
    const auto key = *reinterpret_cast<const std::string*>(node);
    assert(key.rfind(prefix, 0) == 0);
    assert(saved_rows[header - tree_header_offset].erase(key) == 1);
    return node;
}

void destroy_string_for_test(uintptr_t) {}
void delete_node_for_test(uintptr_t, size_t size) { assert(size == native_node_size); }

struct Site {
    alignas(double) std::array<unsigned char, online_offset + 8> buffer{};
    uintptr_t address() { return reinterpret_cast<uintptr_t>(buffer.data()); }
    uintptr_t set() { return address() + native_owned_offset; }
    double& balance() { return *reinterpret_cast<double*>(address() + money_offset); }
    size_t& count() { return *reinterpret_cast<size_t*>(set() + tree_count_offset); }
};
} // namespace

EquipmentKind station_equipment_kind(std::string_view id) {
    if (id == "dozer" || id == "cat285xe") return EquipmentKind::vehicle;
    if (id == "bucket") return EquipmentKind::attachment;
    if (id == "trailer") return EquipmentKind::trailer;
    return EquipmentKind::none;
}

int main() {
    find_native = &find_for_test;
    insert_native = &insert_for_test;
    unlink_native = &unlink_for_test;
    destroy_native_string = &destroy_string_for_test;
    delete_native_node = &delete_node_for_test;
    enable_ownership();

    Site original;
    saved_rows[original.set()].insert("dozer");
    saved_rows[original.set()].insert("bucket");
    saved_rows[original.set()].insert("trailer");
    original.count() = saved_rows[original.set()].size();
    original.balance() = 50000;
    assert(!owns_vehicle(original.address(), "dozer"));
    assert(buy_vehicle(original.address(), "dozer", 100000) == PurchaseResult::insufficient_funds);
    assert(original.balance() == 50000 && !owns_vehicle(original.address(), "dozer"));

    assert(buy_vehicle(original.address(), "cat285xe", 25812) == PurchaseResult::bought);
    assert(original.balance() == 24188);
    assert(saved_rows[original.set()].count("cat285xe") == 1);
    assert(owns_vehicle(original.address(), "cat285xe"));
    assert(buy_vehicle(original.address(), "cat285xe", 25812) == PurchaseResult::owned);
    assert(original.balance() == 24188);

    assert(!owns_vehicle(original.address(), "bucket"));
    assert(!owns_vehicle(original.address(), "trailer"));
    assert(buy_vehicle(original.address(), "bucket", 3000) == PurchaseResult::bought);
    assert(buy_vehicle(original.address(), "trailer", 15000) == PurchaseResult::bought);
    assert(buy_vehicle(original.address(), "trailer", 15000) == PurchaseResult::owned);
    assert(original.balance() == 6188);

    Site reloaded;
    reloaded.balance() = original.balance();
    saved_rows[reloaded.set()] = saved_rows[original.set()];
    reloaded.count() = original.count();
    assert(owns_vehicle(reloaded.address(), "cat285xe"));
    assert(!owns_vehicle(reloaded.address(), "dozer"));
    assert(owns_vehicle(reloaded.address(), "bucket"));
    assert(owns_vehicle(reloaded.address(), "trailer"));
    assert(reloaded.balance() == 6188);

    Site another_save;
    another_save.balance() = 30000;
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
    assert(api->set_owned(reloaded.address(), "pipe", 1) == PV_OWNERSHIP_UNKNOWN_ITEM);
    assert(api->get_owned(reloaded.address(), nullptr) == PV_OWNERSHIP_UNKNOWN_ITEM);

    const auto saved_balance = reloaded.balance();
    const auto saved_count = reloaded.count();
    assert(api->get_owned(reloaded.address(), "dozer") == PV_OWNERSHIP_UNOWNED);
    assert(api->set_owned(reloaded.address(), "dozer", 1) == PV_OWNERSHIP_OWNED);
    assert(api->set_owned(reloaded.address(), "dozer", 1) == PV_OWNERSHIP_OWNED);
    assert(reloaded.count() == saved_count + 1);
    assert(api->set_owned(reloaded.address(), "bucket", 0) == PV_OWNERSHIP_UNOWNED);
    assert(api->set_owned(reloaded.address(), "bucket", 0) == PV_OWNERSHIP_UNOWNED);
    assert(saved_rows[reloaded.set()].count("bucket") == 1);
    assert(reloaded.count() == saved_count && reloaded.balance() == saved_balance);

    saved_rows[original.set()] = saved_rows[reloaded.set()];
    original.count() = reloaded.count();
    assert(api->get_owned(original.address(), "dozer") == PV_OWNERSHIP_OWNED);
    assert(api->get_owned(original.address(), "bucket") == PV_OWNERSHIP_UNOWNED);
    assert(api->get_owned(original.address(), "trailer") == PV_OWNERSHIP_OWNED);
    assert(api->set_owned(original.address(), "bucket", 1) == PV_OWNERSHIP_OWNED);
    assert(api->get_owned(original.address(), "bucket") == PV_OWNERSHIP_OWNED);
}
