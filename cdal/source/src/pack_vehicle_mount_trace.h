// Included by pack_vehicle.cpp with the other vehicle callbacks.
using mount_health::Kind;
using mount_health::Ownership;
using mount_health::Readback;

constexpr ULONGLONG kRideSampleLifetime = 2500;
constexpr std::size_t kMountTraceCapacity = 128;
constexpr std::size_t kHealthPairReserve = 16;
constexpr unsigned kHealthPairsPerBinding = 32;

struct MountDefinition {
    CachedRow character, vehicle;
    Kind kind = Kind::Other;
    std::uint32_t character_key = 0, vehicle_key = 0, type = 0;
    std::uint16_t ordinal = UINT16_MAX;
    bool operator==(const MountDefinition&) const = default;
};

struct MountOwner {
    std::uint32_t driver = 0, owner = 0;
    std::uint64_t registration = 0;
    bool seat_active = false;
    bool operator==(const MountOwner&) const = default;
};

struct MountBank {
    ActorStatus actor{};
    bool server = false;
    bool operator==(const MountBank&) const = default;
};

enum class MountEvidence { Settlement, Protection, Rate, Readback, Dismount, DismountRefused };

struct BlackstarSeatEvidence {
    int enabled = -1;
    std::uint32_t driver_uid = 0;
    std::int64_t client_ride_uid = -1, server_ride_uid = -1;
    std::uintptr_t driver_actor = 0;
    const char* driver_state = "unobserved";
};

struct MtEvent {
    const char* stage = "";
    const char* detail = "";
    Kind kind = Kind::Other;
    std::uint64_t generation = 0, transaction = 0, tick = 0;
    std::uint32_t ride = 0, rider = 0, character = 0, vehicle = 0;
    std::uintptr_t actor = 0, owner = 0, entry = 0, caller = 0;
    bool server = false;
    int forced = -1;
    const char* source = "unclassified";
    std::int64_t before = 0, after = 0, request = 0;
    std::uint32_t hud_uid = 0, link_uid = 0, actor_uid = 0;
    std::uint16_t ordinal = UINT16_MAX, selector = 0, skill = UINT16_MAX;
    const char* subject = "mount";
    const char* stat = "Health";
    const char* operation = "-";
    std::uint64_t elapsed = 0;
    std::uint32_t membership_uid = 0;
    std::uint64_t registration = 0;
    const char* ownership = "-";
    std::int64_t native_status = -1;
    std::int64_t applied = 0;
    bool settlement_limit = false;
    MountEvidence evidence = MountEvidence::Settlement;
    BlackstarSeatEvidence blackstar_seat{};
};

struct PendingDirectWrite {
    MtEvent event{};
    std::uint64_t sequence = 0;
};

struct MountBinding {
    OccupiedRide occupied{};
    MountDefinition definition{};
    MountOwner authority{};
    std::uintptr_t world = 0;
    std::uint64_t generation = 0, seen = 0;
    std::array<MountBank, 2> banks{};
    std::array<PendingDirectWrite, 2> pending_writes{};
    unsigned event_count = 0, pair_count = 0;
    bool query_reported[2]{};
};

struct NativeMountRequest {
    MtEvent event{};
    std::uintptr_t return_slot = 0, return_pc = 0;
};

std::atomic<bool> mount_trace_ready{false};
std::atomic<std::uint32_t> mount_ride_uid{0};
std::array<std::atomic<std::uintptr_t>, 2> mount_entries{};
std::mutex mount_trace_mutex;
ShipPending mount_trace_pending{};
MountBinding mount_binding{};
std::uintptr_t mount_trace_world = 0, mount_delta_return = 0;
std::uint64_t mount_generation = 0, mount_transaction = 0;
std::array<MtEvent, kMountTraceCapacity> mount_events{};
std::size_t mount_event_count = 0;
unsigned mount_recorded_rides = 0, mount_refusals = 0, mount_generation_drops = 0;
unsigned mount_health_pair_drops = 0;
struct MountRefusal { std::uint32_t uid = 0; const char* reason = nullptr; };
std::array<MountRefusal, 64> mount_seen_refusals{};
std::array<std::atomic<std::uint64_t>, 4> mount_attempts{};
ULONGLONG next_mount_heartbeat = 0;
unsigned mount_heartbeats = 0;
thread_local NativeMountRequest native_mount_request{};

