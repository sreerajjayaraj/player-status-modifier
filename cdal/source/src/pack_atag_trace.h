// Included after the mount Health observer in pack_vehicle.cpp.
using atag_trace::Stat;
using atag_trace::Subject;

struct AtagSites {
    std::uintptr_t owner_call = 0, driver_call = 0;
    std::uintptr_t selector = 0, rate = 0, amount = 0;
};

struct AtagEntry {
    ActorStatus actor{};
    std::uintptr_t entry = 0;
    Subject subject = Subject::Unrelated;
    Stat stat = Stat::Other;
    std::uint16_t selector = UINT16_MAX;
    bool server = false;
    PendingDirectWrite pending{};
};

struct AtagRide {
    Vessel mount{};
    MountDefinition definition{};
    std::uintptr_t world = 0, user = 0;
    std::uint32_t pilot = 0;
    std::uint64_t generation = 0, seen = 0;
    std::array<unsigned, 6> rows{};
    std::array<AtagEntry, 8> entries{};
    std::array<ULONGLONG, 8> next_rate{}, next_recovery{}, next_direct{};
};

AtagSites atag_sites{};
AtagRide atag_ride{};
std::uint64_t atag_generation = 0;
unsigned atag_recorded_rides = 0;
std::atomic<bool> atag_trace_ready{false};
std::atomic<std::uint32_t> atag_live_uid{0};
std::atomic<std::uint32_t> atag_pilot_uid{0};
std::array<std::atomic<std::uintptr_t>, 8> atag_entries{};
std::array<std::atomic<std::uint64_t>, 2> atag_skill_calls{};
constexpr ULONGLONG kAtagEvidenceLifetime = 12000;
thread_local NativeMountRequest atag_hp_request{};

const char* AtagSubjectName(Subject subject) noexcept {
    if (subject == Subject::Mount) return "mount";
    return subject == Subject::Driver ? "driver" : "-";
}

MtEvent AtagEvent(const char* stage, const char* detail, const AtagEntry& entry) noexcept {
    MtEvent event{stage, detail, Kind::Atag, atag_ride.generation};
    event.ride = atag_ride.mount.uid;
    event.rider = atag_ride.pilot;
    event.character = atag_ride.definition.character_key;
    event.vehicle = atag_ride.definition.vehicle_key;
    event.actor_uid = entry.actor.uid;
    event.actor = entry.actor.actor;
    event.owner = entry.actor.container;
    event.entry = entry.entry;
    event.server = entry.server;
    event.selector = entry.selector;
    event.subject = AtagSubjectName(entry.subject);
    event.stat = entry.stat == Stat::Health ? "Health" : entry.stat == Stat::Stamina ? "Stamina" : "-";
    return event;
}

void QueueAtagEvent(MtEvent event) noexcept {
    const auto stat = atag_trace::SelectStat(event.selector);
    const unsigned lane = (std::strcmp(event.subject, "driver") == 0 ? 3u : 0u) +
        (stat == Stat::Health ? 1u : stat == Stat::Stamina ? 2u : 0u);
    if (atag_recorded_rides <= 24 && atag_ride.rows[lane] < 64) {
        ++atag_ride.rows[lane];
        QueueMountEvent(event);
    }
}

void ClearAtagRide(const char* reason) noexcept {
    if (atag_ride.generation) QueueAtagEvent(AtagEvent("atag-invalidated", reason, {}));
    atag_live_uid.store(0, std::memory_order_release);
    atag_pilot_uid.store(0, std::memory_order_release);
    for (auto& entry : atag_entries) entry.store(0, std::memory_order_release);
    atag_ride = {};
}

