constexpr std::uintptr_t kHudRideUid = 0x370;
constexpr std::uintptr_t kVehicleComponent = 0x48;
constexpr std::uintptr_t kCurrentRideRecord = 0x18;
constexpr std::uintptr_t kRideRecordUid = 0x10;
constexpr std::uintptr_t kVehicleIndexInFrame = 0x1A0;
constexpr std::uintptr_t kHudVehicleKeyCall = 0x27F;
// The native StatEntry write sequence also used by the mount Health observers.
constexpr std::uintptr_t kShipWriteSequence = 0x48;
constexpr ULONGLONG kShipReadbackLifetime = 5000;
constexpr unsigned kShipHealingLogLimit = 24;

struct ShipAddresses {
    ActorOffsets offsets;
    std::uintptr_t characters = 0, gimmicks = 0, vehicles = 0;
    std::uintptr_t server_normal = 0, server_child = 0;
    std::uintptr_t character_vehicle_link = 0x9E;
};

struct Vessel {
    std::uintptr_t actor = 0, components = 0, marker = 0, owner = 0;
    std::uint32_t uid = 0;
    std::uint16_t source_index = UINT16_MAX;
    std::uint8_t category = 0;

    bool operator==(const Vessel&) const = default;
};

struct OccupiedRide {
    ActorStatus player;
    Vessel ride;
    std::uintptr_t user = 0, controller = 0, component = 0, record = 0;

    bool operator==(const OccupiedRide&) const = default;
};

struct VesselMetadata {
    CachedRow source, vehicle;
    std::uint16_t index = UINT16_MAX;
    std::uint32_t key = 0, type = 0;

    bool operator==(const VesselMetadata&) const = default;
};

struct ShipSelection {
    OccupiedRide occupied;
    VesselMetadata metadata;
    ActorStatus hull;
    Vessel hull_source;
    std::uintptr_t hull_vtable = 0;
};

struct ShipPending {
    OccupiedRide occupied;
    std::uintptr_t frame = 0;
    DWORD thread = 0;
};

struct ShipReadback {
    unsigned id = 0;
    ULONGLONG tick = 0;
    std::uint64_t sequence = 0;
    std::int64_t adjusted = 0;
};

ShipAddresses ship_addresses;
std::atomic<bool> ship_ready{false};
std::atomic<std::uintptr_t> ship_entry{0};
std::mutex ship_mutex;
ShipPending ship_pending;
ShipSelection ship_selection;
ShipReadback ship_readback;
unsigned ship_binding_logs = 0, ship_healing_logs = 0;

bool CharacterVehicleBranch(std::uint8_t category) {
    return category == 1 || (category >= 3 && category <= 9 && category != 7);
}

bool ReadVessel(std::uintptr_t actor, Vessel& out) {
    const auto& offsets = ship_addresses.offsets;
    Vessel next{};
    next.actor = actor;
    std::uintptr_t metadata = 0, gimmick = 0;
    std::uint8_t dead = 0;
    if (!ReadField(actor, offsets.uid, next.uid) || !next.uid ||
        !ReadField(actor, offsets.components, next.components) ||
        !ReadField(actor, kActorMetadata, metadata) || !ReadField(metadata, 1, next.category) ||
        !ReadField(next.components, offsets.status, next.marker) ||
        !ReadField(next.marker, offsets.dead, dead) || dead ||
        !ReadField(next.marker, offsets.container, next.owner) || next.owner < 0x10000) return false;

    if (!(CharacterVehicleBranch(next.category)
        ? ReadField(next.marker, offsets.character_row, next.source_index)
        : (next.category == 7 && ReadField(next.components, 0x30, gimmick) &&
           ReadField(gimmick, 0x48, next.source_index))) || next.source_index == UINT16_MAX) return false;
    out = next;
    return true;
}

struct RideProbe {
    std::uint32_t hud = 0, link = 0, actor = 0;
    const char* failed = "";
};

