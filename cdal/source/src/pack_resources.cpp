#include "features.h"
#include "config.h"
#include "logger.h"
#include "mount_health_trace.h"
#include "native_access.h"
#include "pack_actor.h"
#include "pack_grounded_palm.h"
#include "runtime/native_resource_scaling.h"

#include <cdal/hooks.hpp>
#include <cdal/ids.hpp>

#include <immintrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <limits>
#include <mutex>
#include <span>
#include <string_view>

namespace psm {
namespace {
namespace ids = cdal::ids;

enum Role : unsigned { Health, Stamina, Spirit, Count };

std::uintptr_t g_stat_entries = 0;
std::uintptr_t g_entry_stride = 0;
constexpr std::uintptr_t kDefinitionHolderData = 8;
constexpr std::uintptr_t kDataDefinition = 0x10;
constexpr std::uintptr_t kCurrent = 8;
constexpr std::uintptr_t kBaseMaximum = 0x18;
constexpr std::uintptr_t kBonusMaximum = 0x20;
constexpr std::uintptr_t kMinimum = 0x28;
constexpr std::uintptr_t kLastUpdate = 0x38;

struct BoundEntry {
    std::uintptr_t entry = 0;
    std::uintptr_t container = 0;
    std::uintptr_t entries = 0;
    ControlledActor identity{};
    std::uint64_t spirit_debit_time = 0;
};

struct Binding {
    std::atomic<bool> active{false};
    std::uintptr_t selector_offset = 0;
    std::array<std::atomic<std::uintptr_t>, 2> fast_entry{};
    std::array<BoundEntry, 2> owners{};
    std::atomic<unsigned> samples{0};
};

std::array<Binding, Count> g_roles;
std::mutex g_binding_lock;
std::uintptr_t g_client_definitions = 0;
std::uintptr_t g_server_definitions = 0;

struct SharedHooks {
    cdal::hooks::MidHook entry;
    cdal::hooks::MidHook rate;
    cdal::hooks::MidHook delta;
};

constexpr std::array<const char*, Count> kRoleName{"Health", "Stamina", "Spirit"};

enum class TraceStage : unsigned { Gauge, Commit, BoundedStore, UnpairedGauge, HudFeedback };

struct TraceReturn {
    std::uintptr_t rva = 0;
    const char* image = "unknown";
};

struct TraceEvent {
    TraceStage stage{};
    Role role = Count;
    unsigned actor = 0;
    unsigned realm = 0;
    unsigned path = 0;
    TraceReturn caller{};
    std::int64_t qpc = 0;
    std::int64_t before = 0;
    std::int64_t value = 0;
    std::int64_t limit = 0;
    TraceReturn parent{};
};

struct GaugeTrace {
    std::int64_t units = 0;
    unsigned debit = 0;
    bool seen = false;
};

struct TraceBudget {
    std::array<unsigned, 7> samples{};
    std::array<std::array<GaugeTrace, 4>, 2> gauges{};
    unsigned debit = 0;
    unsigned spirit_feedback_debit = 0;
};

struct StockTrace {
    std::mutex mutex;
    std::array<TraceEvent, 128> pending{};
    std::size_t size = 0;
    std::uintptr_t actor = 0;
    std::uintptr_t user = 0;
    unsigned actor_sequence = 0;
    std::array<TraceBudget, 2> resources{};
};

StockTrace g_stock_trace;
std::atomic<bool> g_trace_ready{false};
std::atomic<bool> g_trace_pending{false};
std::uintptr_t g_delta_commit_return = 0;
bool g_trace_delta_frame = false;
std::uintptr_t g_trace_wrapper_return = 0;
std::atomic<std::uintptr_t> g_spirit_keyed_return{0};
std::atomic<bool> g_spirit_recovery_lockout_ready{false};
std::atomic<unsigned> g_spirit_recovery_lockout_samples{0};

enum class HudDebitSource { None, Stamina, KeyedSpirit, GroundedPalm };

struct ResourceHudDebit {
    ControlledActor owner{};
    std::uintptr_t entry = 0;
    std::int64_t before = 0;
    std::int64_t after = 0;
    std::int64_t maximum = 0;
    std::uint64_t tick = 0;
    bool restored = false;
    bool sampled_low = false;
    HudDebitSource source = HudDebitSource::None;
};

std::mutex g_resource_hud_lock;
std::array<ResourceHudDebit, 2> g_resource_hud;
cdal::hooks::MidHook g_spirit_refresh;
constexpr std::uint64_t kHudHoldMilliseconds = 240;
constexpr std::uint64_t kHudRecoveryMilliseconds = 400;

bool ReadSelector(std::uintptr_t slot, std::uintptr_t offset, std::uint16_t& selector) noexcept {
    std::uintptr_t root = 0;
    std::uintptr_t holder = 0;
    std::uintptr_t data = 0;
    std::uintptr_t definition = 0;
    return ReadField(slot, 0, root) && ReadField(root, 0, holder) &&
           ReadField(holder, kDefinitionHolderData, data) &&
           ReadField(data, kDataDefinition, definition) &&
           ReadField(definition, offset, selector) && selector != UINT16_MAX;
}

bool MatchesSelector(Role role, std::uint16_t selector) noexcept {
    std::uint16_t client = 0;
    std::uint16_t server = 0;
    const auto offset = g_roles[role].selector_offset;
    return (role == Health || selector != 0) &&
           ReadSelector(g_client_definitions, offset, client) &&
           ReadSelector(g_server_definitions, offset, server) &&
           selector == client && selector == server;
}

void ObserveEntry(cdal_context& ctx) {
    const auto entry = ctx.rax;
    const auto owner = ctx.rsi;
    std::uintptr_t entries = 0;
    std::uint16_t selector = UINT16_MAX;
    if (!ReadField(entry, 0, selector) || selector == UINT16_MAX) {
        return;
    }
    for (unsigned i = 0; i < Count; ++i) {
        auto& binding = g_roles[i];
        if (!binding.active.load(std::memory_order_acquire) ||
            !MatchesSelector(static_cast<Role>(i), selector)) {
            continue;
        }
        ControlledActor actor{};
        if (!ReadControlledStatusOwner(owner, actor) ||
            !ReadField(owner, g_stat_entries, entries) || entries < 0x10000 ||
            !g_entry_stride || entry < entries || (entry - entries) % g_entry_stride != 0) {
            return;
        }

        const unsigned realm = (actor.server_container == owner) ? 1u : 0u;
        std::lock_guard guard(g_binding_lock);
        auto& bound = binding.owners[realm];
        if (bound.identity != actor || bound.entry != entry || bound.entries != entries) {
            bound = {entry, owner, entries, actor};
            binding.fast_entry[realm].store(entry, std::memory_order_release);
            binding.samples.store(0, std::memory_order_relaxed);
            Log("%s: bound native entry for controlled character selector=%u realm=%u",
                kRoleName[i], static_cast<unsigned>(selector), realm);
        }
        return;
    }
}

bool OwnsEntry(Role role, std::uintptr_t entry,
               ControlledActor* owner = nullptr, unsigned* owner_realm = nullptr) {
    auto& binding = g_roles[role];
    if (!entry || !binding.active.load(std::memory_order_acquire)) {
        return false;
    }
    unsigned realm = 0;
    if (binding.fast_entry[realm].load(std::memory_order_acquire) != entry) {
        realm = 1;
        if (binding.fast_entry[realm].load(std::memory_order_acquire) != entry) {
            return false;
        }
    }

    std::lock_guard guard(g_binding_lock);
    auto& bound = binding.owners[realm];
    ControlledActor actor{};
    std::uintptr_t entries = 0;
    std::uint16_t selector = UINT16_MAX;
    const auto expected_actor = realm ? bound.identity.server_actor : bound.identity.actor;
    if (entry != bound.entry || !ReadControlledActor(actor) || actor.user != bound.identity.user ||
        !expected_actor || expected_actor != (realm ? actor.server_actor : actor.actor) ||
        bound.container != (realm ? actor.server_container : actor.container) ||
        !ReadField(bound.container, g_stat_entries, entries) || entries != bound.entries ||
        !ReadField(entry, 0, selector) || !MatchesSelector(role, selector)) {
        binding.fast_entry[realm].store(0, std::memory_order_release);
        bound = {};
        return false;
    }
    if (owner) *owner = actor;
    if (owner_realm) *owner_realm = realm;
    return true;
}

void QueueStockTrace(const ControlledActor& actor, TraceEvent event) {
    std::unique_lock guard(g_stock_trace.mutex, std::try_to_lock);
    if (!guard || g_stock_trace.size == g_stock_trace.pending.size()) return;
    if (g_stock_trace.actor != actor.actor || g_stock_trace.user != actor.user) {
        g_stock_trace.actor = actor.actor;
        g_stock_trace.user = actor.user;
        ++g_stock_trace.actor_sequence;
        g_stock_trace.resources = {};
    }
    auto& budget = g_stock_trace.resources[event.role - Stamina];
    const bool gauge = event.stage == TraceStage::Gauge || event.stage == TraceStage::HudFeedback;
    const bool debit = event.value < event.before;
    unsigned bucket = 0;
    switch (event.stage) {
    case TraceStage::Gauge: bucket = 0; break;
    case TraceStage::Commit: bucket = debit ? 1 : 2; break;
    case TraceStage::BoundedStore: bucket = debit ? 3 : 4; break;
    case TraceStage::UnpairedGauge: bucket = 5; break;
    case TraceStage::HudFeedback: bucket = 6; break;
    }
    if (!gauge && event.stage != TraceStage::UnpairedGauge && debit) ++budget.debit;
    constexpr std::array<unsigned, 7> limits{40, 20, 20, 16, 16, 4, 40};
    auto& samples = budget.samples[bucket];
    const auto limit = event.role == Spirit && event.stage == TraceStage::Commit ? 48u : limits[bucket];
    if (samples >= limit) return;
    if (event.stage == TraceStage::HudFeedback && event.role == Spirit && budget.debit) {
        if (budget.spirit_feedback_debit == budget.debit) return;
        budget.spirit_feedback_debit = budget.debit;
    }
    if (gauge) {
        auto& last = budget.gauges[event.realm][event.path];
        const auto units = (event.value / 1000) - event.limit;
        if (last.seen && last.units == units && last.debit == budget.debit) return;
        last = {units, budget.debit, true};
    }
    LARGE_INTEGER tick{};
    QueryPerformanceCounter(&tick);
    event.actor = g_stock_trace.actor_sequence;
    event.qpc = tick.QuadPart;
    g_stock_trace.pending[g_stock_trace.size++] = event;
    ++samples;
    g_trace_pending.store(true, std::memory_order_release);
}

bool ResourceHudEnabled(const ModConfig& config, Role role) noexcept {
    const bool stamina = (role == Stamina) != config.advanced.swap_player_stamina_spirit;
    return (stamina ? config.stamina : config.spirit).enabled;
}

bool ReadResourceMaximum(std::uintptr_t entry, std::int64_t& maximum) {
    std::int64_t base = 0, bonus = 0;
    if (!ReadField(entry, kBaseMaximum, base) || !ReadField(entry, kBonusMaximum, bonus) ||
        base <= 0 || bonus < 0 || base > INT64_MAX - bonus) return false;
    maximum = base + bonus;
    return true;
}

void RememberHudCommit(Role role, const ControlledActor& actor, std::uintptr_t entry,
                       std::int64_t before, std::int64_t after, std::int64_t maximum,
                       HudDebitSource source) {
    if (!actor.server_actor || before > maximum || after > maximum) return;
    const auto now = GetTickCount64();
    std::lock_guard guard(g_resource_hud_lock);
    auto& debit = g_resource_hud[role - Stamina];
    if (after < before) {
        debit = source != HudDebitSource::None
            ? ResourceHudDebit{actor, entry, before, after, maximum, now, false, false, source}
            : ResourceHudDebit{};
        return;
    }
    // Stamina and keyed Spirit presentation rely on a matching fast refill.
    if (debit.source != HudDebitSource::GroundedPalm &&
        (debit.source != HudDebitSource::KeyedSpirit || source == HudDebitSource::KeyedSpirit) &&
        debit.owner == actor &&
        debit.entry == entry && debit.maximum == maximum &&
        now - debit.tick <= 32 && before >= debit.after && before < debit.before && after >= debit.before) {
        debit.restored = true;
    }
}

std::int64_t ResourceHudValue(Role role, const ControlledActor& actor, std::int64_t raw, std::int64_t floor) {
    ResourceHudDebit debit;
    {
        std::lock_guard guard(g_resource_hud_lock);
        auto& current = g_resource_hud[role - Stamina];
        if (current.source == HudDebitSource::KeyedSpirit && current.owner == actor &&
            raw / 1000 < current.before / 1000) {
            current.sampled_low = true;
        }
        debit = current;
    }
    const auto elapsed = GetTickCount64() - debit.tick;
    if (elapsed >= kHudHoldMilliseconds + kHudRecoveryMilliseconds || debit.owner != actor || raw < floor ||
        (debit.source != HudDebitSource::GroundedPalm &&
         (!debit.restored || debit.sampled_low || raw < debit.before)) ||
        g_roles[role].fast_entry[1].load(std::memory_order_acquire) != debit.entry) return raw;
    ControlledActor rebound{};
    unsigned realm = 0;
    std::int64_t maximum = 0;
    if (!OwnsEntry(role, debit.entry, &rebound, &realm) || realm != 1 || rebound != actor ||
        !ReadResourceMaximum(debit.entry, maximum) || maximum != debit.maximum || raw > maximum) return raw;
    const auto low = (std::max)(debit.after, floor);
    if (raw <= low) return raw;
    if (elapsed <= kHudHoldMilliseconds) return low;
    const auto progress = static_cast<std::int64_t>(elapsed - kHudHoldMilliseconds);
    const auto span = raw - low;
    constexpr auto duration = static_cast<std::int64_t>(kHudRecoveryMilliseconds);
    return low + (span / duration) * progress + ((span % duration) * progress) / duration;
}

void SampleStockGauge(cdal_context& ctx, unsigned path) {
    if (!g_trace_ready.load(std::memory_order_acquire)) return;
    const auto config = GetConfig();
    if (!config.general.enabled) return;
    uint16_t selector = static_cast<uint16_t>(ctx.rbx);
    if (path >= 2 && !ReadField(ctx.r14, 0x258, selector)) return;
    const bool stamina = MatchesSelector(Stamina, selector);
    const bool spirit = MatchesSelector(Spirit, selector);
    if (stamina == spirit) return;
    const auto value = std::bit_cast<std::int64_t>(ctx.rcx);
    const auto floor_units = path == 0 ? std::bit_cast<std::int64_t>(ctx.rdi) : 0;
    if (value < 0 || floor_units < 0 || floor_units > INT64_MAX / 1000) return;
    ControlledActor current{};
    if (!ReadControlledActor(current) || !ctx.rbp) return;
    const bool server = ctx.rbp == current.server_actor;
    const bool owned = server || ctx.rbp == current.actor;
    const auto role = stamina ? Stamina : Spirit;
    if (spirit && !server && owned) ObservePackedGroundedPalmAction(ctx.rbp);
    const auto displayed = owned && ResourceHudEnabled(config, role) ?
        ResourceHudValue(role, current, value, floor_units * 1000) : value;
    if (config.general.log_enabled) {
        const auto stage = !owned ? TraceStage::UnpairedGauge :
            displayed == value ? TraceStage::Gauge : TraceStage::HudFeedback;
        QueueStockTrace(current, {stage, role, 0, server ? 1u : 0u,
            path, {}, 0, value, displayed, floor_units});
    }
    if (displayed != value) ctx.rcx = std::bit_cast<std::uintptr_t>(displayed);
}

TraceReturn ReadTraceReturn(std::uintptr_t pc) noexcept {
    const auto game = GetModuleHandleW(nullptr);
    if (ExecutableImageAddress(game, pc))
        return {pc - reinterpret_cast<std::uintptr_t>(game), "game"};
    const auto combat = GetModuleHandleW(L"CombatEvolved.asi");
    if (ExecutableImageAddress(combat, pc))
        return {pc - reinterpret_cast<std::uintptr_t>(combat), "CombatEvolved"};
    return {};
}

bool SpiritRecoveryLockoutRequested(const ModConfig& config) noexcept {
    return config.general.enabled && config.spirit.enabled && config.spirit.recovery_lockout_ms &&
        g_spirit_recovery_lockout_ready.load(std::memory_order_acquire);
}

void RememberSpiritRecoveryLockout(const ControlledActor& owner, std::uintptr_t entry,
                                  std::uint64_t commit_time) {
    std::uint64_t stored_time = 0;
    if (!commit_time || !ReadField(entry, kLastUpdate, stored_time) || stored_time != commit_time) return;
    std::lock_guard guard(g_binding_lock);
    auto& bound = g_roles[Spirit].owners[1];
    if (bound.entry == entry && bound.identity == owner && commit_time >= bound.spirit_debit_time) {
        bound.spirit_debit_time = commit_time;
    }
}

void DelaySpiritRecovery(cdal_context& ctx) {
    if (std::bit_cast<std::int64_t>(ctx.r11) <= 0 ||
        g_roles[Spirit].fast_entry[1].load(std::memory_order_acquire) != ctx.rbx) return;
    const auto config = GetConfig();
    ControlledActor owner{};
    unsigned realm = 0;
    if (!SpiritRecoveryLockoutRequested(config) || !OwnsEntry(Spirit, ctx.rbx, &owner, &realm) || realm != 1) return;

    std::uint64_t debit_time = 0;
    {
        std::lock_guard guard(g_binding_lock);
        const auto& bound = g_roles[Spirit].owners[1];
        if (bound.entry != ctx.rbx || bound.identity != owner) return;
        debit_time = bound.spirit_debit_time;
    }
    const std::uint64_t lockout_ms = config.spirit.recovery_lockout_ms;
    if (!debit_time || ctx.rax < debit_time || ctx.rsi <= ctx.rax ||
        debit_time > UINT64_MAX - lockout_ms) return;

    const bool native_uses_floor = ctx.r8 > ctx.rax && ctx.r8 < ctx.rsi;
    const auto native_start = native_uses_floor ? ctx.r8 : ctx.rax;
    const auto delayed_start = (std::min)(ctx.rsi, debit_time + lockout_ms);
    if (delayed_start <= native_start) return;
    // Advancing RAX past the native deadline would also bypass its floor
    // assignment. Preserve that assignment before shortening elapsed time.
    if (native_uses_floor) ctx.r9 = ctx.r10;
    ctx.rax = delayed_start;
    if (config.general.log_enabled &&
        g_spirit_recovery_lockout_samples.fetch_add(1, std::memory_order_relaxed) < 12) {
        Log("Spirit: delayed passive recovery after confirmed spend lockout_ms=%llu excluded_ms=%llu",
            static_cast<unsigned long long>(lockout_ms),
            static_cast<unsigned long long>(delayed_start - native_start));
    }
}

void TraceStockWrite(std::uintptr_t entry, TraceStage stage, std::int64_t before,
                     std::int64_t value, TraceReturn caller, const ModConfig& config,
                     std::uintptr_t commit_stack = 0, std::uint64_t commit_time = 0) {
    if (before == value || before < 0 || value < 0) return;
    ControlledActor current{};
    unsigned realm = 0;
    const auto role = OwnsEntry(Stamina, entry, &current, &realm) ? Stamina :
        OwnsEntry(Spirit, entry, &current, &realm) ? Spirit : Count;
    if (role == Count) return;
    std::int64_t maximum = 0;
    if (!ReadResourceMaximum(entry, maximum)) return;
    std::uintptr_t pc = 0, parent = 0;
    if (role == Spirit && commit_stack && g_trace_delta_frame &&
        ReadField(commit_stack, 0x38, pc) && pc && pc == g_trace_wrapper_return) {
        ReadField(commit_stack, 0x68, parent);
    }
    if (stage == TraceStage::Commit && realm == 1) {
        const bool grounded = role == Spirit && value < before && ObserveGroundedPalmSpiritDebit(current, entry);
        const bool keyed_spirit = parent && parent == g_spirit_keyed_return.load(std::memory_order_acquire);
        if (role == Spirit && value < before && (keyed_spirit || grounded) &&
            SpiritRecoveryLockoutRequested(config)) {
            RememberSpiritRecoveryLockout(current, entry, commit_time);
        }
        if (ResourceHudEnabled(config, role)) {
            const auto source = role == Stamina ? HudDebitSource::Stamina :
                grounded ? HudDebitSource::GroundedPalm :
                keyed_spirit ? HudDebitSource::KeyedSpirit : HudDebitSource::None;
            RememberHudCommit(role, current, entry, before, value, maximum, source);
        }
    }
    if (config.general.log_enabled) {
        TraceEvent event{stage, role, 0, realm, 0, caller, 0, before, value, maximum};
        if (pc) event.caller = ReadTraceReturn(pc);
        if (parent) event.parent = ReadTraceReturn(parent);
        QueueStockTrace(current, event);
    }
}

bool ReadBounds(std::uintptr_t entry, std::int64_t& current, std::int64_t& maximum) {
    std::int64_t base = 0;
    std::int64_t bonus = 0;
    std::int64_t minimum = 0;
    if (!ReadField(entry, kCurrent, current) || !ReadField(entry, kBaseMaximum, base) ||
        !ReadField(entry, kBonusMaximum, bonus) || !ReadField(entry, kMinimum, minimum) ||
        bonus < 0 || base < 0 || base > INT64_MAX - bonus || minimum < 0) {
        return false;
    }
    maximum = base + bonus;
    return current > minimum && current < maximum;
}

void ScaleResource(std::uintptr_t entry, std::uintptr_t& value, bool rate, std::uint64_t max_elapsed = 0) {
    const auto delta = std::bit_cast<std::int64_t>(value);
    if (!delta) {
        return;
    }
    const bool health_recovery = delta > 0 && OwnsEntry(Health, entry);
    const Role role = health_recovery ? Health :
        OwnsEntry(Stamina, entry) ? Stamina : OwnsEntry(Spirit, entry) ? Spirit : Count;
    if (role == Count) {
        return;
    }
    const auto config = GetConfig();
    const bool use_stamina = (role == Stamina) != config.advanced.swap_player_stamina_spirit;
    const auto& stat = health_recovery ? config.health : (use_stamina ? config.stamina : config.spirit);
    if (!config.general.enabled || !stat.enabled) {
        return;
    }
    constexpr auto safe_operand = (std::numeric_limits<std::int64_t>::max)() / 2;
    auto scaled = native_resource::ScaleSigned(delta, stat.consumption_multiplier, stat.heal_multiplier);
    if (scaled == delta || scaled > safe_operand) {
        return;
    }
    if (health_recovery) {
        std::int64_t current = 0;
        std::int64_t maximum = 0;
        if (!ReadBounds(entry, current, maximum) || maximum > safe_operand) {
            return;
        }
        if (rate) {
            // GetValueAt multiplies the signed rate by elapsed ticks before adding a signed 16-bit remainder.
            constexpr auto accumulator_limit = static_cast<std::uint64_t>(INT64_MAX) - 32767;
            if (!max_elapsed || static_cast<std::uint64_t>(scaled) > accumulator_limit / max_elapsed) {
                return;
            }
        } else {
            // ApplyDelta adds this gain to the time-evaluated value and then clamps natively.
            scaled = (std::min)(scaled, maximum);
        }
    }
    if (scaled == delta) {
        return;
    }
    value = std::bit_cast<std::uintptr_t>(scaled);
    if (g_roles[role].samples.fetch_add(1, std::memory_order_relaxed) < 24) {
        Log("%s: scaled native %s original=%lld adjusted=%lld", kRoleName[role],
            rate ? "rate" : "delta", static_cast<long long>(delta), static_cast<long long>(scaled));
    }
}

template <typename Callback>
void RunCallback(cdal_context& ctx, Callback callback) noexcept {
    const auto error = GetLastError();
    const auto fp = _mm_getcsr();
    try {
        callback(ctx);
    } catch (...) {
        // No C++ exceptions may cross a native chain.
    }
    _mm_setcsr(fp);
    SetLastError(error);
}

void OnEntry(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](cdal_context& c) {
        ObserveAtagNativeEntry(c.rsi, c.rax);
        std::uint16_t selector = UINT16_MAX;
        if (PackedStaminaPathAvailable() && ReadField(c.rax, 0, selector) &&
            (MatchesSelector(Health, selector) || MatchesSelector(Stamina, selector))) {
            ObserveOwnedMountEntry(c.rsi, c.rax);
        }
        ObserveEntry(c);
    });
}
void OnRate(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](cdal_context& c) {
        // The game's delay check can move the starting tick forward after this hook.
        const auto max_elapsed = c.rsi > c.rax ? c.rsi - c.rax : 0;
        ObserveAtagNativeRate(c.rbx, std::bit_cast<std::int64_t>(c.r11), max_elapsed);
        DelaySpiritRecovery(c);
        if (!PreserveOwnedMountStamina(c.rbx, c.r11, true, max_elapsed)) ScaleResource(c.rbx, c.r11, true, max_elapsed);
    });
}
void OnDelta(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](cdal_context& c) {
        const auto request = std::bit_cast<std::int64_t>(c.rbx);
        if (!PreserveOwnedMountStamina(c.rsi, c.rbx)) ScaleResource(c.rsi, c.rbx, false);
        ObserveOwnedMountDeltaInput(c, request);
    });
}