bool ReadAtagDefinition(std::uintptr_t actor, Vessel& ride, MountDefinition& definition) noexcept {
    CachedRow character{}, vehicle{};
    std::uint32_t key = 0;
    std::uint16_t ordinal = UINT16_MAX;
    return ReadVessel(actor, ride) && CharacterVehicleBranch(ride.category) &&
        ReadCachedRow(ship_addresses.characters, ride.source_index, character) &&
        ReadField(character.row, 0, key) && mount_health::Identify(16988, 0x3F87111C, key) == Kind::Atag &&
        ReadField(character.row, ship_addresses.character_vehicle_link, ordinal) && ReadCachedRow(ship_addresses.vehicles, ordinal, vehicle) &&
        ReadMountDefinition(ride, ordinal, vehicle.row, definition) && definition.kind == Kind::Atag;
}

bool ReadAtagPilot(ControlledActor& selected, std::uint32_t& uid) noexcept {
    return ReadControlledActor(selected) && ReadField(selected.actor, ship_addresses.offsets.uid, uid) && uid;
}

bool BindAtagRide(const Vessel& ride, const MountDefinition& definition, const char* source) noexcept {
    std::uintptr_t world = 0;
    ControlledActor selected{};
    MountOwner authority{};
    std::uint32_t pilot = 0;
    if (!ReadField(mount_trace_world, 0, world) || !world ||
        !ReadAtagPilot(selected, pilot) || !ReadMountOwner(ride, authority) ||
        ride.uid == pilot || mount_health::CheckOwner(Kind::Atag, pilot, authority.driver,
            authority.owner, authority.registration) != Ownership::Accepted) {
        OccupiedRide rejected{};
        rejected.ride = ride;
        rejected.player.uid = pilot;
        RefuseMount(rejected, definition, "atag-seat-zero-or-selected-driver-mismatch");
        return false;
    }
    if (!atag_ride.generation || atag_ride.mount.uid != ride.uid || atag_ride.pilot != pilot ||
        atag_ride.user != selected.user || atag_ride.definition.character_key != definition.character_key ||
        atag_ride.world != world) {
        ClearAtagRide("A.T.A.G. ride or driver changed");
        atag_ride.generation = ++atag_generation;
        ++atag_recorded_rides;
        atag_ride.mount = ride;
        atag_ride.pilot = pilot;
        atag_ride.user = selected.user;
        atag_ride.world = world;
        atag_ride.definition = definition;
        atag_pilot_uid.store(pilot, std::memory_order_release);
        atag_live_uid.store(ride.uid, std::memory_order_release);
        AtagEntry observed{};
        observed.actor.actor = ride.actor;
        observed.actor.uid = ride.uid;
        observed.server = IsServerRideActor(ride.actor);
        observed.subject = Subject::Mount;
        QueueAtagEvent(AtagEvent("atag-ride-verified", source, observed));
    } else if (IsServerRideActor(ride.actor)) {
        // Prefer a fresh authoritative actor for seat validation.
        atag_ride.mount = ride;
    }
    atag_ride.seen = GetTickCount64();
    return true;
}

void SeedAtagFromHud(const MountBinding& binding) noexcept {
    if (atag_trace_ready.load(std::memory_order_acquire)) {
        BindAtagRide(binding.occupied.ride, binding.definition, "verified HUD and seat zero");
    }
}

bool AtagRideStillCurrent(ControlledActor& selected) noexcept {
    std::uintptr_t world = 0;
    std::uint32_t pilot = 0;
    Vessel ride{};
    MountOwner owner{};
    if (atag_ride.generation && GetTickCount64() - atag_ride.seen <= kAtagEvidenceLifetime &&
        ReadField(mount_trace_world, 0, world) && world == atag_ride.world &&
        ReadAtagPilot(selected, pilot) && pilot == atag_ride.pilot && selected.user == atag_ride.user &&
        ReadVessel(atag_ride.mount.actor, ride) && ride == atag_ride.mount && ReadMountOwner(ride, owner) &&
        mount_health::CheckOwner(Kind::Atag, pilot, owner.driver, owner.owner,
                                owner.registration) == Ownership::Accepted) return true;
    ClearAtagRide("A.T.A.G. evidence expired or current pilot, ride or world changed");
    return false;
}

