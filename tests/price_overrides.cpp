#include <windows.h>
#include <algorithm>
#include <cassert>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include "../shop_catalog.hpp"

namespace fs = std::filesystem;

namespace {
struct TestFolder {
    fs::path path = fs::temp_directory_path() / ("paid-vehicles-prices-" + std::to_string(GetCurrentProcessId()));

    TestFolder() {
        if (!fs::create_directory(path)) throw std::runtime_error("Price test folder already exists");
    }
    ~TestFolder() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

void write(const fs::path& path, std::string_view content) {
    std::ofstream file(path, std::ios::binary);
    file << content;
    assert(file);
}

void expect_price(const Catalog& catalog, std::string_view id, int price, std::string_view basis) {
    const auto quote = std::find_if(catalog.entries.begin(), catalog.entries.end(),
        [id](const Quote& entry) { return entry.mod == "tool_pack" && entry.item == id; });
    assert(quote != catalog.entries.end());
    assert(quote->price == price && quote->basis == basis);
}

int quote_price(const Catalog& catalog, std::string_view id) {
    const auto quote = std::find_if(catalog.entries.begin(), catalog.entries.end(),
        [id](const Quote& entry) { return entry.item == id; });
    assert(quote != catalog.entries.end());
    return quote->price;
}

void verify_tuning(const fs::path& directory) {
    const auto root = directory / "tuning-fixtures";
    const auto pack = root / "tuning_pack";
    fs::create_directories(pack);
    const auto defaults = directory / "tuning_defaults.toml";
    const auto personal = directory / "tuning_prices.toml";
    const auto persisted = directory / "Map.price-sidecar.toml";
    const auto global_file = directory / "tuning.toml";
    write(defaults, "[prices]\nhauler = 10000\nloader = 10000\nexcavator = 10000\ndozer = 10000\n"
                    "vehicle = 10000\nbucket = 10000\nattachment = 10000\ntrailer = 15000\n"
                    "[vanilla]\ntruck = 37000\n[overrides.tuning_pack]\nfixed_vehicle = 1555\n");
    write(personal, "[vanilla]\ntruck = 37001\n"
                    "[overrides.tuning_pack]\npersonal_vehicle = 2543\n");
    std::string manifest = "format = 2\nid = 'tuning_pack'\n# paid-vehicles: author_vehicle = 8350\n";
    const auto add = [&](const char* id, std::string_view item) {
        manifest += "\n[[item]]\nid = '" + std::string(id) + "'\nfile = '" + id + ".toml'\n";
        write(pack / (std::string(id) + ".toml"), item);
    };
    add("cargo", "[[seat]]\n[[container]]\nbody = 'bed'\n[[body]]\nname = 'bed'\n"
                 "[[body.shape]]\n[body.shape.hopper]\nfloor_half_width = 1.0\nrail_half_width = 1.0\n"
                 "floor_y = 0.0\nrail_y = 1.0\nfront_z = 0.0\nlip_z = 15.84092\n");
    add("fitted", "[bracket]\n[[seat]]\n[bucket]\nhalf_width = 5.4396\ndepth = 1.457\nwall_height = 0.88\n");
    add("digging", "[[seat]]\n[[body]]\nname = 'boom'\n[[body]]\nname = 'stick'\n"
                   "[bucket]\nhalf_width = 2.794\ndepth = 1.695\nwall_height = 1.3161\n");
    add("forces", "[[seat]]\n[track_pair]\n[[body]]\nname = 'blade'\nmass = 38340\n"
                  "[body.cut.face]\nwidth = 8.16\nheight = 1.263\n[[engine]]\npower = 300000\n"
                  "[[hydrostatic_drive]]\nrimpull = 780000\n[hydrostatic_drive.range]\nshare = 'speed.value'\n"
                  "[[control]]\nkind = 'select'\nname = 'speed'\npositions = [1, 2, 3]\n");
    add("engine", "[[seat]]\n[[engine]]\npower = 600000\n");
    add("road", "[[seat]]\n[[road_drive]]\nengine_torque = 2600\ngear_ratios = [1, 2, 3]\nreverse_ratios = [-1, -2]\n");
    add("forward", "[[seat]]\n[[wheel_drive]]\ngear_ratios = [1, 2, 3, 4, 5, 6]\n");
    add("reverse", "[[seat]]\n[[wheel_drive]]\ngear_ratios = [1, 2, 3, 4]\nreverse_ratios = [-1, -2, -3]\n");
    add("hydro", "[[seat]]\n[[hydrostatic_drive]]\n[hydrostatic_drive.range]\nshare = 'speed.value'\n"
                 "[[control]]\nkind = 'select'\nname = 'speed'\npositions = [1, 2, 3, 4, 5]\n");
    add("bucket", "[hooks]\n[bucket]\nload_half_width = 6.0444\nlip_z = 1.3633\nback_z = -0.1389\nwall_height = 0.88\n");
    add("width", "[hooks]\n[[body]]\n[[body.shape]]\nbox = [3.8, 0.5, 1.0]\n");
    add("mass", "[hooks]\n[[body]]\nmass = 2200\n");
    add("reference", "[[seat]]\n[[engine]]\npower = 150000\n[[wheel_drive]]\ngear_ratios = [1, 2, 3, 4]\n");
    add("missing", "[[seat]]\n[bracket]\n");
    add("detachable", "[[seat]]\n[bracket]\nstart = 'bucket'\n");
    add("fixed_vehicle", "[[seat]]\n");
    add("personal_vehicle", "[[seat]]\n");
    add("author_vehicle", "[[seat]]\n");
    write(pack / "mod.toml", manifest);

    const EquipmentPricing definitions({root}, defaults, personal);
    const auto priced = [&](const PriceTuning& tuning) { return definitions.quote(tuning); };
    const auto baseline = priced({});
    assert(baseline.warnings.empty());
    assert(quote_price(baseline, "digging") == 19142);
    const auto detachable = std::find_if(baseline.entries.begin(), baseline.entries.end(),
        [](const Quote& quote) { return quote.item == "detachable"; });
    assert(detachable != baseline.entries.end() && detachable->default_attachment == "bucket");
    const struct Variation {
        PriceControl field;
        const char* item;
        int original, neutral;
    } variations[]{
        {PriceControl::cargo_space, "cargo", 15000, 10000},
        {PriceControl::fitted_bucket, "fitted", 28284, 10000},
        {PriceControl::blade_area, "forces", 17500, 14500},
        {PriceControl::machine_mass, "forces", 17500, 15000},
        {PriceControl::engine_power, "forces", 17500, 16500},
        {PriceControl::engine_power, "engine", 11200, 10000},
        {PriceControl::road_torque, "road", 11200, 10000},
        {PriceControl::track_push, "forces", 17500, 16500},
        {PriceControl::forward_gears, "forward", 10400, 10000},
        {PriceControl::reverse_gears, "reverse", 10200, 10000},
        {PriceControl::hydrostatic_ranges, "hydro", 10300, 10000},
        {PriceControl::bucket_size, "bucket", 24627, 10000},
        {PriceControl::tool_width, "width", 18000, 10000},
        {PriceControl::tool_mass, "mass", 17500, 10000},
    };
    for (const auto& example : variations) {
        assert(quote_price(baseline, example.item) == example.original);
        PriceTuning tuning;
        auto& value = tuning.values[static_cast<size_t>(example.field)];
        value = 0;
        const auto neutralized = priced(tuning);
        assert(quote_price(neutralized, example.item) == example.neutral);
        if (example.field == PriceControl::fitted_bucket) assert(quote_price(neutralized, "digging") == 10000);
        assert(quote_price(neutralized, "reference") == 10000 && quote_price(neutralized, "missing") == 10000);
        value = 2;
        assert(quote_price(priced(tuning), example.item) > example.original);
    }

    PriceTuning tuning;
    tuning.values[static_cast<size_t>(PriceControl::scale)] = 1.5;
    auto scaled = priced(tuning);
    assert(quote_price(scaled, "fitted") == 42426);
    assert(quote_price(scaled, "reference") == 15000 && quote_price(scaled, "missing") == 15000);
    assert(quote_price(scaled, "fixed_vehicle") == 1555 && quote_price(scaled, "personal_vehicle") == 2543 &&
           quote_price(scaled, "author_vehicle") == 8350);
    const StationRow rows[]{
        {"medium_loader", nullptr, 0, 0x100},
        {"truck", nullptr, 0, 0x100},
        {"bucket", nullptr, 0, 0x101},
        {"trailer", nullptr, 0, 0x102},
        {"native_other", nullptr, 0, 0x100},
        {"unmeasured_mod", nullptr, 0, 0x102},
        {"fitted", nullptr, 0, 0x100},
        {"personal_vehicle", nullptr, 0, 0x100},
        {"pipe", nullptr, 0, 0x103},
    };
    std::map<std::string, int> prices;
    for (const auto& offer : shop_offers({rows, std::size(rows)}, 5, scaled))
        prices.emplace(offer.id, offer.price);
    assert(prices.at("medium_loader") == 78000 && prices.at("truck") == 37001);
    assert(prices.at("bucket") == 4500 && prices.at("trailer") == 22500 && prices.at("native_other") == 15000);
    assert(prices.at("unmeasured_mod") == 22500 && prices.at("fitted") == 42426);
    assert(prices.at("personal_vehicle") == 2543 && !prices.count("pipe"));

    EquipmentPriceRules rules;
    rules.exact = {{"personal_vehicle", 900}, {"unmeasured_mod", 3200}};
    const auto career_offers = [&] {
        std::map<std::string, int> values;
        for (const auto& offer : shop_offers({rows, std::size(rows)}, 5, definitions.quote(tuning, rules)))
            values.emplace(offer.id, offer.price);
        return values;
    };
    auto career = career_offers();
    assert(career.at("personal_vehicle") == 900 && career.at("truck") == 37001);
    assert(career.at("unmeasured_mod") == 3200);
    rules.honor_external = false;
    career = career_offers();
    assert(career.at("personal_vehicle") == 900 && career.at("truck") == 42000);
    rules.exact.erase("personal_vehicle");
    assert(career_offers().at("personal_vehicle") == 15000);
    const auto generated = definitions.quote(tuning, rules);
    assert(quote_price(generated, "fixed_vehicle") == 15000 && quote_price(generated, "author_vehicle") == 15000);
    tuning.values[static_cast<size_t>(PriceControl::scale)] = 0;
    rules.honor_external = true;
    const auto free_offers = career_offers();
    assert(free_offers.at("medium_loader") == 0 && free_offers.at("fitted") == 0 &&
           free_offers.at("native_other") == 0);
    assert(free_offers.at("truck") == 37001 && free_offers.at("personal_vehicle") == 2543 &&
           free_offers.at("unmeasured_mod") == 3200);

    std::vector<std::string> warnings;
    const auto weight = [](PriceControl control) { return static_cast<size_t>(control); };
    assert(resolve_price_tuning(read_global_pricing(global_file, warnings)).values == PriceTuning{}.values);
    auto map = read_map_pricing(persisted, warnings);
    assert(map.editable && warnings.empty() && map.fields == PriceOverrides{} && !map.map_only_ownership);
    assert(map.equipment.honor_external && map.equipment.exact.empty());
    write(global_file, "[tuning]\nscale = 1.5\nengine_power = 2\ncargo_space = 2\n");
    const auto old_global = read_global_pricing(global_file, warnings);
    assert(old_global.mode == PricingMode::map_first_global && warnings.empty());
    map.fields[weight(PriceControl::scale)] = 2;
    map.fields[weight(PriceControl::cargo_space)] = 0;
    map.equipment = rules;
    save_map_pricing(persisted, map);
    auto saved = read_map_pricing(persisted, warnings);
    assert(saved == map && saved.editable && !saved.fields[weight(PriceControl::engine_power)]);
    auto combined = resolve_price_tuning(old_global, saved.fields);
    assert(combined.value(PriceControl::scale) == 2 && combined.value(PriceControl::cargo_space) == 0);
    assert(combined.value(PriceControl::engine_power) == 2);
    assert(quote_price(priced(combined), "engine") == 24800);
    assert(quote_price(priced(combined), "cargo") == 20000);

    auto global_only = old_global;
    global_only.mode = *parse_pricing_mode("global only");
    const auto global_result = resolve_price_tuning(global_only, saved.fields);
    assert(global_result.value(PriceControl::scale) == 1.5 && global_result.value(PriceControl::cargo_space) == 2);
    auto map_defaults = old_global;
    map_defaults.mode = *parse_pricing_mode("map first, built-in defaults fallback");
    assert(resolve_price_tuning(map_defaults, saved.fields).value(PriceControl::engine_power) == 1);
    assert(resolve_price_tuning(map_defaults, {}).values == PriceTuning{}.values);
    assert(resolve_price_tuning({}, saved.fields).value(PriceControl::engine_power) == 1);

    map.fields[weight(PriceControl::scale)] = -1;
    try {
        save_map_pricing(persisted, map);
        assert(false);
    } catch (const std::runtime_error&) {}
    assert(read_map_pricing(persisted, warnings).fields == saved.fields);
    map.fields[weight(PriceControl::scale)] = 0.123456789;
    save_map_pricing(persisted, map);
    assert(read_map_pricing(persisted, warnings).fields == map.fields && warnings.empty());

    write(persisted, "version = 1\nmode = 'global only'\n[tuning]\nscale = nan\nengine_power = 2\n"
                     "forward_gears = true\nreverse_gears = -1\ntrack_push = 0\n");
    write(global_file, "mode = 'global only'\n[tuning]\nscale = 1.5\nforward_gears = 2\n"
                       "hydrostatic_ranges = 'bad'\nunknown = 5\n");
    auto global = read_global_pricing(global_file, warnings);
    auto partial = read_map_pricing(persisted, warnings);
    assert(global.mode == PricingMode::global_only && partial.editable && warnings.size() == 5);
    assert(resolve_price_tuning(global, partial.fields).value(PriceControl::engine_power) == 1);
    global.mode = PricingMode::map_first_global;
    combined = resolve_price_tuning(global, partial.fields);
    assert(combined.value(PriceControl::track_push) == 0 && combined.value(PriceControl::engine_power) == 2);
    assert(combined.value(PriceControl::scale) == 1.5 && combined.value(PriceControl::forward_gears) == 2 &&
           combined.value(PriceControl::hydrostatic_ranges) == 1);
    warnings.clear();
    write(persisted, "version = 1\n[equipment_prices]\ntruck = 9000\nloader = 0\n'broken/id' = 100\n");
    const auto prices_from_file = read_map_pricing(persisted, warnings);
    assert(prices_from_file.editable && prices_from_file.equipment.price("truck") == 9000);
    assert(prices_from_file.equipment.exact.size() == 1 && warnings.size() == 2);
    write(persisted, "version = 2\n[tuning]\nscale = 4\n");
    assert(!read_map_pricing(persisted, warnings).editable);
    write(global_file, "mode = 'unrecognized'\n[tuning]\nscale = 1.5\n");
    assert(read_global_pricing(global_file, warnings).mode == PricingMode::map_first_global);
    assert(scale_price(3, .5) == 2 && scale_price(1, .01) == 1);
    const auto max = (std::numeric_limits<int>::max)();
    assert(scale_price(max, 10) == max && scale_price(45, 0) == 1);
}
} // namespace

int main() {
    TestFolder fixture;
    const auto local = fixture.path / "mods";
    const auto pack = local / "tool_pack";
    const auto workshop = fixture.path / "workshop";
    const auto copy = workshop / "10001";
    const auto defaults = fixture.path / "default_prices.toml";
    const auto personal = fixture.path / "prices.toml";
    const auto sidecar = pack / "paid-vehicles.toml";
    fs::create_directories(pack);
    fs::create_directories(copy);

    const std::string manifest =
        "\xef\xbb\xbf# paid-vehicles: sample_bucket = 9000\r\n"
        "# paid-vehicles: sample_loader = 65000\r\n"
        "format = 2\r\n"
        "id = 'tool_pack'\r\n"
        "[[item]]\r\nid = 'sample_bucket'\r\nfile = 'bucket.toml'\r\n"
        "[[item]]\r\nid = 'sample_loader'\r\nfile = 'loader.toml'\r\n"
        "[[item]]\r\nid = 'extra_tool'\r\nfile = 'tool.toml'\r\n";
    for (const auto& folder : {pack, copy}) {
        write(folder / "mod.toml", manifest);
        write(folder / "bucket.toml", "[hooks]\n[bucket]\n");
        write(folder / "loader.toml", "[bracket]\n[[seat]]\n");
        write(folder / "tool.toml", "[hooks]\n");
    }
    write(defaults, "[prices]\nattachment = 5000\nloader = 75000\n[overrides.tool_pack]\nsample_loader = 60000\n");
    write(copy / "paid-vehicles.toml", "[prices]\nsample_bucket = 99999\n");
    const std::vector<fs::path> roots{local, workshop};

    auto quotes = scan(roots, defaults, personal);
    expect_price(quotes, "sample_bucket", 9000, "author price");
    expect_price(quotes, "sample_loader", 60000, "player override");
    expect_price(quotes, "extra_tool", 5000, "attachment");
    assert(quotes.warnings.empty());

    write(sidecar, "[prices]\nsample_bucket = 12500\nextra_tool = 6800\n");
    quotes = scan(roots, defaults, personal);
    expect_price(quotes, "sample_bucket", 12500, "author price");
    expect_price(quotes, "extra_tool", 6800, "author price");

    write(personal, "[overrides.tool_pack]\nsample_bucket = 10000\nsample_loader = 55000\nextra_tool = 0\n");
    quotes = scan(roots, defaults, personal);
    expect_price(quotes, "sample_bucket", 10000, "player override");
    expect_price(quotes, "sample_loader", 55000, "player override");
    expect_price(quotes, "extra_tool", 6800, "author price");
    const StationRow rows[]{
        {"sample_bucket", "Sample bucket", 0, 0x101},
        {"sample_loader", "Sample loader", 0, 0x100},
    };
    const auto offers = shop_offers({rows, 2}, 0, quotes);
    assert(offers.size() == 2 && offers[0].price == 10000 && offers[1].price == 55000);
    assert(quotes.warnings.size() == 1);

    write(personal, "[overrides.tool_pack\n");
    write(sidecar, "[prices]\nsample_bucket = 12.5\nextra_tool = 2147483648\n");
    quotes = scan(roots, defaults, personal);
    expect_price(quotes, "sample_bucket", 9000, "author price");
    expect_price(quotes, "extra_tool", 5000, "attachment");
    assert(quotes.warnings.size() == 3);

    write(sidecar, "[prices\n");
    quotes = scan(roots, defaults);
    expect_price(quotes, "sample_bucket", 9000, "author price");
    assert(quotes.warnings.size() == 1);

    write(pack / "bucket.toml", "[hooks]\n[bucket]\nload_half_width = 1.0\n"
        "lip_z = 1.5\nback_z = -0.5\nwall_height = 0.5\n");
    write(pack / "loader.toml", "[bracket]\nstart = 'sample_bucket'\n[[seat]]\n");
    const auto measurements = read_vehicle_measurements(local, {"sample_loader", "sample_bucket", "extra_tool"});
    assert(measurements.size() == 1);
    assert(measurements.at("sample_loader").category == "loader");
    assert(measurements.at("sample_loader").size == 2.0);
    assert(read_vehicle_measurements(local, {"extra_tool"}).empty());
    assert(stock_vehicle_measurement("dozer")->size == 4.08);
    assert(!stock_vehicle_measurement("unknown"));
    verify_tuning(fixture.path);
}
