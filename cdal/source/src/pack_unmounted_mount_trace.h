// Shares the vehicle stat callbacks and their deferred event queue.
namespace reserved_mount = ids::ClientFrameEventCallMercenaryReservedSlot;

constexpr ULONGLONG kUnmountedSampleLifetime = 15000;

struct UnmountedIdentity {
    MountBank bank{};
    ControlledActor player{};
    MountOwner membership{};
    std::uintptr_t world = 0;
    std::uint32_t character = 0, player_uid = 0;
    std::uint16_t ordinal = UINT16_MAX;
    Kind kind = Kind::Other;
    bool owned_record = false;
    bool operator==(const UnmountedIdentity&) const = default;
};

struct UnmountedSample {
    UnmountedIdentity identity{};
    PendingDirectWrite pending{};
    std::uint64_t generation = 0, seen = 0;
    unsigned events = 0, pairs = 0;
    bool query_reported = false;
};

std::atomic<bool> unmounted_trace_ready{false};
std::atomic<std::uint64_t> unmounted_reserve_calls{0}, unmounted_named_targets{0};
std::uintptr_t unmounted_client_normal = 0, unmounted_client_child = 0;
std::array<UnmountedSample, 8> unmounted_samples{};
std::array<std::atomic<std::uintptr_t>, 8> unmounted_entries{};
std::array<MountRefusal, 48> unmounted_refusals{};
std::size_t unmounted_refusal_count = 0;
unsigned unmounted_reserve_logs = 0;
thread_local NativeMountRequest unmounted_request{};
std::atomic<bool> blackstar_village_ready{false};
// The release store to blackstar_village_ready publishes this selection.
// In the expanded frame EBX holds a row sentinel. The actor is saved at RBP-0x40.
bool blackstar_frame_actor = false;
std::atomic<bool> blackstar_roof_ready{false};
std::atomic<bool> blackstar_placement_ready{false};
std::uintptr_t blackstar_roof_error = 0;
std::uintptr_t blackstar_indoor_error = 0, blackstar_region_error = 0;
unsigned blackstar_village_logs = 0;
unsigned blackstar_roof_logs = 0;
constexpr std::uint64_t kBlackstarRoofLogLimit = 48;
std::atomic<std::uint64_t> blackstar_roof_attempts{0};
thread_local vehicle::BlackstarSummonSelection blackstar_summon_selection{};
thread_local vehicle::BlackstarPlacementTrace blackstar_placement_trace{};

Kind UnmountedKind(std::uint32_t character) noexcept {
    switch (character) {
    case 1003917: return Kind::WhiteBear;
    case 1003918:
    case 1000392: return Kind::SilverFang;
    case 1000799: return Kind::Blackstar;
    case 1004233: return Kind::Wyvern;
    default: return Kind::Other;
    }
}

Kind ReadUnmountedCharacter(std::uint16_t ordinal, std::uint32_t& key) noexcept {
    CachedRow row{};
    return ReadCachedRow(ship_addresses.characters, ordinal, row) && ReadField(row.row, 0, key)
        ? UnmountedKind(key) : Kind::Other;
}

#include "pack_blackstar_trace.h"

constexpr char kMissingMountOwner[] = "summon-owner-uid-unavailable";
constexpr char kMissingMercenaryNumber[] = "mercenary-number-unverified";

const char* ResolveUnmountedOwnership(UnmountedIdentity& identity, const char* reason) noexcept {
    if ((reason == kMissingMountOwner || reason == kMissingMercenaryNumber) &&
        MatchBlackstarOwnedRecord(identity)) return nullptr;
    return reason;
}

bool ReadUnmountedPlayerRide(const ActorStatus& player, std::uint32_t& ride_uid) noexcept {
    std::uintptr_t vehicle = 0, record = 0;
    return ReadField(player.components, kVehicleComponent, vehicle) &&
        (!vehicle || (ReadField(vehicle, kCurrentRideRecord, record) &&
                      (!record || ReadField(record, kRideRecordUid, ride_uid))));
}

