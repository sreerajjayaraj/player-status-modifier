#include "features.h"
#include "pack_grounded_palm.h"
#include "config.h"
#include "logger.h"
#include "mount_health_trace.h"
#include "plugin_identity.h"
#include "native_access.h"

#include <Windows.h>

#include <filesystem>
#include <string_view>
#include <utility>
#include <vector>

namespace psm {
void Disable(cdal::Feature& feature, const std::string& reason) {
    feature.off(reason);
    Log("%s off: %s", feature.name().c_str(), reason.c_str());
}
}  // namespace psm

namespace {
HMODULE g_module = nullptr;

bool in_game_process() noexcept {
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path)) {
        return false;
    }
    const wchar_t* name = path;
    for (const wchar_t* part = path; *part; ++part) {
        if (*part == L'\\' || *part == L'/') {
            name = part + 1;
        }
    }
    return CompareStringOrdinal(name, -1, L"CrimsonDesert.exe", -1, TRUE) == CSTR_EQUAL;
}

std::filesystem::path ModuleDirectory() {
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(g_module, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path)) {
        return {};
    }
    return std::filesystem::path(std::wstring_view(path, length)).parent_path();
}

using ConfigFile = std::pair<std::wstring, std::filesystem::file_time_type>;

std::vector<ConfigFile> ConfigFiles(const std::wstring& path) {
    std::vector<ConfigFile> files;
    for (const auto& file : GetConfigMergePaths(path)) {
        std::error_code error;
        const auto written = std::filesystem::last_write_time(file, error);
        if (!error) {
            files.emplace_back(file, written);
        }
    }
    return files;
}

void ReportBlockedFeature(const char* name, const char* reason) {
    cdal::Feature feature{"PSM", name};
    psm::Disable(feature, reason);
}

void ReportBlockedFeatures() {
    ReportBlockedFeature("Additional Stamina and Spirit cost paths", "requires a verified standalone debit caller");
    ReportBlockedFeature("DesertLink Inventory Manager transfer", "separate transfer backend lacks a stable published ownership contract");
    ReportBlockedFeature("Resource redirection", "needs simultaneous controlled Stamina and Spirit bindings");
    ReportBlockedFeature("Affinity", "disabled in d228");
    ReportBlockedFeature("Durability", "disabled in d228; the retired SIMD path has no matching CDAL ID");
    ReportBlockedFeature("Dragon flying restrictions", "current flying restriction writer needs verification");
    ReportBlockedFeature("Position control", "disabled in d228");
}

DWORD WINAPI Start(LPVOID) {
    try {
        const auto directory = ModuleDirectory();
        if (directory.empty()) {
            return 0;
        }
        const auto config_path = (directory / psm::identity::ConfigName).wstring();
        auto files = ConfigFiles(config_path);
        LoadConfig(config_path);
        const auto config = GetConfig();
        InitializeLogger((directory / psm::identity::LogName).wstring(),
                         config.general.log_enabled, config.general.verbose, config.general.max_log_lines);
        Log("PSM %s starting", psm::identity::Build);
        Sleep(config.general.init_delay_ms);

        cdal::Options options;
        options.allow_scan = false;
        if (!cdal::init(options)) {
            Log("CDAL initialization failed: %s", cdal::last_error().c_str());
            return 0;
        }
        if (!cdal_build_matched()) {
            Log("PSM startup stopped: exact CDAL data for this game executable is required");
            return 0;
        }
        Log("CDAL resolved game build %s", cdal::build().c_str());

        // This ASI owns callbacks and an INI watcher for the life of the game.
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                reinterpret_cast<LPCWSTR>(&Start), &pinned)) {
            Log("PSM startup stopped: could not retain its own callback module");
            return 0;
        }

        ReportBlockedFeatures();
        if (!psm::OpenStockCodeWitness()) {
            Log("PSM could not map the stock executable for read-only hook validation");
        }
        psm::InstallPackedActor();
        psm::InstallPackedResources();
        psm::InstallPackedGroundedPalm();
        psm::InstallPackedSpiritHudRefresh();
        psm::InstallPackedDamage();
        psm::InstallPackedVehicles();
        psm::InstallPackedStorage();
        psm::InstallPackedReceipts();
        psm::InstallPackedCheckedReceipts();
        psm::InstallPackedDirectShopReceipts();
        psm::CloseStockCodeWitness();

        cdal::Feature menu{"PSM", "DesertLink Add Item"};
        psm::Disable(menu, "waiting for DesertLink Add Item policy V1");
        const auto menu_deadline = GetTickCount64() + 60000;
        for (;;) {
            const bool menu_saved = psm::ServiceCmmSettings(config_path);
            auto updated = ConfigFiles(config_path);
            if (menu_saved || updated != files) {
                files = std::move(updated);
                LoadConfig(config_path);
                const auto current = GetConfig();
                UpdateLoggerConfig(current.general.log_enabled, current.general.verbose,
                                   current.general.max_log_lines);
                Log("config: reloaded; stamina=%.3f/%.3f item gain=%.3f",
                    current.stamina.consumption_multiplier, current.stamina.heal_multiplier,
                    current.items.gain_multiplier);
            }
            if (GetTickCount64() < menu_deadline) {
                psm::PollMenuPolicy(menu);
            }
            psm::FlushPackedResourceTrace();
            psm::FlushPackedMountHealthTrace();
            Sleep(1000);
        }
    } catch (...) {
        psm::CloseStockCodeWitness();
        Log("PSM worker stopped after an initialization or configuration error");
        return 0;
    }
}
}  // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH && in_game_process()) {
        g_module = module;
        DisableThreadLibraryCalls(module);
        if (HANDLE worker = CreateThread(nullptr, 0, Start, nullptr, 0, nullptr)) {
            CloseHandle(worker);
        }
    }
    return TRUE;
}
