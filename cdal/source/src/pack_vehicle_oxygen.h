constexpr std::uint32_t kBreathStatusKey = 1000078;
constexpr std::uint32_t kPlayerStatusGroupKey = 1000001;
constexpr std::uintptr_t kWorldControlToken = 0x58;
constexpr std::uintptr_t kActorControlToken = 0xA0;
constexpr std::uintptr_t kActorLocallyControlled = 0x94;
constexpr std::uintptr_t kActorLocalFlags = 0x5E;
constexpr std::uintptr_t kRootBreathGauge = 0x1B0;
constexpr std::uintptr_t kGaugeStatusSelector = 0xE2;
constexpr std::uintptr_t kServerDispatchSlot = 0x330;
constexpr std::uintptr_t kMinimumDispatchCall = 0x8A;

struct BreathAddresses {
    ActorOffsets offsets;
    std::uintptr_t world = 0, manager_offset = 0;
    std::uintptr_t characters = 0, groups = 0, statuses = 0, server_vtable = 0;
    std::uintptr_t rate_kind = 0, native_index = 0, actor_group = 0, group_map = 0;
};

struct BreathBank {
    ActorStatus status;
    CachedRow character, group, definition;
    std::uintptr_t entry = 0;
    std::uint32_t hero = 0;
    std::uint16_t selector = UINT16_MAX;

    bool operator==(const BreathBank&) const = default;
};

struct LocalBreath {
    BreathBank bank;
    std::uintptr_t world = 0, manager = 0, user = 0, token = 0, gauge = 0;

    bool operator==(const LocalBreath&) const = default;
};

BreathAddresses breath_addresses;
std::atomic<bool> breath_ready{false};
std::atomic<std::uintptr_t> breath_local_entry{0}, breath_server_entry{0};
std::mutex breath_mutex;
LocalBreath breath_local;
BreathBank breath_server;
std::uintptr_t last_gauge_actor = 0, last_gauge = 0;
ULONGLONG next_gauge_sample = 0;
unsigned breath_local_logs = 0, breath_server_logs = 0;

bool ReadBreathBank(std::uintptr_t actor, std::uint16_t selector, BreathBank& out) {
    const auto& addresses = breath_addresses;
    BreathBank next{};
    next.selector = selector;
    std::uint8_t rate_kind = 0;
    std::uint32_t status_key = 0, group_key = 0, native_index = 0, map_count = 0, selector_count = 0;
    std::uint16_t actor_index = UINT16_MAX, group_index = UINT16_MAX, resolved_selector = 0;
    std::uintptr_t map = 0, selectors = 0;
    std::int32_t slot = -1;
    if (!selector || selector == UINT16_MAX || !ReadActorStatus(actor, addresses.offsets, next.status) ||
        !ReadCachedRow(addresses.statuses, selector, next.definition) ||
        !ReadField(next.definition.row, 0x08, status_key) || status_key != kBreathStatusKey ||
        !ReadField(next.definition.row, addresses.rate_kind, rate_kind) || rate_kind != 2 ||
        !ReadField(next.definition.row, addresses.native_index, native_index) ||
        !ReadField(next.status.marker, addresses.offsets.character_row, actor_index) ||
        !ReadCachedRow(addresses.characters, actor_index, next.character) ||
        !ReadField(next.character.row, 0x08, next.hero) ||
        (next.hero != 1 && next.hero != 4 && next.hero != 6) ||
        !ReadField(next.character.row, addresses.actor_group, group_index) ||
        !ReadCachedRow(addresses.groups, group_index, next.group) ||
        !ReadField(next.group.row, 0x08, group_key) || group_key != kPlayerStatusGroupKey ||
        !ReadField(next.group.row, addresses.group_map, map) || !ReadField(next.group.row, 0x58, map_count) ||
        native_index >= map_count || !ReadField(map, sizeof(slot) * std::uintptr_t{native_index}, slot) ||
        slot <= 0 || slot >= kMaxStatSlots || !ReadField(next.group.row, 0x10, selectors) ||
        !ReadField(next.group.row, 0x18, selector_count) || static_cast<std::uint32_t>(slot) >= selector_count ||
        !ReadField(selectors, sizeof(selector) * static_cast<std::uintptr_t>(slot), resolved_selector) ||
        resolved_selector != selector) return false;

    if (!g_vehicle_stat_stride) return false;
    const auto offset = g_vehicle_stat_stride * static_cast<std::uintptr_t>(slot);
    if (offset > UINTPTR_MAX - next.status.entries) return false;
    next.entry = next.status.entries + offset;
    BoundedValue bounds{};
    if (!ReadField(next.entry, 0, resolved_selector) || resolved_selector != selector ||
        !ReadBounds(next.entry, addresses.offsets, bounds) || bounds.maximum <= bounds.minimum) return false;
    out = next;
    return true;
}

