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
}
