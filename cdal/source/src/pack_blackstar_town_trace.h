// Included after the occupied-mount authority and health callbacks.
namespace {
struct BlackstarTownIdentity {
    std::uint64_t generation = 0;
    std::uint64_t registration = 0;
    std::uint32_t rider = 0, mount = 0, actor = 0;
};

using NativeVehicleRegion = std::uint8_t(__fastcall*)(std::uintptr_t, std::uintptr_t);
cdal::hooks::FunctionHook<NativeVehicleRegion>* town_region_hook = nullptr;
std::atomic<bool> blackstar_town_trace_ready{false};
std::atomic<unsigned> blackstar_region_samples{0}, blackstar_ride_off_samples{0};
constexpr unsigned kBlackstarTownSampleLimit = 48;

BlackstarTownIdentity ReadBlackstarTownIdentity(std::uintptr_t actor) noexcept {
    if (!actor || !blackstar_town_trace_ready.load(std::memory_order_acquire) ||
        !mount_ride_uid.load(std::memory_order_acquire)) return {};
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock || mount_binding.definition.kind != Kind::Blackstar ||
        !mount_binding.authority.registration || !mount_binding.generation) return {};
    const auto& match = mount_binding;
    const auto& config = GetConfig();
    if (!config.general.enabled || !config.dragon_limit.village_summon ||
        GetTickCount64() - match.seen > kRideSampleLifetime) return {};
    ControlledActor controlled{};
    if (!ReadControlledActor(controlled) || controlled.actor != match.occupied.player.actor ||
        !vehicle::IdentifiesBlackstarTownActor(actor, controlled.actor, controlled.server_actor,
            match.occupied.ride.actor, match.banks[1].actor.actor)) return {};

    OccupiedRide occupied{};
    MountOwner owner{};
    std::uintptr_t world = 0;
    std::uint32_t uid = 0;
    if (!ReadField(mount_trace_world, 0, world) || world != match.world ||
        !ReadOccupiedRide(match.occupied.controller, match.occupied.ride.actor, occupied) ||
        occupied != match.occupied || !ReadMountOwner(occupied.ride, owner) || owner != match.authority ||
        !ReadField(actor, ship_addresses.offsets.uid, uid) ||
        (uid != occupied.player.uid && uid != occupied.ride.uid)) return {};
    return {match.generation, owner.registration, occupied.player.uid, occupied.ride.uid, uid};
}

__declspec(noinline) std::uint8_t __fastcall ObserveBlackstarTownRegion(std::uintptr_t condition,
                                                                      std::uintptr_t context) {
    BlackstarTownIdentity identity{};
    std::uintptr_t caller = 0, actor = 0;
    if (mount_ride_uid.load(std::memory_order_acquire)) {
        const PreserveCallbackStatus status;
        caller = GameCallerRva(reinterpret_cast<std::uintptr_t>(_ReturnAddress()));
        if (ReadField(context, 0x828, actor)) identity = ReadBlackstarTownIdentity(actor);
    }
    const auto result = town_region_hook->original()(condition, context);
    if (identity.registration) {
        const PreserveCallbackStatus status;
        struct SampleKey {
            std::uint64_t generation = 0;
            std::uintptr_t caller = 0;
            std::uint32_t actor = 0;
            std::uint8_t result = 0;
            bool operator==(const SampleKey&) const = default;
        };
        thread_local std::array<SampleKey, 8> recent{};
        thread_local unsigned cursor = 0;
        const SampleKey key{identity.generation, caller, identity.actor, result};
        if (std::find(recent.begin(), recent.end(), key) == recent.end()) {
            recent[cursor++ % recent.size()] = key;
            if (blackstar_region_samples.fetch_add(1, std::memory_order_relaxed) < kBlackstarTownSampleLimit) {
                Log("mount-health: blackstar-town-region generation=%llu rider_uid=%u mount_uid=%u actor_uid=%u registration=%llu caller=0x%llX result=%u",
                    static_cast<unsigned long long>(identity.generation), identity.rider, identity.mount,
                    identity.actor, static_cast<unsigned long long>(identity.registration),
                    static_cast<unsigned long long>(caller), static_cast<unsigned>(result));
            }
        }
    }
    return result;
}

