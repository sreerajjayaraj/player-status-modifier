#include "pack_grounded_palm.h"

#include "config.h"
#include "features.h"
#include "logger.h"
#include "native_access.h"
#include "pack_actor.h"
#include "runtime/native_resource_scaling.h"

#include <cdal/hooks.hpp>
#include <cdal/ids.hpp>
#include <immintrin.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace psm {
namespace {
namespace ids = cdal::ids;

using cdal::hooks::MidHook;

constexpr std::uint32_t kFirstSkill = 15033;
constexpr std::uint32_t kFirstAction = 0x30EC4419;
constexpr std::array<std::uint32_t, 3> kFirstPalmActions{kFirstAction, 0x37FA1191, 0x7834C606};
constexpr std::uint32_t kWaitSkill = 10009;
constexpr std::int64_t kBaseCost = 5000;
constexpr std::int64_t kRecoveryPulse = 400;
constexpr std::uint64_t kSampleInterval = 32;
constexpr std::uint64_t kMinimumCast = 160;
constexpr std::uint64_t kIdleGrace = 260;
constexpr std::uint64_t kRecoveryWindow = 1800;
constexpr std::uint64_t kMaximumSampleGap = 200;

struct GroundingLayout {
    std::uint32_t support_enabled, support_id, alternate, touching, contact_state;
    std::uint32_t support_object, contact_object;
    bool operator==(const GroundingLayout&) const = default;
};

struct Sites {
    std::uintptr_t root, gauge_call, gauge_callee, wrapper, arguments, lookup, apply;
    std::uintptr_t control_slot, character, catalog_load, catalog_slot, character_lookup, action;
    std::uintptr_t actor_key, dead_flag, character_row;
    std::uintptr_t manager, controlled, control_token, local_control;
    GroundingLayout grounding;
};

Sites g_sites{};
std::atomic<bool> g_ready{false};

struct Player {
    ControlledActor owner{};
    HWND foreground = nullptr;
    std::uintptr_t world = 0;
    std::uintptr_t client_status = 0;
    std::uintptr_t server_status = 0;
    std::uint32_t uid = 0;

