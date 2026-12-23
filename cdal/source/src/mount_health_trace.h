#pragma once

#include <cstdint>

struct cdal_context;

namespace psm {
bool PackedDamageTraceAvailable() noexcept;
bool PackedResourceCommitTraceAvailable() noexcept;
bool PackedStaminaPathAvailable() noexcept;
bool ScaleOwnedMountDamage(cdal_context& ctx, std::uintptr_t verified_dispatch_return) noexcept;
void ObserveOwnedMountEntry(std::uintptr_t owner, std::uintptr_t entry) noexcept;
bool PreserveOwnedMountStamina(std::uintptr_t entry, std::uintptr_t& native_input,
                               bool rate = false, std::uint64_t max_elapsed = 0) noexcept;
void ObserveOwnedMountHpInput(const cdal_context& ctx, std::int64_t request);
void ObserveOwnedMountHpResult(const cdal_context& ctx) noexcept;
void ObserveOwnedMountDeltaInput(const cdal_context& ctx, std::int64_t request);
void ObserveOwnedMountDeltaResult(const cdal_context& ctx, const std::int64_t* native_before) noexcept;
void ObserveOwnedMountStoreInput(const cdal_context& ctx);
void ObserveOwnedMountStoreResult(const cdal_context& ctx) noexcept;
void ObserveMountHpRequest(const cdal_context& ctx, std::uintptr_t dispatch_return,
                           std::uintptr_t apply_return) noexcept;
void ObserveMountDeltaCommit(const cdal_context& ctx, std::int64_t before, std::int64_t after) noexcept;
void ObserveAtagNativeEntry(std::uintptr_t owner, std::uintptr_t entry) noexcept;
void ObserveAtagNativeRate(std::uintptr_t entry, std::int64_t rate, std::uint64_t elapsed) noexcept;
void ObserveAtagNativeBounded(const cdal_context& ctx) noexcept;
void FlushPackedMountHealthTrace();
}
