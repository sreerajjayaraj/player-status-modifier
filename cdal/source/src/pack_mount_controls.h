// Included by pack_vehicle.cpp after the native vehicle and actor readers.

namespace {
struct OwnedMountResource {
    UnmountedIdentity identity{};
    std::uint16_t vehicle = 0;
    bool ridden = false;
    bool operator==(const OwnedMountResource&) const = default;
};

struct BlackstarDismountCheck {
    const OwnedMountResource& prior;
    BlackstarSeatEvidence& evidence;
};

struct MountEntryBinding {
    OwnedMountResource mount{};
    std::uintptr_t entry = 0, owner = 0;
    ULONGLONG seen = 0;
    ULONGLONG ridden_seen = 0;
    const char* dismount_wait = nullptr;
    BlackstarSeatEvidence blackstar_seat{};
};

constexpr std::size_t kMountEntryBindings = 32;
std::array<MountEntryBinding, kMountEntryBindings> mount_entry_bindings{};
std::array<std::atomic<std::uintptr_t>, kMountEntryBindings> mount_stamina_entries{};
std::atomic<bool> mount_controls_ready{false};
constexpr unsigned kMountSettlementLines = 8;
constexpr std::size_t kMountSettlementSeries = 128;

struct MountSettlementKey {
    Kind kind = Kind::Other;
    std::uint32_t character = 0, player = 0;
    std::uint64_t mount = 0;
    std::uint16_t selector = 0;
    bool ridden = false, driver = false, registered = false, server = false, debit = false;
    MountEvidence evidence = MountEvidence::Settlement;
    bool operator==(const MountSettlementKey&) const = default;
};

struct MountSettlementQueue {
    struct Series {
        MountSettlementKey key{};
        unsigned used = 0;
    };
    std::array<Series, kMountSettlementSeries> series{};
    std::array<MtEvent, kMountSettlementSeries * kMountSettlementLines> events{};
    std::size_t count = 0;
    unsigned new_series_dropped = 0;