template <unsigned Path>
void OnStockGauge(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](cdal_context& c) { SampleStockGauge(c, Path); });
}

void OnStockCommit(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](const cdal_context& c) {
        if (!g_trace_ready.load(std::memory_order_acquire) || c.rbx > 1) return;
        std::int64_t before = 0, after = 0;
        if (!ReadField(c.rsp, 0x58, before) || !ReadField(c.rsi, kCurrent, after)) return;
        ObserveOwnedMountDeltaResult(c, &before);
        if ((after < before) != (c.rbx == 1)) return;
        ObserveMountDeltaCommit(c, before, after);
        const auto config = GetConfig();
        if (!config.general.enabled || (!config.general.log_enabled && !ResourceHudEnabled(config, Stamina) &&
                                       !ResourceHudEnabled(config, Spirit) && !GroundedPalmAvailable() &&
                                       !SpiritRecoveryLockoutRequested(config))) return;
        TraceStockWrite(c.rsi, TraceStage::Commit, before, after, {}, config, c.rsp, c.rbp);
    });
}

void OnStockBoundedStore(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](const cdal_context& c) {
        if (!g_trace_ready.load(std::memory_order_acquire)) return;
        const auto config = GetConfig();
        if (!config.general.enabled || !config.general.log_enabled) return;
        std::uintptr_t caller = 0;
        std::int64_t before = 0;
        // SetCurrentBody's five pushes and 64-byte frame remain live at this site.
        if (!ReadField(c.rsp, 0x68, caller) || caller == g_delta_commit_return ||
            !ReadField(c.rdi, kCurrent, before)) return;
        ObserveOwnedMountStoreInput(c);
        const auto game = GetModuleHandleW(nullptr);
        const auto location = ExecutableImageAddress(game, caller) ?
            TraceReturn{caller - reinterpret_cast<std::uintptr_t>(game), "game"} : TraceReturn{};
        TraceStockWrite(c.rdi, TraceStage::BoundedStore, before, std::bit_cast<std::int64_t>(c.rbx), location, config);
    });
}

