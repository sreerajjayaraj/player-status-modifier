#pragma once

#include <cdal/cdal.hpp>

namespace psm {
void Disable(cdal::Feature& feature, const std::string& reason);
void InstallPackedActor();
void InstallPackedResources();
void InstallPackedSpiritHudRefresh();
void FlushPackedResourceTrace();
void InstallPackedDamage();
void InstallPackedVehicles();
void InstallPackedStorage();
void InstallPackedReceipts();
void InstallPackedCheckedReceipts();
void InstallPackedDirectShopReceipts();
void PollMenuPolicy(cdal::Feature& feature);
bool ServiceCmmSettings(const std::wstring& active_ini) noexcept;
bool PackedDamageTraceAvailable() noexcept;
bool PackedHealthRecoveryAvailable() noexcept;
bool PackedStaminaPathAvailable() noexcept;
bool PackedSpiritPathAvailable() noexcept;
bool PackedSpiritLockoutAvailable() noexcept;
bool PackedItemGainAvailable() noexcept;
bool MenuItemPolicyAvailable() noexcept;
bool PackedShipHealingAvailable() noexcept;
bool PackedOxygenAvailable() noexcept;
bool PackedMountControlsAvailable() noexcept;
}