    bool operator==(const Player&) const = default;
};

enum class Action { Unavailable, Idle, FirstPalm, Other };
enum class Phase { NeedIdle, Idle, Casting, Completed };
struct ActionInstance {
    std::uintptr_t slot = 0;
    std::uintptr_t publication = 0;
    bool operator==(const ActionInstance&) const = default;
};
enum class SampleResult : unsigned {
    NoGaugeActor, NoControlledActor, DifferentActor, NoAuthority, LocalControl, ClientStatus,
    ServerStatus, MirrorIdentity, Character, ActionOwner, Grounding, ActionSlots, ControlChanged,
    Eligible, PalmSlots, Count
};
constexpr const char* kSampleLabels[] = {
    "no-gauge-actor", "no-controlled-actor", "different-actor", "no-authority", "local-control",
    "client-status", "server-status", "mirror-identity", "character", "action-owner",
    "grounding", "action-slots", "control-changed", "eligible", "palm-slots"
};
static_assert(std::size(kSampleLabels) == static_cast<unsigned>(SampleResult::Count));
enum class Event : unsigned {
    First, Completed, Interrupted, NativeArgument, NativeCommit, FallbackArgument, FallbackCommit, Count
};

struct Fallback {
    DWORD thread = 0;
    std::uintptr_t entry = 0;
    std::uintptr_t return_slot = 0;
    std::uint64_t requested = 0;
    std::uint64_t wrapper_call = 0;
};

struct State {
    Player player{};
    Phase phase = Phase::NeedIdle;
    std::uintptr_t entry = 0;
    std::uint64_t sample = 0, start = 0, complete = 0, wait_since = 0, spent = 0, cast = 0;
    std::uint32_t action_hash = 0;
    ActionInstance first_action{};
    Fallback fallback{};
};

struct ServerDebitRoute {
    std::uintptr_t table = 0, lookup_definition = 0, apply = 0, keyed_return = 0;
};

struct ServerDebitRequest {
    std::uintptr_t entry = 0;
    std::uint64_t time = 0, cast = 0;
    std::uint16_t selector = 0;
};

std::mutex g_mutex;
State g_state;
std::uint64_t g_cast_sequence = 0;
thread_local std::uint64_t g_wrapper_call = 0;
std::array<unsigned, static_cast<unsigned>(Event::Count)> g_log_counts{};
std::array<unsigned, static_cast<unsigned>(SampleResult::Count)> g_sample_logs{};
ServerDebitRoute g_server_route{};
std::atomic<bool> g_server_route_ready{false};
thread_local const ServerDebitRequest* g_server_request = nullptr;

void Trace(Event event, const char* description, std::uintptr_t entry = 0,
           std::optional<std::int64_t> argument = std::nullopt) noexcept {
    auto& count = g_log_counts[static_cast<unsigned>(event)];
    if (!g_state.cast || count >= 24) return;
    ++count;
    try {
        const auto cast = static_cast<unsigned long long>(g_state.cast);
        const auto pointer = reinterpret_cast<void*>(entry);
        if (argument) {
            Log("palm-compat: %s cast=%llu skill=%u action=%08X actor-uid=%u entry=%p argument=%lld",
                description, cast, kFirstSkill, g_state.action_hash, g_state.player.uid, pointer,
                static_cast<long long>(*argument));
        } else {
            Log("palm-compat: %s cast=%llu skill=%u action=%08X actor-uid=%u entry=%p",
                description, cast, kFirstSkill, g_state.action_hash, g_state.player.uid, pointer);
        }
    } catch (...) {
        // Diagnostics cannot affect the native call.
    }
}

HWND ForegroundGameWindow() noexcept {
    DWORD process = 0;
    const auto window = GetForegroundWindow();
    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId()
        ? window : nullptr;
}

bool ConfigActive(const ModConfig& config) noexcept {
    return config.general.enabled && config.spirit.enabled && !config.advanced.swap_player_stamina_spirit &&
        std::isfinite(config.spirit.consumption_multiplier) && config.spirit.consumption_multiplier > 0;
}

bool ReadControl(const ControlledActor& actor, std::uintptr_t& world) noexcept {
    std::uintptr_t manager = 0, user = 0, selected = 0, token = 0;
    std::uint8_t local = 0;
    return ReadField(g_sites.control_slot, 0, world) &&
        ReadField(world, g_sites.manager, manager) && ReadField(manager, 0x58, user) && user == actor.user &&
        ReadField(user, g_sites.controlled, selected) && selected == actor.actor &&
        ReadField(selected, g_sites.control_token, token) && token == user &&
        ReadField(selected, g_sites.local_control, local) && local != 0;
}

bool ReadLiveActor(std::uintptr_t actor, std::uintptr_t owner, std::uintptr_t& parts,
                   std::uintptr_t& status, std::uint32_t& uid, std::uint8_t& category) noexcept {
    std::uintptr_t reverse = 0, metadata = 0;
    std::uint8_t dead = 1;
    return ReadField(actor, 0x68, parts) && ReadField(parts, 0x20, status) &&
        ReadField(status, 0x08, reverse) && reverse == actor &&
        ReadField(status, g_sites.dead_flag, dead) && !dead &&
        ReadField(status, 0x18, reverse) && reverse == owner &&
        ReadField(owner, 0, reverse) && reverse == status &&
        ReadField(actor, g_sites.actor_key, uid) && uid && ReadField(actor, 0x88, metadata) &&
        ReadField(metadata, 1, category) && (category == 1 || category == 4);
}

bool ReadCharacterKey(std::uintptr_t status, std::uint32_t& key) noexcept {
    std::uintptr_t pool = 0, entries = 0, row = 0;
    std::uint16_t index = 0;
    std::uint32_t count = 0;
    return ReadField(g_sites.catalog_slot, 0, pool) && ReadField(status, g_sites.character_row, index) &&
        ReadField(pool, 0x20, count) && count <= 65536 && index < count &&
        ReadField(pool, 0x18, entries) &&
        ReadField(entries, std::uintptr_t{index} * 0x30 + 0x20, row) &&
        ReadField(row, 0, key);
}

using GroundingCode = std::array<std::uint8_t, 0x54>;

std::optional<GroundingLayout> DecodeGroundingLayout(GroundingCode code) noexcept {
    // The stock leaf has the same pointer chain and branches on both Steam
    // images. Only the seven published member displacements may vary in this shape.
    constexpr GroundingCode shape{
        0x48, 0x8B, 0x41, 0x68, 0x48, 0x8B, 0x48, 0x40,
        0x48, 0x8B, 0x81, 0xC8, 0x00, 0x00, 0x00,
        0x48, 0x8B, 0x48, 0x60, 0x48, 0x8B, 0x81, 0, 0, 0, 0,
        0x80, 0xB8, 0, 0, 0, 0, 0x00, 0x74, 0x09,
        0x83, 0xB8, 0, 0, 0, 0, 0xFF, 0x75, 0x25,
        0x80, 0xB8, 0, 0, 0, 0, 0x00, 0x75, 0x19,
        0x48, 0x8B, 0x81, 0, 0, 0, 0,
        0x80, 0xB8, 0, 0, 0, 0, 0x01, 0x74, 0x0C,
        0x80, 0xB8, 0, 0, 0, 0, 0x00, 0x74, 0x03,
        0x32, 0xC0, 0xC3, 0xB0, 0x01, 0xC3
    };
    const auto take_displacement = [&code](std::size_t offset) {
        std::uint32_t displacement = 0;
        std::memcpy(&displacement, code.data() + offset, sizeof displacement);
        std::fill_n(code.begin() + offset, sizeof displacement, std::uint8_t{0});
        return displacement;
    };
    const auto support_object = take_displacement(0x16);
    const auto contact_object = take_displacement(0x38);
    const auto enabled = take_displacement(0x1C);
    const auto id = take_displacement(0x25);
    const auto alternate = take_displacement(0x2E);
    const auto touching = take_displacement(0x3E);
    const auto state = take_displacement(0x47);
    if (code != shape || enabled < 0x100 || enabled >= 0x4000 || alternate != enabled + 1 ||
        id < 0x100 || id >= 0x4000 || id % alignof(std::int32_t) ||
        (id <= alternate && enabled < id + sizeof(std::int32_t)) ||
        touching < 0x100 || touching >= 0x1000 || state < 0x100 || state >= 0x1000 ||
        touching == state || support_object < sizeof(std::uintptr_t) || support_object > 0x4000 ||
        contact_object < sizeof(std::uintptr_t) || contact_object > 0x4000 ||
        support_object % alignof(std::uintptr_t) || contact_object % alignof(std::uintptr_t) ||
        support_object == contact_object) {
        return std::nullopt;
    }
    return GroundingLayout{enabled, id, alternate, touching, state, support_object, contact_object};
}

std::optional<GroundingLayout> ResolveGroundingLayout(HMODULE game, std::uintptr_t entry) noexcept {
    GroundingCode code{};
    // This leaf has no unwind entry. Use the public entry, executable main
    // image, original stock span and full instruction layout as witnesses.
    if (!ExecutableImageAddress(game, entry) || !StockCodeSpanMatches(entry, code.size()) ||
        cdal_read_original(entry, code.data(), code.size(), nullptr) != CDAL_OK) {
        return std::nullopt;
    }
    const auto layout = DecodeGroundingLayout(code);
    if (!layout ||
        cdal::value(ids::GroundedPhysics::SupportObject) != layout->support_object ||
        cdal::value(ids::GroundedPhysics::ContactObject) != layout->contact_object ||
        cdal::value(ids::GroundedSupport::SupportPresent) != layout->support_enabled ||
        cdal::value(ids::GroundedSupport::ActiveSupportId) != layout->support_id ||
        cdal::value(ids::GroundedSupport::AlternateSupport) != layout->alternate ||
        cdal::value(ids::GroundedContact::Touching) != layout->touching ||
        cdal::value(ids::GroundedContact::State) != layout->contact_state) {
        return std::nullopt;
    }
    return layout;
}

bool IsGrounded(std::uintptr_t motion) noexcept {
    const auto& layout = g_sites.grounding;
    std::uintptr_t physics = 0, ground = 0, contact = 0;
    std::uint8_t enabled = 0, alternate = 0, touching = 0, contact_state = 0;
    std::int32_t ground_id = -1;
    if (!ReadField(motion, 0x60, physics) || !ReadField(physics, layout.support_object, ground) ||
        !ReadField(ground, layout.support_enabled, enabled) || !ReadField(ground, layout.support_id, ground_id) ||
        !ReadField(ground, layout.alternate, alternate)) return false;
    return (enabled && ground_id != -1) ||
        (!alternate && ReadField(physics, layout.contact_object, contact) &&
         ReadField(contact, layout.touching, touching) && ReadField(contact, layout.contact_state, contact_state) &&
         (touching == 1 || contact_state == 0));
}

struct NativeAction {
    std::uint32_t skill = 0, hash = 0;
    std::uint8_t state = 0;
    bool active = false;
    ActionInstance instance{};
};

void TraceSample(SampleResult result, const Player& player, std::uint32_t character,
                 const NativeAction& upper = {}, const NativeAction& lower = {}) noexcept {
    const auto kind = static_cast<unsigned>(result);
    if (g_sample_logs[kind] >= 8) return;
    ++g_sample_logs[kind];
    try {
        Log("palm-compat: sample=%s actor-uid=%u character=%u phase=%u upper=%u/%08X/%u/%u lower=%u/%08X/%u/%u",
            kSampleLabels[kind], player.uid, character, static_cast<unsigned>(g_state.phase),
            upper.skill, upper.hash, static_cast<unsigned>(upper.state), static_cast<unsigned>(upper.active),
            lower.skill, lower.hash, static_cast<unsigned>(lower.state), static_cast<unsigned>(lower.active));
    } catch (...) {
        // A diagnostic failure must not interrupt action sampling.
    }
}

bool ReadAction(std::uintptr_t controller, std::uintptr_t offset, NativeAction& action) noexcept {
    std::uintptr_t slot = 0, first = 0, second = 0, metadata = 0, active = 0;
    std::uint8_t valid = 0;
    if (!ReadField(controller, offset, slot)) return false;
    if (!slot) return true;
    if (!ReadField(slot, 0, first) || !ReadField(slot, 0x08, second) ||
        !ReadField(slot, 0x10, metadata) || !ReadField(slot, 0x118, active)) return false;
    if (!first || !second || !metadata) return !active;
    if (!ReadField(metadata, 0x111, valid)) return false;
    if (!valid) return !active;
    action.active = active != 0;
    action.instance = {slot, active};
    return ReadField(metadata, 0xA8, action.skill) && ReadField(metadata, 0x18, action.hash) &&
        ReadField(metadata, 0xF0, action.state);
}

const NativeAction& EffectiveAction(const NativeAction& upper, const NativeAction& lower) noexcept {
    return (upper.active || upper.state == 2) ? upper : lower;
}

bool IsFirstPalm(const NativeAction& action) noexcept {
    return action.active && action.skill == kFirstSkill &&
        std::ranges::find(kFirstPalmActions, action.hash) != kFirstPalmActions.end();
}

Action ClassifyAction(const NativeAction& upper, const NativeAction& lower) noexcept {
    const auto& action = EffectiveAction(upper, lower);
    const auto has_ability = [](const NativeAction& candidate) {
        return candidate.active && candidate.skill && candidate.skill != kWaitSkill;
    };
    // The native controller suppresses the lower lane while the upper state is 2.
    // Otherwise a live lower action can still invalidate an isolated first palm.
    const bool first = IsFirstPalm(action);
    if (&action == &upper && upper.state != 2 && has_ability(lower) &&
        (!first || !IsFirstPalm(lower))) return Action::Other;
    if (!has_ability(action)) return Action::Idle;
    return first ? Action::FirstPalm : Action::Other;
}

bool IsNativeWaitPair(const NativeAction& upper, const NativeAction& lower) noexcept {
    constexpr std::array<std::uint32_t, 3> upper_wait{0x25DC7FB9, 0x26107D3C, 0xD0BB6CBF};
    constexpr std::array<std::uint32_t, 3> lower_wait{0x26107D3C, 0xD0BB6CBF, 0xB1AF75E3};
    // Other skill-zero states in fist_upper still branch into palm two.
    return upper.active && upper.skill == 0 &&
        std::ranges::find(upper_wait, upper.hash) != upper_wait.end() &&
        lower.active && lower.skill == kWaitSkill &&
        std::ranges::find(lower_wait, lower.hash) != lower_wait.end();
}

Action Sample(std::uintptr_t expected_actor, HWND foreground, Player& player, bool trace,
              NativeAction& selected, bool& native_wait) noexcept {
    native_wait = false;
    player.foreground = foreground;
    auto& owner = player.owner;
    std::uintptr_t parts = 0, server_parts = 0, controller = 0, wrapper = 0, reverse = 0, motion = 0;
    std::uint32_t server_uid = 0;
    std::uint32_t character = 0;
    std::uint8_t category = 0, server_category = 0;
    NativeAction upper, lower;
    const auto blocked = [&](SampleResult result) {
        if (trace) TraceSample(result, player, character, upper, lower);
        return Action::Unavailable;
    };
    if (!ReadControlledActor(owner)) return blocked(SampleResult::NoControlledActor);
    if (owner.actor != expected_actor) return blocked(SampleResult::DifferentActor);
    if (!owner.server_actor || !owner.server_container) return blocked(SampleResult::NoAuthority);
    if (!ReadControl(owner, player.world)) return blocked(SampleResult::LocalControl);
    if (!ReadLiveActor(owner.actor, owner.container, parts, player.client_status, player.uid, category))
        return blocked(SampleResult::ClientStatus);
    if (!ReadLiveActor(owner.server_actor, owner.server_container, server_parts, player.server_status,
                       server_uid, server_category)) return blocked(SampleResult::ServerStatus);
    if (player.uid != server_uid || category != server_category) return blocked(SampleResult::MirrorIdentity);
    if (!ReadCharacterKey(player.client_status, character) || character != 1)
        return blocked(SampleResult::Character);
    if (!ReadField(parts, 0x40, controller) || !ReadField(controller, 0x58, wrapper) ||
        !ReadField(wrapper, 0, reverse) || reverse != owner.actor ||
        !ReadField(controller, 0xC8, motion) || !ReadField(motion, 0x68, reverse) ||
        reverse != owner.actor) return blocked(SampleResult::ActionOwner);
    if (!IsGrounded(motion)) return blocked(SampleResult::Grounding);
    if (!ReadAction(controller, 0x88, upper) || !ReadAction(controller, 0x90, lower))
        return blocked(SampleResult::ActionSlots);
    if (!ReadControl(owner, reverse) || reverse != player.world || ForegroundGameWindow() != foreground)
        return blocked(SampleResult::ControlChanged);
    if (trace) {
        const auto is_palm = [](const NativeAction& action) {
            return (action.skill >= kFirstSkill && action.skill <= kFirstSkill + 2) || action.hash == kFirstAction;
        };
        TraceSample(is_palm(upper) || is_palm(lower) ? SampleResult::PalmSlots : SampleResult::Eligible,
                    player, character, upper, lower);
    }

    selected = EffectiveAction(upper, lower);
    native_wait = IsNativeWaitPair(upper, lower);
    return ClassifyAction(upper, lower);
}

bool HasPendingCast() noexcept {
    return g_state.phase == Phase::Casting || g_state.phase == Phase::Completed;
}

void ResetCast(const char* reason) noexcept {
    if (HasPendingCast()) Trace(Event::Interrupted, reason);
    g_state = {};
}

void ObserveSample(const Player& player, Action action, std::uint64_t now,
                   NativeAction selected = {}, bool native_wait = false) noexcept {
    auto& state = g_state;
    if (action == Action::Unavailable) {
        ResetCast("standalone candidate canceled after losing the action sample");
        return;
    }
    if (state.player != player || (state.sample && now - state.sample > kMaximumSampleGap)) {
        ResetCast(state.player != player ? "standalone candidate canceled after the player changed" :
                  "standalone candidate canceled after an action sample gap");
        state.player = player;
    }
    state.sample = now;
    if (action == Action::Idle && native_wait) {
        if (!state.wait_since) state.wait_since = now;
    } else {
        state.wait_since = 0;
    }
    if (action == Action::Other) {
        if (HasPendingCast()) {
            Trace(Event::Interrupted, "standalone candidate canceled by another action");
        }
        state.phase = Phase::NeedIdle;
        state.cast = 0;
        state.fallback = {};
        return;
    }
    if (action == Action::FirstPalm) {
        if (state.phase == Phase::Completed && now - state.complete < kIdleGrace) {
            if (selected.instance.publication && selected.instance == state.first_action) {
                state.phase = Phase::Casting;
            } else {
                Trace(Event::Interrupted, "standalone candidate canceled by a new action before idle settled");
                state.phase = Phase::NeedIdle;
                state.cast = 0;
                state.fallback = {};
            }
            return;
        }
        if (state.phase == Phase::Idle || state.phase == Phase::Completed) {
            state.phase = Phase::NeedIdle;
            state.cast = 0;
            state.fallback = {};
            if (!state.spent || now - state.spent > kIdleGrace) {
                state.phase = Phase::Casting;
                state.start = now;
                state.first_action = selected.instance;
                state.action_hash = selected.hash;
                state.cast = ++g_cast_sequence;
                Trace(Event::First, "first action observed");
            }
        }
        return;
    }
    if (state.phase == Phase::Casting && now - state.start >= kMinimumCast) {
        state.phase = Phase::Completed;
        state.complete = now;
        Trace(Event::Completed, "action returned to idle");
    } else if (state.phase != Phase::Completed || now - state.complete > kRecoveryWindow) {
        if (HasPendingCast()) {
            Trace(Event::Interrupted, state.phase == Phase::Casting ?
                  "standalone candidate ended before the minimum cast time" :
                  "standalone candidate expired without a qualifying recovery pulse");
            state.cast = 0;
        }
        state.phase = Phase::Idle;
    }
}

bool CompletedInWindow(const State& state, std::uint64_t now) noexcept {
    return state.phase == Phase::Completed && now - state.complete >= kIdleGrace &&
        now - state.complete <= kRecoveryWindow;
}

bool ReadyForServerDebit(const State& state, std::uint64_t now) noexcept {
    return state.cast && CompletedInWindow(state, now) && state.wait_since &&
        now - state.wait_since >= kIdleGrace && now - state.sample <= kMaximumSampleGap;
}

void CancelForDebit(std::uint64_t now) noexcept {
    g_state.phase = Phase::NeedIdle;
    g_state.spent = now;
    g_state.fallback = {};
}

bool FitsNativeDebit(std::uintptr_t entry, const ModConfig& config) noexcept {
    std::int64_t current = 0, base = 0, bonus = 0, floor = 0;
    const auto scaled = native_resource::ScaleSigned(-kBaseCost, config.spirit.consumption_multiplier, 1.0);
    return scaled < 0 && scaled != INT64_MIN &&
        ReadField(entry, 0x08, current) && ReadField(entry, 0x18, base) &&
        ReadField(entry, 0x20, bonus) && ReadField(entry, 0x28, floor) &&
        base > 0 && bonus >= 0 && base <= INT64_MAX - bonus &&
        floor >= 0 && current > floor && current <= base + bonus;
}

struct PreserveCallbackStatus {
    const DWORD error = GetLastError();
    const unsigned control = _mm_getcsr();
    ~PreserveCallbackStatus() { _mm_setcsr(control); SetLastError(error); }
};

void ObserveGaugeAction(std::uintptr_t actor) noexcept {
    if (!GroundedPalmAvailable()) return;
    const PreserveCallbackStatus preserve{};
    try {
        const auto foreground = ForegroundGameWindow();
        std::lock_guard guard(g_mutex);
        const auto config = GetConfig();
        if (!foreground || !ConfigActive(config)) {
            ResetCast("standalone candidate canceled after focus or settings changed");
            return;
        }
        if (!actor) {
            if (config.general.log_enabled) TraceSample(SampleResult::NoGaugeActor, {}, 0);
            ResetCast("standalone candidate canceled when the gauge lost its actor");
            return;
        }
        const auto now = GetTickCount64();
        if (g_state.player.owner.actor == actor && g_state.player.foreground == foreground &&
            g_state.sample && now - g_state.sample < kSampleInterval) return;

        Player player{};
        NativeAction selected{};
        bool native_wait = false;
        const auto action = Sample(actor, foreground, player, config.general.log_enabled, selected, native_wait);
        ObserveSample(player, action, now, selected, native_wait);
    } catch (...) {
        // No C++ exception may cross the game callback.
    }
}

void OnGaugeAction(cdal_context& ctx) noexcept {
    ObserveGaugeAction(ctx.rdx == ctx.r15 ? ctx.rdx : 0);
}

void OnCostArguments(cdal_context& ctx) noexcept {
    if (!GroundedPalmAvailable()) return;
    const auto wrapper_call = ++g_wrapper_call;
    const auto amount = std::bit_cast<std::int64_t>(ctx.r8);
    const auto* request = g_server_request;
    std::uintptr_t parent = 0;
    const bool server_debit = request && amount == 0 && ctx.rsi == request->time &&
        ctx.rdi == request->selector && ReadField(ctx.rsp, 0x28, parent) && parent == g_server_route.keyed_return;
    // The dispatched call enters with zero. Only this authorization in the
    // native write scope can turn it into a debit.
    if (!server_debit && amount >= 0 && amount != kRecoveryPulse) return;
    const PreserveCallbackStatus preserve{};
    try {
        const auto foreground = ForegroundGameWindow();
        const auto config = GetConfig();
        if (!foreground || !ConfigActive(config)) {
            std::lock_guard guard(g_mutex);
            ResetCast("standalone candidate canceled after focus or settings changed");
            return;
        }

        ControlledActor owner{};
        if (!ReadPackedSpiritServerEntry(ctx.rax, owner) || !owner.server_actor || !owner.server_container) return;
        std::uint16_t entry_selector = UINT16_MAX;
        const auto selector = static_cast<std::uint16_t>(ctx.rdi);
        const bool valid = std::bit_cast<std::uintptr_t>(amount) == ctx.rbx &&
            ctx.rdx == ctx.rsi && ctx.rdi == selector &&
            ReadPackedSpiritSelector(selector) && ReadField(ctx.rax, 0, entry_selector) &&
            entry_selector == selector;

        // The resource backend is consulted before the palm lock, since its
        // post-commit hook can call back into this module.
        std::lock_guard guard(g_mutex);
        auto& state = g_state;
        if (state.player.owner != owner || state.player.foreground != foreground ||
            (state.entry && state.entry != ctx.rax)) {
            ResetCast("standalone candidate canceled when the native cost owner changed");
            return;
        }
        const bool pending = HasPendingCast();
        const auto now = GetTickCount64();
        if (amount < 0 && !server_debit) {
            if (valid) {
                state.entry = ctx.rax;
                if (pending) Trace(Event::NativeArgument, "native negative argument observed", ctx.rax, amount);
            }
            CancelForDebit(now);
            return;
        }
        if (!pending) return;
        if (server_debit && (state.cast != request->cast || ctx.rax != request->entry)) return;
        if (!valid) {
            Trace(Event::Interrupted, "standalone candidate canceled because the recovery arguments differed");
            CancelForDebit(now);
            return;
        }

        Player player{};
        NativeAction selected{};
        bool native_wait = false;
        const auto action = Sample(owner.actor, foreground, player, config.general.log_enabled, selected, native_wait);
        if (player.owner != owner || player != state.player) {
            ResetCast("standalone candidate canceled when the recovery pulse could not pair to the player");
            return;
        }
        ObserveSample(player, action, now, selected, native_wait);
        if (server_debit ? !ReadyForServerDebit(state, now) : !CompletedInWindow(state, now)) return;

        if (!FitsNativeDebit(ctx.rax, config) || ctx.rsp < 0x10008 ||
            ForegroundGameWindow() != foreground) {
            ResetCast("standalone candidate canceled because the native debit could not be applied");
            return;
        }
        // ApplyDelta will push the verified wrapper return PC at this stack slot.
        // The post-commit observer must find it on this thread before accepting
        // the one-use tag. The original game call owns the write and notification.
        state.entry = ctx.rax;
        CancelForDebit(now);
        state.fallback = {GetCurrentThreadId(), ctx.rax, ctx.rsp - sizeof(std::uintptr_t), now, wrapper_call};
        ctx.r8 = std::bit_cast<std::uintptr_t>(-kBaseCost);
        Trace(Event::FallbackArgument, server_debit ? "requested standalone debit on native server update" :
              "requested fallback through ApplyDelta", ctx.rax, -kBaseCost);
    } catch (...) {
        // No C++ exception may cross the game callback.
    }
}

bool StockSpan(std::uintptr_t address, std::size_t size) noexcept {
    constexpr std::size_t witness_size = 16;
    for (std::size_t offset = 0; offset + witness_size < size; offset += witness_size) {
        if (!StockCodeMatches(address + offset)) return false;
    }
    return StockCodeMatches(address + size - witness_size);
}

std::uintptr_t StockBranchTarget(std::uintptr_t call, std::uint8_t opcode) noexcept {
    std::array<std::uint8_t, 5> code{};
    std::int32_t displacement = 0;
    if (cdal_read_original(call, code.data(), code.size(), nullptr) != CDAL_OK || code[0] != opcode) return 0;
    std::memcpy(&displacement, code.data() + 1, sizeof displacement);
    return call + code.size() + displacement;
}

bool StockCallTargets(std::uintptr_t call, std::uintptr_t target) noexcept {
    return target && StockBranchTarget(call, 0xe8) == target;
}

bool MatchStockBytes(std::uintptr_t address, const auto& expected) noexcept {
    auto original = expected;
    return cdal_read_original(address, original.data(), original.size(), nullptr) == CDAL_OK &&
        original == expected;
}

bool WritableImageSlot(HMODULE game, std::uintptr_t slot) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<const void*>(slot), &info, sizeof info) ||
        info.AllocationBase != game || info.State != MEM_COMMIT || info.Type != MEM_IMAGE ||
        (info.Protect & PAGE_GUARD)) return false;
    const auto access = info.Protect & 0xff;
    return access == PAGE_READWRITE || access == PAGE_WRITECOPY;
}