void OnMountDeltaEarlyReturn(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](const cdal_context& c) { ObserveOwnedMountDeltaResult(c, nullptr); });
}

void OnMountStoreResult(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](const cdal_context& c) { ObserveOwnedMountStoreResult(c); });
}

void InstallMountResourceReturns(HMODULE game, std::uintptr_t delta, std::uintptr_t setter, std::uintptr_t store) {
    cdal::Feature mount_resource_settlement_feature{"PSM", "Mount resource settlement returns"};
    std::string reason;
    if (!mount_resource_settlement_feature.require({ids::StatEntry::ApplyDelta, ids::StatEntry::SetCurrentBody,
            ids::StatEntry::SetCurrentBody_BeforeBoundedStore, ids::StatEntry::ApplyDelta_UnchangedEpilogue,
            ids::StatEntry::SetCurrentBody_ResultEpilogue}, &reason)) {
        Disable(mount_resource_settlement_feature, reason);
        return;
    }
    // ApplyDelta can leave without calling the setter. The standalone setter
    // observer runs after its verified value store, before its frame is removed.
    constexpr std::array<std::uint8_t, 5> equal_value_branch{0x48,0x39,0xf8,0x0f,0x84};
    std::array<std::uint8_t, equal_value_branch.size()> observed_branch{};
    std::int32_t displacement = 0;
    const auto compare = delta + 0x55;
    if (!InsideNativeFunction(game, delta, compare + 8) || !StockCodeMatches(compare) ||
        !ReadField(compare, 0, observed_branch) || observed_branch != equal_value_branch ||
        !ReadField(compare, equal_value_branch.size(), displacement) || displacement <= 0 || displacement > 0x200) {
        Disable(mount_resource_settlement_feature, "native early settlement branch did not verify");
        return;
    }
    const auto early_return = cdal::address(ids::StatEntry::ApplyDelta_UnchangedEpilogue);
    const auto after_store = cdal::address(ids::StatEntry::SetCurrentBody_ResultEpilogue);
    constexpr std::array<std::uint8_t, 12> early_code{
        0x48,0x8b,0x5c,0x24,0x40,0x30,0xc0,0x48,0x83,0xc4,0x20,0x5f};
    constexpr std::array<std::uint8_t, 11> after_code{
        0x48,0x83,0xc4,0x40,0x41,0x5e,0x5f,0x5e,0x5d,0x5b,0xc3};
    std::array<std::uint8_t, early_code.size()> observed_early{};
    std::array<std::uint8_t, after_code.size()> observed_after{};
    if (early_return != compare + 9 + static_cast<std::uintptr_t>(displacement) ||
        after_store != store + 16 ||
        !InsideNativeFunction(game, delta, early_return + early_code.size() - 1) ||
        !InsideNativeFunction(game, setter, after_store + after_code.size() - 1) ||
        !InsideNativeFunction(game, delta, early_return) || !InsideNativeFunction(game, setter, after_store) ||
        !StockCodeMatches(early_return) || !StockCodeMatches(after_store) ||
        !ReadField(early_return, 0, observed_early) || observed_early != early_code ||
        !ReadField(after_store, 0, observed_after) || observed_after != after_code) {
        Disable(mount_resource_settlement_feature, "native resource return spans did not verify");
        return;
    }
    using Hook = cdal::hooks::MidHook;
    auto hooks = std::make_unique<std::array<Hook, 2>>();
    (*hooks)[0] = Hook::create_at(early_return, OnMountDeltaEarlyReturn, {"PSM", 0}, &reason);
    if (!(*hooks)[0] || !StockCodeMatches(after_store)) {
        Disable(mount_resource_settlement_feature, reason.empty() ? "bounded setter return changed" : reason);
        return;
    }
    (*hooks)[1] = Hook::create_at(after_store, OnMountStoreResult, {"PSM", 0}, &reason);
    if (!(*hooks)[1]) {
        Disable(mount_resource_settlement_feature, reason);
        return;
    }
    (void)hooks.release();
    mount_resource_settlement_feature.on();
}