void SeedAtagFromHud(const MountBinding& binding) noexcept;

const char* MountKindName(Kind kind) noexcept {
    switch (kind) {
    case Kind::Horse: return "horse";
    case Kind::Atag: return "atag";
    case Kind::Blackstar: return "blackstar";
    case Kind::Wyvern: return "wyvern";
    case Kind::WhiteBear: return "white-bear";
    case Kind::SilverFang: return "silver-fang";
    case Kind::RegisteredSpecial: return "registered-special";
    default: return "other";
    }
}

void QueueMountEvent(MtEvent event) noexcept {
    if (mount_event_count >= mount_events.size() - kHealthPairReserve) {
        ++mount_generation_drops;
        return;
    }
    event.tick = GetTickCount64();
    mount_events[mount_event_count++] = event;
}

void QueueMountHealthPair(MtEvent request, MtEvent result, unsigned& pair_count) noexcept {
    if (pair_count >= kHealthPairsPerBinding || mount_event_count > mount_events.size() - 2) {
        ++mount_health_pair_drops;
        return;
    }
    ++pair_count;
    result.tick = GetTickCount64();
    mount_events[mount_event_count++] = request;
    mount_events[mount_event_count++] = result;
}

void QueueMountTransaction(MtEvent event) noexcept {
    if (mount_recorded_rides <= 32 && mount_binding.event_count < 32) {
        ++mount_binding.event_count;
        QueueMountEvent(event);
    }
}

MtEvent MountEvent(const char* stage, const char* detail, const MountBinding& binding,
                   const MountBank& bank = {}) noexcept {
    return {stage, detail, binding.definition.kind, binding.generation, 0, 0, binding.occupied.ride.uid,
            binding.occupied.player.uid, binding.definition.character_key, binding.definition.vehicle_key,
            bank.actor.actor, bank.actor.container, bank.actor.entries, 0, bank.server};
}

void ClearMountBinding(const char* detail) noexcept {
    mount_ride_uid.store(0, std::memory_order_release);
    for (auto& entry : mount_entries) entry.store(0, std::memory_order_release);
    if (mount_binding.generation && mount_recorded_rides <= 32) {
        QueueMountEvent(MountEvent("invalidated", detail, mount_binding));
    }
    mount_binding = {};
}

void RefuseMount(const OccupiedRide& occupied, const MountDefinition& definition, const char* detail,
                 const RideProbe& probe = {}) noexcept {
    const auto uid = occupied.ride.uid ? occupied.ride.uid : probe.actor ? probe.actor : probe.hud;
    if (mount_refusals == mount_seen_refusals.size()) return;
    for (unsigned i = 0; i < mount_refusals; ++i) {
        if (mount_seen_refusals[i].uid == uid && mount_seen_refusals[i].reason == detail) return;
    }
    mount_seen_refusals[mount_refusals++] = {uid, detail};
    MountBinding refusal{};
    refusal.occupied = occupied;
    refusal.definition = definition;
    auto event = MountEvent("refused", detail, refusal);
    event.ride = uid;
    event.hud_uid = probe.hud;
    event.link_uid = probe.link;
    event.actor_uid = probe.actor;
    event.ordinal = definition.ordinal;
    QueueMountEvent(event);
}

bool ReadMountCharacter(const Vessel& ride, std::uint16_t ordinal, CachedRow& row,
                        std::uint32_t& key) noexcept {
    std::uint16_t link = UINT16_MAX;
    return CharacterVehicleBranch(ride.category) &&
        ReadCachedRow(ship_addresses.characters, ride.source_index, row) &&
        ReadField(row.row, ship_addresses.character_vehicle_link, link) && link == ordinal &&
        ReadField(row.row, 0, key) && key;
}

