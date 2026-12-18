#include <modloader.h>
#include "../catalog.hpp"
#include "../package/paid_vehicles/paid_vehicles_api.h"
#include "../framework/cash_control_api.h"
#include "../framework/gui/new_save_api.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;
const uint8_t* game;
struct Hook { uint32_t target; void* newest; };
std::map<uint32_t, Hook> chain;
std::map<std::string, size_t> registrations;
std::map<std::string, size_t> subscriptions;
std::string_view setting_disabled;
int tuning_creation_warnings;

void log(const char* mod, const char* format, ...) {
    char message[4096]{};
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof message, format, args);
    va_end(args);
    if (std::string_view(message).find("[pricing] Unable to create mod_configs/paid_vehicles/tuning.toml") !=
        std::string_view::npos) ++tuning_creation_warnings;
    std::printf("%s: %s\n", mod, message);
}

int hook(const char* mod, uint32_t site, uint32_t target, void* replacement, void** original) {
    assert(replacement && original);
    int32_t displacement;
    std::memcpy(&displacement, game + site + 1, sizeof displacement);
    if (game[site] != 0xe8 || int64_t{site} + 5 + displacement != target) {
        std::fprintf(stderr, "%s: rejected %x -> %x\n", mod, site, target);
        return 0;
    }
    ++registrations[mod];
    auto [position, inserted] = chain.emplace(site, Hook{target, const_cast<uint8_t*>(game + target)});
    assert(inserted || position->second.target == target);
    *original = position->second.newest;
    position->second.newest = replacement;
    return 1;
}

int subscribe(const char* mod, int event, void* callback) {
    assert(event == ML_FRAME && callback);
    ++subscriptions[mod];
    return 1;
}

int setting(const char*, const char* key, char* result, int size) {
    assert(std::string_view(key) != "debug vehicle cleanup" && std::string_view(key) != "debug despawn placed vehicles");
    if (setting_disabled == key) {
        assert(size >= 4);
        strcpy_s(result, size, "off");
        return 1;
    }
    return 0;
}

HMODULE load(const std::filesystem::path& file) {
    auto module = LoadLibraryW(std::filesystem::absolute(file).c_str());
    assert(module);
    return module;
}

void write_fixture(const fs::path& path, std::string_view content) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << content;
    file.close();
    assert(file);
}

std::string read_fixture(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    return {std::istreambuf_iterator<char>(file), {}};
}