    void Push(MtEvent event, bool ridden) noexcept {
        const bool registered = event.registration && event.registration != UINT64_MAX;
        const bool debit = event.after < event.before ||
            (event.request < 0 && std::strcmp(event.operation, "bounded-store") != 0);
        const MountSettlementKey key{event.kind, event.character, event.rider,
            registered ? event.registration : event.ride, event.selector, ridden,
            std::strcmp(event.subject, "driver") == 0, registered, event.server, debit, event.evidence};
        if (!key.mount) return;
        auto series_slot = std::find_if(series.begin(), series.end(),
            [&](const Series& slot) { return !slot.used || slot.key == key; });
        if (series_slot == series.end()) {
            if (new_series_dropped != UINT_MAX) ++new_series_dropped;
            return;
        }
        if (series_slot->used == kMountSettlementLines) return;
        series_slot->key = key;
        ++series_slot->used;
        event.settlement_limit = series_slot->used == kMountSettlementLines;
        event.tick = GetTickCount64();
        events[count++] = event;
    }
};

struct MountResourceObservation {
    OwnedMountResource mount{};
    ActorStatus actor{};
    MtEvent event{};
    std::uintptr_t stack = 0;
    std::uint64_t sequence = 0;
};

MountSettlementQueue mount_settlements{};
MountSettlementQueue mount_evidence{};
OwnedMountResource observed_ridden_mount{};
thread_local MountResourceObservation pending_mount_hp{}, pending_mount_delta{}, pending_mount_store{};

std::int64_t ReadStablePlayerRide(const ActorStatus& rider) noexcept {
    std::uint32_t first = 0, second = 0;
    if (!ReadUnmountedPlayerRide(rider, first) || !ReadUnmountedPlayerRide(rider, second) || first != second)
        return -1;
    return first;
}

const char* CheckMountDismountSeat(const UnmountedIdentity& mount, const UnmountedIdentity* previous_ride,
                                 const ActorStatus& player, const Vessel& ride, const MountOwnerProbe& probe,
                                 BlackstarSeatEvidence& seat) noexcept {
    const auto& owner = mount.membership;
    seat.enabled = probe.enabled;
    seat.driver_uid = owner.driver;
    const bool local_server = IsServerRideActor(player.actor);
    auto& player_ride = local_server ? seat.server_ride_uid : seat.client_ride_uid;
    player_ride = ReadStablePlayerRide(player);
    if (!local_server && mount.player.server_actor) {
        ActorStatus server{};
        if (ReadActorStatus(mount.player.server_actor, ship_addresses.offsets, server) &&
            server.uid == player.uid && server.container == mount.player.server_container &&
            IsServerRideActor(server.actor)) {
            seat.server_ride_uid = ReadStablePlayerRide(server);
        }
    }
    if (!owner.seat_active) {
        seat.driver_state = "component-inactive";
        return !probe.vehicle && (player_ride < 0 || player_ride == mount.bank.actor.uid ||
            seat.server_ride_uid == mount.bank.actor.uid)
            ? "native-seat-component-missing-without-cleared-player-link" : nullptr;
    }
    if (owner.driver && (owner.driver != player.uid ||
        (previous_ride && previous_ride->membership.driver != owner.driver))) {
        seat.driver_state = "unresolved-seat-driver";
        return "native-seat-driver-unverified";
    }
    if (owner.driver) {
        seat.driver_actor = mount.bank.server ? mount.player.server_actor : player.actor;
        seat.driver_state = "controlled-driver";
    } else {
        seat.driver_state = "zero-driver";
    }
    if (player_ride == mount.bank.actor.uid || seat.server_ride_uid == mount.bank.actor.uid)
        return "native-seat-still-occupied";
    if (player_ride < 0 || (seat.server_ride_uid < 0 &&
        (mount.player.server_actor || (previous_ride && previous_ride->player.server_actor) ||
         (owner.driver && mount.bank.server)))) {
        return "native-driver-ride-link-unverified";
    }
    MountOwner checked{};
    MountOwnerProbe reread{};
    if (!ReadMountOwner(ride, checked, &reread) || checked != owner || reread.vehicle != probe.vehicle ||
        reread.enabled != probe.enabled) return "native-seat-changed-during-readback";
    if (owner.driver) seat.driver_state = "controlled-driver-detached";
    return nullptr;
}

const char* InspectOwnedMountResource(std::uintptr_t owner, OwnedMountResource& out,
                                      const BlackstarDismountCheck* blackstar_dismount = nullptr,
                                      BlackstarSeatEvidence* live_seat = nullptr) noexcept {
    out = {};
    const auto& offsets = ship_addresses.offsets;
    auto& mount = out.identity;
    auto& actor = mount.bank.actor;
    std::uintptr_t target = 0, vtable = 0;
    ActorStatus player{};
    if (!AtagOwnerActor(owner, target)) return "mount-status-owner-actor-unreadable";
    if (!ReadActorStatus(target, offsets, actor)) return "mount-actor-status-unverified";
    if (actor.container != owner) return "mount-status-container-mismatch";
    if (!CharacterVehicleBranch(actor.category)) return "mount-actor-category-unverified";
    if (!ReadField(mount_trace_world, 0, mount.world) || !mount.world) return "world-unavailable";
    if (!ReadControlledActor(mount.player)) return "controlled-actor-unavailable";
    if (target == mount.player.actor || target == mount.player.server_actor ||
        owner == mount.player.container || owner == mount.player.server_container) return "mount-aliases-player";
    if (!ReadActorStatus(mount.player.actor, offsets, player) || player.container != mount.player.container)
        return "controlled-status-owner-mismatch";
    if (actor.uid == player.uid) return "mount-uid-aliases-player";
    mount.bank.server = IsServerRideActor(target);
    if (!mount.bank.server && (!ReadField(target, 0, vtable) ||
        (vtable != unmounted_client_normal && vtable != unmounted_client_child))) return "mount-realm-unverified";

    mount.player_uid = player.uid;
    CachedRow character{};
    if (!ReadField(actor.marker, offsets.character_row, mount.ordinal) ||
        !ReadCachedRow(ship_addresses.characters, mount.ordinal, character) ||
        !ReadField(character.row, 0, mount.character) || !mount.character) return "character-info-row-unavailable";
    bool exact_named_ride = false;
    if (blackstar_dismount) {
        const auto& prior = blackstar_dismount->prior.identity;
        if (mount.world != prior.world) return "dismount-world-changed";
        if (mount.player.user != prior.player.user || mount.player.actor != prior.player.actor ||
            mount.player_uid != prior.player_uid) return "dismount-controlled-player-changed";
        if (mount.bank != prior.bank) return "dismount-mount-bank-changed";
        if (UnmountedKind(mount.character) != Kind::Blackstar || mount.character != prior.character ||
            mount.ordinal != prior.ordinal) return "dismount-blackstar-character-row-mismatch";
        mount.kind = Kind::Blackstar;
        out.vehicle = blackstar_dismount->prior.vehicle;
    } else {
        CachedRow vehicle{};
        VehicleInfoFields fields{};
        std::uint16_t vehicle_ordinal = UINT16_MAX;
        if (!ReadField(character.row, ship_addresses.character_vehicle_link, vehicle_ordinal) ||
            !ReadCachedRow(ship_addresses.vehicles, vehicle_ordinal, vehicle) ||
            !ReadVehicleInfo(vehicle.row, fields)) return "linked-vehicle-info-unavailable";
        if (!fields.key || !fields.type || fields.blocked || fields.platform) return "linked-vehicle-info-invalid";
        out.vehicle = fields.key;
        mount.kind = mount_health::Identify(fields.key, fields.type, mount.character);
        exact_named_ride = mount.kind == Kind::Atag || mount.kind == Kind::Blackstar;
        if (mount.kind == Kind::Other) {
            if (fields.key == 16960 || fields.key == 16975 || fields.key == 16984)
                return "named-vehicle-character-mismatch";
            mount.kind = fields.key == 16988 && fields.type == 0x3F87111C && mount.character == 1001467
                ? Kind::Atag : Kind::RegisteredSpecial;
        }
    }

    Vessel ride{};
    ride.components = actor.components;
    std::uint32_t selected_ride = 0;
    const bool player_ride_read = ReadUnmountedPlayerRide(player, selected_ride);
    if (!player_ride_read && !blackstar_dismount) return "player-ride-link-unreadable";
    MountOwnerProbe probe{};
    if (!ReadMountOwner(ride, mount.membership, &probe)) return probe.failure;
    if (mount.membership.owner && mount.membership.owner != player.uid) return "mount-owner-uid-mismatch";
    const bool registered = mount.membership.owner == player.uid && mount.membership.registration &&
        mount.membership.registration != UINT64_MAX;
    if (blackstar_dismount) {
        // The enabled component gates the native rider lookup. Confirm whether
        // the observed driver still rides this actor before reading either stat.
        if (const auto* reason = CheckMountDismountSeat(mount, &blackstar_dismount->prior.identity,
                player, ride, probe, blackstar_dismount->evidence)) return reason;
    } else {
        out.ridden = selected_ride == actor.uid;
        if (out.ridden) {
            if (mount.membership.seat_active && mount.membership.driver != player.uid)
                return "native-seat-driver-mismatch";
            if (exact_named_ride && mount.membership.driver == player.uid) return nullptr;
            if (!mount.membership.seat_active && mount.kind != Kind::Horse)
                return "player-ride-link-retained-after-seat-cleared";
        } else if (mount.membership.seat_active) {
            // An enabled vehicle component alone does not prove occupancy.
            // Only a live, directly registered actor can qualify here for policy.
            if (!registered) return "enabled-vehicle-registration-unverified";
            BlackstarSeatEvidence seat{};
            const auto* reason = CheckMountDismountSeat(mount, nullptr, player, ride, probe, seat);
            if (live_seat) *live_seat = seat;
            if (reason) return reason;
        }
    }
    if (!registered && (out.ridden || !MatchBlackstarOwnedRecord(mount))) {
        return mount.membership.owner ? "owned-mount-registration-unverified" : "mount-owner-uid-unavailable";
    }
    if (blackstar_dismount &&
        mount.membership.registration != blackstar_dismount->prior.identity.membership.registration)
        return "dismount-mount-registration-changed";
    return nullptr;
}

bool ReadOwnedMountResource(std::uintptr_t owner, OwnedMountResource& out,
                            BlackstarSeatEvidence* live_seat = nullptr) noexcept {
    return InspectOwnedMountResource(owner, out, nullptr, live_seat) == nullptr;
}

bool MountControlsEnabled(const ModConfig& config, Kind kind) noexcept {
    return config.general.enabled && config.mount.enabled &&
        (kind == Kind::Horse || config.mount.special_enabled);
}

bool MountStaminaRequested(const ModConfig& config, Kind kind) noexcept {
    return MountControlsEnabled(config, kind) &&
        (kind == Kind::Horse ? config.mount.lock_stamina : config.mount.lock_special_stamina);
}

double MountDamageMultiplier(const ModConfig& config, Kind kind) noexcept {
    if (!MountControlsEnabled(config, kind)) return 1.0;
    if (kind == Kind::Horse) return config.mount.lock_health ? 0.0 : config.mount.incoming_damage_multiplier;
    return config.mount.lock_special_health ? 0.0 : config.mount.special_incoming_damage_multiplier;
}

Stat ReadMountStat(std::uintptr_t entry, const ActorStatus& actor) noexcept {
    std::uint16_t selector = UINT16_MAX;
    if (!g_vehicle_stat_stride || entry < actor.entries ||
        (entry - actor.entries) % g_vehicle_stat_stride != 0 ||
        (entry - actor.entries) / g_vehicle_stat_stride >= kMaxStatSlots || !ReadField(entry, 0, selector)) return Stat::Other;
    const auto stat = atag_trace::SelectStat(selector);
    return stat == Stat::Health && entry != actor.entries ? Stat::Other : stat;
}

bool MountSettlementRequested() {
    if (!mount_controls_ready.load(std::memory_order_acquire)) return false;
    const auto config = GetConfig();
    return config.general.enabled && config.general.log_enabled;
}

MtEvent MountResourceEvent(const OwnedMountResource& mount, const ActorStatus& actor,
                           std::uintptr_t entry, Stat stat, bool driver) noexcept {
    auto event = UnmountedEvent("resource-settled", mount.ridden ? "ridden" : "unmounted", mount.identity);
    event.vehicle = mount.vehicle;
    event.actor = actor.actor;
    event.actor_uid = actor.uid;
    event.owner = actor.container;
    event.entry = entry;
    event.server = driver ? IsServerRideActor(actor.actor) : mount.identity.bank.server;
    event.subject = driver ? "driver" : "mount";
    event.stat = stat == Stat::Health ? "Health" : "Stamina";
    event.selector = stat == Stat::Health ? 0 : 25;
    return event;
}

bool QueueMountReadback(MtEvent event, bool ridden, bool dismount) noexcept {
    const auto& offsets = ship_addresses.offsets;
    std::uint64_t sequence = 0, after = 0;
    BoundedValue bounds{};
    if (!ReadField(event.entry, 0x48, sequence) || !ReadBounds(event.entry, offsets, bounds) ||
        !ReadField(event.entry, 0x48, after) || after != sequence) return false;
    event.evidence = dismount ? MountEvidence::Dismount : MountEvidence::Readback;
    event.stage = "resource-readback";
    event.operation = dismount ? "dismount-readback" : "typed-lookup";
    event.before = bounds.current;
    mount_evidence.Push(event, ridden);
    return true;
}

bool SelectMountObservation(std::uintptr_t owner, std::uintptr_t entry,
                            MountResourceObservation& observation,
                            const OwnedMountResource* driver_ride = nullptr) noexcept {
    auto& mount = observation.mount;
    auto& actor = observation.actor;
    bool driver = false;
    if (owner && ReadOwnedMountResource(owner, mount)) {
        if (mount.ridden) observed_ridden_mount = mount;
        actor = mount.identity.bank.actor;
    } else {
        // An earlier typed mount lookup must still agree with the live seat before
        // any player entry can be treated as a driver entry.
        const auto& prior = driver_ride ? *driver_ride : observed_ridden_mount;
        if (!prior.ridden) return false;
        const auto& selected = prior.identity.player;
        const auto driver_actor = owner && owner == selected.container ? selected.actor :
            owner && owner == selected.server_container ? selected.server_actor : 0;
        if (!driver_actor || !ReadActorStatus(driver_actor, ship_addresses.offsets, actor) ||
            actor.container != owner || actor.uid != prior.identity.player_uid ||
            !ReadOwnedMountResource(prior.identity.bank.actor.container, mount) || mount != prior) return false;
        driver = true;
    }
    if (!mount.ridden && mount.identity.kind == Kind::Horse) return false;
    const auto stat = ReadMountStat(entry, actor);
    BoundedValue bounds{};
    if (stat == Stat::Other || !ReadBounds(entry, ship_addresses.offsets, bounds)) return false;
    observation.event = MountResourceEvent(mount, actor, entry, stat, driver);
    observation.event.before = bounds.current;
    return true;
}

bool SameDismountBank(const OwnedMountResource& prior, const OwnedMountResource& current) noexcept {
    const auto& old = prior.identity;
    const auto& live = current.identity;
    return prior.ridden && old.kind != Kind::Horse && old.kind == live.kind && prior.vehicle == current.vehicle &&
        old.character == live.character && old.world == live.world && old.player.user == live.player.user &&
        old.player.actor == live.player.actor && old.player_uid == live.player_uid && old.bank == live.bank &&
        live.membership.owner == live.player_uid && live.membership.registration &&
        live.membership.registration != UINT64_MAX && old.membership.registration == live.membership.registration;
}

void CloseDismountWatch(MountEntryBinding& binding, const char* reason) noexcept {
    const auto& prior = binding.mount;
    if (prior.identity.kind == Kind::Blackstar) {
        const auto& actor = prior.identity.bank.actor;
        const auto stat = binding.entry == actor.entries ? Stat::Health : Stat::Stamina;
        auto event = MountResourceEvent(prior, actor, binding.entry, stat, false);
        event.stage = "resource-dismount-refused";
        event.evidence = MountEvidence::DismountRefused;
        event.operation = reason;
        event.blackstar_seat = binding.blackstar_seat;
        mount_evidence.Push(event, true);
    }
    binding.ridden_seen = 0;
    binding.dismount_wait = nullptr;
    binding.blackstar_seat = {};
}

// Keep the dismount watch fresh from the live ride, independent of the last
// typed lookup used by Stamina protection and settlement.
void ObserveRecentMountDismounts(ULONGLONG now) noexcept {
    for (auto& binding : mount_entry_bindings) {
        const auto& prior = binding.mount;
        if (!binding.ridden_seen) continue;
        if (now - binding.ridden_seen > kUnmountedSampleLifetime) {
            CloseDismountWatch(binding, binding.dismount_wait ? binding.dismount_wait : "ridden-proof-expired");
            continue;
        }
        OwnedMountResource current{};
        const char* readback_source = "native-mount-and-player-link";
        binding.blackstar_seat = {};
        if (const auto* strict = InspectOwnedMountResource(binding.owner, current, nullptr, &binding.blackstar_seat)) {
            const BlackstarDismountCheck check{prior, binding.blackstar_seat};
            const auto* refusal = prior.identity.kind == Kind::Blackstar
                ? InspectOwnedMountResource(binding.owner, current, &check) : strict;
            if (refusal) {
                binding.dismount_wait = refusal;
                continue;
            }
            readback_source = strict;
        }
        if (!SameDismountBank(prior, current)) {
            CloseDismountWatch(binding, "mount-registration-or-bank-changed");
            continue;
        }
        const auto& actor = current.identity.bank.actor;
        const auto stat = ReadMountStat(binding.entry, actor);
        if (stat == Stat::Other) {
            CloseDismountWatch(binding, "typed-entry-changed");
            continue;
        }
        if (current.ridden) {
            binding.ridden_seen = now;
            binding.dismount_wait = nullptr;
            continue;
        }
        auto event = MountResourceEvent(current, actor, binding.entry, stat, false);
        event.source = readback_source;
        event.blackstar_seat = binding.blackstar_seat;
        if (!QueueMountReadback(event, false, true)) {
            binding.dismount_wait = "post-dismount-value-unstable";
            continue;
        }
        binding.mount = current;
        binding.ridden_seen = 0;
        binding.dismount_wait = nullptr;
    }
}

std::uintptr_t ResourceOwnerForTrace(std::uintptr_t entry) noexcept {
    for (const auto& binding : mount_entry_bindings) {
        if (binding.entry == entry && GetTickCount64() - binding.seen <= kUnmountedSampleLifetime)
            return binding.owner;
    }
    return 0;
}

void BeginMountSettlement(MountResourceObservation& pending, std::uintptr_t owner, std::uintptr_t entry,
                          std::uintptr_t stack, std::int64_t request, std::int64_t applied,
                          const char* operation) {
    pending = {};
    if (!entry || !MountSettlementRequested()) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    MountResourceObservation next{};
    if (!lock || !SelectMountObservation(owner ? owner : ResourceOwnerForTrace(entry), entry, next)) return;
    if (!ReadField(entry, 0x48, next.sequence)) return;
    next.stack = stack;
    next.event.operation = operation;
    next.event.request = request;
    next.event.applied = applied;
    pending = next;
}

void FinishMountSettlement(MountResourceObservation& pending, std::uintptr_t stack,
                           std::uintptr_t observed_entry, std::int64_t status,
                           const std::int64_t* native_before = nullptr, bool bounded = false) noexcept {
    if (!pending.stack || (pending.stack != stack)) return;
    auto captured = std::exchange(pending, {});
    if (observed_entry && captured.event.entry != observed_entry) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    MountResourceObservation current{};
    const auto* driver_ride = std::strcmp(captured.event.subject, "driver") == 0 ? &captured.mount : nullptr;
    if (!lock || !SelectMountObservation(captured.event.owner, captured.event.entry, current, driver_ride) ||
        current.mount != captured.mount || current.actor != captured.actor ||
        current.event.selector != captured.event.selector) return;
    std::uint64_t sequence = 0;
    if (!ReadField(captured.event.entry, 0x48, sequence) || sequence < captured.sequence ||
        sequence - captured.sequence > 1 ||
        (status == 0 && sequence != captured.sequence) ||
        (sequence == captured.sequence && current.event.before != captured.event.before) ||
        (bounded && (sequence == captured.sequence || current.event.before != captured.event.applied))) return;
    auto& event = captured.event;
    if (native_before) event.before = *native_before;
    event.after = current.event.before;
    event.native_status = status;
    event.transaction = ++mount_transaction;
    mount_settlements.Push(event, captured.mount.ridden);
}

void InstallOwnedMountControls() {
    cdal::Feature mount_control_feature{"PSM", "Mount and special mount INI controls"};
    std::string reason;
    if (!mount_control_feature.require({ids::StatusComponent::ApplyHpDelta, ids::StatusComponent::ApplyStatDelta,
            ids::StatDefinitions::StaminaSelector, ids::StatEntry::ApplyDelta, ids::StatEntry::SetCurrentBody, ids::StatEntry::Stride,
            ids::ClientFrameEventCallMercenaryReservedSlot::Slot1_AfterSpawn, ids::Actor::AcquireRiderBySeat,
            cdal::ids::StatusComponent::ApplyHpDelta_Prepared, cdal::ids::StatEntry::SetCurrentBody_BoundedWrite, cdal::ids::StatEntry::SetCurrentBody_BeforeBoundedStore}, &reason)) {
        Disable(mount_control_feature, reason);
        return;
    }
    if (!g_vehicle_stat_stride || !mount_trace_ready.load(std::memory_order_acquire) ||
        !unmounted_trace_ready.load(std::memory_order_acquire) || !PackedStaminaPathAvailable()) {
        Disable(mount_control_feature, "typed mount identity, Health dispatcher or named Stamina routes unavailable");
        return;
    }
    mount_controls_ready.store(true, std::memory_order_release);
    mount_control_feature.on();
    Log("mount: INI Health and Stamina controls ready for verified owned mounts");
}

}  // namespace