void OnSpiritGaugeRefresh(cdal_context& ctx) noexcept {
    RunCallback(ctx, [](cdal_context& c) {
        constexpr std::uintptr_t carry = 1, parity = 1 << 2;
        if ((c.rflags & (carry | parity)) != carry) return;
        ResourceHudDebit debit;
        {
            std::lock_guard guard(g_resource_hud_lock);
            debit = g_resource_hud[Spirit - Stamina];
        }
        constexpr std::uint64_t tail_ms = 120;
        const bool ready = debit.source == HudDebitSource::GroundedPalm ||
            (debit.source == HudDebitSource::KeyedSpirit && debit.restored && !debit.sampled_low);
        if (!ready || !debit.entry || GetTickCount64() - debit.tick >
            kHudHoldMilliseconds + kHudRecoveryMilliseconds + tail_ms) return;
        const auto config = GetConfig();
        if (!config.general.enabled || !ResourceHudEnabled(config, Spirit)) return;
        ControlledActor actor{};
        unsigned realm = 0;
        if (OwnsEntry(Spirit, debit.entry, &actor, &realm) && realm == 1 && actor == debit.owner &&
            (c.rbx == actor.actor || c.rbx == actor.server_actor)) {
            c.rflags &= ~carry;
        }
    });
}

bool StockCallTargets(HMODULE game, std::uintptr_t owner, std::uintptr_t call, std::uintptr_t target) {
    uint8_t opcode = 0;
    int32_t displacement = 0;
    return target && InsideNativeFunction(game, owner, call) && StockCodeMatches(call) &&
        ReadField(call, 0, opcode) && opcode == 0xe8 && ReadField(call, 1, displacement) &&
        static_cast<std::uintptr_t>(static_cast<std::int64_t>(call) + 5 + displacement) == target;
}