bool ReadOccupiedRide(std::uintptr_t controller, std::uintptr_t ride, OccupiedRide& out,
                      RideProbe* probe = nullptr) {
    OccupiedRide next{};
    ControlledActor selected{};
    RideProbe sample{};
    const auto refuse = [&](const char* reason) {
        sample.failed = reason;
        if (probe) *probe = sample;
        return false;
    };
    if (probe) {
        ReadField(controller, kHudRideUid, sample.hud);
        ReadField(ride, ship_addresses.offsets.uid, sample.actor);
    }
    if (!ReadControlledActor(selected)) return refuse("controlled-actor-unavailable");
    if (ride == selected.actor || ride == selected.server_actor) return refuse("ride-aliases-controlled-actor");
    if (!ReadActorStatus(selected.actor, ship_addresses.offsets, next.player) ||
        next.player.container != selected.container) return refuse("controlled-status-owner-mismatch");
    if (!ReadField(controller, kHudRideUid, sample.hud) || !sample.hud) return refuse("hud-ride-uid-missing");
    if (!ReadField(next.player.components, kVehicleComponent, next.component) ||
        !ReadField(next.component, kCurrentRideRecord, next.record) ||
        !ReadField(next.record, kRideRecordUid, sample.link) || !sample.link) return refuse("native-ride-link-missing");
    if (sample.link != sample.hud) return refuse("hud-and-native-ride-uid-differ");
    if (!ReadVessel(ride, next.ride)) return refuse("ride-actor-status-or-definition-missing");
    sample.actor = next.ride.uid;
    if (sample.actor != sample.link || sample.actor == next.player.uid) return refuse("resolved-ride-uid-mismatch");
    if (next.ride.owner == next.player.container || next.ride.owner == selected.server_container) {
        return refuse("ride-and-controlled-stat-owner-alias");
    }
    next.user = selected.user;
    next.controller = controller;
    if (probe) *probe = sample;
    out = next;
    return true;
}

bool ReadVesselMetadata(const Vessel& ride, std::uint16_t index, std::uintptr_t record, VesselMetadata& out) {
    VesselMetadata next{};
    next.index = index;
    const bool character = CharacterVehicleBranch(ride.category);
    const auto source = character ? ship_addresses.characters : ship_addresses.gimmicks;
    std::uint16_t link = UINT16_MAX;
    VehicleInfoFields fields{};
    if (!ReadCachedRow(source, ride.source_index, next.source) ||
        !ReadField(next.source.row, character ? ship_addresses.character_vehicle_link : 0x2E8, link) || link != index ||
        !ReadCachedRow(ship_addresses.vehicles, index, next.vehicle) || next.vehicle.row != record ||
        !ReadVehicleInfo(record, fields) || fields.platform != 1 || fields.blocked) return false;

    next.key = fields.key;
    next.type = fields.type;
    if (!((next.key == 16970 && next.type == 0x4798223F) ||
          (next.key == 16964 && next.type == 0x2197F080) ||
          (next.key == 16981 && next.type == 0x1C2DC3E1))) return false;
    out = next;
    return true;
}

void RevokeShipReadback(const char* reason) {
    if (!ship_readback.id) return;
    const auto pending = std::exchange(ship_readback, {});
    Log("ship-healing: readback-revoked id=%u uid=%u vehicle=%u reason=%s",
        pending.id, ship_selection.hull.uid, ship_selection.metadata.key, reason);
}

void ResetShipSelection() {
    ship_entry.store(0, std::memory_order_release);
    RevokeShipReadback("ship-selection-reset");
    ship_selection = {};
}

bool CurrentShip(const ShipSelection& selection) {
    OccupiedRide ride{};
    VesselMetadata metadata{};
    return ReadOccupiedRide(selection.occupied.controller, selection.occupied.ride.actor, ride) &&
        ride == selection.occupied &&
        ReadVesselMetadata(ride.ride, selection.metadata.index, selection.metadata.vehicle.row, metadata) &&
        metadata == selection.metadata;
}

bool ReadServerHull(const ShipSelection& selection, std::uintptr_t owner, std::uintptr_t entry,
                    ActorStatus& hull, Vessel& source, std::uintptr_t& vtable) {
    const auto& ride = selection.occupied.ride;
    const auto& player = selection.occupied.player;
    const auto& offsets = ship_addresses.offsets;
    std::uintptr_t actor = 0, marker = 0, hud_entries = 0;
    if (owner == ride.owner || owner == player.container || !ReadField(owner, 0, marker) ||
        !ReadField(marker, kStatusActor, actor) || actor == ride.actor || actor == player.actor ||
        !ReadField(actor, 0, vtable) ||
        (vtable != ship_addresses.server_normal && vtable != ship_addresses.server_child) ||
        !ReadActorStatus(actor, offsets, hull) || hull.container != owner || hull.marker != marker ||
        hull.entries != entry || entry == player.entries ||
        !ReadField(ride.owner, offsets.entries, hud_entries) || entry == hud_entries ||
        hull.uid != ride.uid || hull.category != ride.category ||
        !ReadVessel(actor, source) || source.source_index != ride.source_index) return false;
    return source.marker == hull.marker && source.owner == hull.container &&
        source.uid == hull.uid && source.category == hull.category;
}

