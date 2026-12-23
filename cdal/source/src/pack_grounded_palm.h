#pragma once

#include <cstdint>

namespace psm {
struct ControlledActor;

void InstallPackedGroundedPalm();
bool GroundedPalmAvailable() noexcept;
void ObservePackedGroundedPalmAction(std::uintptr_t actor) noexcept;

// Called after an authoritative Spirit decrease has committed. Consumes a
// fallback tag only on the original wrapper thread and entry.
bool ObserveGroundedPalmSpiritDebit(const ControlledActor& owner, std::uintptr_t entry) noexcept;

bool ReadPackedSpiritServerEntry(std::uintptr_t entry, ControlledActor& owner) noexcept;
bool ReadPackedSpiritServerBinding(std::uintptr_t& entry, std::uint16_t& selector, ControlledActor& owner) noexcept;
bool ReadPackedSpiritSelector(std::uint16_t selector) noexcept;
}  // namespace psm
