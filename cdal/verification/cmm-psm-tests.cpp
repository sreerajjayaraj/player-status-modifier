#include "config.h"
#include "features.h"
#include "plugin_identity.h"
#include "cmm/crimson_mod_menu.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace psm {
bool PackedDamageTraceAvailable() noexcept { return true; }
bool PackedHealthRecoveryAvailable() noexcept { return true; }
bool PackedStaminaPathAvailable() noexcept { return true; }
bool PackedSpiritPathAvailable() noexcept { return true; }
bool PackedSpiritLockoutAvailable() noexcept { return true; }
bool PackedItemGainAvailable() noexcept { return true; }
bool MenuItemPolicyAvailable() noexcept { return false; }
bool PackedShipHealingAvailable() noexcept { return true; }
bool PackedOxygenAvailable() noexcept { return false; }
bool PackedMountControlsAvailable() noexcept { return true; }
}

namespace {
void Require(bool ok, const char* message) {
    if (ok) return;
    std::cerr << message << '\n';
    std::exit(1);
}

template<class Function>
Function Lookup(HMODULE module, const char* name) {
    const auto address = GetProcAddress(module, name);
    Function function{};
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    Require(function != nullptr, name);
    return function;
}

std::string Read(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}
}

int wmain(int argc, const wchar_t* const* argv) {
    Require(argc == 2, "expected the inert CMM ABI fixture path");
    const auto module = LoadLibraryW(argv[1]);
    Require(module != nullptr, "load inert CMM fixture");
    const auto registration = Lookup<const CrimsonModRegistration*(*)()>(module, "MockRegistration");
    const auto enable = Lookup<void(*)(bool)>(module, "MockSetHostEnabled");
    const auto enabled = Lookup<bool(*)()>(module, "MockHostEnabled");
    const auto queries = Lookup<int(*)()>(module, "MockEnableQueries");

    const auto folder = std::filesystem::current_path() / (L"cmm-psm-test-" + std::to_wstring(GetCurrentProcessId()));
    Require(std::filesystem::create_directory(folder), "create independent fixture directory");
    const auto path = folder / psm::identity::ConfigName;
    const auto ini = path.wstring();
    const auto legacy = folder / L"player-status-modifier.ini";
    const auto layer = folder / L"player-status-modifier-cdal-preview.extra.ini";
    const std::string original = "; retained\r\n[General]\r\nEnabled=1\r\n[Items]\r\nGainMultiplier=2\r\n";
    const std::string legacy_bytes = "[General]\r\nEnabled=0\r\n[Items]\r\nGainMultiplier=9\r\n";
    const std::string layer_bytes = "[SpecialMount]\r\nEnabled=0\r\n";
    std::ofstream(path, std::ios::binary) << original;
    std::ofstream(legacy, std::ios::binary) << legacy_bytes;
    std::ofstream(layer, std::ios::binary) << layer_bytes;

    Require(LoadConfig(ini), "native config loads before CMM");
    enable(false);
    Require(!psm::ServiceCmmSettings(ini) && !enabled() &&
            GetConfig().general.enabled && queries() == 0, "CMM host master state must not control PSM");
    const auto& api = *registration();
    Require(api.mod_id && api.on_setting_changed && api.on_button_clicked && api.get_tab_content,
            "adapter registers via the existing settings API");
    const auto set = [&](const char* tab, const char* key, CrimsonSettingValue value) {
        api.on_setting_changed(tab, key, &value, api.user_data);
    };
    const auto click = [&](const char* tab, const char* key) { api.on_button_clicked(tab, key, api.user_data); };

    CrimsonModTabContent player{};
    Require(api.get_tab_content("Player", "en", &player, api.user_data) && player.section_count == 1,
            "adapter provides player controls");
    bool oxygen_locked = false;
    for (std::uint32_t i = 0; i < player.sections[0].item_count; ++i) {
        const auto& item = player.sections[0].items[i];
        if (std::strcmp(item.key, "oxygen") == 0) oxygen_locked = item.read_only != 0;
    }
    Require(oxygen_locked, "unavailable oxygen route is read only");
    set("Special Mounts", "special_enabled", crimson::Value(true));
    set("Player", "oxygen", crimson::Value(true));
    set("Items", "item_gain", crimson::Value(3.0f));
    Require(Read(path) == original, "draft changes leave gameplay and bytes alone");
    click("Items", "cmm_discard");
    Require(!psm::ServiceCmmSettings(ini) && Read(path) == original, "Discard does not write");

    set("Player", "health_recovery", crimson::Value(2.5f));
    set("Items", "item_gain", crimson::Value(3.0f));
    click("Items", "cmm_apply");
    Require(psm::ServiceCmmSettings(ini) && LoadConfig(ini), "Apply writes and normal worker can reload");
    const auto changes = Read(path);
    Require(changes.contains("GainMultiplier=3") && changes.contains("HealMultiplier=2.5") &&
            changes.contains("Enabled=0") && changes.contains("; retained") &&
            !changes.contains("SpecialMount") && !changes.contains("Oxygen") &&
            Read(legacy) == legacy_bytes && Read(layer) == layer_bytes,
            "Apply preserves legacy switch, independent files and unavailable controls");
    Require(GetConfig().general.enabled && !GetConfig().health.enabled &&
            GetConfig().health.heal_multiplier == 1.0 && GetConfig().items.gain_multiplier == 3.0,
            "native runtime only applies enabled INI settings");

    psm::ServiceCmmSettings(ini);
    set("Player", "enabled", crimson::Value(false));
    click("Player", "cmm_apply");
    Require(psm::ServiceCmmSettings(ini) && LoadConfig(ini) && !GetConfig().general.enabled,
            "the native INI switch controls gameplay after Apply");
    enable(true);
    Require(!psm::ServiceCmmSettings(ini) && enabled() &&
            !GetConfig().general.enabled && queries() == 0, "CMM host master never re-enables PSM");
    std::filesystem::remove(path);
    std::filesystem::remove(layer);
    std::filesystem::remove(legacy);
    std::filesystem::remove(folder);
    std::cout << "PASS CDAL settings ABI, independent host and INI state, route gates and native Apply/Discard\n";
}