void ObserveMounted(cdal_context& ctx) {
    PreserveCallbackStatus status;
    if (!ship_ready.load(std::memory_order_acquire)) return;
    std::unique_lock lock(ship_mutex, std::try_to_lock);
    if (!lock) return;
    OccupiedRide occupied{}, again{};
    ship_pending = {};
    if (ctx.rbp < 0x10000 || !ReadOccupiedRide(ctx.rsi, ctx.r13, occupied) ||
        !ReadOccupiedRide(ctx.rsi, ctx.r13, again) || occupied != again) return;
    if (ship_selection.occupied != occupied) ResetShipSelection();
    ship_pending = {occupied, ctx.rbp, GetCurrentThreadId()};
}

void ObserveUnridden(cdal_context& ctx) {
    PreserveCallbackStatus status;
    if (!ship_ready.load(std::memory_order_acquire)) return;
    std::unique_lock lock(ship_mutex, std::try_to_lock);
    if (!lock) return;
    if (ctx.rsi == ship_pending.occupied.controller) ship_pending = {};
    if (ctx.rsi == ship_selection.occupied.controller) ResetShipSelection();
}

void ObserveVehicleInfo(cdal_context& ctx) {
    PreserveCallbackStatus status;
    if (!ship_ready.load(std::memory_order_acquire)) return;
    std::unique_lock lock(ship_mutex, std::try_to_lock);
    if (!lock || ship_pending.frame != ctx.rbp || ship_pending.thread != GetCurrentThreadId() ||
        ship_pending.occupied.controller != ctx.rsi || ship_pending.occupied.ride.actor != ctx.r13) return;

    ShipSelection candidate{};
    candidate.occupied = ship_pending.occupied;
    ship_pending = {};
    std::uint16_t index = UINT16_MAX;
    if (!ReadField(ctx.rbp, kVehicleIndexInFrame, index) ||
        !ReadVesselMetadata(candidate.occupied.ride, index, ctx.rcx, candidate.metadata) ||
        !CurrentShip(candidate)) {
        ResetShipSelection();
        return;
    }
    if (ship_selection.occupied == candidate.occupied && ship_selection.metadata == candidate.metadata) return;
    ResetShipSelection();
    ship_selection = candidate;
}

void FinishShipReadback(std::uint64_t sequence, std::int64_t current) {
    using mount_health::Readback;
    const auto result = mount_health::CheckReadback(ship_readback.sequence, sequence, current, ship_readback.adjusted);
    if (result == Readback::Waiting) return;

    const auto pending = std::exchange(ship_readback, {});
    const bool settled = result == Readback::Confirmed;
    Log("ship-healing: %s id=%u uid=%u vehicle=%u %s=%lld sequence=%llu->%llu",
        settled ? "settled" : "readback-ambiguous", pending.id, ship_selection.hull.uid,
        ship_selection.metadata.key, settled ? "after" : "observed", current, pending.sequence, sequence);
}