void InstallKeyedSpiritFeedback() {
    cdal::Feature keyed_spirit_feature{"PSM", "Native Spirit debit gauge feedback"};
    std::string reason;
    if (!keyed_spirit_feature.require({ids::StatusComponent::ApplyKeyedDelta,
            ids::StatusComponent::ApplyKeyedDelta_ApplySpiritCall}, &reason)) {
        Disable(keyed_spirit_feature, reason);
        return;
    }
    const auto game = GetModuleHandleW(nullptr);
    const auto keyed = cdal::address(ids::StatusComponent::ApplyKeyedDelta);
    const auto call = cdal::address(ids::StatusComponent::ApplyKeyedDelta_ApplySpiritCall);
    const auto wrapper = g_trace_wrapper_return >= 0x36 ? g_trace_wrapper_return - 0x36 : 0;
    std::uint8_t opcode = 0;
    std::int32_t offset = 0;
    if (!wrapper || !InsideNativeFunction(game, keyed, call) ||
        !InsideNativeFunction(game, keyed, call + 5) || !StockCodeMatches(call) ||
        !ReadField(call, 0, opcode) || opcode != 0xe8 || !ReadField(call, 1, offset)) {
        Disable(keyed_spirit_feature, "the native keyed Spirit dispatch did not verify");
        return;
    }
    const auto thunk = call + 5 + offset;
    if (!StockCodeMatches(thunk) || !ReadField(thunk, 0, opcode) || opcode != 0xe9 ||
        !ReadField(thunk, 1, offset) || thunk + 5 + offset != wrapper) {
        Disable(keyed_spirit_feature, "the native keyed Spirit tail did not verify");
        return;
    }
    g_spirit_keyed_return.store(call + 5, std::memory_order_release);
    Log("Spirit: verified keyed debit and refill gauge feedback ready");
}

void InstallSpiritRecoveryLockout() {
    cdal::Feature spirit_lockout_feature{"PSM", "Spirit passive recovery lockout"};
    std::string reason;
    if (!spirit_lockout_feature.require({ids::StatEntry::GetValueAt, ids::StatEntry::EvaluatedRateCoefficient_Hook,
            ids::StatEntry::ApplyDelta, ids::StatEntry::SetCurrentBody, cdal::ids::StatEntry::SetCurrentBody_BeforeBoundedStore}, &reason)) {
        Disable(spirit_lockout_feature, reason);
        return;
    }
    if (!g_trace_ready.load(std::memory_order_acquire) ||
        !g_spirit_keyed_return.load(std::memory_order_acquire)) {
        Disable(spirit_lockout_feature, "verified Spirit spend commit unavailable");
        return;
    }
    const auto game = GetModuleHandleW(nullptr);
    const auto evaluate = cdal::address(ids::StatEntry::GetValueAt);
    const auto rate = cdal::address(ids::StatEntry::EvaluatedRateCoefficient_Hook);
    const auto delta = cdal::address(ids::StatEntry::ApplyDelta);
    const auto setter = cdal::address(ids::StatEntry::SetCurrentBody);
    const auto store = cdal::address(cdal::ids::StatEntry::SetCurrentBody_BeforeBoundedStore);
    constexpr auto rate_window = std::to_array<std::uint8_t>({
        0x4d, 0x85, 0xc0, 0x74, 0x1c, 0x48, 0x8d, 0x4b, 0x28, 0x4c, 0x3b, 0xc6, 0x73, 0x13,
        0x48, 0x8d, 0x4b, 0x28, 0x49, 0x3b, 0xc0, 0x73, 0x0a, 0x49, 0x8b, 0xc0, 0x48, 0x8d,
        0x4b, 0x28, 0x4d, 0x8b, 0xca, 0x48, 0x2b, 0xf0});
    constexpr std::array<std::uint8_t, 6> delta_clock{0x48, 0x89, 0xd5, 0x48, 0x89, 0xce};
    constexpr std::array<std::uint8_t, 13> stored_clock{
        0x48, 0x8b, 0x44, 0x24, 0x78, 0x48, 0xff, 0x47, 0x48, 0x48, 0x89, 0x47, 0x38};
    const auto matches = [](std::uintptr_t address, const auto& expected) {
        auto code = expected;
        return cdal_read_original(address, code.data(), code.size(), nullptr) == CDAL_OK && code == expected;
    };
    if (!InsideNativeFunction(game, evaluate, rate + rate_window.size() - 1) ||
        !InsideNativeFunction(game, delta, delta + 0x16) ||
        !InsideNativeFunction(game, setter, store - stored_clock.size()) ||
        !StockCodeMatches(rate + 0x14) || !matches(rate, rate_window) ||
        !StockCodeMatches(delta + 0x16) || !matches(delta + 0x16, delta_clock) ||
        !StockCodeMatches(store - stored_clock.size()) || !matches(store - stored_clock.size(), stored_clock)) {
        Disable(spirit_lockout_feature, "native Spirit recovery interval or committed clock did not verify");
        return;
    }
    g_spirit_recovery_lockout_ready.store(true, std::memory_order_release);
    spirit_lockout_feature.on();
    Log("Spirit: passive recovery lockout ready when RecoveryLockoutMs is set");
}