bool ScaleOwnedMountDamage(cdal_context& ctx, std::uintptr_t verified_dispatch_return) noexcept {
    if (!mount_controls_ready.load(std::memory_order_acquire) ||
        !verified_dispatch_return || static_cast<std::uint16_t>(ctx.rsi) ||
        static_cast<std::uint16_t>(ctx.r13)) return false;
    const auto requested = std::bit_cast<std::int64_t>(ctx.rdi);
    const auto config = GetConfig();
    if (requested >= 0 || !config.general.enabled || !config.mount.enabled ||
        (MountDamageMultiplier(config, Kind::Horse) == 1.0 &&
         MountDamageMultiplier(config, Kind::RegisteredSpecial) == 1.0)) return false;

    std::uintptr_t caller = 0, target = 0, source = 0;
    std::uint8_t forced = 0;
    std::uint32_t source_uid = 0;
    if (!ReadField(ctx.rbp, 0x118, caller) || caller != verified_dispatch_return ||
        !ReadField(ctx.rbp, 0x120, target) || target != ctx.rbx ||
        !ReadField(ctx.rbp, 0x138, source) || !ReadField(source, ship_addresses.offsets.uid, source_uid) || !source_uid ||
        !ReadField(ctx.rbp, 0x150, forced) || forced) return false;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    OwnedMountResource mount{};
    const auto& bank = mount.identity.bank;
    BoundedValue bounds{};
    if (!lock || !ReadOwnedMountResource(target, mount) || !bank.server ||
        source_uid == bank.actor.uid || bank.actor.entries != ctx.rax ||
        !ReadBounds(ctx.rax, ship_addresses.offsets, bounds) ||
        bounds.current != std::bit_cast<std::int64_t>(ctx.r14) || bounds.current <= bounds.minimum) return false;
    const auto multiplier = MountDamageMultiplier(config, mount.identity.kind);
    if (multiplier == 1.0 || !damage::ValidMultiplier(multiplier)) return false;
    const auto adjusted = (std::max)(damage::ScaleNegative(requested, multiplier, false),
                                    bounds.minimum - bounds.current);
    if (adjusted == requested) return false;
    ctx.rdi = std::bit_cast<std::uintptr_t>(adjusted);
    if (config.general.log_enabled && (mount.ridden || mount.identity.kind != Kind::Horse)) {
        auto event = MountResourceEvent(mount, bank.actor, ctx.rax, Stat::Health, false);
        event.evidence = MountEvidence::Protection;
        event.stage = "resource-policy";
        event.operation = "incoming-damage";
        event.caller = GameCallerRva(caller);
        event.forced = forced;
        event.source = IsServerRideActor(source) ? "server-actor" : "present-separate-actor";
        event.before = bounds.current;
        event.request = requested;
        event.applied = adjusted;
        mount_evidence.Push(event, mount.ridden);
    }
    return true;
}