void ObserveShipHealth(cdal_context& ctx) {
    PreserveCallbackStatus status;
    if (static_cast<std::uint16_t>(ctx.rbx) != 0 || !ctx.rax ||
        !ship_ready.load(std::memory_order_acquire)) return;
    std::unique_lock lock(ship_mutex, std::try_to_lock);
    if (!lock || !ship_selection.occupied.ride.actor ||
        (ship_selection.hull.container && ship_selection.hull.container != ctx.rsi)) return;

    ActorStatus hull{}, check{};
    Vessel source{}, source_check{};
    std::uintptr_t vtable = 0, vtable_check = 0;
    std::uint64_t sequence = 0;
    const bool sampled_sequence = ship_readback.id && ctx.rax == ship_selection.hull.entries &&
        ReadField(ctx.rax, kShipWriteSequence, sequence);
    BoundedValue bounds{};
    if (!ReadServerHull(ship_selection, ctx.rsi, ctx.rax, hull, source, vtable) ||
        !CurrentShip(ship_selection) || !ReadBounds(ctx.rax, ship_addresses.offsets, bounds) ||
        !ReadServerHull(ship_selection, ctx.rsi, ctx.rax, check, source_check, vtable_check) ||
        hull != check || source != source_check || vtable != vtable_check) {
        RevokeShipReadback("typed-health-proof-lost");
        return;
    }

    if (ship_selection.hull.container &&
        (hull != ship_selection.hull || source != ship_selection.hull_source || vtable != ship_selection.hull_vtable)) {
        ResetShipSelection();
        return;
    }
    if (ship_selection.hull == hull) {
        if (!ship_readback.id) return;
        if (GetTickCount64() - ship_readback.tick >= kShipReadbackLifetime) {
            RevokeShipReadback("expired");
            return;
        }
        std::uint64_t checked_sequence = 0;
        if (sampled_sequence && ReadField(ctx.rax, kShipWriteSequence, checked_sequence) &&
            sequence == checked_sequence) FinishShipReadback(sequence, bounds.current);
        return;
    }
    ship_selection.hull = hull;
    ship_selection.hull_source = source;
    ship_selection.hull_vtable = vtable;
    ship_entry.store(hull.entries, std::memory_order_release);
    if (ship_binding_logs++ < 24) Log("ship-healing: bound occupied vessel uid=%u vehicle=%u",
                                      hull.uid, ship_selection.metadata.key);
}

bool CurrentHull(const ShipSelection& selection) {
    ActorStatus hull{};
    Vessel source{};
    std::uintptr_t vtable = 0;
    return ReadServerHull(selection, selection.hull.container, selection.hull.entries, hull, source, vtable) &&
        hull == selection.hull && source == selection.hull_source && vtable == selection.hull_vtable;
}

void ScaleOccupiedShip(cdal_context& ctx) {
    PreserveCallbackStatus status;
    if (!ctx.rdi || ctx.rdi != ship_entry.load(std::memory_order_acquire) ||
        !ship_ready.load(std::memory_order_acquire)) return;
    const auto config = GetConfig();
    std::unique_lock lock(ship_mutex, std::try_to_lock);
    if (!lock || ship_selection.hull.entries != ctx.rdi) return;
    if (!config.general.enabled || !config.ship_healing.enabled) {
        RevokeShipReadback("superseded-by-setter");
        return;
    }

    BoundedValue initial{}, final{};
    const auto native = std::bit_cast<std::int64_t>(ctx.rbx);
    if (!ReadBounds(ctx.rdi, ship_addresses.offsets, initial) || native <= initial.current || !initial.contains(native)) {
        RevokeShipReadback("superseded-by-setter");
        return;
    }
    if (!CurrentShip(ship_selection) || !CurrentHull(ship_selection) ||
        !CurrentShip(ship_selection) || !CurrentHull(ship_selection) ||
        !ReadBounds(ctx.rdi, ship_addresses.offsets, final) || initial != final) {
        ResetShipSelection();
        return;
    }
    RevokeShipReadback("superseded-by-setter");
    const auto adjusted = vehicle::ScaleShipHealing(final, native, config.ship_healing.multiplier);
    if (adjusted == native) return;
    ctx.rbx = std::bit_cast<std::uintptr_t>(adjusted);
    if (ship_healing_logs >= kShipHealingLogLimit) return;

    const auto id = ++ship_healing_logs;
    const auto tick = GetTickCount64();
    std::uint64_t sequence = 0, checked_sequence = 0;
    std::int64_t current = 0;
    const bool sampled = ReadField(ctx.rdi, kShipWriteSequence, sequence) &&
        ReadField(ctx.rdi, ship_addresses.offsets.current, current) && current == final.current &&
        ReadField(ctx.rdi, kShipWriteSequence, checked_sequence) && sequence == checked_sequence;
    ship_readback = {id, tick, sequence, adjusted};
    Log("ship-healing: request id=%u uid=%u vehicle=%u before=%lld native=%lld adjusted=%lld after=unobserved",
        id, ship_selection.hull.uid, ship_selection.metadata.key, final.current, native, adjusted);
    if (!sampled) RevokeShipReadback("unstable-setter-sample");
}

#include "pack_vehicle_mount_trace.h"
#include "pack_unmounted_mount_trace.h"

void ObserveVehicleMount(cdal_context& ctx) {
    const PreserveCallbackStatus status;
    TraceMountMounted(ctx);
    ObserveMounted(ctx);
}

