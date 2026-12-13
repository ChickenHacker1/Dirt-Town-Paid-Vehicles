#include "catalog.hpp"
#include <iostream>
int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::cerr << "Usage: price-preview prices.toml mods-root [mods-root ...]\n";
        return 2;
    }
    try {
        std::vector<std::filesystem::path> roots(argv + 2, argv + argc);
        auto result = scan(roots, argv[1]);
        for (auto& q : result.entries)
            std::cout << q.mod << '/' << q.item << '\t' << q.name << '\t' << q.price << '\t' << q.basis << '\n';
        for (auto& w : result.warnings) std::cerr << w << '\n';
        return result.warnings.empty() ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