void ObserveOwnedMountEntry(std::uintptr_t owner, std::uintptr_t entry) noexcept {
    if (!mount_controls_ready.load(std::memory_order_acquire)) return;
    const auto config = GetConfig();
    const bool trace = config.general.enabled && config.general.log_enabled;
    if (!trace && !MountStaminaRequested(config, Kind::Horse) &&
        !MountStaminaRequested(config, Kind::RegisteredSpecial)) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    OwnedMountResource mount{};
    ActorStatus actor{};
    BlackstarSeatEvidence seat{};
    const bool is_mount = ReadOwnedMountResource(owner, mount, trace ? &seat : nullptr);
    if (is_mount) {
        actor = mount.identity.bank.actor;
        if (trace && mount.ridden) observed_ridden_mount = mount;
    } else {
        MountResourceObservation driver{};
        if (!trace || !SelectMountObservation(owner, entry, driver)) return;
        mount = driver.mount;
        actor = driver.actor;
    }
    const auto stat = ReadMountStat(entry, actor);
    if (stat == Stat::Other ||
        (!trace && (stat != Stat::Stamina || !MountStaminaRequested(config, mount.identity.kind)))) return;
    auto slot = std::find_if(mount_entry_bindings.begin(), mount_entry_bindings.end(),
        [entry](const auto& sample) { return sample.entry == entry; });
    if (slot == mount_entry_bindings.end()) {
        slot = std::min_element(mount_entry_bindings.begin(), mount_entry_bindings.end(),
            [](const auto& left, const auto& right) {
                return (std::max)(left.seen, left.ridden_seen) < (std::max)(right.seen, right.ridden_seen);
            });
    }
    const auto now = GetTickCount64();
    if (trace && (mount.ridden || mount.identity.kind != Kind::Horse) &&
        (slot->entry != entry || slot->owner != owner || slot->mount != mount)) {
        const bool dismount = !mount.ridden && slot->entry == entry && slot->owner == owner &&
            slot->ridden_seen && now - slot->ridden_seen <= kUnmountedSampleLifetime &&
            SameDismountBank(slot->mount, mount);
        auto event = MountResourceEvent(mount, actor, entry, stat, !is_mount);
        event.blackstar_seat = seat;
        if (dismount && !QueueMountReadback(event, false, true)) {
            slot->dismount_wait = "post-dismount-value-unstable";
            return;
        }
        if (!dismount) QueueMountReadback(event, mount.ridden, false);
    }
    const bool watch = trace && is_mount && mount.ridden && mount.identity.kind != Kind::Horse &&
        mount.identity.membership.owner == mount.identity.player_uid &&
        mount.identity.membership.registration && mount.identity.membership.registration != UINT64_MAX;
    *slot = {mount, entry, owner, now, watch ? now : 0};
    const auto stamina = is_mount && stat == Stat::Stamina ? entry : 0;
    mount_stamina_entries[slot - mount_entry_bindings.begin()].store(stamina, std::memory_order_release);
}