void check_export(HMODULE module) {
    const auto get_api = reinterpret_cast<PVGetOwnershipApiFn>(GetProcAddress(module, "PVGetOwnershipApi"));
    assert(get_api && !get_api(0) && !get_api(PV_OWNERSHIP_API_V1 + 1));
    const auto* paid = get_api(PV_OWNERSHIP_API_V1);
    assert(paid && paid->version == PV_OWNERSHIP_API_V1 && paid->size == sizeof(PVOwnershipApi));
    assert(paid->get_owned(0, "dozer") == PV_OWNERSHIP_UNAVAILABLE);
    assert(paid->set_owned(0, "dozer", 1) == PV_OWNERSHIP_UNAVAILABLE);
    assert(paid->visit_vehicles(0, [](const PVVehicleOffer*, void*) { assert(false); }, nullptr) ==
           PV_OWNERSHIP_UNAVAILABLE);
    const auto get_access = reinterpret_cast<PVGetVehicleAccessApiFn>(GetProcAddress(module, "PVGetVehicleAccessApi"));
    assert(get_access && !get_access(0) && !get_access(PV_VEHICLE_ACCESS_API_V1 + 1));
    const auto* access = get_access(PV_VEHICLE_ACCESS_API_V1);
    assert(access && access->version == PV_VEHICLE_ACCESS_API_V1 && access->size == sizeof(*access));
    assert(access->get_access(0, "dozer") == PV_VEHICLE_ACCESS_UNAVAILABLE);
    assert(access->set_access(0, "dozer", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_VEHICLE_ACCESS_UNAVAILABLE);
    const auto get_placed = reinterpret_cast<PVGetPlacedVehicleApiFn>(GetProcAddress(module, "PVGetPlacedVehicleApi"));
    assert(get_placed && !get_placed(0) && !get_placed(PV_PLACED_VEHICLE_API_V1 + 1));
    const auto* placed = get_placed(PV_PLACED_VEHICLE_API_V1);
    assert(placed && placed->size == sizeof(*placed) && !placed->available(0));
    assert(placed->validate(0, "dozer", "mission_dozer", 1, 48.f, 88.f, 90.f) == PV_PLACED_VEHICLE_UNAVAILABLE);
    assert(placed->spawn(0, "dozer", "mission_dozer", 48.f, 88.f, 90.f) == PV_PLACED_VEHICLE_UNAVAILABLE);
    assert(placed->set_access(0, "dozer", "mission_dozer", PV_VEHICLE_ACCESS_FORCE_ALLOW) == PV_PLACED_VEHICLE_UNAVAILABLE);
}

void check_cash_export(HMODULE module) {
    const auto get = reinterpret_cast<CCGetCashApiFn>(GetProcAddress(module, "CCGetCashApi"));
    assert(get && !get(2));
    const auto* cash = get(CC_CASH_API_V1);
    double* balance = nullptr;
    assert(cash && cash->size == sizeof(CCCashApi) && cash->version == CC_CASH_API_V1);
    assert(cash->balance_slot(0, &balance) == CC_CASH_UNMANAGED && !balance);
}

const DTNewSaveProvider& checked_provider(HMODULE module, std::string_view expected_id) {
    const auto registration = reinterpret_cast<DTRegisterNewSaveSettingsFn>(
        GetProcAddress(module, "DTRegisterNewSaveSettings"));
    static const DTNewSaveProvider* registered;
    static int32_t priority;
    if (registration) {
        const DTNewSaveRuntime runtime{DT_NEW_SAVE_RUNTIME_V1, sizeof(DTNewSaveRuntime),
            +[](const DTNewSaveProvider* provider, int32_t position) -> int32_t {
                registered = provider;
                priority = position;
                return 1;
            }, nullptr};
        registered = nullptr;
        registration(&runtime);
        assert(registered && registered->module_id == expected_id && !registered->can_host);
        assert(priority == (expected_id == "cash_control" ? 100 : 200));
        return *registered;
    }
    const auto legacy = reinterpret_cast<DTGetNewSaveProviderFn>(GetProcAddress(module, "DTGetNewSaveProvider"));
    assert(expected_id == "cash_control" && legacy);
    const auto* provider = legacy(DT_NEW_SAVE_V1);
    assert(provider && provider->module_id == expected_id);
    return *provider;
}

void check_vehicle_settings(HMODULE module, const fs::path& map) {
    const auto& provider = checked_provider(module, "paid_vehicles");
    const DTNewSaveWidgets widgets{
        sizeof(DTNewSaveWidgets),
        +[](const char*) { assert(false); },
        +[](const char* label, int32_t* value) -> int32_t {
            if (std::string_view(label) == "Isolate this save's fleet") assert(*value == 1);
            else if (std::string_view(label) == "Allow entry to vehicles that start on the map") assert(*value == 0);
            return 0;
        },
        +[](const char* label, char* value, size_t, uint32_t flags) -> int32_t {
            const std::string_view name(label);
            if (name == "Overall price multiplier") assert(std::string_view(value) == "1.75");
            else assert(name == "Resale percentage" && std::string_view(value) == "42");
            assert(flags == DT_NEW_SAVE_TEXT_NUMBER);
            return 0;
        }, nullptr, +[](const char* text) { assert(text && *text); }
    };
    auto* draft = provider.begin(map.c_str());
    assert(draft && provider.draw(draft, &widgets));
    provider.destroy(draft);
}

void reset() {
    chain.clear();
    registrations.clear();
    subscriptions.clear();
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    assert(argc == 3 || argc == 4 || argc == 5 || argc == 6);
    const auto exe = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(exe != INVALID_HANDLE_VALUE);
    const auto mapping = CreateFileMappingW(exe, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    assert(mapping);
    game = static_cast<const uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    assert(game);

    wchar_t host[MAX_PATH]{};
    const auto size = GetModuleFileNameW(nullptr, host, MAX_PATH);
    assert(size && size < MAX_PATH);
    const auto folder = fs::path(host).parent_path();
    assert(folder.filename().wstring().rfind(L"paid-vehicles-shipping-", 0) == 0);
    const auto config = folder / L"mod_configs";
    const auto tuning = config / L"paid_vehicles/tuning.toml";
    assert(!fs::exists(config));
    fs::create_directories(folder / L"mods/logs");
    const auto loader = load(folder / L"version.dll");
    using Bind = void (*)(const MLApi*);
    const auto bind = reinterpret_cast<Bind>(GetProcAddress(loader, "DTBindFixtureApi"));
    assert(bind);
    MLApi api{};
    api.version = ML_API_VERSION;
    api.loader_version = "4.0.1";
    api.game = const_cast<uint8_t*>(game);
    api.game_id = "25c710534b58";
    api.engine = 1;
    api.Log = &log;
    api.HookCall = &hook;
    api.Subscribe = &subscribe;
    api.Setting = &setting;
    bind(&api);

    std::vector<std::string> warnings;
    const PriceTuning defaults;
    write_fixture(config, "directory blocked by fixture file");
    auto paid = load(argv[2]);
    check_export(paid);
    assert(registrations["paid_vehicles"] == 32 && tuning_creation_warnings == 1);
    assert(resolve_price_tuning(read_global_pricing(tuning, warnings)).values == defaults.values);
    assert(read_fixture(config) == "directory blocked by fixture file");
    assert(FreeLibrary(paid));
    assert(fs::remove(config));

    reset();
    warnings.clear();
    paid = load(argv[2]);
    check_export(paid);
    assert(registrations["paid_vehicles"] == 32 && subscriptions["paid_vehicles"] == 1);
    assert(chain.at(0x9091DF).target == 0xF5D1B0);
    assert(chain.at(0x9095B1).target == 0xB0FCE0);
    for (const uint32_t deferred : {0x1296867, 0x128552A, 0x1285E1D,
                                    0x1297E3F, 0x1281D03, 0x12824D0}) assert(!chain.count(deferred));
    for (const uint32_t call : {0x8EB689, 0x1297E57, 0x129687F, 0x1296295}) assert(!chain.count(call));
    const auto map = folder / L"custom.toml";
    write_fixture(map, "name = 'New Save fixture'\n");
    write_fixture(map_pricing_path(map),
                  "version = 1\nmap_only_ownership = true\nrestrict_unowned_vehicle_access = true\n"
                  "resale_percentage = 42\n[tuning]\nscale = 1.75\n");
    check_vehicle_settings(paid, map);
    for (const uint32_t entry : {0x11FC757, 0x11FC77B, 0x907445, 0x9075CE, 0x9075DB, 0x9071F0, 0x9074B0,
                                 0x907587, 0x1161A9C}) assert(chain.count(entry));
    assert(chain.at(0x1160206).target == 0xCEC800 && !chain.count(0x12F490C));
    assert(!chain.count(0x906A15) && !chain.count(0x109C03F) && !chain.count(0xF5401D) && !chain.count(0xF5410E));
    const auto generated = read_fixture(tuning);
    assert(generated.find("\nmode = \"map first, global fallback\"\n") != std::string::npos);
    const auto settings = read_global_pricing(tuning, warnings);
    assert(warnings.empty() && settings.mode == PricingMode::map_first_global);
    for (size_t i = 0; i < price_fields.size(); ++i) {
        assert(settings.fields[i] == defaults.values[i]);
        assert(generated.find(std::string(price_fields[i].key) + " = 1.0\n") != std::string::npos);
    }
    assert(tuning_creation_warnings == 1);
    assert(FreeLibrary(paid));

    reset();
    api.engine = 0;
    paid = load(argv[2]);
    assert(registrations["paid_vehicles"] == 33 && subscriptions.empty() && chain.count(0x9121F6));
    assert(FreeLibrary(paid));

    reset();
    api.engine = 1;
    setting_disabled = "vehicles shop";
    paid = load(argv[2]);
    assert(registrations["paid_vehicles"] == 18 && !chain.count(0x91C1C5) && !chain.count(0x1160206));
    assert(FreeLibrary(paid));
    setting_disabled = {};

    reset();
    setting_disabled = "vehicle ownership";
    paid = load(argv[2]);
    assert(registrations["paid_vehicles"] == 28 && !chain.count(0x1160206));
    assert(FreeLibrary(paid));
    setting_disabled = {};

    for (const std::string_view existing : {"", "# legacy with custom comments\r\n[tuning]\r\nscale = 2\r\n",
                                            "# malformed on purpose\n[tuning\n"}) {
        write_fixture(tuning, existing);
        reset();
        paid = load(argv[2]);
        assert(read_fixture(tuning) == existing && tuning_creation_warnings == 1);
        assert(FreeLibrary(paid));
    }
    warnings.clear();
    assert(resolve_price_tuning(read_global_pricing(tuning, warnings)).values == defaults.values);
    assert(!warnings.empty());
    assert(fs::remove(tuning));

    reset();
    api.game_id = "3c3449b46d64";
    paid = load(argv[2]);
    assert(chain.empty() && subscriptions.empty() && !fs::exists(tuning));
    assert(FreeLibrary(paid));

    if (argc == 4 || argc == 5) {
        reset();
        api.game_id = "25c710534b58";
        const auto standalone = load(argv[3]);
        check_cash_export(standalone);
        const size_t cash_hooks = GetProcAddress(standalone, "DTRegisterNewSaveSettings") ? 12 : 17;
        assert(registrations["cash_control"] == cash_hooks && !registrations.count("paid_vehicles") && !chain.count(0x1297E3F));
        checked_provider(standalone, "cash_control");
        assert(chain.count(0xACA8CF) && chain.count(0xAAE0B2) && chain.count(0x98C739));
        assert(FreeLibrary(standalone));

        for (const bool cash_first : {false, true}) {
            reset();
            const auto first = load(cash_first ? argv[3] : argv[2]);
            const auto second = load(cash_first ? argv[2] : argv[3]);
            check_cash_export(cash_first ? first : second);
            const auto vehicles = cash_first ? second : first;
            check_export(vehicles);
            assert(GetProcAddress(vehicles, "PVGetCashGroup"));
            assert(registrations["cash_control"] == cash_hooks && registrations["paid_vehicles"] == 32);
            check_vehicle_settings(vehicles, map);
            checked_provider(cash_first ? first : second, "cash_control");
            assert(chain.count(0x909591) && chain.count(0x846CA5));
            assert(chain.at(0x930614).target == 0x909040 && chain.at(0x9091DF).target == 0xF5D1B0);
            assert(FreeLibrary(second));
            assert(FreeLibrary(first));
        }
        std::puts("Cash Control registered standalone and alongside Paid Vehicles in both load orders.");
        if (argc == 5) {
            std::array<int, 3> order{2, 3, 4};
            do {
                reset();
                std::array<HMODULE, 5> loaded{};
                for (const int index : order) loaded[index] = load(argv[index]);
                assert(registrations["dirt_town_shared_gui"] == 5);
                assert(registrations["cash_control"] == cash_hooks && registrations["paid_vehicles"] == 32);
                const auto get = reinterpret_cast<DTGetNewSaveRuntimeFn>(
                    GetProcAddress(loaded[4], "DTGetNewSaveRuntime"));
                assert(get && !get(0) && get(DT_NEW_SAVE_RUNTIME_V1) && !get(DT_NEW_SAVE_RUNTIME_V1)->launch_draft("paid_vehicles"));
                const auto bridge = reinterpret_cast<DTGetNewSaveProviderFn>(
                    GetProcAddress(loaded[4], "DTGetNewSaveProvider"));
                assert(bridge && bridge(DT_NEW_SAVE_V1)->can_host());
                assert(std::string_view(bridge(DT_NEW_SAVE_V1)->module_id) < "cash_control");
                check_vehicle_settings(loaded[2], map);
                checked_provider(loaded[3], "cash_control");
                for (auto index = order.rbegin(); index != order.rend(); ++index) assert(FreeLibrary(loaded[*index]));
            } while (std::next_permutation(order.begin(), order.end()));
            std::puts("The shared runtime and both providers loaded in all six orders.");
        }
    }

    if (argc == 6) {
        reset();
        api.game_id = "25c710534b58";
        const auto missions = load(argv[3]);
        const auto parcels = load(argv[4]);
        const auto gravel = load(argv[5]);
        assert(registrations["land_ownership"] == 17);
        assert(chain.count(0x1090E08) && chain.count(0x1068664));
        assert(registrations["dynamic_missions"] == 20);
        assert(registrations["gravel_inbound"] > 10);
        for (const uint32_t shared : {0x930614, 0xF71224, 0x1090DCA, 0x10914A3, 0x91C1C5, 0x9095B1})
            assert(chain.count(shared) && chain.at(shared).newest != game + chain.at(shared).target);
        paid = load(argv[2]);
        assert(registrations["paid_vehicles"] == 32 && subscriptions["paid_vehicles"] == 1);
        check_export(paid);
        assert(FreeLibrary(paid));
        assert(FreeLibrary(gravel));
        assert(FreeLibrary(parcels));
        assert(FreeLibrary(missions));
        reset();
        paid = load(argv[2]);
        const auto parcels_after = load(argv[4]);
        const auto missions_after = load(argv[3]);
        const auto gravel_after = load(argv[5]);
        assert(registrations["paid_vehicles"] == 32 && registrations["dynamic_missions"] == 20 &&
               registrations["land_ownership"] == 17);
        assert(chain.count(0xAAE08E) && chain.count(0xAAE0B2) && chain.count(0x98E929));
        assert(registrations["gravel_inbound"] > 10 && chain.count(0x91C1C5) && !chain.count(0x12F490C));
        assert(FreeLibrary(gravel_after));
        assert(FreeLibrary(missions_after));
        assert(FreeLibrary(parcels_after));
        assert(FreeLibrary(paid));
        std::puts("Paid Vehicles, Gravel Inbound, and the editor mods registered in both load orders.");
    }

    FreeLibrary(loader);
    UnmapViewOfFile(game);
    CloseHandle(mapping);
    CloseHandle(exe);
    std::puts("Startup tuning creation, existing file preservation, and unwritable-path fallback passed.");
    std::puts("Shipping Paid Vehicles DLL passed standalone hooks, shop-disabled save hooks, HUD fallback, and API export.");
}