void InstallStockResourceTrace() {

    cdal::Feature resource_trace_feature{"PSM", "Stamina combat HUD feedback and resource trace"};
    std::string reason;
    if (!resource_trace_feature.require({ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues,
            ids::StatusComponent::GetValueByKey, ids::StatEntry::ApplyDelta, ids::StatEntry::SetCurrentBody,
            cdal::ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues_GaugeWithFloor, cdal::ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues_GaugeWithoutFloor, cdal::ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues_GaugeExplicit, cdal::ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues_GaugeExplicitAlternate,
            cdal::ids::StatEntry::SetCurrentBody_BeforeBoundedStore, ids::StatEntry::ApplyDelta_AfterSetCurrent,
            cdal::ids::StatusComponent::ApplySpiritDelta}, &reason)) {
        Disable(resource_trace_feature, reason);
        return;
    }
    if (!g_roles[Stamina].active.load(std::memory_order_acquire) ||
        !g_roles[Spirit].active.load(std::memory_order_acquire)) {
        Disable(resource_trace_feature, "typed player resources are unavailable");
        return;
    }
    constexpr std::array gauge_ids{cdal::ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues_GaugeWithFloor, cdal::ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues_GaugeWithoutFloor,
        cdal::ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues_GaugeExplicit, cdal::ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues_GaugeExplicitAlternate};
    const auto game = GetModuleHandleW(nullptr);
    const auto gauge = cdal::address(ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues);
    const auto query = cdal::address(ids::StatusComponent::GetValueByKey);
    const auto delta = cdal::address(ids::StatEntry::ApplyDelta);
    const auto writer = cdal::address(ids::StatEntry::SetCurrentBody);
    using GaugeInstruction = std::array<std::uint8_t, 10>;
    constexpr std::array<GaugeInstruction, 4> gauge_instructions{{
        {0x48,0xb8,0xcf,0xf7,0x53,0xe3,0xa5,0x9b,0xc4,0x20},
        {0x48,0xbf,0xcf,0xf7,0x53,0xe3,0xa5,0x9b,0xc4,0x20},
        {0x49,0xbf,0xcf,0xf7,0x53,0xe3,0xa5,0x9b,0xc4,0x20},
        {0x49,0xbf,0xcf,0xf7,0x53,0xe3,0xa5,0x9b,0xc4,0x20},
    }};
    for (std::size_t i = 0; i < gauge_ids.size(); ++i) {
        const auto sample = cdal::address(gauge_ids[i]);
        GaugeInstruction observed{};
        if (!InsideNativeFunction(game, gauge, sample) || !StockCodeMatches(sample) ||
            !ReadField(sample, 0, observed) || observed != gauge_instructions[i] ||
            !StockCallTargets(game, gauge, sample - 8, query)) {
            Disable(resource_trace_feature, "gauge sample or its value query did not verify");
            return;
        }
    }
    const auto commit = cdal::address(ids::StatEntry::ApplyDelta_AfterSetCurrent);
    const auto store = cdal::address(cdal::ids::StatEntry::SetCurrentBody_BeforeBoundedStore);
    // Verify the native tail's frame for the saved return and the value store after the observer.
    constexpr std::array<uint8_t, 10> writer_frame{0x53, 0x55, 0x56, 0x57, 0x41, 0x56, 0x48, 0x83, 0xec, 0x40};
    constexpr std::array<uint8_t, 4> value_store{0x48, 0x89, 0x5f, 0x08};
    std::array<uint8_t, writer_frame.size()> frame{};
    std::array<uint8_t, value_store.size()> value{};
    constexpr std::array<std::uint8_t, 6> commit_prefix{0x0f,0xb7,0x16,0x48,0x8b,0x0d};
    std::array<std::uint8_t, commit_prefix.size()> observed_commit{};
    if (!InsideNativeFunction(game, delta, commit) || !StockCodeMatches(commit) ||
        !ReadField(commit, 0, observed_commit) || observed_commit != commit_prefix ||
        !StockCallTargets(game, delta, commit - 5, writer) ||
        !InsideNativeFunction(game, writer, store) || !StockCodeMatches(store) ||
        !StockCodeMatches(writer + 11) || !ReadField(writer, 11, frame) || frame != writer_frame ||
        !ReadField(store, 12, value) || value != value_store) {
        Disable(resource_trace_feature, "post-delta or bounded-write path did not verify");
        return;
    }
    constexpr std::array callbacks{OnStockGauge<0>, OnStockGauge<1>, OnStockGauge<2>, OnStockGauge<3>,
        OnStockCommit, OnStockBoundedStore};
    const std::array addresses{cdal::address(gauge_ids[0]), cdal::address(gauge_ids[1]),
        cdal::address(gauge_ids[2]), cdal::address(gauge_ids[3]), commit, store};
    auto hooks = std::make_unique<std::array<cdal::hooks::MidHook, addresses.size()>>();
    for (std::size_t i = 0; i < addresses.size(); ++i) {
        if (!StockCodeMatches(addresses[i])) {
            Disable(resource_trace_feature, "trace site changed before installation");
            return;
        }
        (*hooks)[i] = cdal::hooks::MidHook::create_at(addresses[i], callbacks[i], {"PSM", 0}, &reason);
        if (!(*hooks)[i]) {
            Disable(resource_trace_feature, reason);
            return;
        }
    }
    // The delta frame saves its caller at RSP+0x38. The typed wrapper's
    // additional 0x30 bytes are only followed after verifying both frames.
    constexpr std::array<uint8_t, 12> delta_frame{0x48, 0x89, 0x5c, 0x24, 0x08, 0x55, 0x56, 0x57,
                                                 0x48, 0x83, 0xec, 0x20};
    constexpr std::array<uint8_t, 5> wrapper_frame{0x57, 0x48, 0x83, 0xec, 0x20};
    std::array<uint8_t, delta_frame.size()> actual_delta{};
    std::array<uint8_t, wrapper_frame.size()> actual_wrapper{};
    const auto wrapper = cdal::address(cdal::ids::StatusComponent::ApplySpiritDelta);
    g_trace_delta_frame = StockCodeMatches(delta) && ReadField(delta, 0, actual_delta) && actual_delta == delta_frame;
    g_trace_wrapper_return = g_trace_delta_frame && wrapper &&
        StockCodeMatches(wrapper) && StockCodeMatches(wrapper + 0xF) &&
        ReadField(wrapper, 0xF, actual_wrapper) && actual_wrapper == wrapper_frame &&
        StockCallTargets(game, wrapper, wrapper + 0x31, delta) ? wrapper + 0x36 : 0;
    g_delta_commit_return = commit;
    g_trace_ready.store(true, std::memory_order_release);
    (void)hooks.release();
    InstallMountResourceReturns(game, delta, writer, store);
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    Log("resource trace: stock Stamina and Spirit samples and native commits enabled; qpc-frequency=%lld",
        static_cast<long long>(frequency.QuadPart));
    Log("Stamina: combat HUD feedback ready on the native typed gauge");
}

// Both cache paths address the same u16 in R15. The alternate path loads
// the ordinal conditionally, so its success store is nine bytes later.
constexpr std::size_t kSelectorLabelLoad = 0x1B;
constexpr std::size_t kSelectorSuccessPath = 0x27;
constexpr std::size_t kCompactSelectorBlock = 0x3B;
constexpr std::size_t kExpandedSelectorBlock = 0x44;

bool MatchesSelectorCacheBlock(std::span<const std::uint8_t> code, std::string_view label,
                               Role role, std::uintptr_t displacement) noexcept {
    if (code.size() != kCompactSelectorBlock && code.size() != kExpandedSelectorBlock) return false;
    const auto named = role == Stamina ? " Stamina " : role == Spirit ? " gv_StatusKey_StatMP " : "";
    if (!*named || !label.starts_with("[StatusInfo] ") || label.find(named) == label.npos ||
        !displacement || displacement > UINT16_MAX) return false;

    const auto matches = [code](std::size_t offset, const auto& bytes) {
        return std::equal(bytes.begin(), bytes.end(), code.begin() + offset);
    };
    constexpr std::array<std::uint8_t, 4> failure_store{0x66, 0x45, 0x89, 0xAF};
    constexpr std::array<std::uint8_t, 3> label_load{0x48, 0x8D, 0x05};
    constexpr std::array<std::uint8_t, 4> success_store{0x66, 0x41, 0x89, 0x87};
    constexpr std::array<std::uint8_t, 12> compact_path{
        0x49,0x8D,0x41,0x08,0x48,0x85,0xC0,0x74,0xD0,0x0F,0xB7,0x00};
    constexpr std::array<std::uint8_t, 21> expanded_path{
        0x49,0x8D,0x49,0x08,0x48,0x85,0xC9,0x74,0xD0,0x66,0x44,0x3B,0x29,
        0x41,0x0F,0xB7,0xC5,0x66,0x0F,0x45,0x01};
    const bool valid_load = code.size() == kCompactSelectorBlock
        ? matches(kSelectorSuccessPath, compact_path)
        : matches(kSelectorSuccessPath, expanded_path);
    std::uint32_t failed = 0, cached = 0;
    std::memcpy(&failed, code.data() + failure_store.size(), sizeof failed);
    std::memcpy(&cached, code.data() + code.size() - sizeof cached, sizeof cached);
    return valid_load && failed == displacement && cached == displacement &&
        matches(0, failure_store) && matches(kSelectorLabelLoad, label_load) &&
        code[kSelectorLabelLoad + 7] == 0xE9 &&
        matches(code.size() - sizeof cached - success_store.size(), success_store);
}