void ObserveBlackstarRideOff(cdal_context& ctx) {
    const PreserveCallbackStatus status;
    const auto identity = ReadBlackstarTownIdentity(ctx.rdx);
    std::uint32_t key = 0;
    std::uint8_t flag = 0;
    std::uintptr_t caller = 0;
    if (!identity.registration || !ReadField(ctx.r8, 0, key) ||
        !ReadField(ctx.rsp, 0x20, flag) || !ReadField(ctx.rsp, 0x198, caller) ||
        blackstar_ride_off_samples.fetch_add(1, std::memory_order_relaxed) >= kBlackstarTownSampleLimit) return;
    Log("mount-health: blackstar-ride-off-ack generation=%llu rider_uid=%u mount_uid=%u actor_uid=%u registration=%llu packet_key=%u flag=%u caller=0x%llX",
        static_cast<unsigned long long>(identity.generation), identity.rider, identity.mount, identity.actor,
        static_cast<unsigned long long>(identity.registration), key, static_cast<unsigned>(flag),
        static_cast<unsigned long long>(GameCallerRva(caller)));
}

void InstallBlackstarTownTrace() {
    cdal::Feature town_trace_feature{"PSM", "Blackstar town dismount diagnostic"};
    namespace region = ids::ConditionData_IsVehicleAllowedInEnteredRegion;
    namespace ride_off = ids::TrocTrRideOffByServerAck;
    std::string reason;
    if (!town_trace_feature.require({ids::ConditionData_IsVehicleAllowedInEnteredRegion::Evaluate,
        ids::VehicleRegion::ContainsRelatedKey, cdal::ids::TrocTrRideOffByServerAck::Receive, cdal::ids::TrocTrRideOffByServerAck::Receive_RideOffCall}, &reason)) {
        Disable(town_trace_feature, reason);
        return;
    }
    const auto evaluator = cdal::address(region::Evaluate);
    const auto ack = cdal::address(ride_off::Receive);
    const auto ack_call = cdal::address(cdal::ids::TrocTrRideOffByServerAck::Receive_RideOffCall);
    if (!ExactVehicleBuild("1.0.0.3850") || !mount_trace_ready.load(std::memory_order_acquire) ||
        !VehicleCode(evaluator, evaluator, 16) ||
        !NativeCallTargets(evaluator, evaluator + 0x2F, cdal::address(ids::VehicleRegion::ContainsRelatedKey)) ||
        ack_call != ack + 0x3F7 ||
        !MountWitness(ack, 0x3F7, {0xe8,0x04,0x9e,0x85,0x01}) ||
        !StockCodeMatches(ack_call + 5 + 0x1859E04)) {
        Disable(town_trace_feature, "native region predicate or ride-off dispatch did not verify");
        return;
    }
    auto ack_hook = std::make_unique<MidHook>();
    if (!HookOfficialCode(*ack_hook, cdal::ids::TrocTrRideOffByServerAck::Receive_RideOffCall, ride_off::Receive,
                          ObserveBlackstarRideOff, reason, true)) {
        Disable(town_trace_feature, reason);
        return;
    }
    auto region_hook = std::make_unique<cdal::hooks::FunctionHook<NativeVehicleRegion>>();
    town_region_hook = region_hook.get();
    if (!VehicleCode(evaluator, evaluator, 16) || !UnclaimedVehicleCode(evaluator) ||
        !NativeCallTargets(evaluator, evaluator + 0x2F, cdal::address(ids::VehicleRegion::ContainsRelatedKey)) ||
        !town_region_hook->install(region::Evaluate, &ObserveBlackstarTownRegion, {"PSM", 0}, &reason)) {
        town_region_hook = nullptr;
        ack_hook.reset();
        Disable(town_trace_feature, reason.empty() ? "native region predicate ownership did not verify" : reason);
        return;
    }
    region_hook.release();
    ack_hook.release();
    blackstar_town_trace_ready.store(true, std::memory_order_release);
    town_trace_feature.on();
    Log("mount-health: read-only Blackstar town region and ride-off acknowledgement trace ready");
}
}  // namespace
