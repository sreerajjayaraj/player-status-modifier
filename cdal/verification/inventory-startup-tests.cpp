// Offline CTest. The executable is mapped as an image for CDAL's own module_base
// API. No game entry point, ASI, external mod, or game function is invoked.
#include <Windows.h>
#include <cdal/hooks.hpp>
#include <cstdio>
#include <cstdarg>
#include <string_view>
#include <filesystem>
#include "native_access.h"

static HMODULE image;
static HMODULE FixtureModule(LPCWSTR name) {
    return name ? GetModuleHandleW(name) : image;
}
// Substitute the fixture image only inside this standalone test executable.
static DWORD FixtureName(HMODULE module, LPWSTR path, DWORD size) {
    return GetModuleFileNameW(module ? module : image, path, size);
}
#define GetModuleFileNameW FixtureName
#define GetModuleHandleW FixtureModule
#include "stock_code_witness.cpp"
#include "pack_inventory.cpp"
#undef GetModuleHandleW
#undef GetModuleFileNameW

void Log(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
    std::puts("");
}
ModConfig GetConfig() { return {}; }
void psm::Disable(cdal::Feature& feature, const std::string& reason) {
    Log("off %s: %s", feature.name().c_str(), reason.c_str());
    feature.off(reason);
}
bool psm::PackedActorAvailable() noexcept { return true; }
bool psm::ReadControlledActor(ControlledActor&) noexcept { return false; }
bool psm::ReadControlledActorMatch(uintptr_t, ControlledActor&) noexcept { return false; }
static uintptr_t __fastcall StandIn(uintptr_t) { std::abort(); }
#define CHECK(test) do { if (!(test)) { Log("FAIL line %d %s (CDAL %s, Windows %lu)", \
    __LINE__, #test, cdal_last_error(), GetLastError()); return 1; } } while (0)