bool PreserveOwnedMountStamina(std::uintptr_t entry, std::uintptr_t& native_input,
                               bool rate, std::uint64_t max_elapsed) noexcept {
    const auto requested = std::bit_cast<std::int64_t>(native_input);
    if (!entry || requested >= 0 || !mount_controls_ready.load(std::memory_order_acquire)) return false;
    const auto fast_slot = std::find_if(mount_stamina_entries.begin(), mount_stamina_entries.end(),
        [entry](const auto& known) { return known.load(std::memory_order_acquire) == entry; });
    if (fast_slot == mount_stamina_entries.end()) return false;
    const auto config = GetConfig();
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return false;
    auto& known = mount_entry_bindings[fast_slot - mount_stamina_entries.begin()];
    if (known.entry != entry || !MountStaminaRequested(config, known.mount.identity.kind)) return false;
    OwnedMountResource current{};
    const auto& saved = known.mount.identity;
    BoundedValue bounds{};
    if (GetTickCount64() - known.seen > kUnmountedSampleLifetime ||
        !ReadOwnedMountResource(saved.bank.actor.container, current) || current.identity.world != saved.world ||
        current.identity.player.actor != saved.player.actor || current.identity.player.user != saved.player.user ||
        current.identity.bank != saved.bank || current.identity.membership.registration != saved.membership.registration ||
        current.identity.kind != saved.kind || current.identity.character != saved.character ||
        ReadMountStat(entry, current.identity.bank.actor) != Stat::Stamina ||
        !ReadBounds(entry, ship_addresses.offsets, bounds)) {
        fast_slot->store(0, std::memory_order_release);
        known = {};
        return false;
    }
    native_input = 0;
    if (config.general.log_enabled && (current.ridden || current.identity.kind != Kind::Horse)) {
        auto event = MountResourceEvent(current, current.identity.bank.actor, entry, Stat::Stamina, false);
        event.evidence = rate ? MountEvidence::Rate : MountEvidence::Protection;
        event.stage = "resource-policy";
        event.operation = rate ? "stamina-rate" : "stamina-debit";
        event.before = bounds.current;
        event.request = requested;
        event.elapsed = max_elapsed;
        mount_evidence.Push(event, current.ridden);
    }
    return true;
}