void ObserveVehicleDismount(cdal_context& ctx) {
    const PreserveCallbackStatus status;
    TraceMountUnridden(ctx);
    ObserveUnridden(ctx);
}

void ObserveVehicleDefinition(cdal_context& ctx) {
    const PreserveCallbackStatus status;
    TraceMountVehicleInfo(ctx);
    ObserveVehicleInfo(ctx);
}

void ObserveVehicleHealth(cdal_context& ctx) {
    const PreserveCallbackStatus status;
    ObserveAtagNativeEntry(ctx.rsi, ctx.rax);
    TraceMountHealthQuery(ctx);
    TraceUnmountedHealthQuery(ctx);
    ObserveShipHealth(ctx);
}

void ObserveVehicleBoundedWrite(cdal_context& ctx) {
    const PreserveCallbackStatus status;
    ObserveAtagNativeBounded(ctx);
    TraceMountBoundedWrite(ctx);
    TraceUnmountedBoundedWrite(ctx);
    ScaleOccupiedShip(ctx);
}

bool VehicleCatalogLoad(std::uintptr_t owner, std::uintptr_t offset, std::uintptr_t expected) {
    const auto site = owner + offset;
    if (!ImageData(expected) || !VehicleCode(owner, site, 7)) return false;
    const auto bytes = cdal::hooks::read_original(site, 7);
    if (bytes.size() != 7 || bytes[0] != 0x48 || bytes[1] != 0x8b || bytes[2] != 0x0d) return false;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, bytes.data() + 3, sizeof displacement);
    return site + bytes.size() + displacement == expected;
}

bool ExpandedVehicleCatalog(std::uintptr_t lookup) {
    // Native range check, 0x30-byte records from manager+0x18, loaded row at record+0x20.
    return MountWitness(lookup, 0x19, {0x3b,0x51,0x20}) &&
        MountWitness(lookup, 0x33, {0x48,0x8d,0x3c,0x6d,0,0,0,0,0x48,0x03,0xfd}) &&
        MountWitness(lookup, 0x3E, {0x48,0xc1,0xe7,0x04,0x48,0x03,0x7e,0x18}) &&
        MountWitness(lookup, 0x12A, {0x48,0x8b,0x47,0x20,0xeb,0x02,0x33,0xc0});
}

struct ShipVehicleLayout {
    std::uintptr_t character_link = 0;
    std::uintptr_t loader_store_call = 0;
};

constexpr ShipVehicleLayout DecodeShipVehicleLayout(std::array<std::uint8_t, 10> code) noexcept {
    const auto character_link = code[3];
    code[3] = 0;
    // The stock function must read the character key and write it through
    // the same native output pointer before this layout can be used.
    constexpr std::array<std::uint8_t, 10> key_read{
        0x0f,0xb7,0x81,0,0,0,0,0x66,0x89,0x03};
    if (code != key_read) return {};
    switch (character_link) {
    case 0x9E: return {character_link, 0x112};
    case 0xA0: return {character_link, 0x147};
    default: return {};
    }
}

ShipVehicleLayout ResolveShipVehicleLayout(std::uintptr_t key) {
    const auto instruction = key + 0x5E;
    std::array<std::uint8_t, 10> original{};
    if (!key || !VehicleCode(key, instruction, original.size()) ||
        cdal_read_original(instruction, original.data(), original.size(), nullptr) != CDAL_OK) {
        return {};
    }
    return DecodeShipVehicleLayout(original);
}