bool ReadControlledBreath(std::uintptr_t actor, std::uintptr_t gauge, LocalBreath& out) {
    const auto& addresses = breath_addresses;
    LocalBreath next{};
    next.gauge = gauge;
    ControlledActor selected{};
    std::uintptr_t control = 0;
    std::uint8_t local = 0, flags = 0;
    std::uint16_t selector = UINT16_MAX;
    if (!ReadControlledActor(selected) || selected.actor != actor ||
        !ReadField(addresses.world, 0, next.world) ||
        !ReadField(next.world, addresses.manager_offset, next.manager) ||
        !ReadField(next.manager, kWorldControlToken, next.token) || !next.token ||
        !ReadField(actor, kActorControlToken, control) || control != next.token ||
        !ReadField(actor, kActorLocallyControlled, local) || !local ||
        !ReadField(actor, kActorLocalFlags, flags) || !(flags & 0x10) ||
        !ReadField(gauge, kGaugeStatusSelector, selector) || !ReadBreathBank(actor, selector, next.bank) ||
        next.bank.status.container != selected.container) return false;
    next.user = selected.user;
    out = next;
    return true;
}

bool ReadServerBreath(const LocalBreath& local, std::uintptr_t owner, std::uintptr_t entry,
                      BreathBank& out) {
    BreathBank next{};
    const auto& player = local.bank;
    std::uintptr_t marker = 0, vtable = 0, actor = 0;
    BoundedValue bounds{};
    if (!player.entry || owner == player.status.container || entry == player.entry ||
        !ReadField(owner, 0, marker) || marker == player.status.marker ||
        !ReadField(marker, 0, vtable) || vtable != breath_addresses.server_vtable ||
        !ReadField(marker, kStatusActor, actor) || actor == player.status.actor ||
        !ReadBreathBank(actor, player.selector, next) || next.entry != entry ||
        next.hero != player.hero || next.status.uid != player.status.uid ||
        next.status.category != (player.hero == 1 ? 1 : 4) ||
        next.status.marker != marker || next.status.container != owner ||
        next.status.entries == player.status.entries ||
        !ReadBounds(next.entry, breath_addresses.offsets, bounds) || bounds.minimum != 0) return false;
    out = next;
    return true;
}

bool CurrentBreath(const LocalBreath& snapshot) {
    LocalBreath now{};
    return snapshot.bank.entry &&
        ReadControlledBreath(snapshot.bank.status.actor, snapshot.gauge, now) && now == snapshot;
}

void ResetBreath() {
    breath_local_entry.store(0, std::memory_order_release);
    breath_server_entry.store(0, std::memory_order_release);
    breath_local = {};
    breath_server = {};
}

void ObserveBreathGauge(cdal_context& ctx) {
    PreserveCallbackStatus status;
    if (!breath_ready.load(std::memory_order_acquire)) return;
    std::unique_lock lock(breath_mutex, std::try_to_lock);
    if (!lock) return;
    LocalBreath local{};
    std::uintptr_t gauge = 0;
    if (!ReadField(ctx.rsi, kRootBreathGauge, gauge)) return;
    const auto now = GetTickCount64();
    if (ctx.rbx == last_gauge_actor && gauge == last_gauge && now < next_gauge_sample) return;
    last_gauge_actor = ctx.rbx;
    last_gauge = gauge;
    next_gauge_sample = now + 500;
    if (!ReadControlledBreath(ctx.rbx, gauge, local) || !CurrentBreath(local) || breath_local == local) return;
    ResetBreath();
    breath_local = local;
    breath_local_entry.store(local.bank.entry, std::memory_order_release);
    if (breath_local_logs++ < 24) Log("oxygen: bound local Breath hero=%u uid=%u selector=%u",
                                      local.bank.hero, local.bank.status.uid, static_cast<unsigned>(local.bank.selector));
}