bool CheckSelectorCacheBlock(HMODULE game, std::uintptr_t owner, std::uintptr_t block,
                             std::span<std::uint8_t> code, Role role, std::uintptr_t displacement) noexcept {
    if (!InsideNativeFunction(game, owner, block) ||
        !InsideNativeFunction(game, owner, block + code.size() - 1) ||
        !StockCodeSpanMatches(block, code.size()) ||
        cdal_read_original(block, code.data(), code.size(), nullptr) != CDAL_OK ||
        code[kSelectorLabelLoad] != 0x48 || code[kSelectorLabelLoad + 1] != 0x8D ||
        code[kSelectorLabelLoad + 2] != 0x05) return false;

    std::int32_t relative = 0;
    std::memcpy(&relative, code.data() + kSelectorLabelLoad + 3, sizeof relative);
    const auto label_address = block + kSelectorLabelLoad + 7 + static_cast<std::intptr_t>(relative);
    std::array<char, 128> label{};
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void*>(label_address), &region, sizeof region) ||
        region.AllocationBase != game || region.Type != MEM_IMAGE || region.State != MEM_COMMIT ||
        region.Protect != PAGE_READONLY ||
        label.size() > region.RegionSize - (label_address - reinterpret_cast<std::uintptr_t>(region.BaseAddress)) ||
        !ReadField(label_address, 0, label)) return false;
    const std::string_view text(label.data(), label.size());
    const auto null = text.find('\0');
    return null != text.npos && StockDataMatches(label_address, label.data(), null + 1) &&
        MatchesSelectorCacheBlock(code, text.substr(0, null), role, displacement);
}

bool ResolveNamedSelector(std::uint32_t id, std::uint32_t cache_id, Role role, std::string& reason) {
    const auto displacement = cdal::value(id);
    const auto game = GetModuleHandleW(nullptr);
    const auto owner = cdal::address(ids::StatusInfoManager::ValidateAndCacheRows);
    std::array<std::uint8_t, kCompactSelectorBlock> compact{};
    std::array<std::uint8_t, kExpandedSelectorBlock> expanded{};
    const auto block = cdal::address(cache_id);
    if (!displacement || !owner || !block ||
        !(CheckSelectorCacheBlock(game, owner, block, compact, role, *displacement) ||
          CheckSelectorCacheBlock(game, owner, block, expanded, role, *displacement))) {
        reason = "public selector does not match the stock named stat cache";
        return false;
    }
    g_roles[role].selector_offset = *displacement;
    return true;
}

bool InstallRateGroup(SharedHooks& hooks, std::string& reason) {
    const auto game = GetModuleHandleW(nullptr);
    if (!StockCodeMatches(cdal::address(ids::StatEntry::EvaluatedRateCoefficient_Hook)) ||
        !StockCodeMatches(cdal::address(ids::StatEntry::ImmediateDelta_Hook)) ||
        !InsideNativeFunction(game, cdal::address(ids::StatEntry::GetValueAt),
            cdal::address(ids::StatEntry::EvaluatedRateCoefficient_Hook)) ||
        !InsideNativeFunction(game, cdal::address(ids::StatEntry::ApplyDelta),
            cdal::address(ids::StatEntry::ImmediateDelta_Hook))) {
        reason = "rate or immediate delta site has a different native owner";
        return false;
    }
    hooks.rate = cdal::hooks::MidHook::create(ids::StatEntry::EvaluatedRateCoefficient_Hook, OnRate, {"PSM", 0}, &reason);
    if (!hooks.rate) {
        return false;
    }
    hooks.delta = cdal::hooks::MidHook::create(ids::StatEntry::ImmediateDelta_Hook, OnDelta, {"PSM", 0}, &reason);
    if (!hooks.delta) {
        hooks.rate.reset();
        return false;
    }
    return true;
}
}  // namespace

bool PackedResourceCommitTraceAvailable() noexcept {
    return g_trace_ready.load(std::memory_order_acquire);
}

bool PackedHealthRecoveryAvailable() noexcept {
    return g_roles[Health].active.load(std::memory_order_acquire);
}

bool PackedSpiritPathAvailable() noexcept {
    return g_roles[Spirit].active.load(std::memory_order_acquire);
}

bool PackedSpiritLockoutAvailable() noexcept {
    return g_spirit_recovery_lockout_ready.load(std::memory_order_acquire);
}

bool PackedStaminaPathAvailable() noexcept {
    return g_roles[Stamina].active.load(std::memory_order_acquire);
}

bool ReadPackedSpiritServerEntry(std::uintptr_t entry, ControlledActor& owner) noexcept {
    try {
        unsigned realm = 0;
        return OwnsEntry(Spirit, entry, &owner, &realm) && realm == 1;
    } catch (...) {
        return false;
    }
}

bool ReadPackedSpiritServerBinding(std::uintptr_t& entry, std::uint16_t& selector,
                                 ControlledActor& owner) noexcept {
    entry = g_roles[Spirit].fast_entry[1].load(std::memory_order_acquire);
    return ReadPackedSpiritServerEntry(entry, owner) && ReadField(entry, 0, selector) &&
        ReadPackedSpiritSelector(selector);
}

bool ReadPackedSpiritSelector(std::uint16_t selector) noexcept {
    return g_roles[Spirit].active.load(std::memory_order_acquire) && MatchesSelector(Spirit, selector);
}

void InstallPackedSpiritHudRefresh() {
    if (!g_trace_ready.load(std::memory_order_acquire)) return;

    cdal::Feature spirit_gauge_feature{"PSM", "Spirit gauge refresh"};
    std::string reason;
    if (!spirit_gauge_feature.require({ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues,
            cdal::ids::UIGamePlayControlRootStatusGauge::UpdateSpiritActionGauge, cdal::ids::UIGamePlayControlRootStatusGauge::UpdateSpiritActionGauge_RefreshGate}, &reason)) {
        Disable(spirit_gauge_feature, reason);
        return;
    }
    const auto game = GetModuleHandleW(nullptr);
    const auto owner = cdal::address(cdal::ids::UIGamePlayControlRootStatusGauge::UpdateSpiritActionGauge);
    const auto gate = cdal::address(cdal::ids::UIGamePlayControlRootStatusGauge::UpdateSpiritActionGauge_RefreshGate);
    const auto call = owner + 0xE0;
    const auto refresh = cdal::address(ids::pa::uiCommonScript::UIGamePlayControlCommon_StatGauge::RefreshValues);
    constexpr std::array<std::uint8_t, 7> idle_branch{0xc5, 0xf8, 0x2f, 0x40, 0x08, 0x0f, 0x82};
    std::array<std::uint8_t, idle_branch.size()> bytes{};
    if (!InsideNativeFunction(game, owner, gate) ||
        !StockCodeMatches(gate - 5) || !StockCodeMatches(gate) ||
        !ReadField(gate - 5, 0, bytes) || bytes != idle_branch ||
        !StockCallTargets(game, owner, call, refresh) || call <= gate) {
        Disable(spirit_gauge_feature, "selected Spirit gauge refresh path did not verify");
        return;
    }
    g_spirit_refresh = cdal::hooks::MidHook::create_at(gate, OnSpiritGaugeRefresh, {"PSM", 0}, &reason);
    if (!g_spirit_refresh) {
        Disable(spirit_gauge_feature, reason);
        return;
    }
    Log("Spirit: selected native gauge refresh ready for confirmed resource debits");
}