std::uintptr_t CatalogSlot(std::uintptr_t load) noexcept {
    std::array<std::uint8_t, 7> rip_load{};
    std::int32_t displacement = 0;
    if (cdal_read_original(load, rip_load.data(), rip_load.size(), nullptr) != CDAL_OK ||
        rip_load[0] != 0x48 || rip_load[1] != 0x8b || rip_load[2] != 0x0d) return 0;
    std::memcpy(&displacement, rip_load.data() + 3, sizeof displacement);
    return load + rip_load.size() + displacement;
}

bool StockSites(HMODULE game, const Sites& s) noexcept {
    const auto owned = [game](std::uintptr_t entry, std::uintptr_t site) {
        return InsideNativeFunction(game, entry, site);
    };
    constexpr std::array<std::uint8_t, 6> gauge_arguments{0x49, 0x8b, 0xd7, 0x48, 0x8b, 0xce};
    constexpr std::array<std::uint8_t, 6> cost_arguments{0x48, 0x89, 0xc1, 0x48, 0x89, 0xc5};
    const std::array<std::uint8_t, 4> row_load{0x0F, 0xB7, 0x52,
                                               static_cast<std::uint8_t>(s.character_row)};
    return s.arguments == s.wrapper + 0x2B && s.catalog_load == s.character + 0xC9 &&
        s.character_row <= INT8_MAX && MatchStockBytes(s.character + 0xC5, row_load) &&
        CatalogSlot(s.catalog_load) == s.catalog_slot &&
        WritableImageSlot(game, s.control_slot) && WritableImageSlot(game, s.catalog_slot) &&
        owned(s.root, s.gauge_call - gauge_arguments.size()) &&
        owned(s.root, s.gauge_call + 15) && StockSpan(s.gauge_call - gauge_arguments.size(), 22) &&
        MatchStockBytes(s.gauge_call - gauge_arguments.size(), gauge_arguments) &&
        StockCallTargets(s.gauge_call, s.gauge_callee) &&
        owned(s.gauge_callee, s.gauge_callee) && StockSpan(s.gauge_callee, 0x40) &&
        owned(s.wrapper, s.wrapper + 0x37) && StockSpan(s.wrapper, 0x38) &&
        StockCodeMatches(s.arguments) && MatchStockBytes(s.arguments, cost_arguments) &&
        StockCallTargets(s.wrapper + 0x20, s.lookup) && StockCallTargets(s.wrapper + 0x31, s.apply) &&
        owned(s.lookup, s.lookup) && StockSpan(s.lookup, 20) &&
        owned(s.apply, s.apply) && StockSpan(s.apply, 28) &&
        owned(s.character, s.character + 0xd4) && StockSpan(s.character, 0x30) &&
        StockSpan(s.character + 0xbd, 0x18) && StockCodeMatches(s.catalog_load) &&
        StockCallTargets(s.character + 0xd0, s.character_lookup) &&
        owned(s.character_lookup, s.character_lookup + 0xeb) && StockSpan(s.character_lookup, 0x28) &&
        StockSpan(s.character_lookup + 0x33, 0x14) && StockCodeMatches(s.character_lookup + 0xe8) &&
        owned(s.action, s.action + 0x11a) && StockSpan(s.action, 0x30) &&
        StockSpan(s.action + 0xa8, 0x73);
}