bool ReadMountDefinition(const Vessel& ride, std::uint16_t ordinal, std::uintptr_t native_row,
                         MountDefinition& out, const char** failed = nullptr) noexcept {
    out.ordinal = ordinal;
    const auto refuse = [&](const char* reason) {
        if (failed) *failed = reason;
        return false;
    };
    VehicleInfoFields fields{};
    if (!ReadVehicleInfo(native_row, fields)) return refuse("native-vehicle-row-unreadable");
    out.vehicle_key = fields.key;
    out.type = fields.type;
    if (!ReadCachedRow(ship_addresses.vehicles, ordinal, out.vehicle) || out.vehicle.row != native_row) {
        return refuse("vehicle-cache-row-differs-from-native-return");
    }
    if (fields.blocked) return refuse("vehicle-row-blocked");
    if (fields.platform) return refuse("vehicle-row-is-platform");
    if (!ReadMountCharacter(ride, ordinal, out.character, out.character_key)) {
        return refuse("character-definition-or-vehicle-link-mismatch");
    }
    out.kind = mount_health::Identify(out.vehicle_key, out.type, out.character_key);
    return out.kind != Kind::Other || refuse("mount-definition-outside-trace");
}

struct MountOwnerProbe {
    std::uintptr_t vehicle = 0;
    const char* failure = nullptr;
    std::uint8_t enabled = 0;
};

bool ReadMountOwner(const Vessel& ride, MountOwner& out, MountOwnerProbe* probe = nullptr) noexcept {
    const auto refuse = [&](const char* reason) {
        if (probe) probe->failure = reason;
        return false;
    };
    std::uintptr_t vehicle = 0, membership = 0;
    std::uint8_t active = 0;
    MountOwner owner{};
    if (!ReadField(ride.components, kVehicleComponent, vehicle))
        return refuse("mount-vehicle-component-unreadable");
    if (vehicle && !ReadField(vehicle, 0xEB, active))
        return refuse("native-seat-flag-unreadable");
    if (active && !ReadField(vehicle, 0x48, owner.driver))
        return refuse("native-seat-driver-unreadable");
    if (!ReadField(ride.components, 0x118, membership))
        return refuse("mount-membership-component-unreadable");
    if (membership && !ReadField(membership, 0x18, owner.owner))
        return refuse("mount-membership-owner-unreadable");
    if (membership && !ReadField(membership, 0x20, owner.registration))
        return refuse("mount-membership-registration-unreadable");
    if (probe) {
        probe->vehicle = vehicle;
        probe->enabled = active;
    }
    owner.seat_active = active != 0;
    out = owner;
    return true;
}

bool CurrentMount() noexcept {
    const auto& current = mount_binding;
    OccupiedRide ride{};
    MountDefinition definition{};
    MountOwner owner{};
    std::uintptr_t world = 0;
    if (current.generation && GetTickCount64() - current.seen <= kRideSampleLifetime &&
        ReadField(mount_trace_world, 0, world) && world == current.world &&
        ReadOccupiedRide(current.occupied.controller, current.occupied.ride.actor, ride) &&
        ride == current.occupied &&
        ReadMountDefinition(ride.ride, current.definition.ordinal, current.definition.vehicle.row, definition) &&
        definition == current.definition && ReadMountOwner(ride.ride, owner) && owner == current.authority) return true;
    ClearMountBinding("ride, rider, world or ownership changed");
    return false;
}

void TraceMountMounted(const cdal_context& ctx) noexcept {
    if (!mount_trace_ready.load(std::memory_order_acquire)) return;
    mount_attempts[0].fetch_add(1, std::memory_order_relaxed);
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    OccupiedRide occupied{};
    RideProbe probe{};
    mount_trace_pending = {};
    if (!ReadOccupiedRide(ctx.rsi, ctx.r13, occupied, &probe) || ctx.r15 != occupied.player.actor) {
        ClearMountBinding("HUD ride identity unavailable");
        RefuseMount(occupied, {}, occupied.ride.uid ? "hud-character-does-not-match-controlled-actor" :
            probe.failed, probe);
        return;
    }
    if (mount_binding.generation && occupied != mount_binding.occupied) ClearMountBinding("ride identity changed");
    mount_trace_pending = {occupied, ctx.rbp, GetCurrentThreadId()};
}