const char* InspectUnmountedHealth(std::uintptr_t owner, std::uintptr_t entry,
                                  UnmountedIdentity& out) noexcept {
    const auto& offsets = ship_addresses.offsets;
    auto& actor = out.bank.actor;
    std::uintptr_t marker = 0, target = 0, vtable = 0;
    if (!ReadField(owner, 0, marker) || !ReadField(marker, kStatusActor, target) ||
        !ReadField(marker, offsets.character_row, out.ordinal)) return "";
    out.kind = ReadUnmountedCharacter(out.ordinal, out.character);
    if (out.kind == Kind::Other) return "";
    if (!ReadActorStatus(target, offsets, actor) || actor.marker != marker ||
        actor.container != owner || actor.entries != entry) {
        actor.actor = target;
        ReadField(target, offsets.uid, actor.uid);
        return "reciprocal-health-entry-mismatch";
    }
    out.bank.server = IsServerRideActor(actor.actor);
    if (!out.bank.server && (!ReadField(actor.actor, 0, vtable) ||
        (vtable != unmounted_client_normal && vtable != unmounted_client_child))) return "actor-realm-unverified";
    if (!ReadField(mount_trace_world, 0, out.world) || !out.world || !ReadControlledActor(out.player)) {
        return "world-or-controlled-actor-unavailable";
    }
    ActorStatus player{};
    if (target == out.player.actor || target == out.player.server_actor || owner == out.player.container ||
        owner == out.player.server_container || !ReadActorStatus(out.player.actor, offsets, player) ||
        player.container != out.player.container || actor.uid == player.uid) return "controlled-health-identity-mismatch";
    out.player_uid = player.uid;
    std::uint32_t ride_uid = 0;
    Vessel ride{};
    ride.components = actor.components;
    if (!ReadUnmountedPlayerRide(player, ride_uid) || !ReadMountOwner(ride, out.membership)) {
        return "native-ride-or-membership-unreadable";
    }
    if (ride_uid == actor.uid || out.membership.seat_active) return "actor-has-active-rider";
    if (!out.membership.owner) return kMissingMountOwner;
    if (out.membership.owner != player.uid) return "summon-owner-uid-mismatch";
    if (!out.membership.registration || out.membership.registration == UINT64_MAX) return kMissingMercenaryNumber;
    return nullptr;
}

MtEvent UnmountedEvent(const char* stage, const char* detail, const UnmountedIdentity& identity) noexcept {
    const auto& actor = identity.bank.actor;
    MtEvent event{};
    event.stage = stage;
    event.detail = detail;
    event.kind = identity.kind;
    event.ride = event.actor_uid = actor.uid;
    event.rider = identity.player_uid;
    event.character = identity.character;
    event.ordinal = identity.ordinal;
    event.actor = actor.actor;
    event.owner = actor.container;
    event.entry = actor.entries;
    event.server = identity.bank.server;
    event.membership_uid = identity.membership.owner;
    event.registration = identity.membership.registration;
    event.ownership = identity.owned_record ? "native-owned-record" :
        identity.membership.owner ? "actor-membership" : "-";
    return event;
}

void RefuseUnmounted(const UnmountedIdentity& identity, const char* reason) noexcept {
    const auto uid = identity.bank.actor.uid;
    if (!uid || unmounted_refusal_count == unmounted_refusals.size()) return;
    for (std::size_t i = 0; i < unmounted_refusal_count; ++i) {
        if (unmounted_refusals[i].uid == uid && unmounted_refusals[i].reason == reason) return;
    }
    unmounted_refusals[unmounted_refusal_count++] = {uid, reason};
    QueueMountEvent(UnmountedEvent("unmounted-refused", reason, identity));
}

void QueueUnmounted(UnmountedSample& sample, MtEvent event) noexcept {
    if (sample.events >= 24) return;
    ++sample.events;
    event.generation = sample.generation;
    QueueMountEvent(event);
}

UnmountedSample& RememberUnmounted(const UnmountedIdentity& identity, const char* route) noexcept {
    const auto now = GetTickCount64();
    std::size_t index = 0;
    for (std::size_t i = 0; i < unmounted_samples.size(); ++i) {
        auto& sample = unmounted_samples[i];
        if (sample.identity.bank.actor.entries == identity.bank.actor.entries) {
            if (sample.identity == identity && now - sample.seen <= kUnmountedSampleLifetime) {
                sample.seen = now;
                return sample;
            }
            index = i;
            break;
        }
        if (sample.seen < unmounted_samples[index].seen) index = i;
    }
    auto& sample = unmounted_samples[index];
    sample = {};
    sample.identity = identity;
    sample.generation = ++mount_generation;
    sample.seen = now;
    unmounted_entries[index].store(identity.bank.actor.entries, std::memory_order_release);
    QueueUnmounted(sample, UnmountedEvent("unmounted-health-bound", route, identity));
    return sample;
}

bool KnownUnmountedEntry(std::uintptr_t entry) noexcept {
    return entry && std::any_of(unmounted_entries.begin(), unmounted_entries.end(), [entry](const auto& known) {
        return known.load(std::memory_order_acquire) == entry;
    });
}

UnmountedSample* CurrentUnmounted(std::uintptr_t entry) noexcept {
    for (std::size_t i = 0; i < unmounted_samples.size(); ++i) {
        auto& sample = unmounted_samples[i];
        if (sample.identity.bank.actor.entries != entry) continue;
        UnmountedIdentity current{};
        const auto reason = ResolveUnmountedOwnership(current,
            InspectUnmountedHealth(sample.identity.bank.actor.container, entry, current));
        if (!reason && current == sample.identity && GetTickCount64() - sample.seen <= kUnmountedSampleLifetime) {
            return &sample;
        }
        QueueUnmounted(sample, UnmountedEvent("unmounted-invalidated",
            reason && *reason ? reason : "actor-ownership-world-or-sample-changed", sample.identity));
        unmounted_entries[i].store(0, std::memory_order_release);
        sample = {};
        break;
    }
    return nullptr;
}

