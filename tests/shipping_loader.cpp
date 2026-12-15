#include <modloader.h>

namespace {
const MLApi* fixture_api;
}

extern "C" __declspec(dllexport) void DTBindFixtureApi(const MLApi* api) {
    fixture_api = api;
}

extern "C" __declspec(dllexport) const MLApi* ModLoaderApi(int version) {
    return version >= 1 && version <= ML_API_VERSION ? fixture_api : nullptr;
}