bool VerifyVehicleCatalogRoutes(std::uintptr_t root, std::uintptr_t key, const ShipVehicleLayout& layout,
                               const ShipAddresses& addresses) {
    const auto characters = cdal::address(ids::CharacterStaticStatus::Lookup);
    const auto gimmicks = cdal::address(ids::GimmickInfo::GetByRow);
    const auto vehicles = NativeCallTarget(root, root + 0x28E);
    if (!NativeCallTargets(root, root + kHudVehicleKeyCall, key) ||
        !NativeCallTargets(root, root + 0x737, key) ||
        !NativeCallTargets(root, root + 0x746, vehicles) ||
        !VehicleCatalogLoad(root, 0x287, addresses.vehicles) ||
        !VehicleCatalogLoad(root, 0x73F, addresses.vehicles) ||
        !VehicleCatalogLoad(key, 0x3C, addresses.characters) ||
        !VehicleCatalogLoad(key, 0x7A, addresses.gimmicks) ||
        !NativeCallTargets(key, key + 0x4B, characters) ||
        !NativeCallTargets(key, key + 0x89, gimmicks) ||
        !ExpandedVehicleCatalog(characters) || !ExpandedVehicleCatalog(gimmicks) ||
        !ExpandedVehicleCatalog(vehicles)) return false;

    // Follow the same checked HUD lookup to the lazy VehicleInfo loader and its row decoder.
    const auto lazy = NativeCallTarget(vehicles, vehicles + 0xCB);
    const auto store = NativeCallTarget(lazy, lazy + layout.loader_store_call);
    const auto decoder = NativeCallTarget(store, store + 0xDC);
    return MountWitness(decoder, 0x65, {0x66,0x89,0x06,0x48,0x8d,0x56,0x04}) &&
        MountWitness(decoder, 0x8D, {0x48,0x8d,0x56,0x08,0x48,0x8b,0x07,0x41,0xb8,0x01,0,0,0}) &&
        MountWitness(decoder, 0xFC, {0x48,0x8d,0x56,0x0b,0x48,0x8b,0x07,0x41,0xb8,0x01,0,0,0}) &&
        MountWitness(decoder, 0x3EA, {0x48,0x8d,0x56,0x40,0x48,0x8b,0x07,0x41,0xb8,0x04,0,0,0});
}