void TraceMountUnridden(const cdal_context& ctx) noexcept {
    if (!mount_trace_ready.load(std::memory_order_acquire)) return;
    mount_attempts[1].fetch_add(1, std::memory_order_relaxed);
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    if (ctx.rsi == mount_trace_pending.occupied.controller) mount_trace_pending = {};
    if (ctx.rsi == mount_binding.occupied.controller) {
        ClearMountBinding("dismount or native ride lookup failed");
    }
}

void TraceMountVehicleInfo(const cdal_context& ctx) noexcept {
    if (!mount_trace_ready.load(std::memory_order_acquire)) return;
    mount_attempts[2].fetch_add(1, std::memory_order_relaxed);
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    if (mount_trace_pending.frame != ctx.rbp ||
        mount_trace_pending.thread != GetCurrentThreadId() ||
        mount_trace_pending.occupied.controller != ctx.rsi ||
        mount_trace_pending.occupied.ride.actor != ctx.r13) {
        RideProbe sample{};
        ReadField(ctx.rsi, kHudRideUid, sample.hud);
        ReadField(ctx.r13, ship_addresses.offsets.uid, sample.actor);
        RefuseMount({}, {}, "vehicle-row-without-matching-hud-ride-sample", sample);
        return;
    }

    MountBinding next{};
    next.occupied = std::exchange(mount_trace_pending, {}).occupied;
    std::uint16_t ordinal = UINT16_MAX;
    const char* refused = "vehicle-native-lookup-default-or-ordinal-missing";
    if (!ctx.rax || ctx.rax != ctx.rcx || !ReadField(ctx.rbp, kVehicleIndexInFrame, ordinal) ||
        !ReadMountDefinition(next.occupied.ride, ordinal, ctx.rax, next.definition, &refused)) {
        ClearMountBinding("VehicleInfo changed or rejected");
        next.definition.ordinal = ordinal;
        RefuseMount(next.occupied, next.definition, refused);
        return;
    }
    if (!ReadField(mount_trace_world, 0, next.world) || !next.world ||
        !ReadMountOwner(next.occupied.ride, next.authority)) {
        ClearMountBinding("ownership data unavailable");
        RefuseMount(next.occupied, next.definition, "ownership data unavailable");
        return;
    }
    const auto owner = mount_health::CheckOwner(next.definition.kind, next.occupied.player.uid, next.authority.driver,
                                               next.authority.owner, next.authority.registration);
    if (owner != Ownership::Accepted) {
        ClearMountBinding("ownership witness refused");
        RefuseMount(next.occupied, next.definition, owner == Ownership::Registration ? "registration absent" :
            owner == Ownership::Driver ? "active driver absent" : "foreign driver or registration");
        return;
    }
    if (mount_binding.generation && mount_binding.occupied == next.occupied &&
        mount_binding.definition == next.definition && mount_binding.authority == next.authority &&
        mount_binding.world == next.world) {
        mount_binding.seen = GetTickCount64();
        if (next.definition.kind == Kind::Atag) SeedAtagFromHud(mount_binding);
        return;
    }
    ClearMountBinding("definition or authoritative owner changed");
    next.generation = ++mount_generation;
    next.seen = GetTickCount64();
    mount_binding = next;
    mount_ride_uid.store(next.occupied.ride.uid, std::memory_order_release);
    if (next.definition.kind == Kind::Atag) SeedAtagFromHud(next);
    if (++mount_recorded_rides <= 32) {
        const bool registered = next.authority.owner == next.occupied.player.uid &&
            next.authority.registration && next.authority.registration != UINT64_MAX;
        QueueMountEvent(MountEvent("ride-verified", registered ? "matching registration" : "matching active driver",
                                  next, {{next.occupied.ride.actor}, false}));
    }
}

