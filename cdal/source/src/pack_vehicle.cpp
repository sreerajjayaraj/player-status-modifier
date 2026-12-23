#include "features.h"
#include "atag_trace_policy.h"
#include "config.h"
#include "logger.h"
#include "mount_health_policy.h"
#include "mount_health_trace.h"
#include "native_access.h"
#include "pack_actor.h"
#include "pack_damage_policy.h"
#include "pack_vehicle_policy.h"

#include <cdal/hooks.hpp>
#include <cdal/ids.hpp>
#include <immintrin.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>

namespace psm {
namespace {
namespace ids = cdal::ids;
namespace root_gauge = ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge;
using MidHook = cdal::hooks::MidHook;
using vehicle::BoundedValue;

struct PreserveCallbackStatus {
    const DWORD error = GetLastError();
    const unsigned control = _mm_getcsr();
    ~PreserveCallbackStatus() { _mm_setcsr(control); SetLastError(error); }
};

constexpr std::uintptr_t kActorMetadata = 0x88;
constexpr std::uintptr_t kStatusActor = 0x08;
std::uintptr_t g_vehicle_stat_stride = 0;
constexpr std::uint16_t kMaxStatSlots = 512;

struct ActorOffsets {
    std::uintptr_t components = 0;
    std::uintptr_t status = 0;
    std::uintptr_t container = 0;
    std::uintptr_t uid = 0, dead = 0, character_row = 0, entries = 0;
    std::uintptr_t current = 0, maximum = 0, bonus = 0, minimum = 0;

    bool operator==(const ActorOffsets&) const = default;
};

bool ResolveActorOffsets(ActorOffsets& out) {
    const auto components = cdal::value(ids::Actor::Components);
    const auto status = cdal::value(ids::ActorComponents::Status);
    const auto container = cdal::value(ids::CommonStatusActorComponent::StatContainer);
    const auto uid = cdal::value(ids::Actor::Key);
    const auto dead = cdal::value(ids::CommonStatusActorComponent::DeadFlag);
    const auto character_row = cdal::value(ids::CommonStatusActorComponent::CharacterInfoRow);
    const auto entries = cdal::value(ids::StatusComponent::StatEntries);
    const auto current = cdal::value(ids::StatEntry::Current);
    const auto maximum = cdal::value(ids::StatEntry::Max);
    const auto bonus = cdal::value(ids::StatEntry::Overcap);
    const auto minimum = cdal::value(ids::StatEntry::Floor);
    if (!components || !status || !container || !uid || !dead || !character_row || !entries ||
        !current || !maximum || !bonus || !minimum) return false;
    out = {*components, *status, *container, *uid, *dead, *character_row, *entries,
           *current, *maximum, *bonus, *minimum};
    return true;
}

struct ActorStatus {
    std::uintptr_t actor = 0;
    std::uintptr_t components = 0;
    std::uintptr_t marker = 0;
    std::uintptr_t container = 0;
    std::uintptr_t entries = 0;
    std::uint32_t uid = 0;
    std::uint8_t category = 0;

    bool operator==(const ActorStatus&) const = default;
};

bool ReadActorStatus(std::uintptr_t actor, const ActorOffsets& offsets, ActorStatus& out) {
    ActorStatus next{};
    next.actor = actor;
    std::uintptr_t metadata = 0, reciprocal = 0;
    std::uint8_t dead = 0;
    std::uint16_t health_selector = UINT16_MAX;
    if (!ReadField(actor, offsets.uid, next.uid) || !next.uid ||
        !ReadField(actor, kActorMetadata, metadata) || !ReadField(metadata, 1, next.category) ||
        !ReadField(actor, offsets.components, next.components) ||
        !ReadField(next.components, offsets.status, next.marker) ||
        !ReadField(next.marker, kStatusActor, reciprocal) || reciprocal != actor ||
        !ReadField(next.marker, offsets.dead, dead) || dead ||
        !ReadField(next.marker, offsets.container, next.container) ||
        !ReadField(next.container, 0, reciprocal) || reciprocal != next.marker ||
        !ReadField(next.container, offsets.entries, next.entries) ||
        !ReadField(next.entries, 0, health_selector) || health_selector != 0) return false;
    out = next;
    return true;
}

bool ReadBounds(std::uintptr_t entry, const ActorOffsets& offsets, BoundedValue& out) {
    std::int64_t base = 0, bonus = 0;
    if (!ReadField(entry, offsets.current, out.current) || !ReadField(entry, offsets.maximum, base) ||
        !ReadField(entry, offsets.bonus, bonus) || !ReadField(entry, offsets.minimum, out.minimum) ||
        base <= 0 || bonus > INT64_MAX - base) return false;
    out.maximum = base + bonus;
    return out.contains(out.current);
}

struct CachedRow {
    std::uintptr_t manager = 0;
    std::uintptr_t records = 0;
    std::uintptr_t row = 0;
    std::uint32_t count = 0;