void ObserveBreathQuery(cdal_context& ctx) {
    PreserveCallbackStatus status;
    if (!ctx.rax || !breath_ready.load(std::memory_order_acquire) ||
        !breath_local_entry.load(std::memory_order_acquire)) return;
    std::uint16_t selector = 0;
    if (!ReadField(ctx.rax, 0, selector) || !selector || selector == UINT16_MAX) return;

    std::unique_lock lock(breath_mutex, std::try_to_lock);
    if (!lock || selector != breath_local.bank.selector || ctx.rsi == breath_local.bank.status.container ||
        !CurrentBreath(breath_local)) return;

    BreathBank server{}, again{};
    if (!ReadServerBreath(breath_local, ctx.rsi, ctx.rax, server) ||
        !ReadServerBreath(breath_local, ctx.rsi, ctx.rax, again) || again != server ||
        !CurrentBreath(breath_local) || breath_server == server) return;
    breath_server = server;
    breath_server_entry.store(server.entry, std::memory_order_release);
    if (breath_server_logs++ < 24) Log("oxygen: bound server Breath hero=%u uid=%u selector=%u",
                                       server.hero, server.status.uid, static_cast<unsigned>(server.selector));
}

void ProtectBreath(std::uintptr_t entry, std::uintptr_t& reg, bool absolute) {
    PreserveCallbackStatus status;
    if (!entry || !breath_ready.load(std::memory_order_acquire) ||
        (entry != breath_local_entry.load(std::memory_order_acquire) &&
         entry != breath_server_entry.load(std::memory_order_acquire))) return;
    const auto native = std::bit_cast<std::int64_t>(reg);
    if (!absolute && native >= 0) return;
    const auto config = GetConfig();
    if (!config.general.enabled || !config.oxygen_unlimited) return;
    std::unique_lock lock(breath_mutex, std::try_to_lock);
    if (!lock) return;
    if (!CurrentBreath(breath_local)) {
        ResetBreath();
        return;
    }
    const bool server = entry == breath_server.entry;
    if (!server && entry != breath_local.bank.entry) return;
    if (server) {
        BreathBank first{}, again{};
        if (!ReadServerBreath(breath_local, breath_server.status.container, entry, first) || first != breath_server ||
            !ReadServerBreath(breath_local, breath_server.status.container, entry, again) || again != first) {
            breath_server = {};
            breath_server_entry.store(0, std::memory_order_release);
            return;
        }
    }
    BoundedValue bounds{};
    if (!CurrentBreath(breath_local) || !ReadBounds(entry, breath_addresses.offsets, bounds)) return;
    const auto adjusted = absolute ? vehicle::PreserveBreath(bounds, native) : 0;
    reg = std::bit_cast<std::uintptr_t>(adjusted);
}

void ScaleBreathRate(cdal_context& ctx) { ProtectBreath(ctx.rbx, ctx.r11, false); }
void ScaleBreathDelta(cdal_context& ctx) { ProtectBreath(ctx.rsi, ctx.rbx, false); }
void PreserveBreathWrite(cdal_context& ctx) { ProtectBreath(ctx.rdi, ctx.rbx, true); }

bool ValidateMinimumDispatch(std::uintptr_t vtable, std::uintptr_t dispatch, std::uintptr_t transition) {
    std::uintptr_t slot = 0;
    return ImageData(vtable) && ReadField(vtable, kServerDispatchSlot, slot) && slot == dispatch &&
        NativeCallTargets(dispatch, dispatch + kMinimumDispatchCall, transition);
}

bool VerifyBreathGauge(std::uintptr_t root, std::uintptr_t sample, std::uintptr_t gauge) {
    // RDX receives the actor in RBX and RCX the child gauge from [RSI+0x1B0].
    constexpr std::uintptr_t kCallToSample = 13;
    return sample > kCallToSample + 6 &&
        VehicleBytes(root, sample - 19, {0x48,0x8b,0xd3,0x49,0x8b,0xc8}) &&
        NativeCallTargets(root, sample - kCallToSample, gauge) &&
        VehicleBytes(root, sample - 8, {0x84,0xc0,0x0f,0x84,0x9e,0,0,0,
                                       0x48,0x8b,0x86,0xb0,0x01,0,0}) &&
        VehicleBytes(root, sample - 0x60, {0x4c,0x8b,0x86,0xb0,0x01,0,0});
}