void ObserveOwnedMountHpInput(const cdal_context& ctx, std::int64_t request) {
    if (!request || static_cast<std::uint16_t>(ctx.rsi) || static_cast<std::uint16_t>(ctx.r13)) return;
    BeginMountSettlement(pending_mount_hp, ctx.rbx, ctx.rax, ctx.rsp, request,
                         std::bit_cast<std::int64_t>(ctx.rdi), "hp-worker");
    if (!pending_mount_hp.stack) return;
    auto& event = pending_mount_hp.event;
    std::uintptr_t caller = 0, source = 0;
    std::uint8_t forced = 0;
    if (!ReadField(ctx.rbp, 0x118, caller) || !ReadField(ctx.rbp, 0x138, source) ||
        !ReadField(ctx.rbp, 0x150, forced) ||
        event.before != std::bit_cast<std::int64_t>(ctx.r14) || event.selector != 0) {
        pending_mount_hp = {};
        return;
    }
    event.caller = GameCallerRva(caller);
    event.forced = forced;
    event.source = !source ? "null" : source == event.actor ? "self" :
        IsServerRideActor(source) ? "server-actor" : "present-unclassified";
}

void ObserveOwnedMountHpResult(const cdal_context& ctx) noexcept {
    if (pending_mount_hp.stack != ctx.rsp) return;
    if (pending_mount_hp.event.owner != ctx.rbx) {
        pending_mount_hp = {};
        return;
    }
    FinishMountSettlement(pending_mount_hp, ctx.rsp, 0, static_cast<std::uint8_t>(ctx.rax));
}