    bool operator==(const CachedRow&) const = default;
};

bool ReadCachedRow(std::uintptr_t global, std::uint16_t index, CachedRow& out) {
    return index != UINT16_MAX && ReadField(global, 0, out.manager) &&
        ReadField(out.manager, 0x20, out.count) && index < out.count &&
        ReadField(out.manager, 0x18, out.records) &&
        ReadField(out.records, static_cast<std::uintptr_t>(index) * 0x30 + 0x20, out.row) &&
        out.row >= 0x10000;
}

struct VehicleInfoFields {
    std::uint16_t key = 0;
    std::uint8_t blocked = 0, platform = 0;
    std::uint32_t type = 0;
};

bool ReadVehicleInfo(std::uintptr_t row, VehicleInfoFields& out) noexcept {
    // Both checked native row decoders write these VehicleInfo fields at the same offsets.
    return ReadField(row, 0x00, out.key) && ReadField(row, 0x08, out.blocked) &&
        ReadField(row, 0x0B, out.platform) && ReadField(row, 0x40, out.type);
}

bool ImageData(std::uintptr_t address) {
    const auto image = GetModuleHandleW(nullptr);
    MEMORY_BASIC_INFORMATION info{};
    return address && image && VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) &&
        info.AllocationBase == image && info.Type == MEM_IMAGE && info.State == MEM_COMMIT &&
        !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && !ExecutableImageAddress(image, address);
}

bool ExactVehicleBuild(const char* build) {
    return cdal_build_matched() && cdal::build() == build;
}

bool VehicleCode(std::uintptr_t owner, std::uintptr_t address, std::size_t size) noexcept {
    if (!owner || !address || !size || size > 16 || address > UINTPTR_MAX - size) return false;
    const auto image = GetModuleHandleW(nullptr);
    const auto last = address + size - 1;
    if (!InsideNativeFunction(image, owner, address) || !InsideNativeFunction(image, owner, last)) return false;
    DWORD64 first_image = 0, last_image = 0;
    const auto* first = RtlLookupFunctionEntry(address, &first_image, nullptr);
    const auto* end = RtlLookupFunctionEntry(last, &last_image, nullptr);
    return first && end && first_image == last_image &&
        first->BeginAddress == end->BeginAddress && first->EndAddress == end->EndAddress &&
        StockCodeMatches(address);
}

bool VehicleBytes(std::uintptr_t owner, std::uintptr_t address,
                  std::initializer_list<std::uint8_t> bytes) noexcept {
    if (!VehicleCode(owner, address, bytes.size())) return false;
    std::array<std::uint8_t, 16> original{};
    return cdal_read_original(address, original.data(), bytes.size(), nullptr) == CDAL_OK &&
        std::equal(bytes.begin(), bytes.end(), original.begin());
}

bool MountWitness(std::uintptr_t owner, std::uintptr_t offset,
                  std::initializer_list<std::uint8_t> bytes) noexcept {
    return owner && offset <= UINTPTR_MAX - owner && VehicleBytes(owner, owner + offset, bytes);
}

std::uintptr_t NativeCallTarget(std::uintptr_t owner, std::uintptr_t call) {
    if (!VehicleCode(owner, call, 5)) return 0;
    const auto bytes = cdal::hooks::read_original(call, 5);
    std::int32_t rel32 = 0;
    if (bytes.size() != 5 || bytes[0] != 0xE8) return 0;
    std::memcpy(&rel32, bytes.data() + 1, sizeof(rel32));
    const auto target = call + bytes.size() + rel32;
    return VehicleCode(target, target, 5) ? target : 0;
}

bool NativeCallTargets(std::uintptr_t owner, std::uintptr_t call, std::uintptr_t target) {
    return target && NativeCallTarget(owner, call) == target;
}

bool UnclaimedVehicleCode(std::uintptr_t address) noexcept {
    std::array<std::uint8_t, 16> raw{}, original{};
    std::uint32_t changed = 0;
    return ReadField(address, 0, raw) &&
        cdal_read_original(address, original.data(), original.size(), &changed) == CDAL_OK &&
        !changed && raw == original;
}

bool HookOfficialCode(MidHook& hook, std::uint32_t id, std::uint32_t owner,
                      MidHook::Callback callback, std::string& reason, bool exclusive = false) {
    const auto address = cdal::address(id);
    if (!VehicleCode(cdal::address(owner), address, 5) || (exclusive && !UnclaimedVehicleCode(address))) {
        reason = "public hook's native owner, original instruction span or hook ownership did not verify";
        return false;
    }
    hook = MidHook::create(id, std::move(callback), {"PSM", 0}, &reason);
    return static_cast<bool>(hook);
}

#include "pack_vehicle_ship.h"
#include "pack_atag_trace.h"
#include "pack_vehicle_oxygen.h"

}  // namespace