constexpr std::uintptr_t BreathCharacterGroupOffset(std::string_view build) noexcept {
    if (build == "1.0.0.3850") return 0x3A6;
    if (build == "1.0.0.3999" || build == "1.0.0.4014") return 0x3AE;
    return 0;
}

void InstallOxygen() {
    cdal::Feature oxygen_feature{"PSM", "Oxygen"};
    std::string reason;
    if (!oxygen_feature.require({ids::WorldSystem::sInstance, ids::WorldSystem::ActorManager,
        ids::ClientUserActor::ControlledActorOffset, ids::pa::ClientUserActor::vftable,
        ids::pa::ClientChildOnlyInGameActor::vftable, ids::pa::ServerChildOnlyInGameActor::vftable,
        ids::Actor::Components, ids::ActorComponents::Status, ids::CommonStatusActorComponent::StatContainer,
        ids::CharacterInfoManager::sInstance, ids::StatusGroupInfo::sTable, ids::StatusInfo::sTable,
        ids::Actor::Key, ids::CommonStatusActorComponent::DeadFlag,
        ids::CommonStatusActorComponent::CharacterInfoRow, ids::StatusComponent::StatEntries, ids::StatEntry::Stride,
        ids::StatEntry::Current, ids::StatEntry::Max, ids::StatEntry::Floor, ids::StatEntry::Overcap,
        ids::StatusInfo::RegenerateType, ids::StatusInfo::GroupMappingIndex, ids::CharacterInfo::StatusGroupInfo,
        ids::StatusGroupInfo::RegeneratingEntryMap,
        ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36, ids::StatusComponent::GetStatEntry, ids::StatusComponent::GetStatEntry_Hook,
        ids::StatEntry::GetValueAt, ids::StatEntry::EvaluatedRateCoefficient_Hook,
        ids::StatEntry::ApplyDelta, ids::StatEntry::ImmediateDelta_Hook, ids::StatEntry::SetCurrentBody,
        ids::UiStatusGauge::SyncStatValue, ids::pa::ServerStatusActorComponent::vftable,
        ids::ServerStatusActorComponent::UpdateBoundaryTransitionSkills, cdal::ids::pa::ServerStatusActorComponent::Slot102,
        cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_BreathGaugeSample, cdal::ids::StatEntry::SetCurrentBody_BoundedWrite}, &reason)) {
        Disable(oxygen_feature, reason);
        return;
    }

    if (!g_vehicle_stat_stride) {
        Disable(oxygen_feature, "public stat-entry stride unavailable");
        return;
    }
    const auto character_group_offset = cdal_build_matched() ? BreathCharacterGroupOffset(cdal::build()) : 0;
    if (!character_group_offset) {
        Disable(oxygen_feature, "Breath callback layout requires an exact verified executable build");
        return;
    }
    const auto manager = cdal::value(ids::WorldSystem::ActorManager);
    const auto rate_kind = cdal::value(ids::StatusInfo::RegenerateType);
    const auto native_index = cdal::value(ids::StatusInfo::GroupMappingIndex);
    const auto actor_group = cdal::value(ids::CharacterInfo::StatusGroupInfo);
    const auto group_map = cdal::value(ids::StatusGroupInfo::RegeneratingEntryMap);
    auto& addresses = breath_addresses;
    addresses.world = cdal::address(ids::WorldSystem::sInstance);
    addresses.characters = cdal::address(ids::CharacterInfoManager::sInstance);
    addresses.groups = cdal::address(ids::StatusGroupInfo::sTable);
    addresses.statuses = cdal::address(ids::StatusInfo::sTable);
    addresses.server_vtable = cdal::address(ids::pa::ServerStatusActorComponent::vftable);
    const auto root = cdal::address(root_gauge::Slot36);
    const auto writer = cdal::address(ids::StatEntry::SetCurrentBody);
    const auto query = cdal::address(ids::StatusComponent::GetStatEntry);
    const auto rate = cdal::address(ids::StatEntry::GetValueAt);
    const auto delta = cdal::address(ids::StatEntry::ApplyDelta);
    const auto sample = cdal::address(cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_BreathGaugeSample);
    const auto gauge = cdal::address(ids::UiStatusGauge::SyncStatValue);
    const auto dispatch = cdal::address(cdal::ids::pa::ServerStatusActorComponent::Slot102);
    const auto transition = cdal::address(ids::ServerStatusActorComponent::UpdateBoundaryTransitionSkills);
    const auto query_site = cdal::address(ids::StatusComponent::GetStatEntry_Hook);
    const auto rate_site = cdal::address(ids::StatEntry::EvaluatedRateCoefficient_Hook);
    const auto delta_site = cdal::address(ids::StatEntry::ImmediateDelta_Hook);
    const auto bounded = cdal::address(cdal::ids::StatEntry::SetCurrentBody_BoundedWrite);
    if (!PackedActorAvailable() || manager != 0x30 || rate_kind != 0x16 || native_index != 0x28 ||
        actor_group != character_group_offset || group_map != 0x50 ||
        !ResolveActorOffsets(addresses.offsets) || !ImageData(addresses.world) ||
        !ImageData(addresses.characters) || !ImageData(addresses.groups) || !ImageData(addresses.statuses) ||
        !VerifyBreathGauge(root, sample, gauge) ||
        !VehicleBytes(query, query_site - 12, {0x48,0x8d,0x04,0xd2,0x48,0xc1,0xe0,0x04,0x48,0x03,0x46,0x58}) ||
        !VehicleBytes(query, query_site, {0x48,0x8b,0x74,0x24,0x38}) ||
        !VehicleBytes(rate, rate_site - 5, {0xc4,0x61,0xfb,0x2c,0xdb,0x4d,0x85,0xc0}) ||
        !NativeCallTargets(delta, delta_site - 5, rate) ||
        !VehicleBytes(delta, delta_site, {0x48,0x8b,0x4c,0x24,0x58,0x4c,0x8d,0x04,0x19}) ||
        !VehicleBytes(writer, bounded, {0x48,0x83,0x7f,0x30,0x00}) ||
        !VehicleBytes(writer, bounded - 16, {0x48,0x8b,0x47,0x28,0x48,0x39,0xc3}) ||
        !ValidateMinimumDispatch(addresses.server_vtable, dispatch, transition)) {
        Disable(oxygen_feature, "paired Breath banks or native gauge, stat and minimum-transition proof unavailable");
        return;
    }
    addresses.manager_offset = *manager;
    addresses.rate_kind = *rate_kind;
    addresses.native_index = *native_index;
    addresses.actor_group = *actor_group;
    addresses.group_map = *group_map;

    auto hooks = std::make_unique<std::array<MidHook, 5>>();
    if (!HookOfficialCode((*hooks)[0], cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_BreathGaugeSample, root_gauge::Slot36, ObserveBreathGauge, reason) ||
        !HookOfficialCode((*hooks)[1], ids::StatusComponent::GetStatEntry_Hook,
                          ids::StatusComponent::GetStatEntry, ObserveBreathQuery, reason) ||
        !HookOfficialCode((*hooks)[2], ids::StatEntry::EvaluatedRateCoefficient_Hook,
                          ids::StatEntry::GetValueAt, ScaleBreathRate, reason) ||
        !HookOfficialCode((*hooks)[3], ids::StatEntry::ImmediateDelta_Hook,
                          ids::StatEntry::ApplyDelta, ScaleBreathDelta, reason) ||
        !HookOfficialCode((*hooks)[4], cdal::ids::StatEntry::SetCurrentBody_BoundedWrite, ids::StatEntry::SetCurrentBody,
                          PreserveBreathWrite, reason)) {
        hooks.reset();
        Disable(oxygen_feature, reason);
        return;
    }
    hooks.release();  // CDAL callbacks remain registered for the process lifetime.
    breath_ready.store(true, std::memory_order_release);
    oxygen_feature.on();
    Log("oxygen: verified Breath hooks installed; awaiting reciprocal local and server banks");
}