void TraceUnmountedHealthQuery(const cdal_context& ctx) noexcept {
    if (!unmounted_trace_ready.load(std::memory_order_acquire) || static_cast<std::uint16_t>(ctx.rbx)) return;
    UnmountedIdentity identity{};
    auto reason = InspectUnmountedHealth(ctx.rsi, ctx.rax, identity);
    if (identity.kind == Kind::Other) return;
    unmounted_named_targets.fetch_add(1, std::memory_order_relaxed);
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    reason = ResolveUnmountedOwnership(identity, reason);
    if (reason) {
        if (KnownUnmountedEntry(ctx.rax)) CurrentUnmounted(ctx.rax);
        RefuseUnmounted(identity, reason);
        return;
    }
    auto& sample = RememberUnmounted(identity, "native typed Health lookup");
    if (sample.query_reported && !sample.pending.event.transaction) return;
    std::uint64_t sequence = 0, sequence_after = 0;
    std::int64_t value = 0;
    if (!ReadField(ctx.rax, 0x48, sequence) ||
        !ReadField(ctx.rax, ship_addresses.offsets.current, value) ||
        !ReadField(ctx.rax, 0x48, sequence_after) || sequence_after != sequence) return;
    if (!sample.query_reported) {
        sample.query_reported = true;
        auto event = UnmountedEvent("unmounted-health-query", "native typed lookup", identity);
        event.before = event.after = value;
        QueueUnmounted(sample, event);
    }
    if (!sample.pending.event.transaction) return;
    const auto check = mount_health::CheckReadback(sample.pending.sequence, sequence, value,
                                                  sample.pending.event.after);
    if (check == Readback::Waiting) return;
    const auto request = std::exchange(sample.pending, {}).event;
    auto event = request;
    event.stage = check == Readback::Confirmed ? "unmounted-bounded-readback-confirmed"
                                               : "unmounted-bounded-readback-ambiguous";
    event.after = value;
    QueueMountHealthPair(request, event, sample.pairs);
}

void TraceUnmountedHpRequest(const cdal_context& ctx, std::uintptr_t dispatch_return,
                             std::uintptr_t apply_return) noexcept {
    if (!unmounted_trace_ready.load(std::memory_order_acquire) || ctx.rsp < 0x10008 ||
        static_cast<std::uint16_t>(ctx.rsi) || static_cast<std::uint16_t>(ctx.r13)) return;
    const auto delta = std::bit_cast<std::int64_t>(ctx.rdi);
    if (delta >= 0) return;
    UnmountedIdentity identity{};
    auto reason = InspectUnmountedHealth(ctx.rbx, ctx.rax, identity);
    if (identity.kind == Kind::Other) return;
    unmounted_named_targets.fetch_add(1, std::memory_order_relaxed);
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    reason = ResolveUnmountedOwnership(identity, reason);
    if (reason) {
        RefuseUnmounted(identity, reason);
        return;
    }
    std::uintptr_t caller = 0, owner = 0, source = 0;
    std::uint8_t forced = 0;
    std::int64_t before = 0;
    if (!ReadField(ctx.rbp, 0x118, caller) || !ReadField(ctx.rbp, 0x120, owner) || owner != ctx.rbx ||
        !ReadField(ctx.rbp, 0x138, source) || !ReadField(ctx.rbp, 0x150, forced) ||
        !ReadField(ctx.rax, ship_addresses.offsets.current, before) ||
        before != std::bit_cast<std::int64_t>(ctx.r14) || !apply_return) return;
    const auto caller_rva = GameCallerRva(caller);
    if (!caller_rva) return;
    auto& sample = RememberUnmounted(identity, "prepared HP worker entry");
    auto event = UnmountedEvent("unmounted-hp-request",
        caller == dispatch_return ? "stat dispatcher" : "direct HP worker", identity);
    event.transaction = ++mount_transaction;
    event.tick = GetTickCount64();
    event.generation = sample.generation;
    event.caller = caller_rva;
    event.forced = forced;
    event.source = !source ? "null" : source == identity.bank.actor.actor ? "self" : "present";
    event.before = event.after = before;
    event.request = delta;
    unmounted_request = {event, ctx.rsp - sizeof(std::uintptr_t), apply_return};
}

void TraceUnmountedDeltaCommit(const cdal_context& ctx, std::int64_t before, std::int64_t after) noexcept {
    if (before == after || !KnownUnmountedEntry(ctx.rsi)) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    auto* sample = lock ? CurrentUnmounted(ctx.rsi) : nullptr;
    if (!sample) return;
    if (after < before && unmounted_request.event.before == before &&
        MountRequestFrameMatches(unmounted_request, ctx.rsp, ctx.rsi, sample->generation)) {
        const auto request = std::exchange(unmounted_request, {}).event;
        auto event = request;
        event.stage = "unmounted-hp-committed";
        event.after = after;
        QueueMountHealthPair(request, event, sample->pairs);
        return;
    }
    auto event = UnmountedEvent("unmounted-delta-committed", "typed stat delta, cause unresolved", sample->identity);
    std::uintptr_t caller = 0;
    if (ReadField(ctx.rsp, 0x38, caller)) event.caller = GameCallerRva(caller);
    event.before = before;
    event.after = after;
    QueueUnmounted(*sample, event);
}

