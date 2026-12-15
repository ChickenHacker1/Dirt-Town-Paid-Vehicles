#include "catalog.hpp"
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::cerr << "Usage: price-preview prices.toml mods-root [mods-root ...] "
                     "[--tuning tuning.toml] [--player-prices prices.toml] [--map site.toml] [--mode MODE]\n";
        return 2;
    }
    try {
        std::vector<std::filesystem::path> roots;
        std::filesystem::path tuning_file, player_prices, map_file;
        std::optional<PricingMode> mode;
        for (int i = 2; i < argc; ++i) {
            const std::wstring_view argument(argv[i]);
            if (argument == L"--mode") {
                if (mode || ++i == argc) throw std::runtime_error("Expected one pricing mode");
                mode = parse_pricing_mode(std::filesystem::path(argv[i]).u8string());
                if (!mode) throw std::runtime_error("Expected map first, global fallback; global only; or "
                                                    "map first, built-in defaults fallback");
            } else if (argument == L"--tuning" || argument == L"--player-prices" || argument == L"--map") {
                if (++i == argc || !std::filesystem::is_regular_file(argv[i]))
                    throw std::runtime_error("Expected an existing file after --tuning, --player-prices or --map");
                auto& target = argument == L"--tuning" ? tuning_file : argument == L"--map" ? map_file : player_prices;
                if (!target.empty()) throw std::runtime_error("Duplicate option");
                target = argv[i];
            } else if (argument.substr(0, 2) == L"--") {
                throw std::runtime_error("Unknown option");
            } else {
                roots.emplace_back(argument);
            }
        }
        if (roots.empty()) throw std::runtime_error("Expected at least one mods root");
        std::vector<std::string> tuning_warnings;
        auto global = read_global_pricing(tuning_file, tuning_warnings);
        if (mode) global.mode = *mode;
        const auto map = global.mode == PricingMode::global_only ? MapPricing{} :
            read_map_pricing(map_pricing_path(map_file), tuning_warnings);
        const auto result = scan(roots, argv[1], player_prices, resolve_price_tuning(global, map.fields));
        for (auto& q : result.entries)
            std::cout << q.mod << '/' << q.item << '\t' << q.name << '\t' << q.price << '\t' << q.basis << '\n';
        for (const auto& w : tuning_warnings) std::cerr << w << '\n';
        for (const auto& w : result.warnings) std::cerr << w << '\n';
        return tuning_warnings.empty() && result.warnings.empty() ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