bool UnclaimedHookSpan(std::uintptr_t address) noexcept {
    std::uint32_t changed = 0;
    std::array<std::uint8_t, 16> original{};
    return StockCodeMatches(address) &&
        cdal_read_original(address, original.data(), original.size(), &changed) == CDAL_OK && !changed;
}

bool OwnsHook(std::uintptr_t address, const MidHook& hook) noexcept {
    bool found = false;
    const auto count = cdal_hook_count();
    for (std::uint32_t i = 0; i < count; ++i) {
        cdal_hook_info info{};
        info.struct_size = sizeof info;
        if (cdal_hook_at(i, &info) != CDAL_OK) return false;
        if (info.target != address) continue;
        if (info.handle != hook.handle() || (info.foreign && *info.foreign)) return false;
        found = true;
    }
    return found;
}

void OnServerStatUpdate(cdal_context& ctx) noexcept {
    if (!g_server_route_ready.load(std::memory_order_acquire) || g_server_request) return;
    const PreserveCallbackStatus preserve{};
    try {
        ServerDebitRequest request;
        ControlledActor actor{};
        {
            std::unique_lock guard(g_mutex, std::try_to_lock);
            if (!guard || g_state.player.owner.server_actor != ctx.rdi ||
                !ReadyForServerDebit(g_state, GetTickCount64())) return;
            request.cast = g_state.cast;
            actor = g_state.player.owner;
        }
        const auto config = GetConfig();
        if (!ConfigActive(config) || !ForegroundGameWindow()) return;

        // The timer owns a reference to this actor through the status update
        // and passes the same native clock to its regular stat writer.
        std::uintptr_t list_actor = 0, parts = 0, status = 0, owner = 0;
        std::int32_t result = -1;
        std::uint64_t last_update = 0;
        if (ctx.rax < ctx.rsp || ctx.rax - ctx.rsp != 0x100E0 || !ReadField(ctx.rax, 0, result) || result ||
            !ReadField(ctx.rsi, 8, list_actor) || list_actor != actor.server_actor ||
            !ReadField(list_actor, 0x68, parts) || !ReadField(parts, 0x20, status) ||
            !ReadField(status, 0x18, owner) || owner != actor.server_container) return;
        ControlledActor bound{};
        if (!ReadPackedSpiritServerBinding(request.entry, request.selector, bound) || bound != actor ||
            !FitsNativeDebit(request.entry, config) || !ReadField(request.entry, 0x38, last_update) ||
            !ctx.r15 || ctx.r15 < last_update) return;
        request.time = ctx.r15;

        // Use the same native definition lookup as ApplyKeyedDelta. Only
        // regenerating rows reach the typed, guarded cost wrapper.
        using LookupDefinition = std::uintptr_t (*)(std::uintptr_t, std::uint32_t);
        const auto lookup = reinterpret_cast<LookupDefinition>(g_server_route.lookup_definition);
        std::uintptr_t table = 0;
        std::uint8_t regenerating = 0;
        if (!ReadField(g_server_route.table, 0, table) || !table ||
            !ReadField(lookup(table, request.selector), 0x16, regenerating) || !regenerating) return;

        using ApplyKeyed = std::uint8_t (*)(std::uintptr_t, std::uint16_t, std::uint64_t, std::int64_t, void*);
        const auto apply = reinterpret_cast<ApplyKeyed>(g_server_route.apply);
        struct ClearRequest {
            ~ClearRequest() { g_server_request = nullptr; }
        } clear_request;
        g_server_request = &request;
        (void)apply(owner, request.selector, request.time, 0, nullptr);
    } catch (...) {
        // The original status tick continues with its original result.
    }
}