void TraceUnmountedBoundedWrite(const cdal_context& ctx) noexcept {
    if (!KnownUnmountedEntry(ctx.rdi)) return;
    std::uintptr_t caller = 0;
    if (!ReadField(ctx.rsp, 0x68, caller) || caller == mount_delta_return) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    auto* sample = lock ? CurrentUnmounted(ctx.rdi) : nullptr;
    std::uint64_t sequence = 0;
    std::int64_t before = 0;
    const auto candidate = std::bit_cast<std::int64_t>(ctx.rbx);
    if (!sample || !ReadField(ctx.rdi, ship_addresses.offsets.current, before) || before == candidate ||
        !ReadField(ctx.rdi, 0x48, sequence)) return;
    auto event = UnmountedEvent("unmounted-bounded-request", "setter request, cause unresolved", sample->identity);
    event.transaction = ++mount_transaction;
    event.tick = GetTickCount64();
    event.generation = sample->generation;
    event.caller = GameCallerRva(caller);
    event.before = before;
    event.after = candidate;
    event.request = std::bit_cast<std::int64_t>(ctx.r8);
    sample->pending = {event, sequence};
}

void ObserveUnmountedReserve(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    if (!unmounted_trace_ready.load(std::memory_order_acquire)) return;
    blackstar_summon_selection = {};
    blackstar_placement_trace = {};
    unmounted_reserve_calls.fetch_add(1, std::memory_order_relaxed);
    UnmountedIdentity evidence{};
    evidence.ordinal = static_cast<std::uint16_t>(ctx.rsi);
    evidence.kind = ReadUnmountedCharacter(evidence.ordinal, evidence.character);
    if (evidence.kind == Kind::Other) return;
    std::uintptr_t linked_owner = 0;
    std::uint16_t row = UINT16_MAX;
    if (!ReadField(ctx.rsp, 0x58, linked_owner) || !ReadControlledActor(evidence.player) ||
        (linked_owner != evidence.player.actor && linked_owner != evidence.player.server_actor) ||
        !ReadField(linked_owner, ship_addresses.offsets.uid, evidence.player_uid) || !evidence.player_uid ||
        !ReadField(ctx.r14, 0x24, row) || row != evidence.ordinal ||
        !ReadField(ctx.r14, 0x28, evidence.membership.registration) ||
        evidence.membership.registration != ctx.rdi ||
        !evidence.membership.registration || evidence.membership.registration == UINT64_MAX) return;
    // The native summon checks can run before the selected record has an actor UID.
    if (evidence.kind == Kind::Blackstar && (blackstar_village_ready.load(std::memory_order_acquire) ||
                                            blackstar_roof_ready.load(std::memory_order_acquire))) {
        blackstar_summon_selection = {ctx.rbp, linked_owner, evidence.membership.registration, evidence.ordinal};
    }
    if (!ReadField(ctx.r14, 0x50, evidence.bank.actor.uid) || !evidence.bank.actor.uid) return;
    evidence.membership.owner = evidence.player_uid;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    if (unmounted_reserve_logs < 32) {
        ++unmounted_reserve_logs;
        QueueMountEvent(UnmountedEvent("unmounted-reserve-record", "native owned record before actor resolution", evidence));
    }
    if (evidence.kind == Kind::Blackstar) {
        BlackstarRecord record{};
        if (ReadBlackstarRecord(linked_owner, ctx.r14, record)) {
            ObserveBlackstarRecord(record, "reserved-slot owned record before actor resolution");
        }
    }
}

bool ReadBlackstarSummonEvidence(const vehicle::BlackstarSummonSelection& selected,
                                UnmountedIdentity& evidence) noexcept {
    evidence.ordinal = selected.character_row;
    evidence.kind = ReadUnmountedCharacter(evidence.ordinal, evidence.character);
    if (evidence.kind != Kind::Blackstar || !ReadControlledActor(evidence.player) ||
        (selected.owner != evidence.player.actor && selected.owner != evidence.player.server_actor) ||
        !ReadField(selected.owner, ship_addresses.offsets.uid, evidence.player_uid) || !evidence.player_uid) return false;
    evidence.membership.registration = selected.registration;
    evidence.membership.owner = evidence.player_uid;
    return true;
}