bool AtagOwnerActor(std::uintptr_t owner, std::uintptr_t& actor) noexcept {
    std::uintptr_t marker = 0;
    return ReadField(owner, 0, marker) && ReadField(marker, kStatusActor, actor);
}

bool ReadAtagActor(std::uintptr_t actor, const ControlledActor& current, AtagEntry& entry) noexcept {
    ActorStatus status{};
    if (!ReadActorStatus(actor, ship_addresses.offsets, status)) return false;
    const auto subject = atag_trace::SelectSubject(status.uid, atag_ride.mount.uid, atag_ride.pilot);
    const bool server = IsServerRideActor(actor);
    if (subject == Subject::Unrelated) return false;
    if (subject == Subject::Driver) {
        if (actor != current.actor && actor != current.server_actor) return false;
    } else if (actor != atag_ride.mount.actor) {
        Vessel alternate{};
        MountDefinition definition{};
        MountOwner owner{};
        if (!ReadAtagDefinition(actor, alternate, definition) ||
            definition.character_key != atag_ride.definition.character_key ||
            !ReadMountOwner(alternate, owner) ||
            mount_health::CheckOwner(Kind::Atag, atag_ride.pilot, owner.driver, owner.owner,
                                    owner.registration) != Ownership::Accepted) return false;
    }
    entry.actor = status;
    entry.subject = subject;
    entry.server = server;
    return true;
}

bool ReadAtagEntry(std::uintptr_t owner, std::uintptr_t pointer, const ControlledActor& current,
                   AtagEntry& out) noexcept {
    std::uintptr_t actor = 0;
    std::uint16_t selector = UINT16_MAX;
    if (!ReadField(pointer, 0, selector) || !AtagOwnerActor(owner, actor) ||
        !ReadAtagActor(actor, current, out) || out.actor.container != owner || pointer < out.actor.entries) {
        return false;
    }
    const auto stat = atag_trace::SelectStat(selector);
    const auto distance = pointer - out.actor.entries;
    if (stat == Stat::Other || (stat == Stat::Health && distance) ||
        !g_vehicle_stat_stride || distance % g_vehicle_stat_stride || distance / g_vehicle_stat_stride >= kMaxStatSlots) return false;
    out.entry = pointer;
    out.selector = selector;
    out.stat = stat;
    return true;
}

std::size_t AtagEntrySlot(const AtagEntry& entry) noexcept {
    return (entry.subject == Subject::Driver ? 4 : 0) + (entry.stat == Stat::Stamina ? 2 : 0) +
        (entry.server ? 1 : 0);
}

AtagEntry& RememberAtagEntry(const AtagEntry& observed, const char* route) noexcept {
    const auto index = AtagEntrySlot(observed);
    auto& slot = atag_ride.entries[index];
    if (slot.entry != observed.entry || slot.actor != observed.actor) {
        slot = observed;
        atag_entries[index].store(slot.entry, std::memory_order_release);
        QueueAtagEvent(AtagEvent("atag-entry-bound", route, slot));
    }
    return slot;
}

bool KnownAtagEntry(std::uintptr_t entry) noexcept {
    if (!entry) return false;
    for (const auto& slot : atag_entries) {
        if (slot.load(std::memory_order_acquire) == entry) return true;
    }
    return false;
}

AtagEntry* CurrentAtagEntry(std::uintptr_t entry, const ControlledActor& selected) noexcept {
    for (auto& slot : atag_ride.entries) {
        if (slot.entry != entry) continue;
        AtagEntry checked{};
        if (ReadAtagEntry(slot.actor.container, entry, selected, checked) && checked.actor == slot.actor &&
            checked.subject == slot.subject && checked.stat == slot.stat && checked.server == slot.server) return &slot;
        atag_entries[AtagEntrySlot(slot)].store(0, std::memory_order_release);
        slot = {};
        return nullptr;
    }
    return nullptr;
}