bool IsServerRideActor(std::uintptr_t actor) noexcept {
    std::uintptr_t vtable = 0;
    return ReadField(actor, 0, vtable) &&
        (vtable == ship_addresses.server_normal || vtable == ship_addresses.server_child);
}

bool ReadMountBank(std::uintptr_t actor, std::uintptr_t entry, MountBank& out) noexcept {
    const auto& binding = mount_binding;
    ActorStatus status{};
    ControlledActor player{};
    if (!ReadControlledActor(player) || actor == player.actor || actor == player.server_actor ||
        !ReadActorStatus(actor, ship_addresses.offsets, status) || status.entries != entry ||
        status.container == player.container || status.container == player.server_container ||
        status.uid != binding.occupied.ride.uid) return false;
    const bool server = IsServerRideActor(actor);
    if (actor != binding.occupied.ride.actor) {
        Vessel identity{};
        CachedRow character{};
        std::uint32_t key = 0;
        MountOwner owner{};
        if (!server || status.container == binding.occupied.ride.owner ||
            !ReadVessel(actor, identity) || identity.source_index != binding.occupied.ride.source_index ||
            !ReadMountCharacter(identity, binding.definition.ordinal, character, key) ||
            character != binding.definition.character || key != binding.definition.character_key ||
            !ReadMountOwner(identity, owner) || (owner.driver && owner.driver != binding.occupied.player.uid) ||
            (owner.owner && owner.owner != binding.occupied.player.uid) ||
            (binding.authority.registration && binding.authority.registration != UINT64_MAX &&
             owner.registration && owner.registration != binding.authority.registration)) return false;
    } else if (status.container != binding.occupied.ride.owner) {
        return false;
    }
    out = {status, server};
    return true;
}

bool ReadObservedBank(std::uintptr_t owner, std::uintptr_t entry, MountBank& out) noexcept {
    std::uintptr_t marker = 0, actor = 0;
    return ReadField(owner, 0, marker) && ReadField(marker, kStatusActor, actor) &&
        ReadMountBank(actor, entry, out) && out.actor.marker == marker && out.actor.container == owner;
}

bool MightBeMountOwner(std::uintptr_t owner) noexcept {
    const auto uid = mount_ride_uid.load(std::memory_order_acquire);
    std::uintptr_t marker = 0, actor = 0;
    std::uint32_t actor_uid = 0;
    return uid && ReadField(owner, 0, marker) && ReadField(marker, kStatusActor, actor) &&
        ReadField(actor, ship_addresses.offsets.uid, actor_uid) && actor_uid == uid;
}

void RememberMountBank(const MountBank& bank, const char* native_path) noexcept {
    const unsigned index = bank.server ? 1 : 0;
    auto& known = mount_binding.banks[index];
    if (known != bank) {
        known = bank;
        mount_binding.pending_writes[index] = {};
        mount_binding.query_reported[index] = false;
        mount_entries[index].store(bank.actor.entries, std::memory_order_release);
        QueueMountTransaction(MountEvent("health-bound", native_path, mount_binding, bank));
    }
}

bool ReadCurrentMountBank(std::uintptr_t entry, MountBank& bank) noexcept {
    for (const auto& known : mount_binding.banks) {
        if (known.actor.entries == entry) {
            return ReadMountBank(known.actor.actor, entry, bank) && bank == known;
        }
    }
    return false;
}

bool IsObservedMountEntry(std::uintptr_t entry) noexcept {
    return entry && (entry == mount_entries[0].load(std::memory_order_acquire) ||
                     entry == mount_entries[1].load(std::memory_order_acquire));
}