void FlushPackedResourceTrace() {
    if (!g_trace_pending.load(std::memory_order_acquire)) return;
    std::array<TraceEvent, 128> batch{};
    std::size_t count = 0;
    {
        std::lock_guard guard(g_stock_trace.mutex);
        count = g_stock_trace.size;
        std::copy_n(g_stock_trace.pending.begin(), count, batch.begin());
        g_stock_trace.size = 0;
        g_trace_pending.store(false, std::memory_order_release);
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto& event = batch[i];
        const auto phase = event.stage == TraceStage::Gauge ? "gauge" :
            event.stage == TraceStage::UnpairedGauge ? "gauge-unpaired" :
            event.stage == TraceStage::Commit ? "commit" : "bounded-prestore";
        if (event.stage == TraceStage::HudFeedback) {
            Log("resource trace: HUD feedback %s actor=%u realm=%u path=%u raw=%lld shown=%lld qpc=%lld",
                kRoleName[event.role], event.actor, event.realm, event.path,
                static_cast<long long>(event.before), static_cast<long long>(event.value),
                static_cast<long long>(event.qpc));
        } else if (event.stage == TraceStage::Gauge || event.stage == TraceStage::UnpairedGauge) {
            Log("resource trace: %s %s actor=%u realm=%u path=%u raw=%lld floor-units=%lld qpc=%lld",
                phase, kRoleName[event.role], event.actor, event.realm, event.path,
                static_cast<long long>(event.value), static_cast<long long>(event.limit),
                static_cast<long long>(event.qpc));
        } else {
            Log("resource trace: %s %s actor=%u realm=%u before=%lld value=%lld max=%lld caller=0x%llX qpc=%lld caller-image=%s parent=0x%llX parent-image=%s",
                phase, kRoleName[event.role], event.actor, event.realm, static_cast<long long>(event.before),
                static_cast<long long>(event.value), static_cast<long long>(event.limit),
                static_cast<unsigned long long>(event.caller.rva), static_cast<long long>(event.qpc), event.caller.image,
                static_cast<unsigned long long>(event.parent.rva), event.parent.image);
        }
    }
}

void InstallPackedResources() {
    cdal::Feature health{"PSM", "Health native recovery"};
    cdal::Feature stamina{"PSM", "Stamina native rate and delta"};
    cdal::Feature spirit{"PSM", "Spirit native rate and delta"};
    std::string health_error;
    std::string stamina_error;
    std::string spirit_error;
    bool health_ready = health.require({ids::StatusComponent::GetStatEntry, ids::StatusComponent::GetStatEntry_Hook,
        ids::StatusComponent::StatEntries, ids::StatEntry::Stride,
        ids::StatDefinitions::ClientRoot, ids::StatDefinitions::ServerRoot, ids::StatDefinitions::HpSelector,
        ids::StatEntry::GetValueAt, ids::StatEntry::EvaluatedRateCoefficient_Hook,
        ids::StatEntry::ApplyDelta, ids::StatEntry::ImmediateDelta_Hook}, &health_error);
    bool stamina_ready = stamina.require({
        ids::StatusComponent::GetStatEntry, ids::StatusComponent::GetStatEntry_Hook,
        ids::StatusComponent::StatEntries, ids::StatEntry::Stride,
        ids::StatDefinitions::ClientRoot, ids::StatDefinitions::ServerRoot, ids::StatDefinitions::StaminaSelector,
        ids::StatusInfoManager::ValidateAndCacheRows,
        ids::StatusInfoManager::ValidateAndCacheRows_StaminaSelectorFailStore,
        ids::StatEntry::GetValueAt, ids::StatEntry::EvaluatedRateCoefficient_Hook,
        ids::StatEntry::ApplyDelta, ids::StatEntry::ImmediateDelta_Hook
    }, &stamina_error);
    bool spirit_ready = spirit.require({
        ids::StatusComponent::GetStatEntry, ids::StatusComponent::GetStatEntry_Hook,
        ids::StatusComponent::StatEntries, ids::StatEntry::Stride,
        ids::StatDefinitions::ClientRoot, ids::StatDefinitions::ServerRoot, ids::StatDefinitions::SpiritSelector,
        ids::StatusInfoManager::ValidateAndCacheRows,
        ids::StatusInfoManager::ValidateAndCacheRows_SpiritSelectorFailStore,
        ids::StatEntry::GetValueAt, ids::StatEntry::EvaluatedRateCoefficient_Hook,
        ids::StatEntry::ApplyDelta, ids::StatEntry::ImmediateDelta_Hook
    }, &spirit_error);
    const auto game = GetModuleHandleW(nullptr);
    auto hooks = std::make_unique<SharedHooks>();
    std::string shared_error;

    const auto entry_array = cdal::value(ids::StatusComponent::StatEntries);
    const auto entry_stride = cdal::value(ids::StatEntry::Stride);
    if (!entry_array || *entry_array < sizeof(std::uintptr_t) || *entry_array > 0x4000 ||
        *entry_array % alignof(std::uintptr_t) || !entry_stride || !ValidNativeStatStride(*entry_stride)) {
        shared_error = "public stat-entry array or stride unavailable";
    } else {
        g_stat_entries = *entry_array;
        g_entry_stride = *entry_stride;
    }
    if (shared_error.empty() && (!PackedActorAvailable() ||
        !StockCodeMatches(cdal::address(ids::StatusComponent::GetStatEntry_Hook)) ||
        !InsideNativeFunction(game,
            cdal::address(ids::StatusComponent::GetStatEntry),
            cdal::address(ids::StatusComponent::GetStatEntry_Hook)))) {
        shared_error = "typed stat lookup or controlled-actor proof unavailable";
    }

    if (health_ready) {
        const auto selector = cdal::value(ids::StatDefinitions::HpSelector);
        health_ready = selector.has_value();
        if (health_ready) {
            g_roles[Health].selector_offset = *selector;
        } else {
            health_error = "HP selector unavailable";
        }
    }
    stamina_ready = stamina_ready && ResolveNamedSelector(ids::StatDefinitions::StaminaSelector,
        ids::StatusInfoManager::ValidateAndCacheRows_StaminaSelectorFailStore, Stamina, stamina_error);
    spirit_ready = spirit_ready && ResolveNamedSelector(ids::StatDefinitions::SpiritSelector,
        ids::StatusInfoManager::ValidateAndCacheRows_SpiritSelectorFailStore, Spirit, spirit_error);

    g_client_definitions = cdal::address(ids::StatDefinitions::ClientRoot);
    g_server_definitions = cdal::address(ids::StatDefinitions::ServerRoot);
    if ((health_ready || stamina_ready || spirit_ready) && shared_error.empty()) {
        hooks->entry = cdal::hooks::MidHook::create(ids::StatusComponent::GetStatEntry_Hook, OnEntry, {"PSM", 0}, &shared_error);
    }
    if (!hooks->entry) {
        if (shared_error.empty()) {
            shared_error = "typed stat entry observer unavailable";
        }
        if (health_ready) health_error = shared_error;
        if (stamina_ready) stamina_error = shared_error;
        if (spirit_ready) spirit_error = shared_error;
        health_ready = stamina_ready = spirit_ready = false;
    }

    if ((health_ready || stamina_ready || spirit_ready) && !InstallRateGroup(*hooks, shared_error)) {
        if (health_ready) health_error = shared_error;
        if (stamina_ready) stamina_error = shared_error;
        if (spirit_ready) spirit_error = shared_error;
        health_ready = stamina_ready = spirit_ready = false;
    }

    const auto publish = [](cdal::Feature& feature, Role role, bool ready, const std::string& reason) {
        if (ready) {
            g_roles[role].active.store(true, std::memory_order_release);
            Log("%s: CDAL sites ready; waiting for current character", kRoleName[role]);
        } else {
            Disable(feature, reason.empty() ? "site group unavailable" : reason);
        }
    };
    publish(health, Health, health_ready, health_error);
    publish(stamina, Stamina, stamina_ready, stamina_error);
    publish(spirit, Spirit, spirit_ready, spirit_error);
    if (health_ready || stamina_ready || spirit_ready) {
        (void)hooks.release();
    }
    InstallStockResourceTrace();
    if (g_trace_ready.load(std::memory_order_acquire)) {
        InstallKeyedSpiritFeedback();
    }
    InstallSpiritRecoveryLockout();
}
}  // namespace psm