void ApplyBlackstarVillageSummon(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    if (!blackstar_village_ready.load(std::memory_order_acquire)) return;
    const auto selected = blackstar_summon_selection;
    if (!selected.frame || ctx.rbp != selected.frame) return;
    std::uintptr_t actor = ctx.rbx;
    if (blackstar_frame_actor &&
        (ctx.rbp < 0x10040 || !ReadField(ctx.rbp - 0x40, 0, actor))) return;
    const auto flags = vehicle::BlackstarVillageBranchFlags(ctx.rflags, static_cast<std::uint8_t>(ctx.rax),
        selected, {ctx.rbp, actor, ctx.rdi, static_cast<std::uint16_t>(ctx.rsi)});
    if (flags == ctx.rflags) return;
    const auto config = GetConfig();
    if (!config.general.enabled || !config.dragon_limit.village_summon) return;

    UnmountedIdentity evidence{};
    std::uintptr_t reserve_owner = 0;
    if (!ReadField(ctx.rsp, 0x58, reserve_owner) || reserve_owner != selected.owner ||
        !ReadBlackstarSummonEvidence(selected, evidence)) return;

    ctx.rflags = flags;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (lock && blackstar_village_logs < 24) {
        ++blackstar_village_logs;
        QueueMountEvent(UnmountedEvent("blackstar-village-summon", "native village check continued", evidence));
    }
}

const char* BlackstarSummonResultName(std::uint32_t result) noexcept {
    if (!result) return "none";
    std::uint32_t named = 0;
    if (blackstar_indoor_error && ReadField(blackstar_indoor_error, 0, named) && result == named) return "indoor";
    if (blackstar_roof_error && ReadField(blackstar_roof_error, 0, named) && result == named) return "roof";
    if (blackstar_region_error && ReadField(blackstar_region_error, 0, named) && result == named) return "region";
    return "other";
}

void ObserveBlackstarPlacementResult(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    if (!blackstar_placement_ready.load(std::memory_order_acquire) ||
        blackstar_placement_trace.selected.frame != ctx.rbp) return;
    const auto trace = std::exchange(blackstar_placement_trace, {});
    std::uintptr_t owner = 0;
    std::uint32_t result = 0;
    UnmountedIdentity evidence{};
    if (!ReadField(ctx.rsp, 0x58, owner) ||
        !trace.MatchesPlacement({ctx.rbp, owner, ctx.rdi, static_cast<std::uint16_t>(ctx.rsi)}) ||
        !ReadField(ctx.rbp, 0x180, result) || !ReadBlackstarSummonEvidence(trace.selected, evidence)) return;
    Log("mount-health: blackstar-placement-result attempt=%llu owner_uid=%u registration=%llu first=%u result=%u reason=%s",
        static_cast<unsigned long long>(trace.attempt), evidence.player_uid,
        static_cast<unsigned long long>(trace.selected.registration), trace.first_result, result,
        BlackstarSummonResultName(result));
}

void ApplyBlackstarRoofSummon(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    if (!blackstar_roof_ready.load(std::memory_order_acquire) ||
        blackstar_summon_selection.frame != ctx.rbp) return;
    const auto selected = std::exchange(blackstar_summon_selection, {});
    const auto native_error = static_cast<std::uint32_t>(ctx.rbx);
    std::uint32_t stored_error = 0;
    std::uintptr_t reserve_owner = 0;
    if (!ReadField(ctx.rbp, 0x180, stored_error) || stored_error != native_error ||
        !ReadField(ctx.rsp, 0x58, reserve_owner)) return;
    const vehicle::BlackstarSummonSelection current{ctx.rbp, reserve_owner, ctx.rdi,
                                                    static_cast<std::uint16_t>(ctx.rsi)};
    UnmountedIdentity evidence{};
    if (!vehicle::MatchesBlackstarSelection(selected, current) ||
        !ReadBlackstarSummonEvidence(selected, evidence)) return;
    const auto config = GetConfig();
    const bool enabled = config.general.enabled && config.dragon_limit.roof_summon_experimental;
    std::uint32_t roof_error = 0;
    const auto continuation = enabled && ReadField(blackstar_roof_error, 0, roof_error)
        ? vehicle::BlackstarRoofGateResult(native_error, roof_error, selected, current) : native_error;

    const auto attempt = blackstar_roof_attempts.fetch_add(1, std::memory_order_relaxed) + 1;
    if (attempt <= kBlackstarRoofLogLimit) {
        Log("mount-health: blackstar-roof-gate attempt=%llu owner_uid=%u registration=%llu enabled=%d first=%u reason=%s continuation=%u",
            static_cast<unsigned long long>(attempt), evidence.player_uid,
            static_cast<unsigned long long>(selected.registration), enabled ? 1 : 0, native_error,
            BlackstarSummonResultName(native_error), continuation);
        if (!continuation && blackstar_placement_ready.load(std::memory_order_acquire)) {
            blackstar_placement_trace = {selected, attempt, native_error, continuation};
        }
    }
    if (native_error == continuation) return;

    // The native TEST uses EBX. The placement worker independently overwrites the frame's output.
    ctx.rbx = 0;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (lock && blackstar_roof_logs < 24) {
        ++blackstar_roof_logs;
        QueueMountEvent(UnmountedEvent("blackstar-roof-summon", "native roof check continued to placement", evidence));
    }
}