void TraceAtagEntry(std::uintptr_t owner, std::uintptr_t pointer) noexcept {
    const auto active_uid = atag_live_uid.load(std::memory_order_acquire);
    if (!active_uid) return;
    std::uint16_t selector = UINT16_MAX;
    std::uintptr_t actor = 0;
    std::uint32_t uid = 0;
    if (!ReadField(pointer, 0, selector) || atag_trace::SelectStat(selector) == Stat::Other ||
        !AtagOwnerActor(owner, actor) || !ReadField(actor, ship_addresses.offsets.uid, uid) ||
        (uid != active_uid && uid != atag_pilot_uid.load(std::memory_order_acquire))) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    ControlledActor selected{};
    AtagEntry observed{};
    if (!lock || !AtagRideStillCurrent(selected) || !ReadAtagEntry(owner, pointer, selected, observed)) return;
    auto& entry = RememberAtagEntry(observed, "native stat lookup");
    const auto& pending = entry.pending;
    if (!pending.event.transaction) return;
    std::int64_t current = 0;
    std::uint64_t sequence = 0, again = 0;
    if (!ReadField(pointer, 0x48, sequence) ||
        !ReadField(pointer, ship_addresses.offsets.current, current) ||
        !ReadField(pointer, 0x48, again) || sequence != again) return;
    const auto result = mount_health::CheckReadback(pending.sequence, sequence, current, pending.event.after);
    if (result == Readback::Waiting) return;
    auto event = std::exchange(entry.pending, {}).event;
    event.stage = result == Readback::Confirmed ? "atag-bounded-confirmed" : "atag-bounded-ambiguous";
    event.after = current;
    QueueAtagEvent(event);
}

const MtEvent* PairedAtagHp(std::uintptr_t stack, const AtagEntry& entry) noexcept {
    const auto& request = atag_hp_request;
    std::uintptr_t actual_return = 0;
    if (request.event.entry != entry.entry || request.event.generation != atag_ride.generation ||
        !request.return_pc || stack > request.return_slot || request.return_slot - stack > 0x4000 ||
        !ReadField(request.return_slot, 0, actual_return) || actual_return != request.return_pc) return nullptr;
    return &request.event;
}

void TraceAtagDelta(std::uintptr_t pointer, std::int64_t before, std::int64_t after,
                    std::uintptr_t caller, std::uintptr_t stack) noexcept {
    if (before == after || !KnownAtagEntry(pointer)) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    ControlledActor selected{};
    if (!lock || !AtagRideStillCurrent(selected)) return;
    const auto* entry = CurrentAtagEntry(pointer, selected);
    if (!entry) return;
    auto& next = atag_ride.next_recovery[AtagEntrySlot(*entry)];
    if (after > before) {
        const auto now = GetTickCount64();
        if (now < next) return;
        next = now + 2000;
    }
    auto event = AtagEvent("atag-delta-committed", "native typed stat commit", *entry);
    event.caller = GameCallerRva(caller);
    if (const auto* hp = PairedAtagHp(stack, *entry)) {
        event = *hp;
        event.stage = "atag-hp-committed";
    }
    event.before = before;
    event.after = after;
    QueueAtagEvent(event);
}

void TraceAtagRate(std::uintptr_t pointer, std::int64_t rate, std::uint64_t elapsed) noexcept {
    if (rate >= 0 || !elapsed || !KnownAtagEntry(pointer)) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    ControlledActor selected{};
    if (!lock || !AtagRideStillCurrent(selected)) return;
    const auto* entry = CurrentAtagEntry(pointer, selected);
    if (!entry || entry->stat != Stat::Stamina) return;
    auto& next = atag_ride.next_rate[AtagEntrySlot(*entry)];
    const auto now = GetTickCount64();
    if (now < next) return;
    next = now + 1500;
    auto event = AtagEvent("atag-rate-input", "native evaluated rate input", *entry);
    event.request = rate;
    event.operation = "rate";
    event.elapsed = elapsed;
    QueueAtagEvent(event);
}