int wmain(int argc, wchar_t** argv) {
    using namespace psm;
    namespace id = cdal::ids;
    CHECK(argc == 4);
    const std::wstring_view mode = argv[3];
    const bool first = mode == L"kaehotic-first";
    const bool late = mode == L"psm-first";
    const bool between = mode == L"between";
    const bool positive = first || late || between || mode == L"stock";
    CHECK(positive || mode == L"unknown" || mode == L"chain" || mode == L"other-role" ||
          mode == L"mid" || mode == L"patch" || mode == L"interior" ||
          mode == L"address" || mode == L"unhooked");
    image = LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    CHECK(image);
    const auto addr = reinterpret_cast<uintptr_t>(image);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(addr + dos->e_lfanew);
    CHECK(addr == nt->OptionalHeader.ImageBase);
    auto dir = std::filesystem::path(argv[2]).u8string();
    cdal_init_options options{};
    options.struct_size = sizeof options;
    options.directory_utf8 = reinterpret_cast<const char*>(dir.c_str());
    options.module_base = image;
    options.module_size = nt->OptionalHeader.SizeOfImage;
    CHECK(cdal_init_ex(&options) == CDAL_OK && cdal_build_matched());
    CHECK(IsInventoryHost(image) && OpenStockCodeWitness());
    const auto holder = cdal::address(id::Inventory::GetHolder);
    CHECK(holder && ExecutableImageAddress(image, holder));
    DWORD64 unwind{};
    if (!RtlLookupFunctionEntry(holder, &unwind, nullptr)) {
        const auto& table = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        CHECK(RtlAddFunctionTable(reinterpret_cast<PRUNTIME_FUNCTION>(addr + table.VirtualAddress),
            static_cast<DWORD>(table.Size / sizeof(RUNTIME_FUNCTION)), addr));
    }
    CHECK(InsideNativeFunction(image, holder, holder));
    CHECK(StockCodeMatches(holder));
    CHECK(ExactInventoryAddress(id::Inventory::GetHolder) == holder);
    const auto expected = cdal::build() == "1.0.0.4090" ? contract::Build::Steam4090 : contract::Build::Steam4014;
    CHECK(ResolvePublicOwner(image, expected, id::Inventory::GetHolder) == holder);
    const auto stale_profile = expected == contract::Build::Steam4090 ? contract::Build::Steam4014 : contract::Build::Steam4090;
    CHECK(!ResolvePublicOwner(image, stale_profile, id::Inventory::GetHolder));
    cdal::hooks::FunctionHook<InventoryOwner> demo, extra;
    const cdal::hooks::Options kc{"Kaehotic Creation", 0};
    const auto install = [&] { return demo.install(id::Inventory::GetHolder, StandIn, kc); };
    if (first || mode == L"chain" || mode == L"interior") CHECK(install());
    if (mode == L"address") CHECK(demo.install_at(holder, StandIn, kc));
    if (mode == L"unhooked") {
        CHECK(install());
        demo.reset();
    }
    if (first) {
        cdal_hook_info record{};
        record.struct_size = sizeof record;
        CHECK(cdal_hook_count() == 1 && cdal_hook_at(0, &record) == CDAL_OK);
        CHECK(IsKaehoticHolder(record, holder));
        auto suspect = record;
        suspect.foreign = "non-CDAL provider";
        CHECK(!IsKaehoticHolder(suspect, holder));
        suspect = record;
        suspect.id = id::ItemInfo::Lookup;
        CHECK(!IsKaehoticHolder(suspect, holder));
        suspect = record;
        suspect.handle = 0;
        CHECK(!IsKaehoticHolder(suspect, holder));
        std::array<uint8_t, 0x9d> original{};
        uint32_t changed = 0;
        CHECK(cdal_read_original(holder, original.data(), original.size(), &changed) == CDAL_OK && changed);
        CHECK(SharedHolderVerified(holder, original));
        original.back() ^= 1;
        CHECK(!SharedHolderVerified(holder, original));
        Log("PASS foreign provider, wrong ID, inactive handle and altered original rejected");
    }
    if (mode == L"unknown" || mode == L"chain")
        CHECK(extra.install(id::Inventory::GetHolder, StandIn, {"Other mod", 0}));
    if (mode == L"other-role") CHECK(demo.install(id::ItemInfo::Lookup, StandIn, kc));
    const cdal_hook_options opt{sizeof(cdal_hook_options), "Kaehotic Creation", 0};
    cdal_hook_handle other{};
    if (mode == L"mid") {
        CHECK(cdal_hook_mid_id(id::Inventory::GetHolder, [](cdal_context*,void*){}, nullptr, &opt, &other) == CDAL_OK);
    }
    if (mode == L"patch" || mode == L"interior") {
        const auto at = holder + (mode == L"interior" ? 64 : 0);
        const auto same = *reinterpret_cast<const uint8_t*>(at);
        CHECK(cdal_patch(at, &same, 1, &opt, &other) == CDAL_OK);
    }
    const auto show = [&] {
        for (uint32_t i = 0; i < cdal_hook_count(); ++i) {
            cdal_hook_info info{};
            info.struct_size = sizeof info;
            if (cdal_hook_at(i, &info) != CDAL_OK) return false;
            Log("hook %s %s id=%u kind=%u index=%u foreign=%s", info.owner, info.name,
                info.id, unsigned(info.kind), info.chain_index, info.foreign);
        }
        return true;
    };
    CHECK(show());
    InstallPackedStorage();
    if (between) CHECK(install());
    InstallPackedReceipts();
    InstallPackedCheckedReceipts();
    InstallPackedDirectShopReceipts();
    if (late) CHECK(install());
    CHECK(show());
    if (positive) {
        CHECK(g_ready && g_receipt_ready && g_checked_receipt_ready && g_direct_shop_ready);
        CHECK(g_binding.build == expected);
        CHECK(g_binding.owner == reinterpret_cast<InventoryOwner>(holder));
        CHECK(g_hooks && g_hooks->plan && g_hooks->move && g_hooks->checked_receipt && g_hooks->honey_lower);
        CHECK(g_checked_receipt.retail.checked_return && g_checked_receipt.retail.wrapped_parent_return);
        CHECK(g_checked_receipt.world_timer_return && g_checked_receipt.catch_return);
        CHECK(g_direct_shop_lanes[0].plan_return && g_direct_shop_lanes[1].plan_return);
        CHECK(cdal_hook_count() == (demo ? 5u : 4u));
        CHECK(ResolvePublicOwner(image, g_binding.build, id::Inventory::GetHolder) == holder);
    } else {
        CHECK(!PackedItemGainAvailable() && !g_ready && !g_receipt_ready && !g_hooks);
    }
    if (demo) CHECK(demo.original() && demo.handle());
    if (other) CHECK(cdal_unhook(other) == CDAL_OK);
    CloseStockCodeWitness();
    std::puts("PASS offline inventory startup");
    return 0;
}