std::uintptr_t ResolveServerUpdateReturn(HMODULE game, std::uintptr_t pass, std::uintptr_t update) noexcept {
    if (!pass || !update) return 0;
    // The audited layouts pass the same actor, stack result slot and clock.
    // The arguments and call result establish the hook contract.
    constexpr std::uintptr_t first_arguments = 0x182;
    constexpr std::uintptr_t last_arguments = 0x190;
    constexpr std::array<std::uint8_t, 22> update_args{
        0x48, 0x8b, 0x4f, 0x68, 0x4d, 0x89, 0xe1, 0x4d, 0x89, 0xf8, 0x48, 0x8d,
        0x94, 0x24, 0xe0, 0x00, 0x01, 0x00, 0x48, 0x8b, 0x49, 0x20};
    constexpr std::array<std::uint8_t, 6> result_test{0x8b, 0x00, 0x85, 0xc0, 0x74, 0x3b};
    std::uintptr_t matched = 0;
    for (auto offset = first_arguments; offset <= last_arguments; ++offset) {
        const auto arguments = pass + offset;
        const auto call = arguments + update_args.size();
        const auto result = call + 5;
        if (InsideNativeFunction(game, pass, arguments) &&
            InsideNativeFunction(game, pass, result + 15) &&
            MatchStockBytes(arguments, update_args) && StockCallTargets(call, update) &&
            MatchStockBytes(result, result_test) &&
            StockSpan(arguments, update_args.size() + 5 + result_test.size())) {
            if (matched) return 0;
            matched = result;
        }
    }
    return matched;
}