void TraceAtagBounded(const cdal_context& ctx) noexcept {
    if (!KnownAtagEntry(ctx.rdi)) return;
    std::uintptr_t caller = 0;
    if (!ReadField(ctx.rsp, 0x68, caller) || caller == mount_delta_return) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    ControlledActor selected{};
    if (!lock || !AtagRideStillCurrent(selected)) return;
    auto* entry = CurrentAtagEntry(ctx.rdi, selected);
    std::int64_t before = 0;
    std::uint64_t sequence = 0;
    const auto expected = std::bit_cast<std::int64_t>(ctx.rbx);
    if (!entry || !ReadField(ctx.rdi, ship_addresses.offsets.current, before) || before == expected ||
        !ReadField(ctx.rdi, 0x48, sequence)) return;
    auto& next = atag_ride.next_direct[AtagEntrySlot(*entry)];
    const auto now = GetTickCount64();
    if (now < next) return;
    next = now + 1000;
    auto event = AtagEvent("atag-bounded-candidate", "native direct setter, pending readback", *entry);
    event.caller = GameCallerRva(caller);
    event.before = before;
    event.after = expected;
    event.request = std::bit_cast<std::int64_t>(ctx.r8);
    event.transaction = ++mount_transaction;
    entry->pending = {event, sequence};
    QueueAtagEvent(event);
}

void TraceAtagHp(const cdal_context& ctx, std::uintptr_t dispatcher_return,
                std::uintptr_t apply_return) noexcept {
    if (!atag_trace_ready.load(std::memory_order_acquire) ||
        static_cast<std::uint16_t>(ctx.rsi) != 0 || static_cast<std::uint16_t>(ctx.r13) != 0) return;
    const auto delta = std::bit_cast<std::int64_t>(ctx.rdi);
    if (delta >= 0 || ctx.rsp < 0x10008) return;
    std::uintptr_t caller = 0, owner = 0, source = 0, actor = 0;
    std::uint8_t forced = 0;
    if (!ReadField(ctx.rbp, 0x118, caller) || !ReadField(ctx.rbp, 0x120, owner) || owner != ctx.rbx ||
        !ReadField(ctx.rbp, 0x138, source) || !ReadField(ctx.rbp, 0x150, forced) ||
        !AtagOwnerActor(owner, actor) || !GameCallerRva(caller)) return;

    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    ControlledActor selected{};
    if (!AtagRideStillCurrent(selected)) {
        Vessel ride{};
        MountDefinition definition{};
        if (!IsServerRideActor(actor) || !ReadAtagDefinition(actor, ride, definition) ||
            !BindAtagRide(ride, definition, "native HP target and seat zero") ||
            !AtagRideStillCurrent(selected)) return;
    }
    AtagEntry observed{};
    std::int64_t before = 0;
    if (!ReadAtagEntry(owner, ctx.rax, selected, observed) || observed.stat != Stat::Health ||
        !ReadField(ctx.rax, ship_addresses.offsets.current, before) ||
        before != std::bit_cast<std::int64_t>(ctx.r14)) return;
    RememberAtagEntry(observed, "prepared HP worker entry");
    auto event = AtagEvent("atag-hp-request", caller == dispatcher_return ? "stat dispatcher" : "direct HP worker",
                          observed);
    event.caller = GameCallerRva(caller);
    event.forced = forced;
    event.source = !source ? "null" : source == actor ? "self" :
        IsServerRideActor(source) ? "server-actor" : "present-unclassified";
    event.before = event.after = before;
    event.request = delta;
    event.transaction = ++mount_transaction;
    atag_hp_request = {event, ctx.rsp - sizeof(std::uintptr_t), apply_return};
    QueueAtagEvent(event);
}

