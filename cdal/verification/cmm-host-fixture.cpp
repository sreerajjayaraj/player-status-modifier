#define CRIMSON_MOD_MENU_HOST_EXPORTS 1
#include "crimson_mod_menu_api.h"
#include <cstring>

static CrimsonModRegistration registration{};
static int managed = 0;
static bool legacy = false;

static int Register(const CrimsonModRegistration* mod) {
    if (!mod || mod->struct_size != sizeof(registration) || mod->abi_version != CRIMSON_MOD_SETTINGS_ABI_VERSION) return 0;
    registration = *mod;
    return 1;
}
static int Unregister(const char*) { registration = {}; return 1; }
static int Managed(const char*, const char*, int enabled) { managed += enabled; return 1; }

extern "C" __declspec(dllexport) int CrimsonModMenu_GetApi(uint32_t version, void* out, uint32_t size) {
    if (version != CRIMSON_MOD_MENU_API_VERSION_1 || !out || size < sizeof(CrimsonModMenuApiV1)) return 0;
    CrimsonModMenuApiV1 api{};
    api.api_version = version;
    api.struct_size = legacy ? CRIMSON_MOD_MENU_API_V1_BASE_SIZE : sizeof(api);
    api.register_mod = &Register;
    api.unregister_mod = &Unregister;
    api.refresh = [](const char*, const char*, CrimsonRefreshScope) { return 1; };
    api.set_tab_managed = &Managed;
    std::memcpy(out, &api, api.struct_size);
    return 1;
}
extern "C" __declspec(dllexport) const CrimsonModRegistration* MockRegistration() { return &registration; }
extern "C" __declspec(dllexport) int MockManaged() { return managed; }
extern "C" __declspec(dllexport) void MockLegacy(bool value) { legacy = value; }

static bool host_enabled = true;
static int enable_queries = 0;

extern "C" __declspec(dllexport) int CrimsonModMenu_GetEnableApi(uint32_t, void*, uint32_t) {
    ++enable_queries;
    return 0;
}
extern "C" __declspec(dllexport) void MockSetHostEnabled(bool enabled) { host_enabled = enabled; }
extern "C" __declspec(dllexport) bool MockHostEnabled() { return host_enabled; }
extern "C" __declspec(dllexport) int MockEnableQueries() { return enable_queries; }