void InstallServerPalmDebit() {
    cdal::Feature palm_update_feature{"PSM", "Grounded Force Palm server update debit"};
    std::string reason;
    if (!palm_update_feature.require({
        ids::TrocTrUpdateRegenerateServerStatRepeatTimer::Execute, ids::StatChange::ApplyByKey,
        ids::GameClock::GetMilliseconds, ids::StatusComponent::ApplyKeyedDelta,
        ids::StatusComponent::ApplyKeyedDelta_ApplySpiritCall,
        ids::StatusComponent::ApplyStatDelta, ids::StatusInfo::sTable
    }, &reason)) {
        Disable(palm_update_feature, reason);
        return;
    }
    const auto game = GetModuleHandleW(nullptr);
    const auto timer = cdal::address(ids::TrocTrUpdateRegenerateServerStatRepeatTimer::Execute);
    const auto timer_body = StockBranchTarget(timer, 0xe9);
    const auto pass = StockBranchTarget(timer_body + 0x39, 0xe8);
    const auto update = cdal::address(ids::StatChange::ApplyByKey);
    const auto site = ResolveServerUpdateReturn(game, pass, update);
    if (!site) {
        Disable(palm_update_feature, "stock actor, clock and result arguments did not match the server update call");
        return;
    }
    const auto time = cdal::address(ids::GameClock::GetMilliseconds);
    const auto keyed = cdal::address(ids::StatusComponent::ApplyKeyedDelta);
    const auto apply_stat = cdal::address(ids::StatusComponent::ApplyStatDelta);
    const auto table = cdal::address(ids::StatusInfo::sTable);
    const auto lookup = StockBranchTarget(keyed + 0x36, 0xe8);
    const auto spirit_call = cdal::address(ids::StatusComponent::ApplyKeyedDelta_ApplySpiritCall);
    const auto wrapper = StockBranchTarget(spirit_call, 0xe8);

    constexpr std::array<std::uint8_t, 4> actor_row{0x48, 0x8b, 0x7e, 0x08};
    constexpr std::array<std::uint8_t, 10> definition_branch{
        0x80, 0x7a, 0x16, 0x00, 0x0f, 0x85, 0x2e, 0x02, 0x00, 0x00};
    constexpr std::array<std::uint8_t, 3> clock_save{0x49, 0x89, 0xc7};
    if (!timer_body || !pass || !InsideNativeFunction(game, timer_body, timer_body + 0x39) ||
        !StockCodeMatches(timer) || !StockCodeMatches(timer_body + 0x39) ||
        !InsideNativeFunction(game, pass, site + 15) || !StockCodeMatches(pass + 0x2B) ||
        !StockCallTargets(pass + 0x2B, time) || !MatchStockBytes(pass + 0x30, clock_save) ||
        !StockCodeMatches(pass + 0x110) || !MatchStockBytes(pass + 0x110, actor_row) ||
        !InsideNativeFunction(game, update, update + 0x5BD) || !StockCodeMatches(update + 0x5BD) ||
        !StockCallTargets(update + 0x5BD, apply_stat) ||
        !InsideNativeFunction(game, keyed, spirit_call) ||
        !InsideNativeFunction(game, keyed, spirit_call + 5) || !StockSpan(keyed, 0x53) ||
        !WritableImageSlot(game, table) || CatalogSlot(keyed + 0x2F) != table ||
        !lookup || !InsideNativeFunction(game, lookup, lookup) || !StockSpan(lookup, 0x2B) ||
        !MatchStockBytes(keyed + 0x49, definition_branch) || !StockSpan(keyed + 0x2C6, 0x55) ||
        !StockCodeMatches(wrapper) || StockBranchTarget(wrapper, 0xe9) != g_sites.wrapper ||
        !UnclaimedHookSpan(site)) {
        Disable(palm_update_feature, "native server actor, clock or keyed Spirit call did not verify");
        return;
    }
    auto hook = MidHook::create_at(site, OnServerStatUpdate, {"PSM", 0}, &reason);
    if (!hook || !OwnsHook(site, hook)) {
        Disable(palm_update_feature, reason.empty() ? "native server update hook ownership changed" : reason);
        return;
    }
    g_server_route = {table, lookup, keyed, spirit_call + 5};
    (void)new MidHook(std::move(hook));
    g_server_route_ready.store(true, std::memory_order_release);
    palm_update_feature.on();
    Log("palm-compat: verified native server update debit ready");
}
}  // namespace