#include "pack_mount_controls.h"
#include "pack_blackstar_town_trace.h"

bool PackedShipHealingAvailable() noexcept {
    return ship_ready.load(std::memory_order_acquire);
}

bool PackedOxygenAvailable() noexcept {
    return breath_ready.load(std::memory_order_acquire);
}

bool PackedMountControlsAvailable() noexcept {
    return mount_controls_ready.load(std::memory_order_acquire);
}

void InstallPackedVehicles() {
    const auto stride = cdal::value(ids::StatEntry::Stride);
    if (stride && ValidNativeStatStride(*stride)) g_vehicle_stat_stride = *stride;
    InstallShipHealing();
    InstallOxygen();
    InstallMountHealthTrace();
    InstallAtagTrace();
    InstallUnmountedTrace();
    InstallBlackstarVillageSummon();
    InstallBlackstarRoofSummon();
    InstallBlackstarTrace();
    InstallOwnedMountControls();
    InstallBlackstarTownTrace();
}

void ObserveMountHpRequest(const cdal_context& ctx, std::uintptr_t dispatch_return,
                           std::uintptr_t apply_return) noexcept {
    TraceAtagHp(ctx, dispatch_return, apply_return);
    TraceMountHpRequest(ctx, dispatch_return, apply_return);
    TraceUnmountedHpRequest(ctx, dispatch_return, apply_return);
}

void ObserveMountDeltaCommit(const cdal_context& ctx, std::int64_t before, std::int64_t after) noexcept {
    if (KnownAtagEntry(ctx.rsi)) {
        std::uintptr_t caller = 0;
        ReadField(ctx.rsp, 0x38, caller);
        TraceAtagDelta(ctx.rsi, before, after, caller, ctx.rsp);
    }
    TraceMountDeltaCommit(ctx, before, after);
    TraceUnmountedDeltaCommit(ctx, before, after);
}

void ObserveAtagNativeEntry(std::uintptr_t owner, std::uintptr_t entry) noexcept {
    TraceAtagEntry(owner, entry);
}

void ObserveAtagNativeRate(std::uintptr_t entry, std::int64_t rate, std::uint64_t elapsed) noexcept {
    TraceAtagRate(entry, rate, elapsed);
}

void ObserveAtagNativeBounded(const cdal_context& ctx) noexcept {
    TraceAtagBounded(ctx);
}

namespace {
void FlushMountResourceQueue(MountSettlementQueue& queue, const char* what) {
    std::array<MtEvent, kMountSettlementSeries * kMountSettlementLines> samples{};
    std::size_t count = 0;
    unsigned dropped = 0;
    {
        std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
        if (!lock) return;
        count = std::exchange(queue.count, 0);
        std::copy_n(queue.events.begin(), count, samples.begin());
        dropped = std::exchange(queue.new_series_dropped, 0);
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto& event = samples[i];
        char after[24]{};
        char seat_detail[224]{};
        const bool settled = event.evidence == MountEvidence::Settlement;
        if (settled) std::snprintf(after, sizeof(after), "%lld", static_cast<long long>(event.after));
        if (event.kind == Kind::Blackstar && (event.evidence == MountEvidence::Dismount ||
            event.evidence == MountEvidence::DismountRefused)) {
            const auto& seat = event.blackstar_seat;
            std::snprintf(seat_detail, sizeof(seat_detail),
                " vehicle_enabled=%d driver_uid=%u driver_actor=%p driver_state=%s client_ride_uid=%lld server_ride_uid=%lld",
                seat.enabled, seat.driver_uid, reinterpret_cast<void*>(seat.driver_actor), seat.driver_state,
                static_cast<long long>(seat.client_ride_uid), static_cast<long long>(seat.server_ride_uid));
        }
        Log("mount-health: %s kind=%s seat=%s subject=%s stat=%s realm=%s "
            "tx=%llu tick=%llu ride=%u rider=%u actor_uid=%u char=%u vehicle=%u registration=%llu "
            "owner_uid=%u ownership=%s entry=%p selector=%u op=%s caller=0x%llX forced=%d source=%s "
            "requested=%lld applied=%lld before=%lld after=%s native_status=%lld series_limit=%d max_elapsed=%llu%s",
            event.stage, MountKindName(event.kind), event.detail, event.subject, event.stat, event.server ? "server" : "client",
            static_cast<unsigned long long>(event.transaction), static_cast<unsigned long long>(event.tick),
            event.ride, event.rider, event.actor_uid, event.character, event.vehicle,
            static_cast<unsigned long long>(event.registration), event.membership_uid, event.ownership,
            reinterpret_cast<void*>(event.entry), event.selector, event.operation,
            static_cast<unsigned long long>(event.caller), event.forced, event.source,
            static_cast<long long>(event.request), static_cast<long long>(event.applied),
            static_cast<long long>(event.before), settled ? after : "unobserved",
            static_cast<long long>(event.native_status), event.settlement_limit,
            static_cast<unsigned long long>(event.elapsed), seat_detail);
    }
    if (dropped) Log("mount-health: %s series limit omitted %u observations", what, dropped);
}
}