void ObserveOwnedMountDeltaInput(const cdal_context& ctx, std::int64_t request) {
    if (pending_mount_hp.event.entry == ctx.rsi && pending_mount_hp.stack >= ctx.rsp &&
        pending_mount_hp.stack - ctx.rsp < 0x4000) return;
    BeginMountSettlement(pending_mount_delta, 0, ctx.rsi, ctx.rsp, request,
                         std::bit_cast<std::int64_t>(ctx.rbx), "immediate-delta");
    std::uintptr_t caller = 0;
    if (pending_mount_delta.stack && ReadField(ctx.rsp, 0x38, caller))
        pending_mount_delta.event.caller = GameCallerRva(caller);
}

void ObserveOwnedMountDeltaResult(const cdal_context& ctx, const std::int64_t* native_before) noexcept {
    FinishMountSettlement(pending_mount_delta, ctx.rsp, ctx.rsi, native_before ? 1 : 0, native_before);
}

void ObserveOwnedMountStoreInput(const cdal_context& ctx) {
    BeginMountSettlement(pending_mount_store, 0, ctx.rdi, ctx.rsp, std::bit_cast<std::int64_t>(ctx.r8),
                         std::bit_cast<std::int64_t>(ctx.rbx), "bounded-store");
    std::uintptr_t caller = 0;
    if (pending_mount_store.stack && ReadField(ctx.rsp, 0x68, caller))
        pending_mount_store.event.caller = GameCallerRva(caller);
}

void ObserveOwnedMountStoreResult(const cdal_context& ctx) noexcept {
    FinishMountSettlement(pending_mount_store, ctx.rsp, ctx.rdi, 1, nullptr, true);
}