// Infer the known frame from the exact CDAL owner and continuation.
constexpr std::uint8_t ReserveFrameSlot(bool exact, std::uintptr_t owner, std::uintptr_t site) noexcept {
    if (!exact || !owner || site <= owner) return 0;
    switch (site - owner) {
    case 0x284: return 0xA8;
    case 0x285: return 0x88;
    default: return 0;
    }
}

void InstallUnmountedTrace() {
    cdal::Feature unmounted_health_feature{"PSM", "Unmounted mount Health diagnostic"};
    std::string reason;
    if (!unmounted_health_feature.require({ids::ClientFrameEventCallMercenaryReservedSlot::Slot1, ids::ClientFrameEventCallMercenaryReservedSlot::Slot1_AfterSpawn,
        ids::pa::ClientNormalInGameActor::vftable, ids::pa::ClientChildOnlyInGameActor::vftable,
        ids::ReadLockScope::Acquire, ids::pa::ClientActorManager::Slot5}, &reason)) {
        Disable(unmounted_health_feature, reason);
        return;
    }
    if (!mount_trace_ready.load(std::memory_order_acquire)) {
        Disable(unmounted_health_feature, "verified mount identity and Health callbacks unavailable");
        return;
    }
    const auto owner = cdal::address(reserved_mount::Slot1);
    const auto site = cdal::address(reserved_mount::Slot1_AfterSpawn);
    const auto frame_slot = ReserveFrameSlot(cdal_build_matched(), owner, site);
    if (!frame_slot) {
        Disable(unmounted_health_feature, "unknown reserve frame for CDAL owner and continuation");
        return;
    }
    const auto reserve_result_offset = site - owner;
    const auto lock = cdal::address(ids::ReadLockScope::Acquire);
    const auto lookup = cdal::address(ids::pa::ClientActorManager::Slot5);
    unmounted_client_normal = cdal::address(ids::pa::ClientNormalInGameActor::vftable);
    unmounted_client_child = cdal::address(ids::pa::ClientChildOnlyInGameActor::vftable);
    if (!ImageData(unmounted_client_normal) || !ImageData(unmounted_client_child) ||
        !lock || !lookup ||
        !MountWitness(owner, 0x15, {0x48,0x8d,0xac,0x24,0xe0,0xfe,0xff,0xff,
                                       0x48,0x81,0xec,0x20,0x02,0,0}) ||
        !MountWitness(owner, 0x78, {0x48,0x8d,0x54,0x24,0x50}) || // Owner scope result, actor at RSP+0x58.
        !MountWitness(owner, 0x133, {0x48,0x8b,0x88,0x18,0x01,0,0,0x8b,0x59,0x18}) ||
        !MountWitness(owner, 0x151, {0x3b,0x58,0x60}) ||
        !MountWitness(owner, reserve_result_offset - 0x18, {0x4c,0x8b,0xf0,0x0f,0xb7,0x70,0x24,0x48,0x8b,0x78,0x28}) ||
        !MountWitness(owner, reserve_result_offset, {0x45,0x8b,0x76,0x50,0x48,0x8b,0x4d,
                     frame_slot,0x48,0x8b,0x01,0xb2,0x01,0xff,0x50,0x20}) ||
        !NativeCallTargets(owner, site - 0x2E, lock) ||
        !NativeCallTargets(owner, site + 0x22, lookup)) {
        Disable(unmounted_health_feature, "native reserve ownership instructions did not verify");
        return;
    }
    auto hook = std::make_unique<MidHook>();
    if (!HookOfficialCode(*hook, reserved_mount::Slot1_AfterSpawn, reserved_mount::Slot1,
                          ObserveUnmountedReserve, reason)) {
        Disable(unmounted_health_feature, reason);
        return;
    }
    hook.release();
    unmounted_trace_ready.store(true, std::memory_order_release);
    unmounted_health_feature.on();
    Log("mount-health: read-only unmounted ownership and Health diagnostic ready for White Bear, Silver Fang, Blackstar and registered Wyvern");
}

