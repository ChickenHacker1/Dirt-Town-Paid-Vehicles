#include "../workshop.hpp"
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    try {
        const auto result = sync_workshop_vehicles(argv[1], argv[2]);
        for (const auto& id : result.linked) std::cout << "Linked " << id << '\n';
        for (const auto& warning : result.warnings) std::cerr << warning << '\n';
        return result.warnings.empty() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