void FlushPackedMountHealthTrace() {
    if (!mount_trace_ready.load(std::memory_order_acquire)) return;
    const bool resource_trace = MountSettlementRequested();
    std::array<MtEvent, kMountTraceCapacity> events{};
    std::size_t count = 0;
    unsigned dropped = 0, pairs_dropped = 0;
    bool heartbeat = false;
    {
        std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
        if (!lock) return;
        if (mount_binding.generation && GetTickCount64() - mount_binding.seen > kRideSampleLifetime) {
            ClearMountBinding("ride sample expired");
        }
        const auto now = GetTickCount64();
        if (resource_trace) ObserveRecentMountDismounts(now);
        if (atag_ride.generation && now - atag_ride.seen > kAtagEvidenceLifetime) {
            ClearAtagRide("A.T.A.G. evidence expired");
        }
        if (mount_heartbeats < 32 && now >= next_mount_heartbeat) {
            ++mount_heartbeats;
            next_mount_heartbeat = now + 30000;
            heartbeat = true;
        }
        count = std::exchange(mount_event_count, 0);
        std::copy_n(mount_events.begin(), count, events.begin());
        dropped = std::exchange(mount_generation_drops, 0);
        pairs_dropped = std::exchange(mount_health_pair_drops, 0);
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto& event = events[i];
        Log("mount-health: %s kind=%s gen=%llu tx=%llu tick=%llu subject=%s stat=%s rider=%u ride=%u "
            "hud_uid=%u link_uid=%u actor_uid=%u char=%u vehicle=%u ordinal=%u realm=%s "
            "actor=%p owner=%p entry=%p selector=%u skill=%u caller=0x%llX forced=%d source=%s "
            "before=%lld after_or_candidate=%lld native_request=%lld elapsed=%llu op=%s native_owner_uid=%u "
            "mercenary_no=%llu ownership=%s native_status=%lld route=%s",
            event.stage, MountKindName(event.kind), static_cast<unsigned long long>(event.generation),
            static_cast<unsigned long long>(event.transaction), static_cast<unsigned long long>(event.tick),
            event.subject, event.stat, event.rider, event.ride, event.hud_uid, event.link_uid, event.actor_uid,
            event.character, event.vehicle, event.ordinal, event.server ? "server" : "client",
            reinterpret_cast<void*>(event.actor), reinterpret_cast<void*>(event.owner),
            reinterpret_cast<void*>(event.entry), event.selector, event.skill,
            static_cast<unsigned long long>(event.caller), event.forced,
            event.source, static_cast<long long>(event.before), static_cast<long long>(event.after),
            static_cast<long long>(event.request), static_cast<unsigned long long>(event.elapsed),
            event.operation, event.membership_uid, static_cast<unsigned long long>(event.registration),
            event.ownership, static_cast<long long>(event.native_status), event.detail);
    }
    FlushMountResourceQueue(mount_settlements, "settlement");
    FlushMountResourceQueue(mount_evidence, "policy and readback");
    if (dropped || pairs_dropped) {
        Log("mount-health: trace limits omitted %u ordinary observations and %u complete Health pairs", dropped, pairs_dropped);
    }
    if (heartbeat) {
        Log("mount-health: observation counts mounted=%llu unridden=%llu vehicle-row=%llu health-query=%llu "
            "skill-owner-call=%llu skill-driver-call=%llu unmounted-reserve=%llu unmounted-target=%llu",
            static_cast<unsigned long long>(mount_attempts[0].load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(mount_attempts[1].load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(mount_attempts[2].load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(mount_attempts[3].load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(atag_skill_calls[0].load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(atag_skill_calls[1].load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(unmounted_reserve_calls.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(unmounted_named_targets.load(std::memory_order_relaxed)));
    }
}
}  // namespace psm