void InstallShipHealing() {
    cdal::Feature ship_feature{"PSM", "Ship healing"};
    std::string reason;
    if (!ship_feature.require({ids::WorldSystem::sInstance, ids::WorldSystem::ActorManager,
        ids::ClientUserActor::ControlledActorOffset, ids::pa::ClientUserActor::vftable,
        ids::pa::ClientChildOnlyInGameActor::vftable, ids::pa::ServerChildOnlyInGameActor::vftable,
        ids::pa::ServerNormalInGameActor::vftable, ids::Actor::Components, ids::ActorComponents::Status,
        ids::CommonStatusActorComponent::StatContainer, ids::CharacterInfoManager::sInstance,
        ids::GimmickInfoManager::sInstance, ids::VehicleInfoManager::sInstance, ids::Actor::GetVehicleKey,
        ids::CharacterStaticStatus::Lookup, ids::GimmickInfo::GetByRow,
        ids::Actor::Key, ids::CommonStatusActorComponent::DeadFlag,
        ids::CommonStatusActorComponent::CharacterInfoRow, ids::StatusComponent::StatEntries,
        ids::StatEntry::Current, ids::StatEntry::Max, ids::StatEntry::Floor, ids::StatEntry::Overcap,
        ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36, ids::StatusComponent::GetValueByKey, ids::StatEntry::SetCurrentBody,
        cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_MountedActor, cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_UnriddenActor, cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_VehicleInfo,
        cdal::ids::StatusComponent::GetValueByKey_HealthQuery, cdal::ids::StatEntry::SetCurrentBody_BoundedWrite, ids::StatusComponent::GetStatEntry}, &reason)) {
        Disable(ship_feature, reason);
        return;
    }

    const auto key = cdal::address(ids::Actor::GetVehicleKey);
    const auto layout = cdal_build_matched() ? ResolveShipVehicleLayout(key) : ShipVehicleLayout{};
    if (!layout.loader_store_call) {
        Disable(ship_feature, "native vehicle-key reader or catalog layout did not verify");
        return;
    }

    auto& addresses = ship_addresses;
    addresses.character_vehicle_link = layout.character_link;
    addresses.characters = cdal::address(ids::CharacterInfoManager::sInstance);
    addresses.gimmicks = cdal::address(ids::GimmickInfoManager::sInstance);
    addresses.vehicles = cdal::address(ids::VehicleInfoManager::sInstance);
    addresses.server_normal = cdal::address(ids::pa::ServerNormalInGameActor::vftable);
    addresses.server_child = cdal::address(ids::pa::ServerChildOnlyInGameActor::vftable);
    const auto root = cdal::address(root_gauge::Slot36);
    const auto query = cdal::address(ids::StatusComponent::GetValueByKey);
    const auto writer = cdal::address(ids::StatEntry::SetCurrentBody);
    const auto mounted = cdal::address(cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_MountedActor);
    const auto unridden = cdal::address(cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_UnriddenActor);
    const auto vehicle = cdal::address(cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_VehicleInfo);
    const auto health = cdal::address(cdal::ids::StatusComponent::GetValueByKey_HealthQuery);
    const auto bounded = cdal::address(cdal::ids::StatEntry::SetCurrentBody_BoundedWrite);
    // Match the resident actor and stat fields consumed by the shared callbacks.
    constexpr ActorOffsets expected_offsets{0x68, 0x20, 0x18, 0x60, 0x293, 0x30, 0x58, 0x08, 0x18, 0x20, 0x28};
    if (!PackedActorAvailable() || !ResolveActorOffsets(addresses.offsets) || addresses.offsets != expected_offsets ||
        !ImageData(addresses.characters) || !ImageData(addresses.gimmicks) ||
        !ImageData(addresses.vehicles) || !ImageData(addresses.server_normal) || !ImageData(addresses.server_child) ||
        mounted != root + 0x239 || vehicle != root + 0x2A1 || unridden != root + 0x53D ||
        !MountWitness(root, 0x38, {0x48,0x8b,0xf1}) ||                  // RSI = HUD controller.
        !MountWitness(root, 0x20D, {0x44,0x8b,0x86,0x70,0x03,0,0}) || // HUD ride UID.
        !VehicleBytes(root, mounted - 5, {0x4c,0x8b,0x6c,0x24,0x48,0x48,0x8b,0x8e,0xe0,0x01,0,0,0x41,0x8b,0x45,0x60}) ||
        !MountWitness(root, 0x273, {0x48,0x8d,0x95,0xa0,0x01,0,0,0x48,0x8b,0x4c,0x24,0x48}) ||
        !VehicleBytes(root, unridden, {0x83,0xbe,0,0x03,0,0,0,0x74,0x47}) ||
        !VehicleBytes(root, vehicle - 7, {0x48,0x85,0xc0,0x48,0x0f,0x45,0xc8,0x8b,0x41,0x40}) ||
        !VehicleBytes(query, health, {0x4c,0x8d,0x4c,0x24,0x50,0x4d,0x8b,0xc6,0x48,0x8b,0xd7,0x48,0x8b,0xc8}) ||
        !NativeCallTargets(query, health - 5, cdal::address(ids::StatusComponent::GetStatEntry)) ||
        !VehicleBytes(writer, bounded - 16, {0x48,0x8b,0x47,0x28,0x48,0x39,0xc3}) ||
        !MountWitness(key, 0x06, {0x48,0x8b,0x81,0x88,0,0,0,0x48,0x8b,0xda,0x0f,0xb6,0x50,0x01}) ||
        !MountWitness(key, 0x43, {0x48,0x8b,0x50,0x20,0x0f,0xb7,0x52,0x30}) ||
        !MountWitness(key, 0x81, {0x48,0x8b,0x50,0x30,0x0f,0xb7,0x52,0x48}) ||
        !MountWitness(key, 0x9C, {0x0f,0xb7,0x81,0xe8,0x02,0,0,0x66,0x89,0x03}) ||
        !VerifyVehicleCatalogRoutes(root, key, layout, addresses)) {
        Disable(ship_feature, "occupied-vessel identity or public native code did not verify");
        return;
    }

    auto hooks = std::make_unique<std::array<MidHook, 5>>();
    if (!HookOfficialCode((*hooks)[0], cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_MountedActor, root_gauge::Slot36, ObserveVehicleMount, reason) ||
        !HookOfficialCode((*hooks)[1], cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_UnriddenActor, root_gauge::Slot36, ObserveVehicleDismount, reason) ||
        !HookOfficialCode((*hooks)[2], cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_VehicleInfo, root_gauge::Slot36, ObserveVehicleDefinition, reason) ||
        !HookOfficialCode((*hooks)[3], cdal::ids::StatusComponent::GetValueByKey_HealthQuery, ids::StatusComponent::GetValueByKey,
                          ObserveVehicleHealth, reason) ||
        !HookOfficialCode((*hooks)[4], cdal::ids::StatEntry::SetCurrentBody_BoundedWrite, ids::StatEntry::SetCurrentBody,
                          ObserveVehicleBoundedWrite, reason)) {
        hooks.reset();
        Disable(ship_feature, reason);
        return;
    }
    hooks.release();  // CDAL callbacks remain registered for the process lifetime.
    ship_ready.store(true, std::memory_order_release);
    ship_feature.on();
    Log("ship-healing: verified hooks installed; awaiting occupied-vessel identity and native Health query");
}
