#include "features.h"
#include "config.h"
#include "logger.h"
#include "plugin_identity.h"

#include "cmm/cmm_ini_page.hpp"

#include <algorithm>
#include <array>
#include <iterator>

namespace psm {
namespace {

enum class Route : std::size_t {
    Always, Health, HealthDamage, HealthRecovery, Stamina, Spirit, SpiritLockout,
    Oxygen, Damage, Items, Ship, Mount, Count
};

using cmm_ini::Field;
using cmm_ini::Kind;

struct Setting {
    Field field;
    Route route;
    double (*read)(const ModConfig&);
};

constexpr auto kSettings = std::to_array<Setting>({
    {{"Player", "enabled", "Enable Player Status Modifier", L"General", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Master switch for this CDAL modification."},
     Route::Always, [](const ModConfig& c) -> double { return c.general.enabled; }},
    {{"Player", "health_enabled", "Enable Health modifiers", L"Health", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Apply the Health consumption and recovery settings below on verified routes."},
     Route::Health, [](const ModConfig& c) -> double { return c.health.enabled; }},
    {{"Player", "health_consumption", "Health loss multiplier", L"Health", L"ConsumptionMultiplier", Kind::Number, 0, 1000, 0.01,
      "Applies to verified player Health loss when Health modifiers are enabled. 1 keeps the native loss."},
     Route::HealthDamage, [](const ModConfig& c) { return c.health.consumption_multiplier; }},
    {{"Player", "health_recovery", "Health recovery multiplier", L"Health", L"HealMultiplier", Kind::Number, 0, 1000, 0.01,
      "Applies when Health modifiers are enabled. 1 keeps native recovery."},
     Route::HealthRecovery, [](const ModConfig& c) { return c.health.heal_multiplier; }},
    {{"Player", "stamina_enabled", "Enable Stamina modifiers", L"Stamina", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Apply the Stamina settings on verified player resource routes."},
     Route::Stamina, [](const ModConfig& c) -> double { return c.stamina.enabled; }},
    {{"Player", "stamina_consumption", "Stamina consumption multiplier", L"Stamina", L"ConsumptionMultiplier", Kind::Number, 0, 1000, 0.01,
      "Applies when Stamina modifiers are enabled. 0 suppresses qualifying costs."},
     Route::Stamina, [](const ModConfig& c) { return c.stamina.consumption_multiplier; }},
    {{"Player", "stamina_recovery", "Stamina recovery multiplier", L"Stamina", L"HealMultiplier", Kind::Number, 0, 1000, 0.01,
      "Applies when Stamina modifiers are enabled. 1 keeps native recovery."},
     Route::Stamina, [](const ModConfig& c) { return c.stamina.heal_multiplier; }},
    {{"Player", "spirit_enabled", "Enable Spirit modifiers", L"Spirit", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Apply the Spirit settings on verified player resource routes."},
     Route::Spirit, [](const ModConfig& c) -> double { return c.spirit.enabled; }},
    {{"Player", "spirit_consumption", "Spirit consumption multiplier", L"Spirit", L"ConsumptionMultiplier", Kind::Number, 0, 1000, 0.01,
      "Applies when Spirit modifiers are enabled. 0 suppresses qualifying costs."},
     Route::Spirit, [](const ModConfig& c) { return c.spirit.consumption_multiplier; }},
    {{"Player", "spirit_recovery", "Spirit recovery multiplier", L"Spirit", L"HealMultiplier", Kind::Number, 0, 1000, 0.01,
      "Applies when Spirit modifiers are enabled. 1 keeps native recovery."},
     Route::Spirit, [](const ModConfig& c) { return c.spirit.heal_multiplier; }},
    {{"Player", "spirit_recovery_delay", "Spirit passive recovery delay (ms)", L"Spirit", L"RecoveryLockoutMs", Kind::Number, 0, 10000, 1,
      "Delays verified passive Spirit recovery after a qualifying cost. 0 disables the delay."},
     Route::SpiritLockout, [](const ModConfig& c) -> double { return c.spirit.recovery_lockout_ms; }},
    {{"Player", "oxygen", "Unlimited underwater oxygen", L"Oxygen", L"Unlimited", Kind::Toggle, 0, 1, 1,
      "Prevents verified oxygen drain while allowing native refill."},
     Route::Oxygen, [](const ModConfig& c) -> double { return c.oxygen_unlimited; }},
    {{"Damage", "outgoing_enabled", "Enable outgoing damage modifier", L"OutgoingDamage", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Scale qualifying player damage on the native Health route."},
     Route::Damage, [](const ModConfig& c) -> double { return c.damage.outgoing.enabled; }},
    {{"Damage", "outgoing_multiplier", "Outgoing damage multiplier", L"OutgoingDamage", L"Multiplier", Kind::Number, 0, 1000, 0.01,
      "Applies when the outgoing modifier is enabled. 1 keeps native damage."},
     Route::Damage, [](const ModConfig& c) { return c.damage.outgoing.multiplier; }},
    {{"Damage", "outgoing_rounding", "Outgoing damage fallback rounding", L"OutgoingDamage", L"UseStatWriteFallback", Kind::Toggle, 0, 1, 1,
      "Use fallback rounding on the verified outgoing Health route."},
     Route::Damage, [](const ModConfig& c) -> double { return c.damage.outgoing.stat_write_fallback; }},
    {{"Damage", "incoming_enabled", "Enable incoming damage modifier", L"IncomingDamage", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Scale qualifying damage to the player on the native Health route."},
     Route::Damage, [](const ModConfig& c) -> double { return c.damage.incoming.enabled; }},
    {{"Damage", "incoming_multiplier", "Incoming damage multiplier", L"IncomingDamage", L"Multiplier", Kind::Number, 0, 1000, 0.01,
      "Applies when the incoming modifier is enabled. 1 keeps native damage."},
     Route::Damage, [](const ModConfig& c) { return c.damage.incoming.multiplier; }},
    {{"Damage", "incoming_rounding", "Incoming damage fallback rounding", L"IncomingDamage", L"UseStatWriteFallback", Kind::Toggle, 0, 1, 1,
      "Use fallback rounding on the verified incoming Health route."},
     Route::Damage, [](const ModConfig& c) -> double { return c.damage.incoming.stat_write_fallback; }},
    {{"Items", "item_gain", "Stackable item gain multiplier", L"Items", L"GainMultiplier", Kind::Number, 0.01, 1000, 0.01,
      "Applies to qualifying stackable gains on verified routes. 1 keeps native quantities."},
     Route::Items, [](const ModConfig& c) { return c.items.gain_multiplier; }},
    {{"Ship", "ship_healing_enabled", "Enable ship healing modifier", L"ShipHealing", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Modify qualifying Health gains on an occupied ship."},
     Route::Ship, [](const ModConfig& c) -> double { return c.ship_healing.enabled; }},
    {{"Ship", "ship_healing_multiplier", "Ship healing multiplier", L"ShipHealing", L"Multiplier", Kind::Number, 0, 1000, 0.01,
      "Applies when ship healing is enabled. 1 keeps native healing."},
     Route::Ship, [](const ModConfig& c) { return c.ship_healing.multiplier; }},
    {{"Mounts", "mount_enabled", "Enable mount modifiers", L"Mount", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Master switch for owned horse and special mount settings."},
     Route::Mount, [](const ModConfig& c) -> double { return c.mount.enabled; }},
    {{"Mounts", "mount_health", "Lock horse Health", L"Mount", L"LockHealth", Kind::Toggle, 0, 1, 1,
      "Blocks qualifying Health loss on owned horses while native healing continues."},
     Route::Mount, [](const ModConfig& c) -> double { return c.mount.lock_health; }},
    {{"Mounts", "mount_stamina", "Lock horse Stamina", L"Mount", L"LockStamina", Kind::Toggle, 0, 1, 1,
      "Blocks qualifying Stamina costs on owned horses while native recovery continues."},
     Route::Mount, [](const ModConfig& c) -> double { return c.mount.lock_stamina; }},
    {{"Mounts", "mount_incoming", "Horse incoming damage multiplier", L"Mount", L"IncomingDamageMultiplier", Kind::Number, 0, 1000, 0.01,
      "Applies to qualifying damage when mount modifiers are enabled and horse Health is unlocked."},
     Route::Mount, [](const ModConfig& c) { return c.mount.incoming_damage_multiplier; }},
    {{"Special Mounts", "special_enabled", "Enable special mount modifiers", L"SpecialMount", L"Enabled", Kind::Toggle, 0, 1, 1,
      "Requires mount modifiers. Applies on verified owned special mount routes."},
     Route::Mount, [](const ModConfig& c) -> double { return c.mount.special_enabled; }},
    {{"Special Mounts", "special_health", "Lock special mount Health", L"SpecialMount", L"LockHealth", Kind::Toggle, 0, 1, 1,
      "Blocks qualifying Health loss on owned special mounts while native healing continues."},
     Route::Mount, [](const ModConfig& c) -> double { return c.mount.lock_special_health; }},
    {{"Special Mounts", "special_stamina", "Lock special mount Stamina", L"SpecialMount", L"LockStamina", Kind::Toggle, 0, 1, 1,
      "Blocks qualifying Stamina costs on owned special mounts while native recovery continues."},
     Route::Mount, [](const ModConfig& c) -> double { return c.mount.lock_special_stamina; }},
    {{"Special Mounts", "special_incoming", "Special mount incoming damage multiplier", L"SpecialMount", L"IncomingDamageMultiplier", Kind::Number, 0, 1000, 0.01,
      "Applies to qualifying damage when special mount modifiers are enabled and Health is unlocked."},
     Route::Mount, [](const ModConfig& c) { return c.mount.special_incoming_damage_multiplier; }},
});

constexpr auto kFields = [] {
    std::array<Field, kSettings.size()> fields{};
    for (std::size_t i = 0; i < kSettings.size(); ++i) {
        fields[i] = kSettings[i].field;
    }
    return fields;
}();

void PreserveResourceSwitches(const std::wstring& path, std::vector<cmm_ini::detail::Edit>& edits) {
    ModConfig current{};
    ReadConfigSnapshot(path, &current);
    const auto preserve = [&](const char* name, const wchar_t* section, const StatConfig& stat) {
        const bool tuning_changed = std::any_of(edits.begin(), edits.end(), [&](const auto& edit) {
            return edit.section == name && edit.key != "Enabled";
        });
        const bool enabled_changed = std::any_of(edits.begin(), edits.end(), [&](const auto& edit) {
            return edit.section == name && edit.key == "Enabled";
        });
        if (tuning_changed && !enabled_changed && !HasExplicitResourceEnable(path, section)) {
            // Legacy INIs infer Enabled from tuning. Preserve the pre-edit switch
            // when the player changed only a multiplier or the passive recovery delay.
            edits.push_back({name, "Enabled", stat.enabled ? "1" : "0"});
        }
    };
    preserve("Health", L"Health", current.health);
    preserve("Stamina", L"Stamina", current.stamina);
    preserve("Spirit", L"Spirit", current.spirit);
}

bool ReadSettings(void* user, cmm_ini::Value* values, std::size_t count) {
    if (count != kSettings.size()) return false;
    const auto& active_ini = *static_cast<const std::wstring*>(user);
    const auto layers = GetConfigMergePaths(active_ini);
    const auto primary = std::find(layers.begin(), layers.end(), active_ini);
    if (primary == layers.end()) return false;
    const std::vector<std::wstring> overrides(std::next(primary), layers.end());

    ModConfig config{};
    if (!ReadMenuConfigSnapshot(layers, &config)) return false;
    const bool health_damage = PackedDamageTraceAvailable();
    const bool health_recovery = PackedHealthRecoveryAvailable();
    const std::array<bool, static_cast<std::size_t>(Route::Count)> route_ready{
        true, health_damage || health_recovery, health_damage, health_recovery,
        PackedStaminaPathAvailable(), PackedSpiritPathAvailable(), PackedSpiritLockoutAvailable(),
        PackedOxygenAvailable(), health_damage, PackedItemGainAvailable() || MenuItemPolicyAvailable(),
        PackedShipHealingAvailable(), PackedMountControlsAvailable()
    };
    for (std::size_t i = 0; i < count; ++i) {
        const auto& setting = kSettings[i];
        const auto& field = setting.field;
        values[i] = {setting.read(config),
            route_ready[static_cast<std::size_t>(setting.route)] &&
                !HasMenuConfigOverride(overrides, field.section, field.ini_key)};
    }
    return true;
}

}  // namespace

bool ServiceCmmSettings(const std::wstring& active_ini) noexcept {
    static bool unavailable = false;
    if (unavailable) return false;
    try {
        static std::wstring config_path = active_ini;
        static cmm_ini::Page page("player-status-modifier-cdal-preview", "Player Status Modifier (CDAL)",
                                  identity::Build, identity::Author, kFields.data(), kFields.size(),
                                  ReadSettings, &config_path, PreserveResourceSwitches);
        return page.Service(active_ini);
    } catch (...) {
        unavailable = true;
        Log("Crimson Mod Menu settings page could not initialize");
        return false;
    }
}

}  // namespace psm