void InstallBlackstarVillageSummon() {
    cdal::Feature blackstar_village_feature{"PSM", "Blackstar village summon"};
    std::string reason;
    if (!blackstar_village_feature.require({ids::DragonSummon::VillageRestrict_Branch,
        ids::ClientFrameEventCallMercenaryReservedSlot::Slot1, ids::ClientFrameEventCallMercenaryReservedSlot::Slot1_AfterSpawn,
        ids::CharacterInfoManager::sInstance, ids::Actor::Key}, &reason)) {
        Disable(blackstar_village_feature, reason);
        return;
    }
    const auto owner = cdal::address(reserved_mount::Slot1);
    const auto branch = cdal::address(ids::DragonSummon::VillageRestrict_Branch);
    const bool reserved = unmounted_trace_ready.load(std::memory_order_acquire) && owner &&
        cdal_build_matched() && branch > owner;
    const bool legacy = reserved && branch - owner == 0x7DB &&
        cdal::address(reserved_mount::Slot1_AfterSpawn) == owner + 0x285 &&
        MountWitness(owner, 0x3E, {0x48,0x8b,0x38,0x48,0x89,0x7d,0x80}) &&
        MountWitness(owner, 0x4F5, {0x48,0x8b,0x5d,0x80}) &&
        MountWitness(owner, 0x575, {0x48,0x8b,0x5d,0x80}) &&
        MountWitness(owner, 0x65C, {0x48,0x8b,0x5d,0x80}) &&
        MountWitness(owner, 0x6C9, {0x81,0xfe,0xff,0xff,0x00,0x00}) &&
        MountWitness(owner, 0x7D3, {0xff,0x90,0xb0,0x02,0x00,0x00,0x84,0xc0,0x0f,0x84,0xe8,0xfe,0xff,0xff}) &&
        MountWitness(owner, 0x7E1, {0x45,0x89,0x7d,0x00});
    // Both JE paths rejoin the row validation. Check the actual destination
    // and the argument setup before trusting the expanded frame.
    const bool expanded = reserved && branch - owner == 0x7EB &&
        cdal::address(reserved_mount::Slot1_AfterSpawn) == owner + 0x284 &&
        MountWitness(owner, 0x3E, {0x48,0x8b,0x38,0x48,0x89,0x7d,0xc0}) &&
        MountWitness(owner, 0x673, {0xbb,0xff,0xff,0x00,0x00,0x48,0x8b,0x45,0x08}) &&
        MountWitness(owner, 0x6D9, {0x3b,0xf3,0x0f,0x84,0x49,0x08,0,0}) &&
        MountWitness(owner, 0x7D0, {0x48,0x8b,0x45,0xc0,0x48,0x8b,0x40,0x68,0x48,0x8b,0x48,0x20,0x48,0x8b,0x01}) &&
        MountWitness(owner, 0x7DF, {0x4c,0x8b,0x45,0xa8,0xff,0x90,0xb0,0x02,0,0,0x84,0xc0}) &&
        MountWitness(owner, 0x7EB, {0x0f,0x84,0xe8,0xfe,0xff,0xff,0x45,0x89,0x7d,0x00});
    if (!legacy && !expanded) {
        Disable(blackstar_village_feature, "native owned-slot village branch did not verify");
        return;
    }
    auto hook = std::make_unique<MidHook>();
    if (!HookOfficialCode(*hook, ids::DragonSummon::VillageRestrict_Branch, reserved_mount::Slot1,
                          ApplyBlackstarVillageSummon, reason, true)) {
        Disable(blackstar_village_feature, reason);
        return;
    }
    hook.release();
    blackstar_frame_actor = expanded;
    blackstar_village_ready.store(true, std::memory_order_release);
    blackstar_village_feature.on();
    Log("mount: owned Blackstar village summon option ready");
}

bool BlackstarRefusalLoad(std::uintptr_t owner, std::uintptr_t offset, std::uintptr_t expected) {
    if (!owner || !ImageData(expected)) return false;
    const auto site = owner + offset;
    if (!VehicleCode(owner, site, 8)) return false;
    const auto load = cdal::hooks::read_original(site, 8);
    if (load.size() != 8 || load[0] != 0x8b || load[1] != 0x05 || load[6] != 0x89 || load[7] != 0x06) {
        return false;
    }
    std::int32_t displacement = 0;
    std::memcpy(&displacement, load.data() + 2, sizeof(displacement));
    return site + 6 + displacement == expected;
}

std::uintptr_t VerifyBlackstarPlacement(std::uintptr_t owner, std::uintptr_t placement, bool expanded) {
    // Both layouts pass the independent placement result at [RBP+0x180].
    // The observer is read-only and starts at the call continuation.
    const auto offset = expanded ? 0x96Au : 0x95Au;
    const auto call = owner + offset;
    const auto result = call + 5;
    const bool frame = expanded
        ? MountWitness(owner, 0x943, {0x48,0x8b,0x45,0xc0,0x48,0x8b,0x48,0x68}) &&
          MountWitness(owner, 0x958, {0x4c,0x8b,0x85,0x78,0x01,0,0}) &&
          MountWitness(owner, 0x97D, {0x41,0x89,0x45,0x00})
        : MountWitness(owner, 0x933, {0x48,0x8b,0x5d,0x80});
    if (!frame ||
        !MountWitness(owner, offset - 11, {0x48,0x8d,0x95,0x80,0x01,0,0,0x48,0x8b,0x49,0x68}) ||
        !NativeCallTargets(owner, call, placement) ||
        !VehicleBytes(owner, result, {0x8b,0x85,0x80,0x01,0,0,0x85,0xc0,0x0f,0x84,0xc1,0,0,0})) {
        return 0;
    }
    return result;
}

