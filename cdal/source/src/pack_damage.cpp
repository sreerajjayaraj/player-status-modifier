#include "features.h"
#include "config.h"
#include "logger.h"
#include "mount_health_trace.h"
#include "native_access.h"
#include "pack_actor.h"
#include "pack_damage_policy.h"

#include <cdal/hooks.hpp>
#include <cdal/ids.hpp>

#include <immintrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>

namespace psm {
namespace {
namespace ids = cdal::ids;

struct DamageSites {
    HMODULE game = nullptr;
    std::uintptr_t dispatcher = 0;
    std::uintptr_t dispatcher_return = 0;
    std::uintptr_t hp_worker = 0;
    std::uintptr_t prepared_apply_return = 0;
};

DamageSites g_sites{};
std::atomic<bool> g_active{false};
std::atomic<bool> g_mount_hp_return{false};
std::atomic<unsigned> g_incoming_samples{0};
std::atomic<unsigned> g_outgoing_samples{0};
std::atomic<bool> g_reported_dispatcher_owner{false};
std::atomic<bool> g_observed_negative_hp{false};
std::atomic<unsigned> g_damage_context_samples{0};

void LogDamageContext(const char* reason, std::int64_t delta) {
    if (g_damage_context_samples.fetch_add(1, std::memory_order_relaxed) < 16) {
        Log("damage: HP worker kept native input reason=%s delta=%lld", reason, static_cast<long long>(delta));
    }
}

template <std::size_t Size>
bool NativeBytes(std::uintptr_t address, const std::array<std::uint8_t, Size>& expected) noexcept {
    std::array<std::uint8_t, Size> actual{};
    return StockCodeSpanMatches(address, Size) &&
           cdal_read_original(address, actual.data(), actual.size(), nullptr) == CDAL_OK &&
           actual == expected;
}

template <std::size_t Size>
std::uintptr_t RelativeDestination(std::uintptr_t address,
                                   const std::array<std::uint8_t, Size>& opcode) noexcept {
    std::array<std::uint8_t, Size + sizeof(std::int32_t)> code{};
    if (!StockCodeMatches(address) ||
        cdal_read_original(address, code.data(), code.size(), nullptr) != CDAL_OK ||
        !std::equal(opcode.begin(), opcode.end(), code.begin())) {
        return 0;
    }
    std::int32_t offset = 0;
    std::memcpy(&offset, code.data() + Size, sizeof offset);
    return address + code.size() + static_cast<std::intptr_t>(offset);
}

std::uintptr_t BranchDestination(std::uintptr_t address, std::uint8_t opcode) noexcept {
    return RelativeDestination(address, std::array{opcode});
}

constexpr std::array<std::uint8_t, 5> kDispatcherEntry{0x48, 0x89, 0x5c, 0x24, 0x08};
constexpr std::array<std::uint8_t, 46> kHpPrologue{
    0x48, 0x89, 0x5c, 0x24, 0x18, 0x4c, 0x89, 0x4c, 0x24, 0x20,
    0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08,
    0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,
    0x48, 0x8d, 0xac, 0x24, 0x20, 0xff, 0xff, 0xff,
    0x48, 0x81, 0xec, 0xe0, 0x01, 0x00, 0x00
};
constexpr std::uintptr_t kCompactPreparedOffset = 0x2C1;
constexpr std::uintptr_t kExpandedPreparedOffset = 0x2C7;
constexpr std::array<std::uint8_t, 10> kCompactHpSelection{
    0x0f, 0xb7, 0x5b, 0x70, 0x0f, 0xb7, 0xf3, 0x49, 0x8b, 0x00
};
constexpr std::array<std::uint8_t, 13> kExpandedHpSelection{
    0x0f, 0xb7, 0x9b, 0x80, 0x00, 0x00, 0x00, 0x0f, 0xb7, 0xf3, 0x49, 0x8b, 0x00
};
constexpr std::array<std::uint8_t, 7> kForcedTerminalTest{0x44, 0x38, 0xa5, 0x50, 0x01, 0x00, 0x00};
constexpr std::array<std::uint8_t, 15> kCandidateSelection{
    0x44, 0x0f, 0xb7, 0xee, 0x45, 0x85, 0xe4, 0x66,
    0x45, 0x0f, 0x45, 0xef, 0x49, 0x8b, 0xce
};
constexpr std::array<std::uint8_t, 30> kPreparedApply{
    0x4c, 0x8b, 0x60, 0x18, 0x48, 0x8d, 0x45, 0xa0, 0x48, 0x89,
    0x44, 0x24, 0x20, 0x4c, 0x8b, 0xcf, 0x4c, 0x8b, 0x85, 0x28,
    0x01, 0x00, 0x00, 0x41, 0x0f, 0xb7, 0xd5, 0x48, 0x8b, 0xcb
};
constexpr std::array<std::uint8_t, 12> kMappedDeltaCall{
    0x49, 0x89, 0xd8, 0x48, 0x89, 0xf2, 0x48, 0x89, 0xc1, 0x48, 0x89, 0xc5
};

constexpr std::array<std::uint8_t, 16> kApplyDeltaEntry{
    0x48, 0x89, 0x5c, 0x24, 0x08, 0x55, 0x56, 0x57,
    0x48, 0x83, 0xec, 0x20, 0x31, 0xc0, 0x4c, 0x89
};
constexpr std::array<std::uint8_t, 12> kApplyDeltaBounds{
    0x48, 0x8b, 0x46, 0x28, 0x48, 0x39, 0xc1, 0x7f, 0x09, 0x48, 0x39, 0xf8
};
constexpr std::array<std::uint8_t, 16> kApplyDeltaUpperBounds{
    0x4c, 0x8b, 0x4e, 0x20, 0x4c, 0x03, 0x4e, 0x18,
    0x49, 0x39, 0xc9, 0x7f, 0x09, 0x49, 0x39, 0xf9
};
constexpr std::array<std::uint8_t, 3> kApplyDeltaCompareCandidate{0x49, 0x39, 0xc0};

bool VerifyNativeDamageSites(HMODULE game, std::uintptr_t worker, std::uintptr_t mutation,
                             std::uintptr_t dispatcher, std::uintptr_t dispatcher_call,
                             std::uintptr_t mutation_return) {
    if (!InsideNativeFunction(game, worker, mutation)) return false;
    // The two released worker layouts are disjoint at the public prepared
    // site. The selected ABI must still pass the complete stock call graph.
    const auto prepared_offset = mutation - worker;
    const bool expanded = prepared_offset == kExpandedPreparedOffset;
    if ((!expanded && prepared_offset != kCompactPreparedOffset) ||
        !InsideNativeFunction(game, worker, mutation_return) ||
        mutation_return != mutation + kPreparedApply.size() + 5 ||
        !InsideNativeFunction(game, dispatcher, dispatcher_call) ||
        !InsideNativeFunction(game, dispatcher, dispatcher_call + 5) ||
        !NativeBytes(worker, kHpPrologue) ||
        !(expanded ? NativeBytes(worker + 0x76, kExpandedHpSelection) : NativeBytes(worker + 0x76, kCompactHpSelection)) ||
        !NativeBytes(worker + (expanded ? 0x175 : 0x16f), kForcedTerminalTest) ||
        !NativeBytes(mutation - 0x2b, kCandidateSelection) ||
        !NativeBytes(mutation, kPreparedApply) ||
        BranchDestination(dispatcher_call, 0xe8) != worker) {
        return false;
    }
    const auto lookup = cdal::address(ids::StatusComponent::GetStatEntry);
    const auto apply = cdal::address(ids::StatEntry::ApplyDelta);
    const auto reader = cdal::address(ids::StatEntry::GetValueAt);
    const auto setter = cdal::address(ids::StatEntry::SetCurrentBody);
    const auto setter_return = cdal::address(ids::StatEntry::ApplyDelta_AfterSetCurrent);
    const auto unchanged = cdal::address(ids::StatEntry::ApplyDelta_UnchangedEpilogue);
    constexpr std::array<std::uint8_t, 2> equal_jump{0x0f, 0x84};
    if (!InsideNativeFunction(game, apply, setter_return) ||
        !InsideNativeFunction(game, apply, setter_return - 5) ||
        !InsideNativeFunction(game, apply, unchanged) ||
        !NativeBytes(apply, kApplyDeltaEntry) || !NativeBytes(apply + 0x4c, kApplyDeltaBounds) ||
        !NativeBytes(apply + 0x68, kApplyDeltaUpperBounds) ||
        !NativeBytes(apply + 0x5e, kApplyDeltaCompareCandidate) ||
        RelativeDestination(apply + 0x58, equal_jump) != unchanged ||
        RelativeDestination(apply + 0x78, equal_jump) != unchanged ||
        BranchDestination(apply + 0x36, 0xe8) != reader ||
        BranchDestination(setter_return - 5, 0xe8) != setter ||
        BranchDestination(mutation - 5, 0xe8) != lookup) {
        return false;
    }
    const auto thunk = BranchDestination(mutation_return - 5, 0xe8);
    if (!ExecutableImageAddress(game, thunk)) return false;
    const auto mapped = BranchDestination(thunk, 0xe9);
    return mapped && mapped == cdal::address(ids::StatusComponent::ApplySpiritDelta) &&
           InsideNativeFunction(game, mapped, mapped + 0x31) &&
           BranchDestination(mapped + 0x20, 0xe8) == lookup &&
           NativeBytes(mapped + 0x25, kMappedDeltaCall) &&
           BranchDestination(mapped + 0x31, 0xe8) == apply;
}

bool NativeDispatcherWorkerCallIntact() noexcept {
    // The dispatcher has already passed control to the actual game worker.
    // Confirm the live native argument setup and direct call, without using the
    // dispatcher's entry hook as an authority for the incoming player delta.
    constexpr std::array<std::uint8_t, 10> arguments{
        0x4c, 0x8b, 0xc0, 0x48, 0x8b, 0xd5, 0x48, 0x8b, 0xce, 0xe8
    };
    std::array<std::uint8_t, arguments.size()> actual{};
    std::int32_t relative = 0;
    const auto returned = g_sites.dispatcher_return;
    return ReadField(returned - 14, 0, actual) && actual == arguments &&
           ReadField(returned - 4, 0, relative) &&
           returned + static_cast<std::intptr_t>(relative) == g_sites.hp_worker;
}

double ResistanceMultiplier(const ResistanceConfig& config) {
    if (!config.enabled) {
        return 1.0;
    }
    const auto resistance = (std::max)({config.fire_resistance, config.ice_resistance,
                                       config.electricity_resistance});
    return resistance >= 0.99 ? 0.01 : 1.0 - resistance;
}

void ScalePreparedHit(cdal_context& ctx) {
    const auto delta = std::bit_cast<std::int64_t>(ctx.rdi);
    if (delta >= 0 || !g_active.load(std::memory_order_acquire)) {
        return;
    }
    if (!g_observed_negative_hp.exchange(true, std::memory_order_relaxed)) {
        Log("damage: observed first negative input at the native HP worker");
    }
    const auto config = GetConfig();
    if (!config.general.enabled ||
        (!config.damage.incoming.enabled && !config.damage.outgoing.enabled && !config.resistance.enabled &&
         (!config.health.enabled || config.health.consumption_multiplier == 1.0))) {
        return;
    }

    std::uintptr_t caller = 0;
    std::uintptr_t source = 0;
    std::uintptr_t target = 0;
    std::uint8_t forced_terminal = 0;
    std::uint16_t selector = 0;
    std::int64_t health = 0;
    std::int64_t floor = 0;
    if (!ReadField(ctx.rbp, 0x118, caller) ||
        !ReadField(ctx.rbp, 0x120, target) || target != ctx.rbx ||
        !ReadField(ctx.rbp, 0x138, source) ||
        !ReadField(ctx.rbp, 0x150, forced_terminal)) {
        LogDamageContext("frame-contract", delta);
        return;
    }
    ControlledActor player{};
    const bool incoming = ReadControlledStatusOwner(target, player);
    if (!player.actor) {
        LogDamageContext("no-controlled-actor", delta);
        return;
    }
    if (!incoming && (!config.damage.outgoing.enabled || !source ||
        (source != player.actor && source != player.server_actor && !ReadControlledActorMatch(source, player)))) {
        return;
    }
    if (forced_terminal || !ExecutableImageAddress(g_sites.game, caller) ||
        !ReadField(ctx.rax, 0, selector) || selector != static_cast<std::uint16_t>(ctx.rsi) ||
        selector != static_cast<std::uint16_t>(ctx.r13) ||
        !ReadField(ctx.rax, 0x08, health) || health != std::bit_cast<std::int64_t>(ctx.r14) ||
        !ReadField(ctx.rax, 0x28, floor) || floor < 0 || health <= floor) {
        LogDamageContext(forced_terminal ? "forced-terminal" :
            !ExecutableImageAddress(g_sites.game, caller) ? "caller-outside-native-image" :
            "selector-or-health-contract", delta);
        return;
    }

    const bool dispatcher_fed = caller == g_sites.dispatcher_return;
    std::array<std::uint8_t, kDispatcherEntry.size()> entry{};
    const bool stock_dispatcher = !dispatcher_fed ||
        (ReadField(g_sites.dispatcher, 0, entry) && entry == kDispatcherEntry);
    if (!damage::CanScalePreparedDamage(incoming, dispatcher_fed, stock_dispatcher,
            incoming && !stock_dispatcher && NativeDispatcherWorkerCallIntact())) {
        if (!g_reported_dispatcher_owner.exchange(true, std::memory_order_relaxed)) {
            Log("damage: yielded HP change because the required native damage route did not validate");
        }
        return;
    }

    std::int64_t adjusted = delta;
    if (incoming) {
        const auto multiplier = config.damage.incoming.enabled ? config.damage.incoming.multiplier : 1.0;
        const auto health_multiplier = config.health.enabled ? config.health.consumption_multiplier : 1.0;
        adjusted = damage::ScaleIncomingDamage(delta, multiplier, health_multiplier,
                                               ResistanceMultiplier(config.resistance),
                                               config.damage.incoming.stat_write_fallback);
    } else {
        // Time extrapolation can only raise HP for a nonnegative rate. Never
        // derive the nonterminal bound from stale stored HP during a drain.
        std::int64_t rate = 0;
        std::int64_t maximum = 0;
        std::int64_t bonus = 0;
        if (!ReadField(ctx.rax, 0x10, rate) || rate < 0 ||
            !ReadField(ctx.rax, 0x18, maximum) || maximum <= 0 ||
            !ReadField(ctx.rax, 0x20, bonus) || bonus < 0 ||
            maximum > (std::numeric_limits<std::int64_t>::max)() - bonus || health > maximum + bonus) {
            return;
        }
        adjusted = damage::ScaleOutgoingDamage(health, floor, delta, config.damage.outgoing.multiplier,
                                               config.damage.outgoing.stat_write_fallback);
    }

    if (adjusted != delta) {
        ctx.rdi = std::bit_cast<std::uintptr_t>(adjusted);
        auto& samples = incoming ? g_incoming_samples : g_outgoing_samples;
        if (samples.fetch_add(1, std::memory_order_relaxed) < 24) {
            Log("damage: scaled native %s HP change original=%lld adjusted=%lld source=%s route=%s",
                incoming ? "incoming" : "outgoing", static_cast<long long>(delta),
                static_cast<long long>(adjusted), source ? "present" : "none",
                !dispatcher_fed ? "direct-hp-worker" : stock_dispatcher ? "dispatcher" : "verified-downstream");
        }
    }
}

void DamageCallback(cdal_context& ctx) noexcept {
    const auto error = GetLastError();
    const auto fp_control = _mm_getcsr();
    const auto original = ctx.rdi;
    try {
        if (g_active.load(std::memory_order_acquire)) {
            ObserveMountHpRequest(ctx, g_sites.dispatcher_return, g_sites.prepared_apply_return);
        }
        std::uintptr_t caller = 0;
        const bool mount_adjusted = g_active.load(std::memory_order_acquire) &&
            std::bit_cast<std::int64_t>(ctx.rdi) < 0 && ReadField(ctx.rbp, 0x118, caller) &&
            caller == g_sites.dispatcher_return && NativeDispatcherWorkerCallIntact() &&
            ScaleOwnedMountDamage(ctx, caller);
        if (!mount_adjusted) ScalePreparedHit(ctx);
        if (g_mount_hp_return.load(std::memory_order_acquire))
            ObserveOwnedMountHpInput(ctx, std::bit_cast<std::int64_t>(original));
    } catch (...) {
        ctx.rdi = original;
        g_active.store(false, std::memory_order_release);
    }
    _mm_setcsr(fp_control);
    SetLastError(error);
}

void MountHpReturnCallback(cdal_context& ctx) noexcept {
    const auto error = GetLastError();
    const auto fp_control = _mm_getcsr();
    ObserveOwnedMountHpResult(ctx);
    _mm_setcsr(fp_control);
    SetLastError(error);
}

void InstallMountHpReturn(HMODULE game, std::uintptr_t worker, std::uintptr_t returned) {
    cdal::Feature mount_health_settlement_feature{"PSM", "Mount Health settlement return"};
    std::string reason;
    if (!mount_health_settlement_feature.require({ids::StatusComponent::ApplyHpDelta,
            ids::StatusComponent::ApplyHpDelta_Prepared, ids::StatusComponent::ApplyHpDelta_AfterMutationCall}, &reason)) {
        Disable(mount_health_settlement_feature, reason);
        return;
    }
    constexpr std::array<std::uint8_t, 12> stock{
        0x88,0x44,0x24,0x51,0x84,0xc0,0x74,0x1e,0x48,0x8b,0x4d,0xb0};
    std::array<std::uint8_t, stock.size()> observed{};
    if (!InsideNativeFunction(game, worker, returned) || !StockCodeMatches(returned) ||
        !ReadField(returned, 0, observed) || observed != stock) {
        Disable(mount_health_settlement_feature, "post-mutation HP worker span did not verify");
        return;
    }
    auto hook = cdal::hooks::MidHook::create_at(returned, MountHpReturnCallback, {"PSM", 0}, &reason);
    if (!hook) {
        Disable(mount_health_settlement_feature, reason);
        return;
    }
    (void)std::make_unique<cdal::hooks::MidHook>(std::move(hook)).release();
    g_mount_hp_return.store(true, std::memory_order_release);
    mount_health_settlement_feature.on();
}

}  // namespace

bool PackedDamageTraceAvailable() noexcept {
    return g_active.load(std::memory_order_acquire);
}

void InstallPackedDamage() {
    cdal::Feature damage_feature{"PSM", "Incoming damage, outgoing damage and resistance"};
    std::string reason;
    if (!damage_feature.require({ids::StatusComponent::ApplyHpDelta, ids::StatusComponent::ApplyStatDelta,
                          ids::StatusComponent::GetStatEntry, ids::StatEntry::ApplyDelta,
                          ids::StatEntry::GetValueAt, ids::StatEntry::SetCurrentBody,
                          ids::StatEntry::ApplyDelta_AfterSetCurrent, ids::StatEntry::ApplyDelta_UnchangedEpilogue,
                          ids::StatusComponent::ApplyStatDelta_ApplyHpCall,
                          ids::StatusComponent::ApplyHpDelta_Prepared,
                          ids::StatusComponent::ApplyHpDelta_AfterMutationCall,
                          ids::StatusComponent::ApplySpiritDelta}, &reason)) {
        Disable(damage_feature, reason);
        return;
    }
    const auto site = cdal::address(cdal::ids::StatusComponent::ApplyHpDelta_Prepared);
    const auto game = GetModuleHandleW(nullptr);
    const auto worker = cdal::address(ids::StatusComponent::ApplyHpDelta);
    const auto dispatcher = cdal::address(ids::StatusComponent::ApplyStatDelta);
    if (!PackedActorAvailable()) {
        Disable(damage_feature, "the controlled actor authority group is unavailable");
        return;
    }
    const auto dispatcher_call = cdal::address(ids::StatusComponent::ApplyStatDelta_ApplyHpCall);
    const auto mutation_return = cdal::address(ids::StatusComponent::ApplyHpDelta_AfterMutationCall);
    if (!site || !StockCodeMatches(site) ||
        !VerifyNativeDamageSites(game, worker, site, dispatcher, dispatcher_call, mutation_return)) {
        Disable(damage_feature, "the native HP worker, stack layout or typed mutation chain could not be verified");
        return;
    }
    // The target itself must be stock. cdal_read_original can validate native
    // witnesses under CDAL's existing hooks but cannot authorize a new chain.
    std::array<std::uint8_t, 8> bytes{};
    if (!ReadField(site, 0, bytes) ||
        !std::equal(bytes.begin(), bytes.end(), kPreparedApply.begin())) {
        Disable(damage_feature, "the HP mutation site already has a foreign or changed instruction span");
        return;
    }

    g_sites = {game, dispatcher, dispatcher_call + 5, worker, mutation_return};
    auto handle = cdal::hooks::MidHook::create_at(site, DamageCallback, {"PSM", 0}, &reason);
    if (!handle) {
        Disable(damage_feature, reason);
        return;
    }
    auto resident = std::make_unique<cdal::hooks::MidHook>(std::move(handle));
    resident.release();
    g_active.store(true, std::memory_order_release);
    InstallMountHpReturn(game, worker, g_sites.prepared_apply_return);
    Log("damage: verified native HP mutation hook installed; awaiting controlled actor");
}

}  // namespace psm
