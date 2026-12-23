#include "pack_actor.h"
#include "features.h"
#include "logger.h"
#include "native_access.h"

#include <cdal/hooks.hpp>
#include <cdal/ids.hpp>

#include <atomic>

namespace psm {
namespace {
namespace ids = cdal::ids;

// These reciprocal links, the client-control token, and the native UID
// comparison are shared by d228's mounted and oxygen ownership contracts.
constexpr std::uintptr_t kManagerUser = 0x58;
constexpr std::uintptr_t kStatusActor = 0x08;
constexpr std::uintptr_t kContainerStatus = 0x00;
constexpr std::uintptr_t kActorMetadata = 0x88;
constexpr std::uintptr_t kPlayableCategory = 1;

struct Sites {
    std::uintptr_t world;
    std::uintptr_t manager;
    std::uintptr_t controlled;
    std::uintptr_t components;
    std::uintptr_t status;
    std::uintptr_t container;
    std::uintptr_t uid, entries, current, base_maximum, overcap;
    std::uintptr_t control_token, local_control;
    std::uintptr_t user_type;
    std::uintptr_t child_type;
    std::uintptr_t normal_type;
    std::uintptr_t server_type;
};

Sites g_sites{};
std::atomic<bool> g_ready{false};
std::atomic<std::uintptr_t> g_server_candidate{0};

bool ReadContainer(std::uintptr_t actor, std::uintptr_t& owner) noexcept {
    std::uintptr_t components = 0;
    std::uintptr_t status = 0;
    std::uintptr_t reverse = 0;
    return ReadField(actor, g_sites.components, components) &&
           ReadField(components, g_sites.status, status) &&
           ReadField(status, kStatusActor, reverse) && reverse == actor &&
           ReadField(status, g_sites.container, owner) &&
           ReadField(owner, kContainerStatus, reverse) && reverse == status;
}

bool ReadPlayableBank(std::uintptr_t actor, std::uintptr_t owner,
                      std::uint8_t& category, std::uintptr_t& health) noexcept {
    std::uintptr_t metadata = 0;
    std::uint16_t selector = UINT16_MAX;
    std::int64_t current = 0;
    std::int64_t base = 0;
    std::int64_t bonus = 0;
    return ReadField(actor, kActorMetadata, metadata) &&
           ReadField(metadata, kPlayableCategory, category) && (category == 1 || category == 4) &&
           ReadField(owner, g_sites.entries, health) &&
           ReadField(health, 0, selector) && selector == 0 &&
           ReadField(health, g_sites.current, current) &&
           ReadField(health, g_sites.base_maximum, base) && ReadField(health, g_sites.overcap, bonus) &&
           base > 0 && bonus >= 0 && base <= INT64_MAX - bonus &&
           current >= 0 && current <= base + bonus;
}

bool ReadServer(std::uintptr_t candidate, std::uintptr_t user,
                std::uintptr_t player, std::uintptr_t& owner) noexcept {
    std::uintptr_t type = 0;
    std::uint32_t server_uid = 0;
    std::uint32_t player_uid = 0;
    std::uintptr_t server_owner = 0;
    if (candidate == player || !ReadField(candidate, 0, type) || type != g_sites.server_type ||
        !ReadField(candidate, g_sites.uid, server_uid) || !server_uid ||
        !ReadField(player, g_sites.uid, player_uid) || player_uid != server_uid ||
        !ReadContainer(candidate, server_owner)) {
        return false;
    }
    std::uintptr_t token = 0;
    std::uint8_t local = 0;
    if (ReadField(candidate, g_sites.control_token, token) && token == user &&
        ReadField(candidate, g_sites.local_control, local) && local != 0) {
        owner = server_owner;
        return true;
    }

    // The native server actor can have a different user token. Keep the d228
    // mirror proof: exact UID, playable category and distinct reciprocal HP banks.
    std::uintptr_t client_owner = 0, client_health = 0, server_health = 0;
    std::uint8_t client_category = 0, server_category = 0;
    if (!ReadContainer(player, client_owner) || client_owner == server_owner ||
        !ReadPlayableBank(player, client_owner, client_category, client_health) ||
        !ReadPlayableBank(candidate, server_owner, server_category, server_health) ||
        client_category != server_category || client_health == server_health) {
        return false;
    }
    owner = server_owner;
    return true;
}

bool BindServerCandidate(std::uintptr_t candidate, ControlledActor& snapshot,
                         std::uintptr_t expected_owner = 0) noexcept {
    std::uintptr_t owner = 0;
    if (!ReadServer(candidate, snapshot.user, snapshot.actor, owner) ||
        (expected_owner && expected_owner != owner)) {
        return false;
    }
    ControlledActor current{};
    std::uintptr_t checked_owner = 0;
    if (!ReadControlledActor(current) || current.user != snapshot.user || current.actor != snapshot.actor ||
        current.container != snapshot.container ||
        !ReadServer(candidate, current.user, current.actor, checked_owner) || checked_owner != owner) {
        snapshot = current;
        return false;
    }
    g_server_candidate.store(candidate, std::memory_order_release);
    snapshot = current;
    snapshot.server_actor = candidate;
    snapshot.server_container = owner;
    return true;
}

void ObserveServer(cdal_context& ctx) noexcept {
    if (!g_ready.load(std::memory_order_acquire)) {
        return;
    }
    ControlledActor local{};
    if (ReadControlledActor(local) && ctx.rcx != local.server_actor) {
        (void)BindServerCandidate(ctx.rcx, local);
    }
}
}  // namespace

bool PackedActorAvailable() noexcept {
    return g_ready.load(std::memory_order_acquire);
}

bool ReadControlledActor(ControlledActor& snapshot) noexcept {
    snapshot = {};
    if (!PackedActorAvailable()) {
        return false;
    }
    std::uintptr_t root = 0;
    std::uintptr_t manager = 0;
    std::uintptr_t type = 0;
    ControlledActor current{};
    if (!ReadField(g_sites.world, 0, root) ||
        !ReadField(root, g_sites.manager, manager) ||
        !ReadField(manager, kManagerUser, current.user) ||
        !ReadField(current.user, 0, type) || type != g_sites.user_type ||
        !ReadField(current.user, g_sites.controlled, current.actor) ||
        !ReadField(current.actor, 0, type) ||
        (type != g_sites.child_type && type != g_sites.normal_type && type != g_sites.server_type) ||
        !ReadContainer(current.actor, current.container)) {
        return false;
    }
    if (type == g_sites.server_type) {
        current.server_actor = current.actor;
        current.server_container = current.container;
    } else {
        const auto candidate = g_server_candidate.load(std::memory_order_acquire);
        if (ReadServer(candidate, current.user, current.actor, current.server_container)) {
            current.server_actor = candidate;
        }
    }
    std::uintptr_t reverse = 0;
    if (!ReadField(g_sites.world, 0, reverse) || reverse != root ||
        !ReadField(root, g_sites.manager, reverse) || reverse != manager ||
        !ReadField(manager, kManagerUser, reverse) || reverse != current.user ||
        !ReadField(current.user, g_sites.controlled, reverse) || reverse != current.actor) {
        return false;
    }
    snapshot = current;
    return true;
}

bool ReadControlledActorMatch(std::uintptr_t actor, ControlledActor& snapshot) noexcept {
    if (!ReadControlledActor(snapshot) || !actor) {
        return false;
    }
    return actor == snapshot.actor || actor == snapshot.server_actor || BindServerCandidate(actor, snapshot);
}

bool ReadControlledStatusOwner(std::uintptr_t owner, ControlledActor& snapshot) noexcept {
    if (!ReadControlledActor(snapshot) || !owner) {
        return false;
    }
    if (owner == snapshot.container || owner == snapshot.server_container) {
        return true;
    }
    std::uintptr_t status = 0;
    std::uintptr_t candidate = 0;
    return ReadField(owner, kContainerStatus, status) &&
           ReadField(status, kStatusActor, candidate) &&
           BindServerCandidate(candidate, snapshot, owner);
}

void InstallPackedActor() {
    cdal::Feature actor_feature{"PSM", "Current actor ownership"};
    std::string reason;
    if (!actor_feature.require({
        ids::WorldSystem::sInstance, ids::WorldSystem::ActorManager,
        ids::ClientUserActor::ControlledActorOffset, ids::Actor::Components,
        ids::ActorComponents::Status, ids::CommonStatusActorComponent::StatContainer,
        ids::Actor::Key, ids::StatusComponent::StatEntries, ids::StatEntry::Current,
        ids::StatEntry::Max, ids::StatEntry::Overcap,
        ids::Actor::ControlToken, ids::Actor::LocalControlFlag,
        ids::pa::ClientUserActor::vftable, ids::pa::ClientChildOnlyInGameActor::vftable,
        ids::pa::ClientNormalInGameActor::vftable, ids::pa::ServerChildOnlyInGameActor::vftable,
        ids::ServerActor::HasStateCounter, ids::ServerActor::StateCounterSourceLoad
    }, &reason)) {
        Disable(actor_feature, reason);
        return;
    }
    const auto manager = cdal::value(ids::WorldSystem::ActorManager);
    const auto controlled = cdal::value(ids::ClientUserActor::ControlledActorOffset);
    const auto components = cdal::value(ids::Actor::Components);
    const auto status = cdal::value(ids::ActorComponents::Status);
    const auto container = cdal::value(ids::CommonStatusActorComponent::StatContainer);
    const auto uid = cdal::value(ids::Actor::Key);
    const auto entries = cdal::value(ids::StatusComponent::StatEntries);
    const auto current = cdal::value(ids::StatEntry::Current);
    const auto base_maximum = cdal::value(ids::StatEntry::Max);
    const auto overcap = cdal::value(ids::StatEntry::Overcap);
    const auto control_token = cdal::value(ids::Actor::ControlToken);
    const auto local_control = cdal::value(ids::Actor::LocalControlFlag);
    if (!manager || !controlled || !components || !status || !container || !uid || !entries ||
        !current || !base_maximum || !overcap || !control_token || !local_control ||
        *control_token < sizeof(std::uintptr_t) || *control_token > 0x4000 ||
        *control_token % alignof(std::uintptr_t) || *local_control < sizeof(std::uintptr_t) ||
        *local_control > 0x4000 || (*local_control >= *control_token &&
                                   *local_control - *control_token < sizeof(std::uintptr_t))) {
        Disable(actor_feature, "controlled actor layout was unavailable");
        return;
    }
    g_sites = {
        cdal::address(ids::WorldSystem::sInstance), *manager, *controlled, *components, *status, *container,
        *uid, *entries, *current, *base_maximum, *overcap, *control_token, *local_control,
        cdal::address(ids::pa::ClientUserActor::vftable),
        cdal::address(ids::pa::ClientChildOnlyInGameActor::vftable),
        cdal::address(ids::pa::ClientNormalInGameActor::vftable),
        cdal::address(ids::pa::ServerChildOnlyInGameActor::vftable)
    };
    if (!StockCodeMatches(cdal::address(ids::ServerActor::StateCounterSourceLoad)) ||
        !InsideNativeFunction(GetModuleHandleW(nullptr),
            cdal::address(ids::ServerActor::HasStateCounter),
            cdal::address(ids::ServerActor::StateCounterSourceLoad))) {
        Disable(actor_feature, "server actor observation had a different native owner");
        return;
    }
    auto hook = cdal::hooks::MidHook::create(ids::ServerActor::StateCounterSourceLoad, ObserveServer, {"PSM", 0}, &reason);
    if (!hook) {
        Disable(actor_feature, reason);
        return;
    }
    // The worker pins this ASI. This shared chain remains active for the process.
    (void)new cdal::hooks::MidHook(std::move(hook));
    g_ready.store(true, std::memory_order_release);
    Log("actor: CDAL reciprocal ownership enabled");
}
}  // namespace psm