void InstallBlackstarRoofSummon() {
    cdal::Feature blackstar_roof_feature{"PSM", "Blackstar roof summon"};
    std::string reason;
    if (!blackstar_roof_feature.require({ids::DragonSummon::RoofRestrict_Test,
        cdal::ids::ClientFrameEventCallMercenaryReservedSlot::Slot1, cdal::ids::ClientFrameEventCallMercenaryReservedSlot::Slot1_AfterSpawn,
        ids::CharacterInfoManager::sInstance, ids::Actor::Key,
        cdal::ids::Unclassified::FlightFreedomFunctionA, cdal::ids::Unclassified::KeepTwoHandedWeaponSelectedFunctionA,
        cdal::ids::DragonSummon::ValidateActorSummon, cdal::ids::DragonSummon::RoofRefusalCode,
        cdal::ids::DragonSummon::IndoorRefusalCode, cdal::ids::DragonSummon::RegionRefusalCode}, &reason)) {
        Disable(blackstar_roof_feature, reason);
        return;
    }
    if (!cdal_build_matched() || !unmounted_trace_ready.load(std::memory_order_acquire)) {
        Disable(blackstar_roof_feature, "verified reserve ownership and summon frame required");
        return;
    }
    const auto owner = cdal::address(reserved_mount::Slot1);
    const auto evaluator = cdal::address(cdal::ids::Unclassified::FlightFreedomFunctionA);
    const auto placement = cdal::address(cdal::ids::Unclassified::KeepTwoHandedWeaponSelectedFunctionA);
    const auto actor_validator = cdal::address(cdal::ids::DragonSummon::ValidateActorSummon);
    const auto roof = cdal::address(cdal::ids::DragonSummon::RoofRefusalCode);
    const auto indoor = cdal::address(cdal::ids::DragonSummon::IndoorRefusalCode);
    const auto region = cdal::address(cdal::ids::DragonSummon::RegionRefusalCode);
    const auto gate = cdal::address(ids::DragonSummon::RoofRestrict_Test);
    const auto reserve = cdal::address(reserved_mount::Slot1_AfterSpawn);
    const bool legacy = owner && gate == owner + 0x73A && reserve == owner + 0x285 &&
        MountWitness(owner, 0x72E, {0xff,0x90,0x48,0x01,0,0,0x8b,0x9d,0x80,0x01,0,0,0x85,0xdb}) &&
        MountWitness(owner, 0x73C, {0x0f,0x84,0xcf,0x01,0,0});
    const bool expanded = owner && gate == owner + 0x742 && reserve == owner + 0x284 &&
        MountWitness(owner, 0x3E, {0x48,0x8b,0x38,0x48,0x89,0x7d,0xc0}) &&
        MountWitness(owner, 0x70A, {0x48,0x8b,0x44,0x24,0x58,0x48,0x8b,0x48,0x68,0x48,0x8b,0x89,0x10,0x01,0,0}) &&
        MountWitness(owner, 0x728, {0x4c,0x8b,0x4d,0xc0,0x4c,0x8b,0xc7,0x48,0x8d,0x95,0x80,0x01,0,0}) &&
        MountWitness(owner, 0x736, {0xff,0x90,0x48,0x01,0,0,0x8b,0x9d,0x80,0x01,0,0,0x85,0xdb}) &&
        MountWitness(owner, 0x744, {0x0f,0x84,0xd7,0x01,0,0}) &&
        MountWitness(owner, 0x921, {0x4c,0x89,0x7d,0xb0,0x4c,0x89,0x7d,0xb8});
    const auto result = (legacy || expanded) ? VerifyBlackstarPlacement(owner, placement, expanded) : 0;
    if (!result ||
        !BlackstarRefusalLoad(evaluator, 0x23B, roof) ||
        !BlackstarRefusalLoad(evaluator, 0x1DE, indoor) ||
        !BlackstarRefusalLoad(actor_validator, 0x17D, region) ||
        !UnclaimedVehicleCode(result)) {
        Disable(blackstar_roof_feature, "native roof gate, placement return or public refusal globals did not verify");
        return;
    }

    auto hooks = std::make_unique<std::array<MidHook, 2>>();
    (*hooks)[0] = MidHook::create_at(result, ObserveBlackstarPlacementResult, {"PSM", 0}, &reason);
    if (!(*hooks)[0] || !HookOfficialCode((*hooks)[1], ids::DragonSummon::RoofRestrict_Test, reserved_mount::Slot1,
                                          ApplyBlackstarRoofSummon, reason, true)) {
        hooks.reset();
        Disable(blackstar_roof_feature, reason);
        return;
    }
    blackstar_roof_error = roof;
    blackstar_indoor_error = indoor;
    blackstar_region_error = region;
    hooks.release();
    blackstar_placement_ready.store(true, std::memory_order_release);
    blackstar_roof_ready.store(true, std::memory_order_release);
    blackstar_roof_feature.on();
    Log("mount: owned Blackstar roof summon and placement result trace ready");
}
