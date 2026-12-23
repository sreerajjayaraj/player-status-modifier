#pragma once

#include <cstdint>

namespace psm {
struct ControlledActor {
    std::uintptr_t user = 0;
    std::uintptr_t actor = 0;
    std::uintptr_t server_actor = 0;
    std::uintptr_t container = 0;
    std::uintptr_t server_container = 0;

    bool operator==(const ControlledActor&) const = default;
};

void InstallPackedActor();
bool PackedActorAvailable() noexcept;
bool ReadControlledActor(ControlledActor& snapshot) noexcept;
bool ReadControlledActorMatch(std::uintptr_t actor, ControlledActor& snapshot) noexcept;
// On a recognized native stat path, prove an authoritative mirror from its
// reciprocal container when the state counter has not captured that actor yet.
bool ReadControlledStatusOwner(std::uintptr_t owner, ControlledActor& snapshot) noexcept;
}
