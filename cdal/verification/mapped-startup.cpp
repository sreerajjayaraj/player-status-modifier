// Report startup readiness on a private image. Do not invoke the game entry
// point, the ASI worker, any game callbacks or the user's configuration.
#include "features.h"
#include "pack_actor.h"
#include "pack_grounded_palm.h"
#include "config.h"
#include "native_access.h"
#include "logger.h"
#include <cdal/hooks.hpp>
#include <cdal/ids.hpp>
#include <cstdarg>
#include <cstdio>
#include <filesystem>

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

int wmain(int argc, wchar_t** argv) {
    using namespace psm;
    namespace fs = std::filesystem;
    fixtureCombatPresent = argc == 4 && !wcscmp(argv[3], L"--combat-present");
    if ((argc != 3 && !fixtureCombatPresent) || !fs::is_regular_file(argv[1]) || !fs::is_directory(argv[2])) {
        std::puts("Usage: mapped-startup-test <CrimsonDesert.exe> <isolated CDAL data directory> [--combat-present]");
        return 2;
    }
    const auto path = fs::canonical(argv[1]);
    const auto db = fs::canonical(argv[2]);
    if (_wcsicmp(path.filename().c_str(), L"CrimsonDesert.exe") ||
        fs::equivalent(db.parent_path(), path.parent_path())) return 2;
    fixtureImage = LoadLibraryExW(path.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!fixtureImage) return 2;
    const auto base = reinterpret_cast<uintptr_t>(fixtureImage);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(fixtureImage);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || base != nt->OptionalHeader.ImageBase) return 2;
    cdal::Options options{};
    options.directory = db;
    options.module_base = reinterpret_cast<const uint8_t*>(base);
    options.module_size = nt->OptionalHeader.SizeOfImage;
    options.allow_scan = false;
    if (!cdal::init(options) || !cdal_build_matched() || !OpenStockCodeWitness()) return 2;
    const auto& table = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (!table.VirtualAddress || !table.Size || table.Size % sizeof(RUNTIME_FUNCTION) ||
        table.VirtualAddress > options.module_size || table.Size > options.module_size - table.VirtualAddress) return 2;
    auto* rows = reinterpret_cast<PRUNTIME_FUNCTION>(base + table.VirtualAddress);
    DWORD64 owner{};
    if (!RtlLookupFunctionEntry(base + rows->BeginAddress, &owner, nullptr) &&
        !RtlAddFunctionTable(rows, static_cast<DWORD>(table.Size / sizeof(*rows)), base)) return 2;
    Log("Mapped game %s", cdal::build().c_str());
    InstallPackedActor();
    InstallPackedResources();
    InstallPackedGroundedPalm();
    InstallPackedSpiritHudRefresh();
    InstallPackedDamage();
    InstallPackedVehicles();
    InstallPackedStorage();
    InstallPackedReceipts();
    InstallPackedCheckedReceipts();
    InstallPackedDirectShopReceipts();
    CloseStockCodeWitness();
    bool ready = true;
    const auto report = [&](const char* name, bool value) {
        Log("%s %s", value ? "READY" : "OFF", name);
        ready &= value;
    };
    report("Actor", PackedActorAvailable());
    report("Stamina", PackedStaminaPathAvailable());
    report("Spirit", PackedSpiritPathAvailable());
    report("Spirit lockout", PackedSpiritLockoutAvailable());
    if (fixtureCombatPresent) report("Grounded Palm (simulated Combat Evolved presence)", GroundedPalmAvailable());
    else Log("SKIP Grounded Palm (no Combat Evolved in test process)");
    report("Damage", PackedDamageTraceAvailable());
    report("Health recovery", PackedHealthRecoveryAvailable());
    report("Ship healing", PackedShipHealingAvailable());
    report("Oxygen", PackedOxygenAvailable());
    report("Mount controls", PackedMountControlsAvailable());
    // Confirm the individual CDAL registrations, including the read-only
    // dismount diagnostics. A passing generic mount check cannot prove these.
    const auto installed = [](std::uint32_t id) {
        const auto site = cdal::address(id);
        if (!site) return false;
        for (std::uint32_t i = 0; i < cdal_hook_count(); ++i) {
            cdal_hook_info h{};
            h.struct_size = sizeof h;
            if (cdal_hook_at(i, &h) != CDAL_OK) return false;
            if (h.handle && h.target == site && h.id == id && h.owner &&
                !std::strcmp(h.owner, "PSM")) return true;
        }
        return false;
    };
    namespace ids = cdal::ids;
    report("Reserve observer", installed(ids::ClientFrameEventCallMercenaryReservedSlot::Slot1_AfterSpawn));
    report("Village branch", installed(ids::DragonSummon::VillageRestrict_Branch));
    report("Roof branch", installed(ids::DragonSummon::RoofRestrict_Test));
    report("Town diagnostic", installed(ids::ConditionData_IsVehicleAllowedInEnteredRegion::Evaluate) &&
           installed(ids::TrocTrRideOffByServerAck::Receive_RideOffCall));
    report("Item gain", PackedItemGainAvailable());
    // This diagnostic exits with the fixture image still mapped so that all
    // installed callbacks remain backed by it through process teardown.
    return ready ? 0 : 1;
}