template <Subject subject>
void ObserveAtagSkillCall(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    if (!atag_trace_ready.load(std::memory_order_acquire)) return;
    constexpr bool driver = subject == Subject::Driver;
    atag_skill_calls[driver ? 1 : 0].fetch_add(1, std::memory_order_relaxed);
    std::uintptr_t actor = 0;
    Vessel ride{};
    MountDefinition definition{};
    if (!ReadField(ctx.rsi, kStatusActor, actor) || !IsServerRideActor(actor) ||
        !ReadAtagDefinition(actor, ride, definition)) return;

    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    ControlledActor controlled{};
    if (!lock || !BindAtagRide(ride, definition, driver ? "native driver resource scope" : "native skill owner") ||
        !AtagRideStillCurrent(controlled)) return;
    AtagEntry payer{};
    if (!ReadAtagActor(driver ? ctx.r15 : actor, controlled, payer) ||
        payer.subject != subject || payer.actor.container != ctx.rcx) {
        OccupiedRide refused{};
        refused.ride = ride;
        refused.player.uid = atag_ride.pilot;
        RefuseMount(refused, definition, driver ? "atag-native-driver-payer-owner-mismatch" :
            "atag-native-mount-payer-owner-mismatch");
        return;
    }

    std::uintptr_t elements = 0;
    std::uint32_t count = 0;
    std::uint16_t skill = UINT16_MAX;
    const auto apply = static_cast<std::uint8_t>(ctx.r9);
    if (!ReadField(ctx.rdx, 0, skill) || skill == UINT16_MAX || apply > 1 ||
        !ReadField(ctx.r8, 8, count) || count > 48 || (count && !ReadField(ctx.r8, 0, elements))) return;
    const auto route = driver ? "native driver skill list" : "native mount skill list";
    auto summary = AtagEvent("atag-skill-list", route, payer);
    summary.skill = skill;
    summary.caller = GameCallerRva(driver ? atag_sites.driver_call : atag_sites.owner_call);
    summary.request = count;
    summary.operation = apply ? "apply" : "remove";
    QueueAtagEvent(summary);
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint16_t selector = UINT16_MAX;
        std::uint8_t rate = 0;
        std::int64_t amount = 0;
        const std::uintptr_t offset = i * 0x18;
        if (!ReadField(elements, offset + atag_sites.selector, selector) ||
            !ReadField(elements, offset + atag_sites.rate, rate) ||
            !ReadField(elements, offset + atag_sites.amount, amount)) return;
        const auto stat = atag_trace::SelectStat(selector);
        if (stat == Stat::Other) continue;
        payer.selector = selector;
        payer.stat = stat;
        auto event = AtagEvent("atag-skill-request", route, payer);
        event.skill = skill;
        event.caller = summary.caller;
        event.request = amount;
        event.operation = rate ? (apply ? "apply-rate" : "remove-rate") :
            (apply ? "apply-once" : "remove-once");
        QueueAtagEvent(event);
    }
}

