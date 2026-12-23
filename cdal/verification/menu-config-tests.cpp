#include "config.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>

namespace {

bool Check(bool condition, const char* message) {
    if (!condition) std::fprintf(stderr, "%s\n", message);
    return condition;
}

bool Write(const std::wstring& path, std::string_view text) {
    std::ofstream file(std::filesystem::path(path), std::ios::binary);
    return static_cast<bool>(file.write(text.data(), static_cast<std::streamsize>(text.size())));
}

}  // namespace

int main() {
    const auto directory = std::filesystem::current_path() / (L"menu-config-test-" + std::to_wstring(GetCurrentProcessId()));
    if (!std::filesystem::create_directory(directory)) return 1;
    const auto defaults = (directory / L"player-status-modifier-cdal-preview.default.ini").wstring();
    const auto primary = (directory / L"player-status-modifier-cdal-preview.ini").wstring();
    const auto overlay = (directory / L"player-status-modifier-cdal-preview.local.ini").wstring();
    const bool prepared =
        Write(defaults, "[Health]\r\nHealMultiplier=2\r\n[IncomingDamage]\r\nEnabled=1\r\n") &&
        Write(primary, "[Health]\r\nEnable=0\r\nHealMultiplier=4\r\n[Spirit]\r\nEnabled=0\r\n"
                       "RecoveryLockoutMs=12000\r\n[Damage]\r\nMultiplier=2\r\n"
                       "[IncomingDamage]\r\nMultiplier=0.8\r\n") &&
        Write(overlay, "[Damage]\r\nMultiplier=3\r\n[IncomingDamage]\r\nEnable=0\r\n"
                       "[Stamina]\r\nHealMultiplier=7\r\n");
    const auto layers = GetConfigMergePaths(primary);
    bool passed = Check(prepared && layers == std::vector{defaults, primary, overlay},
                        "defaults, primary and overrides must be read in native order");

    ModConfig gameplay{}, settings{};
    passed &= Check(ReadConfigSnapshot(primary, &gameplay) && ReadMenuConfigSnapshot(layers, &settings),
                    "native and menu snapshots must load");
    passed &= Check(!gameplay.health.enabled && gameplay.health.heal_multiplier == 1.0 &&
                    !settings.health.enabled && settings.health.heal_multiplier == 4.0,
                    "disabled Health must preserve configured menu tuning without changing gameplay");
    passed &= Check(gameplay.spirit.recovery_lockout_ms == 0 && settings.spirit.recovery_lockout_ms == 10000,
                    "disabled Spirit must keep native gameplay neutral and show the supported delay bound");
    passed &= Check(settings.damage.outgoing.enabled && settings.damage.outgoing.multiplier == 3.0 &&
                    !settings.damage.incoming.enabled && settings.damage.incoming.multiplier == 0.8 &&
                    settings.stamina.enabled && settings.stamina.heal_multiplier == 7.0,
                    "effective settings must respect explicit, aliased, legacy and implicit layer values");

    const std::vector later{overlay};
    passed &= Check(HasMenuConfigOverride(later, L"OutgoingDamage", L"Enabled") &&
                    HasMenuConfigOverride(later, L"OutgoingDamage", L"Multiplier") &&
                    HasMenuConfigOverride(later, L"IncomingDamage", L"Enabled") &&
                    HasMenuConfigOverride(later, L"Stamina", L"Enabled") &&
                    HasMenuConfigOverride(later, L"Stamina", L"HealMultiplier") &&
                    !HasMenuConfigOverride(later, L"IncomingDamage", L"Multiplier") &&
                    !HasMenuConfigOverride(later, L"Health", L"HealMultiplier"),
                    "only settings shadowed by later layers must be read only");

    std::filesystem::remove(overlay);
    std::filesystem::remove(primary);
    std::filesystem::remove(defaults);
    std::filesystem::remove(directory);
    if (!passed) return 1;
    std::puts("PASS CDAL native and CMM snapshots, inactive tuning, layer order and alias overrides");
}