bool GroundedPalmAvailable() noexcept {
    return g_ready.load(std::memory_order_acquire);
}

void ObservePackedGroundedPalmAction(std::uintptr_t actor) noexcept {
    ObserveGaugeAction(actor);
}

bool ObserveGroundedPalmSpiritDebit(const ControlledActor& owner, std::uintptr_t entry) noexcept {
    if (!GroundedPalmAvailable() || !entry || !owner.server_actor || !owner.server_container) return false;
    const PreserveCallbackStatus preserve{};
    try {
        std::lock_guard guard(g_mutex);
        auto& state = g_state;
        if (state.player.owner != owner) return false;
        if (ForegroundGameWindow() != state.player.foreground || (state.entry && state.entry != entry)) {
            state = {};
            return false;
        }

        const auto now = GetTickCount64();
        const auto tag = state.fallback;
        std::uintptr_t return_pc = 0;
        const auto current_stack = reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
        const bool fallback = tag.thread == GetCurrentThreadId() && tag.entry == entry &&
            tag.wrapper_call == g_wrapper_call &&
            now - tag.requested <= kMaximumSampleGap && tag.return_slot > current_stack &&
            ReadField(tag.return_slot, 0, return_pc) && return_pc == g_sites.wrapper + 0x36;
        if (fallback) {
            Trace(Event::FallbackCommit, g_server_request ? "standalone debit committed on native server update" :
                  "fallback debit committed", entry);
        } else if (state.phase == Phase::Casting || state.phase == Phase::Completed || state.spent) {
            Trace(Event::NativeCommit, "native debit committed", entry);
        }
        state.entry = entry;
        CancelForDebit(now);
        // A commit is terminal for the observed cast. Any later expense has
        // to be associated with a new sampled first action.
        state.cast = 0;
        return fallback;
    } catch (...) {
        return false;
    }
}