void InstallAtagTrace() {
    cdal::Feature atag_feature{"PSM", "A.T.A.G. mount and driver resource diagnostic"};
    std::string reason;
    if (!atag_feature.require({ids::StatusComponent::ApplySkillResources, ids::SkillInfo::UseResourceStatList,
        ids::SkillInfo::UseDriverResourceStatList, ids::UseResourceStat::StatusInfo, ids::UseResourceStat::IsRegen,
        ids::UseResourceStat::VaryStatAmount, ids::Actor::AcquireRiderBySeat, ids::StatEntry::Stride,
        cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources, cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources_OwnerCall,
        cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources_DriverCall}, &reason)) {
        Disable(atag_feature, reason);
        return;
    }
    if (!g_vehicle_stat_stride || !mount_trace_ready.load(std::memory_order_acquire)) {
        Disable(atag_feature, "verified shared mount diagnostic unavailable");
        return;
    }
    const auto worker = cdal::address(ids::StatusComponent::ApplySkillResources);
    const auto seat = cdal::address(ids::Actor::AcquireRiderBySeat);
    const auto parent = cdal::address(cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources);
    const auto owner_call = cdal::address(cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources_OwnerCall);
    const auto driver_call = cdal::address(cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources_DriverCall);
    const auto owner_list = cdal::value(ids::SkillInfo::UseResourceStatList);
    const auto driver_list = cdal::value(ids::SkillInfo::UseDriverResourceStatList);
    const auto selector = cdal::value(ids::UseResourceStat::StatusInfo);
    const auto rate = cdal::value(ids::UseResourceStat::IsRegen);
    const auto amount = cdal::value(ids::UseResourceStat::VaryStatAmount);
    if (!worker || !seat || !StockCodeMatches(worker) || owner_list != 0xA0 || driver_list != 0xC0 ||
        selector != 2 || rate != 4 || amount != 8 ||
        owner_call != parent + 0x7D || driver_call != parent + 0x16F ||
        !MountWitness(parent, 0x6C, {0x49,0x81,0xc0,0xa0,0,0,0,0x45,0x0f,0xb6,0xce,
                                     0x48,0x8b,0xd7}) ||
        !MountWitness(parent, 0x15E, {0x49,0x81,0xc0,0xc0,0,0,0,0x45,0x0f,0xb6,0xce,
                                      0x48,0x8b,0xd7}) ||
        !MountWitness(parent, 0x7A, {0x48,0x8b,0xcb}) ||
        !MountWitness(parent, 0x16C, {0x48,0x8b,0xcb}) ||
        !MountWitness(worker, 0x393, {0x48,0x8d,0x0c,0x40,0x4c,0x8d,0x3c,0xce}) || // 0x18-byte elements
        !MountWitness(worker, 0x3B3, {0x80,0x7e,0xf2,0x00}) || // Element base + 4, IsRegen.
        !MountWitness(worker, 0x3CF, {0x0f,0xb7,0x46,0xf0}) || // Element base + 2, StatusInfo.
        !MountWitness(worker, 0x429, {0x4c,0x8b,0x4e,0xf6}) || // Element base + 8, VaryStatAmount.
        !MountWitness(parent, 0x31, {0x48,0x8b,0xf1}) || // RSI retains the mount status object.
        !MountWitness(parent, 0xAC, {0x45,0x33,0xc0}) || // Seat zero.
        !MountWitness(parent, 0xB3, {0x48,0x8b,0x4e,0x08}) ||
        !NativeCallTargets(parent, parent + 0xB7, seat) ||
        !MountWitness(parent, 0xC8, {0x4c,0x8b,0x78,0x08}) || // R15 receives the scoped driver.
        !MountWitness(parent, 0x135, {0x49,0x8b,0x47,0x68,0x48,0x8b,0x48,0x20,0x48,0x8b,0x59,0x18}) ||
        !NativeCallTargets(parent, owner_call, worker) || !NativeCallTargets(parent, driver_call, worker)) {
        Disable(atag_feature, "native A.T.A.G. owner/driver resource instructions or hook ownership did not verify");
        return;
    }
    auto hooks = std::make_unique<std::array<MidHook, 2>>();
    if (!HookOfficialCode((*hooks)[0], cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources_OwnerCall, cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources,
                          ObserveAtagSkillCall<Subject::Mount>, reason, true) ||
        !HookOfficialCode((*hooks)[1], cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources_DriverCall, cdal::ids::StatusComponent::ApplySkillOwnerAndDriverResources,
                          ObserveAtagSkillCall<Subject::Driver>, reason, true)) {
        hooks.reset();
        Disable(atag_feature, reason);
        return;
    }
    atag_sites = {owner_call, driver_call, *selector, *rate, *amount};
    hooks.release();
    atag_trace_ready.store(true, std::memory_order_release);
    atag_feature.on();
    Log("mount-health: A.T.A.G. Health and Stamina mount/driver diagnostic ready");
}