void TraceMountHealthQuery(const cdal_context& ctx) noexcept {
    if (!mount_trace_ready.load(std::memory_order_acquire) ||
        static_cast<std::uint16_t>(ctx.rbx) != 0) return;
    mount_attempts[3].fetch_add(1, std::memory_order_relaxed);
    if (!MightBeMountOwner(ctx.rsi)) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    MountBank bank{};
    if (!lock || !CurrentMount()) return;
    if (!ReadObservedBank(ctx.rsi, ctx.rax, bank)) {
        RefuseMount(mount_binding.occupied, mount_binding.definition, "typed-health-bank-or-realm-mismatch");
        return;
    }
    RememberMountBank(bank, "GetValueByKey native lookup");
    const unsigned index = bank.server ? 1 : 0;
    std::int64_t current = 0;
    std::uint64_t sequence = 0, checked_sequence = 0;
    if (!ReadField(ctx.rax, 0x48, sequence) || !ReadField(ctx.rax, ship_addresses.offsets.current, current) ||
        !ReadField(ctx.rax, 0x48, checked_sequence) || sequence != checked_sequence) return;
    if (!mount_binding.query_reported[index]) {
        mount_binding.query_reported[index] = true;
        auto event = MountEvent("health-query", "native typed lookup", mount_binding, bank);
        event.before = event.after = current;
        QueueMountTransaction(event);
    }
    auto& pending = mount_binding.pending_writes[index];
    if (!pending.event.transaction) return;
    const auto check = mount_health::CheckReadback(pending.sequence, sequence, current, pending.event.after);
    if (check == Readback::Waiting) return;
    const auto request = std::exchange(pending, {}).event;
    auto event = request;
    event.stage = check == Readback::Confirmed ? "bounded-readback-confirmed" : "bounded-readback-ambiguous";
    event.after = current;
    QueueMountHealthPair(request, event, mount_binding.pair_count);
}

std::uintptr_t GameCallerRva(std::uintptr_t caller) noexcept {
    const auto game = GetModuleHandleW(nullptr);
    return ExecutableImageAddress(game, caller) ? caller - reinterpret_cast<std::uintptr_t>(game) : 0;
}

bool MountRequestFrameMatches(const NativeMountRequest& request, std::uintptr_t stack, std::uintptr_t entry,
                              std::uint64_t generation) noexcept {
    std::uintptr_t return_pc = 0;
    return generation && request.event.generation == generation && request.event.entry == entry && request.return_pc &&
        stack <= request.return_slot && request.return_slot - stack < 0x4000 &&
        ReadField(request.return_slot, 0, return_pc) && return_pc == request.return_pc;
}

const NativeMountRequest* MatchingMountRequest(std::uintptr_t stack, std::uintptr_t entry) noexcept {
    return MountRequestFrameMatches(native_mount_request, stack, entry, mount_binding.generation)
        ? &native_mount_request : nullptr;
}

void TraceMountBoundedWrite(const cdal_context& ctx) noexcept {
    if (!IsObservedMountEntry(ctx.rdi)) return;
    std::uintptr_t caller = 0;
    if (!ReadField(ctx.rsp, 0x68, caller) || caller == mount_delta_return) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    MountBank bank{};
    std::int64_t before = 0;
    std::uint64_t sequence = 0;
    if (!lock || !CurrentMount() || !ReadCurrentMountBank(ctx.rdi, bank) ||
        !ReadField(ctx.rdi, ship_addresses.offsets.current, before) ||
        !ReadField(ctx.rdi, 0x48, sequence)) return;
    const auto requested = std::bit_cast<std::int64_t>(ctx.r8);
    const auto value = std::bit_cast<std::int64_t>(ctx.rbx);
    if (value == before) return;
    auto event = MountEvent("bounded-request", "setter request, cause unresolved", mount_binding, bank);
    event.transaction = ++mount_transaction;
    event.tick = GetTickCount64();
    event.caller = GameCallerRva(caller);
    event.before = before;
    event.after = value;
    event.request = requested;
    const auto* native = MatchingMountRequest(ctx.rsp, ctx.rdi);
    if (native) {
        event.transaction = native->event.transaction;
        event.forced = native->event.forced;
        event.source = native->event.source;
        event.detail = native->event.detail;
    }
    mount_binding.pending_writes[bank.server ? 1 : 0] = {event, sequence};
}