void InstallPackedGroundedPalm() {
    if (GroundedPalmAvailable() || !GetModuleHandleW(L"CombatEvolved.asi")) return;

    cdal::Feature palm_feature{"PSM", "Grounded Force Palm"};
    std::string reason;
    if (!PackedActorAvailable() ||
        !palm_feature.require({
            ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36,
            ids::WorldSystem::sInstance, ids::StatusComponent::GetStatEntry, ids::StatEntry::ApplyDelta,
            cdal::ids::StatusComponent::ApplySpiritDelta, cdal::ids::StatusComponent::ApplySpiritDelta_CostArguments, cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_GaugeActionCall,
            cdal::ids::UIGamePlayControlRootStatusGauge::UpdateSpiritActionGauge, cdal::ids::CharacterInfo::ReadStaticStatusForActor, ids::CharacterStaticStatus::Table,
            ids::CharacterStaticStatus::Lookup, ids::ConditionData_CheckActionSkillKey::Evaluate,
            ids::Actor::IsGrounded, ids::Actor::Key, ids::CommonStatusActorComponent::DeadFlag,
            ids::CommonStatusActorComponent::CharacterInfoRow,
            ids::WorldSystem::ActorManager, ids::ClientUserActor::ControlledActorOffset,
            ids::Actor::ControlToken, ids::Actor::LocalControlFlag,
            ids::GroundedPhysics::SupportObject, ids::GroundedPhysics::ContactObject,
            ids::GroundedSupport::SupportPresent, ids::GroundedSupport::ActiveSupportId,
            ids::GroundedSupport::AlternateSupport, ids::GroundedContact::Touching, ids::GroundedContact::State
        }, &reason)) {
        Disable(palm_feature, reason.empty() ? "controlled actor or native sites unavailable" : reason);
        return;
    }

    const auto game = GetModuleHandleW(nullptr);
    const auto actor_key = cdal::value(ids::Actor::Key);
    const auto dead_flag = cdal::value(ids::CommonStatusActorComponent::DeadFlag);
    const auto character_row = cdal::value(ids::CommonStatusActorComponent::CharacterInfoRow);
    const auto manager = cdal::value(ids::WorldSystem::ActorManager);
    const auto controlled = cdal::value(ids::ClientUserActor::ControlledActorOffset);
    const auto control_token = cdal::value(ids::Actor::ControlToken);
    const auto local_control = cdal::value(ids::Actor::LocalControlFlag);
    if (!actor_key || !dead_flag || !character_row ||
        !manager || !controlled || !control_token || !local_control) {
        Disable(palm_feature, "native controlled actor fields or CharacterInfo ordinal unavailable");
        return;
    }
    const auto grounding = ResolveGroundingLayout(game, cdal::address(ids::Actor::IsGrounded));
    if (!grounding) {
        Disable(palm_feature, "the native grounding leaf or its operands could not be verified");
        return;
    }
    const auto character = cdal::address(cdal::ids::CharacterInfo::ReadStaticStatusForActor);
    const auto root = cdal::address(ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36);
    const Sites sites{root, cdal::address(cdal::ids::pa::uiCommonScript::UIGamePlayControlRootStatusGauge::Slot36_GaugeActionCall),
        cdal::address(cdal::ids::UIGamePlayControlRootStatusGauge::UpdateSpiritActionGauge), cdal::address(cdal::ids::StatusComponent::ApplySpiritDelta),
        cdal::address(cdal::ids::StatusComponent::ApplySpiritDelta_CostArguments), cdal::address(ids::StatusComponent::GetStatEntry),
        cdal::address(ids::StatEntry::ApplyDelta), cdal::address(ids::WorldSystem::sInstance), character,
        character + 0xC9, cdal::address(ids::CharacterStaticStatus::Table),
        cdal::address(ids::CharacterStaticStatus::Lookup), cdal::address(ids::ConditionData_CheckActionSkillKey::Evaluate),
        *actor_key, *dead_flag, *character_row, *manager, *controlled, *control_token, *local_control, *grounding};
    if (!game || !StockSites(game, sites)) {
        Disable(palm_feature, "stock grounded palm ownership or instruction contract differs");
        return;
    }

    auto hooks = std::make_unique<std::array<MidHook, 2>>();
    if (UnclaimedHookSpan(sites.gauge_call)) {
        (*hooks)[0] = MidHook::create_at(sites.gauge_call, OnGaugeAction, {"PSM", 0}, &reason);
    }
    if ((*hooks)[0] && UnclaimedHookSpan(sites.arguments)) {
        (*hooks)[1] = MidHook::create_at(sites.arguments, OnCostArguments, {"PSM", 0}, &reason);
    }
    if (!(*hooks)[1] || !OwnsHook(sites.gauge_call, (*hooks)[0]) ||
        !OwnsHook(sites.arguments, (*hooks)[1]) || !StockSites(game, sites) ||
        !GetModuleHandleW(L"CombatEvolved.asi")) {
        hooks.reset();
        Disable(palm_feature, reason.empty() ? "stock hook group could not be activated" : reason);
        return;
    }

    g_sites = sites;
    (void)hooks.release();  // The parent pins this ASI for the game process lifetime.
    g_ready.store(true, std::memory_order_release);
    palm_feature.on();
    Log("palm-compat: grounded skill 15033 action sampling and typed cost hooks ready");
    InstallServerPalmDebit();
}
}  // namespace psm