void TraceMountHpRequest(const cdal_context& ctx, std::uintptr_t dispatch_return,
                         std::uintptr_t apply_return) noexcept {
    const auto delta = std::bit_cast<std::int64_t>(ctx.rdi);
    if (!mount_trace_ready.load(std::memory_order_acquire) || delta >= 0 || ctx.rsp < 0x10008 ||
        static_cast<std::uint16_t>(ctx.rsi) != 0 || static_cast<std::uint16_t>(ctx.r13) != 0 ||
        !MightBeMountOwner(ctx.rbx) || !apply_return) return;
    std::uintptr_t caller = 0, target = 0, source = 0;
    std::uint8_t forced = 0;
    if (!ReadField(ctx.rbp, 0x118, caller) ||
        !ReadField(ctx.rbp, 0x120, target) || target != ctx.rbx ||
        !ReadField(ctx.rbp, 0x138, source) || !ReadField(ctx.rbp, 0x150, forced)) return;
    const auto caller_rva = GameCallerRva(caller);
    if (!caller_rva) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    MountBank bank{};
    std::int64_t before = 0;
    if (!lock || !CurrentMount() || !ReadObservedBank(target, ctx.rax, bank) ||
        !ReadField(ctx.rax, ship_addresses.offsets.current, before) ||
        before != std::bit_cast<std::int64_t>(ctx.r14)) return;

    RememberMountBank(bank, "prepared HP worker entry");
    auto event = MountEvent("hp-request", caller == dispatch_return ? "stat dispatcher" : "direct HP worker",
                            mount_binding, bank);
    event.transaction = ++mount_transaction;
    event.tick = GetTickCount64();
    event.caller = caller_rva;
    event.forced = forced;
    event.source = !source ? "null" : source == bank.actor.actor ? "self" :
        IsServerRideActor(source) ? "server-actor" : "present-unclassified";
    event.before = event.after = before;
    event.request = delta;
    native_mount_request = {event, ctx.rsp - sizeof(std::uintptr_t), apply_return};
}

void TraceMountDeltaCommit(const cdal_context& ctx, std::int64_t before, std::int64_t after) noexcept {
    if (!IsObservedMountEntry(ctx.rsi) || before == after) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    MountBank bank{};
    if (!lock || !CurrentMount() || !ReadCurrentMountBank(ctx.rsi, bank)) return;
    if (after < before && native_mount_request.event.before == before && MatchingMountRequest(ctx.rsp, ctx.rsi)) {
        const auto request = std::exchange(native_mount_request, {}).event;
        auto event = request;
        event.stage = "hp-committed";
        event.after = after;
        QueueMountHealthPair(request, event, mount_binding.pair_count);
        return;
    }
    auto event = MountEvent("delta-committed", "typed stat delta, cause unresolved", mount_binding, bank);
    std::uintptr_t caller = 0;
    if (ReadField(ctx.rsp, 0x38, caller)) event.caller = GameCallerRva(caller);
    event.before = before;
    event.after = after;
    QueueMountTransaction(event);
}

void InstallMountHealthTrace() {
    cdal::Feature mount_health_feature{"PSM", "Mount Health diagnostic"};
    std::string reason;
    if (!mount_health_feature.require({ids::WorldSystem::sInstance, ids::WorldSystem::ActorManager,
        ids::ClientUserActor::ControlledActorOffset, ids::pa::ClientUserActor::vftable,
        ids::pa::ClientChildOnlyInGameActor::vftable, ids::pa::ServerChildOnlyInGameActor::vftable,
        ids::pa::ServerNormalInGameActor::vftable, ids::Actor::Components, ids::ActorComponents::Status,
        ids::Actor::Key, ids::CommonStatusActorComponent::StatContainer,
        ids::CommonStatusActorComponent::DeadFlag, ids::CommonStatusActorComponent::CharacterInfoRow,
        ids::CharacterInfoManager::sInstance, ids::VehicleInfoManager::sInstance, ids::Actor::GetVehicleKey,
        ids::Actor::AcquireRiderBySeat, ids::ServerMercenaryClan::Unsummon, ids::CharacterInfo::ReadBinary,
        ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36, ids::StatusComponent::GetValueByKey, ids::StatusComponent::StatEntries,
        ids::StatusComponent::ApplyHpDelta, ids::StatusComponent::ApplyStatDelta,
        ids::StatusComponent::GetStatEntry, ids::StatEntry::Current, ids::StatEntry::Max,
        ids::StatEntry::Floor, ids::StatEntry::Overcap, ids::StatEntry::ApplyDelta,
        ids::StatEntry::GetValueAt, ids::StatEntry::SetCurrentBody, ids::StatEntry::ApplyDelta_AfterSetCurrent,
        cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_MountedActor, cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_UnriddenActor, cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_VehicleInfo,
        cdal::ids::StatusComponent::GetValueByKey_HealthQuery, cdal::ids::StatusComponent::ApplyHpDelta_Prepared, cdal::ids::StatEntry::SetCurrentBody_BoundedWrite,
        cdal::ids::StatEntry::SetCurrentBody_BeforeBoundedStore}, &reason)) {
        Disable(mount_health_feature, reason);
        return;
    }
    if (!ship_ready.load(std::memory_order_acquire) || !PackedDamageTraceAvailable() ||
        !PackedResourceCommitTraceAvailable()) {
        Disable(mount_health_feature, "shared ride, HP worker and stat observations must all verify");
        return;
    }
    const auto driver = cdal::address(ids::Actor::AcquireRiderBySeat);
    const auto clan = cdal::address(ids::ServerMercenaryClan::Unsummon);
    const auto reader = cdal::address(ids::CharacterInfo::ReadBinary);
    const auto writer = cdal::address(ids::StatEntry::SetCurrentBody);
    const auto before_store = cdal::address(cdal::ids::StatEntry::SetCurrentBody_BeforeBoundedStore);
    const auto delta = cdal::address(ids::StatEntry::ApplyDelta);
    const auto commit = cdal::address(ids::StatEntry::ApplyDelta_AfterSetCurrent);
    mount_trace_world = cdal::address(ids::WorldSystem::sInstance);
    if (!ImageData(mount_trace_world) ||
        !MountWitness(driver, 0x24, {0x48,0x8b,0x43,0x68,0x48,0x8b,0x50,0x48}) ||
        !MountWitness(driver, 0x31, {0x38,0x8a,0xeb,0,0,0}) ||
        !MountWitness(driver, 0x5c, {0x8b,0x5c,0x8b,0x48}) ||
        !MountWitness(clan, 0x5d, {0x48,0x8b,0x43,0x68,0x48,0x8b,0x88,0x18,0x01,0,0,0x8b,0x59,0x18}) ||
        !MountWitness(clan, 0x7f, {0x3b,0x58,0x60}) || !MountWitness(clan, 0xa0, {0x48,0x8b,0x40,0x20}) ||
        !MountWitness(reader, 0x4d, {0x8b,0x45,0x20,0x89,0x07}) ||
        !MountWitness(writer, 0x1c, {0x48,0x8b,0x49,0x20,0x4c,0x89,0xc3}) ||
        before_store < writer + 8 ||
        !MountWitness(writer, before_store - writer - 8, {0x48,0xff,0x47,0x48}) ||
        !MountWitness(writer, before_store - writer + 12, {0x48,0x89,0x5f,0x08}) ||
        !VehicleBytes(delta, commit, {0x0f,0xb7,0x16,0x48,0x8b,0x0d}) ||
        !NativeCallTargets(delta, commit - 5, writer)) {
        Disable(mount_health_feature, "stock mount identity or Health settlement instructions did not verify");
        return;
    }
    mount_delta_return = commit;
    mount_trace_ready.store(true, std::memory_order_release);
    mount_health_feature.on();
    Log("mount-health: read-only diagnostic ready for horse, A.T.A.G., Blackstar and registered Wyvern");
}
