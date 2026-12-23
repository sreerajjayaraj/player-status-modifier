#include "pack_resources.cpp"

#include <array>
#include <cstdio>
#include <cstring>

namespace {
ModConfig config;
psm::ControlledActor actor;
bool grounded_debit = false;
std::uintptr_t sampled_palm_actor = 0;
int failures = 0;

struct Memory {
    alignas(std::uintptr_t) std::array<std::uint8_t, 0x180> storage{};
    std::uintptr_t address() { return reinterpret_cast<std::uintptr_t>(storage.data()); }

    template <typename T>
    void put(std::size_t offset, T value) {
        std::memcpy(storage.data() + offset, &value, sizeof value);
    }
};

void Check(bool pass, const char* message) {
    std::printf("%s %s\n", pass ? "PASS" : "FAIL", message);
    failures += !pass;
}
}

ModConfig GetConfig() { return config; }
void Log(const char*, ...) {}
void psm::Disable(cdal::Feature&, const std::string&) {}
bool psm::PackedActorAvailable() noexcept { return true; }
bool psm::ReadControlledActor(ControlledActor& out) noexcept { out = actor; return actor.actor != 0; }
bool psm::ReadControlledStatusOwner(std::uintptr_t owner, ControlledActor& out) noexcept {
    return ReadControlledActor(out) && (owner == out.container || owner == out.server_container);
}
bool psm::GroundedPalmAvailable() noexcept { return true; }
void psm::ObservePackedGroundedPalmAction(std::uintptr_t sampled) noexcept {
    sampled_palm_actor = sampled;
}
bool psm::ObserveGroundedPalmSpiritDebit(const ControlledActor&, std::uintptr_t) noexcept {
    const bool tagged = grounded_debit;
    grounded_debit = false;
    return tagged;
}

int main() {
    using namespace psm;
    constexpr std::uintptr_t kFixtureEntries = 0x68;
    constexpr std::uintptr_t kFixtureEntryStride = 0xA0;
    g_stat_entries = kFixtureEntries;
    g_entry_stride = kFixtureEntryStride;
    Check(ValidNativeStatStride(kFixtureEntryStride) && !ValidNativeStatStride(0) &&
          !ValidNativeStatStride(0x31) && !ValidNativeStatStride(0x401),
          "stat stride must be aligned and cover the typed stat fields");
    // StatusInfoManager::ValidateAndCacheRows cache blocks from the stock fixtures.
    constexpr std::array<std::uint8_t, 0x3b> stamina_cache{
        0x66,0x45,0x89,0xaf,0xbe,0x00,0x00,0x00, 0x48,0x8b,0x05,0xe4,0xd5,0xa0,0x04,
        0x48,0x8b,0x08,0x48,0x8d,0x45,0x58,0x48,0x89,0x44,0x24,0x60,
        0x48,0x8d,0x05,0x49,0x86,0x6f,0x03,0xe9,0x3b,0x08,0x00,0x00,
        0x49,0x8d,0x41,0x08,0x48,0x85,0xc0,0x74,0xd0,0x0f,0xb7,0x00,
        0x66,0x41,0x89,0x87,0xbe,0x00,0x00,0x00};
    constexpr std::array<std::uint8_t, 0x44> spirit_cache{
        0x66,0x45,0x89,0xaf,0xe8,0x00,0x00,0x00, 0x48,0x8b,0x05,0x84,0x16,0x6a,0x04,
        0x48,0x8b,0x08,0x48,0x8d,0x45,0x58,0x48,0x89,0x44,0x24,0x60,
        0x48,0x8d,0x05,0xb9,0xd4,0x6c,0x03,0xe9,0xbb,0x00,0x00,0x00,
        0x49,0x8d,0x49,0x08,0x48,0x85,0xc9,0x74,0xd0,0x66,0x44,0x3b,0x29,
        0x41,0x0f,0xb7,0xc5,0x66,0x0f,0x45,0x01,0x66,0x41,0x89,0x87,0xe8,0x00,0x00,0x00};
    constexpr auto stamina_label = "[StatusInfo] required Stamina missing";
    constexpr auto spirit_label = "[StatusInfo] required gv_StatusKey_StatMP missing";
    Check(MatchesSelectorCacheBlock(stamina_cache, stamina_label, Stamina, 0xBE),
          "a named Stamina cache with agreeing stores is accepted independently of the build tag");
    Check(MatchesSelectorCacheBlock(spirit_cache, spirit_label, Spirit, 0xE8),
          "the expanded Spirit cache with a conditional ordinal load is accepted");
    Check(!MatchesSelectorCacheBlock(stamina_cache, "[StatusInfo] missing gv_StatusKey_EquipLeftMainWeapon ",
                                    Stamina, 0xBE) &&
          !MatchesSelectorCacheBlock(spirit_cache, spirit_label, Stamina, 0xE8),
          "identical store instructions with a different stat label cannot authorize Stamina");
    auto relocated = stamina_cache;
    relocated[4] = 0xCA;
    Check(!MatchesSelectorCacheBlock(relocated, stamina_label, Stamina, 0xCA),
          "a changed success store cannot be authorized by the failure store alone");
    relocated[0x37] = 0xCA;
    Check(MatchesSelectorCacheBlock(relocated, stamina_label, Stamina, 0xCA) &&
          !MatchesSelectorCacheBlock(relocated, stamina_label, Stamina, 0xBE),
          "relocated stores authorize only the independently resolved displacement");
    Memory root, holder, data, definition, container, entries;
    auto slot = root.address();
    root.put(0, holder.address());
    holder.put(8, data.address());
    data.put(0x10, definition.address());
    definition.put(0x70, std::uint16_t{0});
    definition.put(0xBE, std::uint16_t{19});
    definition.put(0xD8, std::uint16_t{26});
    definition.put(0xC6, std::uint16_t{7});
    g_client_definitions = g_server_definitions = reinterpret_cast<std::uintptr_t>(&slot);
    g_roles[Health].selector_offset = 0x70;
    g_roles[Stamina].selector_offset = 0xBE;
    g_roles[Spirit].selector_offset = 0xD8;
    for (auto& state : g_roles) {
        state.active.store(true);
    }
    container.put(kFixtureEntries, entries.address());
    actor = {1, 2, 0, container.address(), 0};
    const auto hp = entries.address();
    const auto mp = hp + kFixtureEntryStride;
    entries.put(0, std::uint16_t{0});
    entries.put(kFixtureEntryStride, std::uint16_t{26});
    entries.put(kCurrent, std::int64_t{50});
    entries.put(kBaseMaximum, std::int64_t{100});
    config.health.enabled = true;
    config.health.heal_multiplier = 4;
    config.spirit.enabled = true;
    config.spirit.consumption_multiplier = .5;
    config.spirit.heal_multiplier = 2;

    cdal_context query{};
    query.rsi = actor.container;
    query.rax = hp;
    ObserveEntry(query);
    Check(OwnsEntry(Health, hp), "HP selector zero binds when both native definitions agree");
    cdal_context recovery_rate{};
    recovery_rate.rbx = hp;
    recovery_rate.rsi = 200;
    recovery_rate.rax = 100;
    recovery_rate.r11 = 3;
    OnRate(recovery_rate);
    Check(recovery_rate.r11 == 12, "timed Health recovery uses the configured multiplier");

    cdal_context health_delta{};
    health_delta.rsi = hp;
    health_delta.rbx = 10;
    OnDelta(health_delta);
    Check(health_delta.rbx == 40, "the positive Health delta is scaled before native clamping");
    health_delta.rbx = std::bit_cast<std::uintptr_t>(std::int64_t{-10});
    OnDelta(health_delta);
    Check(std::bit_cast<std::int64_t>(health_delta.rbx) == -10, "Health damage never enters recovery scaling");

    config.advanced.swap_player_stamina_spirit = true;
    health_delta.rbx = 8;
    OnDelta(health_delta);
    Check(health_delta.rbx == 32, "resource swap does not change Health healing");
    config.advanced.swap_player_stamina_spirit = false;

    config.health.heal_multiplier = 100;
    health_delta.rbx = 10;
    OnDelta(health_delta);
    Check(health_delta.rbx == 100, "large healing keeps addition safe for the native clamp");
    recovery_rate.r11 = 3;
    recovery_rate.rsi = (std::numeric_limits<std::uint64_t>::max)();
    OnRate(recovery_rate);
    Check(recovery_rate.r11 == 3, "a scaled Health rate cannot overflow native elapsed arithmetic");

    recovery_rate.rsi = 200;
    entries.put(kCurrent, std::int64_t{0});
    OnRate(recovery_rate);
    Check(recovery_rate.r11 == 3, "zero Health defers to the native minimum transition");
    entries.put(kCurrent, std::int64_t{50});
    actor.actor = 3;
    OnRate(recovery_rate);
    Check(recovery_rate.r11 == 3, "Health recovery rejects the previous character after a switch");
    actor.actor = 2;

    query.rax = mp;
    ObserveEntry(query);
    Check(OwnsEntry(Spirit, mp) && !OwnsEntry(Stamina, mp), "named Spirit and Stamina selectors stay independent");
    auto delta = std::bit_cast<std::uintptr_t>(std::int64_t{-100});
    ScaleResource(mp, delta, false);
    Check(std::bit_cast<std::int64_t>(delta) == -50, "Spirit debit uses configured consumption");
    delta = 100;
    ScaleResource(mp, delta, true);
    Check(delta == 200, "Spirit refill uses configured healing");
    actor.actor = 3;
    delta = 100;
    ScaleResource(mp, delta, true);
    Check(delta == 100, "character switch drops previous resource binding");
    actor.actor = 2;
    entries.put(kFixtureEntryStride, std::uint16_t{7});
    ObserveEntry(query);
    Check(!OwnsEntry(Stamina, mp) && !OwnsEntry(Spirit, mp), "equipment selector is rejected");

    entries.put(kFixtureEntryStride, std::uint16_t{26});
    entries.put(kFixtureEntryStride + kCurrent, std::int64_t{80000});
    entries.put(kFixtureEntryStride + kBaseMaximum, std::int64_t{100000});
    ObserveEntry(query);
    g_trace_ready.store(true);
    cdal_context sample{};
    sample.rbp = actor.actor;
    sample.rbx = 26;
    sample.rcx = 95000;
    sample.rdi = 10;
    OnStockGauge<0>(sample);
    OnStockGauge<0>(sample);
    Check(g_stock_trace.size == 1 && g_stock_trace.pending[0].stage == TraceStage::Gauge &&
          g_stock_trace.pending[0].value == 95000 && g_stock_trace.pending[0].limit == 10 &&
          sample.rcx == 95000 && sample.rdi == 10,
          "stock gauge uses the exact typed actor and leaves native operands intact");

    Memory stack;
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto caller = reinterpret_cast<std::uintptr_t>(&OnStockCommit);
    const auto parent = reinterpret_cast<std::uintptr_t>(&OnStockBoundedStore);
    g_trace_delta_frame = true;
    g_trace_wrapper_return = caller;
    stack.put(0x38, caller);
    stack.put(0x68, parent);
    stack.put(0x58, std::int64_t{95000});
    cdal_context commit{};
    commit.rsi = mp;
    commit.rbx = 1;
    commit.rsp = stack.address();
    OnStockCommit(commit);
    OnStockGauge<0>(sample);
    Check(g_stock_trace.size == 3 && g_stock_trace.pending[1].stage == TraceStage::Commit &&
          g_stock_trace.pending[1].before == 95000 && g_stock_trace.pending[1].value == 80000 &&
          g_stock_trace.pending[2].stage == TraceStage::Gauge && g_stock_trace.pending[2].value == 95000,
          "a confirmed native debit records the next stock sample even after a same-frame refill");
    Check(g_stock_trace.pending[1].caller.rva == caller - image &&
          g_stock_trace.pending[1].parent.rva == parent - image,
          "the Spirit commit trace records both verified native frame returns");
    g_trace_delta_frame = false;
    g_trace_wrapper_return = 0;

    cdal_context store{};
    store.rdi = mp;
    store.rbx = 70000;
    store.rsp = stack.address();
    g_delta_commit_return = 0x12345;
    stack.put(0x68, g_delta_commit_return);
    OnStockBoundedStore(store);
    Check(g_stock_trace.size == 3, "the shared writer does not duplicate the observed immediate delta");
    stack.put(0x68, std::uintptr_t{0x23456});
    OnStockBoundedStore(store);
    std::int64_t stored = 0;
    Check(g_stock_trace.size == 4 && g_stock_trace.pending[3].stage == TraceStage::BoundedStore &&
          g_stock_trace.pending[3].value == 70000 && ReadField(mp, kCurrent, stored) && stored == 80000,
          "the alternate writer records its bounded target without writing the player entry");

    sample.rbp += 1;
    OnStockGauge<0>(sample);
    Check(g_stock_trace.size == 5 && g_stock_trace.pending[4].stage == TraceStage::UnpairedGauge,
          "a gauge for an unpaired actor is separately identified");

    Memory server_container, server_entries;
    actor.server_actor = 3;
    actor.server_container = server_container.address();
    server_container.put(kFixtureEntries, server_entries.address());
    const auto server_stamina = server_entries.address();
    const auto server_spirit = server_stamina + kFixtureEntryStride;
    server_entries.put(0, std::uint16_t{19});
    server_entries.put(kBaseMaximum, std::int64_t{440000});
    server_entries.put(kFixtureEntryStride, std::uint16_t{26});
    server_entries.put(kFixtureEntryStride + kBaseMaximum, std::int64_t{170000});
    query.rsi = actor.server_container;
    query.rax = server_stamina;
    ObserveEntry(query);
    query.rax = server_spirit;
    ObserveEntry(query);
    config.stamina.enabled = true;
    config.general.log_enabled = false;

    const auto commit_value = [&](std::uintptr_t entry, std::size_t offset,
                                  std::int64_t before, std::int64_t next) {
        stack.put(0x58, before);
        server_entries.put(offset + kCurrent, next);
        commit.rsi = entry;
        commit.rbx = next < before ? 1 : 0;
        OnStockCommit(commit);
    };
    commit_value(server_stamina, 0, 440000, 421600);
    commit_value(server_stamina, 0, 421600, 440000);
    commit_value(server_spirit, kFixtureEntryStride, 170000, 160000);
    commit_value(server_spirit, kFixtureEntryStride, 160000, 170000);

    std::array<std::byte, 0x260> widget{};
    const auto display = [&](std::uint16_t selector, std::uintptr_t raw) {
        std::memcpy(widget.data() + 0x258, &selector, sizeof selector);
        cdal_context gauge{};
        gauge.rbp = actor.actor;
        gauge.r14 = reinterpret_cast<std::uintptr_t>(widget.data());
        gauge.rcx = raw;
        OnStockGauge<3>(gauge);
        return gauge.rcx;
    };
    sampled_palm_actor = 0;
    Check(display(19, 440000) == 421600 && ReadField(server_stamina, kCurrent, stored) && stored == 440000,
          "fast combat Stamina refill briefly displays the real debit without changing the balance or requiring logging");
    Check(sampled_palm_actor == 0, "Stamina gauge samples do not drive grounded Force Palm");
    Check(display(26, 170000) == 170000 && sampled_palm_actor == actor.actor,
          "the controlled Spirit gauge samples the action and keeps the stock Spirit value");
    Check(display(19, 431000) == 431000, "sustained Stamina drain keeps the current stock sample");
    config.stamina.enabled = false;
    Check(display(19, 440000) == 440000, "disabling Stamina removes combat feedback");
    config.stamina.enabled = true;
    actor.actor = 4;
    Check(display(19, 440000) == 440000, "combat feedback cannot follow the prior player");
    actor.actor = 2;
    Sleep(680);
    Check(display(19, 440000) == 440000, "the HUD returns to the live balance when the feedback expires");

    grounded_debit = true;
    commit_value(server_spirit, kFixtureEntryStride, 170000, 166250);
    commit_value(server_spirit, kFixtureEntryStride, 166250, 170000);
    Check(display(26, 170000) == 166250, "missed grounded Force Palm debit appears on the Spirit gauge");
    grounded_debit = true;
    commit_value(server_spirit, kFixtureEntryStride, 170000, 165000);
    Check(display(26, 170000) == 165000 &&
          ReadField(server_spirit, kCurrent, stored) && stored == 165000,
          "a confirmed grounded palm displays its commit before any refill or client balance update");
    Check(display(26, 164000) == 164000, "a deeper native Spirit sample remains visible during palm feedback");
    commit_value(server_spirit, kFixtureEntryStride, 165000, 166109);
    Check(display(26, 166109) == 165000, "partial Spirit recovery retains the visible grounded palm dip");
    g_resource_hud[Spirit - Stamina].tick -= 650;
    Check(display(26, 166109) == 166109, "grounded palm feedback expires and restores the live Spirit sample");
    commit_value(server_spirit, kFixtureEntryStride, 170000, 160000);
    commit_value(server_spirit, kFixtureEntryStride, 160000, 170000);
    cdal_context idle_branch{};
    idle_branch.rbx = actor.actor;
    idle_branch.rflags = 1;
    OnSpiritGaugeRefresh(idle_branch);
    Check(idle_branch.rflags == 1, "an ordinary Spirit spend does not force a native HUD refresh");
    grounded_debit = true;
    commit_value(server_spirit, kFixtureEntryStride, 170000, 166250);
    OnSpiritGaugeRefresh(idle_branch);
    Check(idle_branch.rflags == 0, "a confirmed grounded debit can wake the native Spirit gauge");

    config.spirit.consumption_multiplier = 1;
    g_trace_delta_frame = true;
    g_trace_wrapper_return = caller;
    g_spirit_keyed_return.store(parent);
    stack.put(0x38, caller);
    stack.put(0x68, parent);
    commit_value(server_spirit, kFixtureEntryStride, 170000, 160000);
    commit_value(server_spirit, kFixtureEntryStride, 160000, 170000);
    Check(display(26, 170000) == 160000, "a verified Spirit spend gets feedback without action or gear recognition");
    idle_branch.rflags = 1;
    OnSpiritGaugeRefresh(idle_branch);
    Check(idle_branch.rflags == 0 && display(26, 170000) == 160000 &&
          ReadField(server_spirit, kCurrent, stored) && stored == 170000,
          "a matched physical Turning Slash shows the real debit and keeps the live balance");
    commit_value(server_spirit, kFixtureEntryStride, 170000, 150000);
    commit_value(server_spirit, kFixtureEntryStride, 150000, 170000);
    Check(display(26, 170000) == 150000, "the verified elemental debit gets the same feedback");
    config.spirit.consumption_multiplier = 0.6875;
    commit_value(server_spirit, kFixtureEntryStride, 170000, 156250);
    commit_value(server_spirit, kFixtureEntryStride, 156250, 170000);
    Check(display(26, 170000) == 156250 &&
          ReadField(server_spirit, kCurrent, stored) && stored == 170000,
          "an elemental debit at the configured amount is visible without an active matching effect");
    config.spirit.consumption_multiplier = 1;
    commit_value(server_spirit, kFixtureEntryStride, 170000, 150000);
    Check(display(26, 150000) == 150000, "a visible elemental spend reaches the stock HUD naturally");
    commit_value(server_spirit, kFixtureEntryStride, 150000, 170000);
    Check(display(26, 170000) == 170000, "a visible elemental spend is not replayed");
    idle_branch.rflags = 1;
    OnSpiritGaugeRefresh(idle_branch);
    Check(idle_branch.rflags == 1, "a spend already shown by the stock HUD needs no forced refresh");
    config.spirit.enabled = false;
    commit_value(server_spirit, kFixtureEntryStride, 170000, 150000);
    commit_value(server_spirit, kFixtureEntryStride, 150000, 170000);
    OnSpiritGaugeRefresh(idle_branch);
    Check(idle_branch.rflags == 1 && display(26, 170000) == 170000,
          "disabling Spirit preserves stock HUD refresh and balance");
    config.spirit.enabled = true;
    commit_value(server_spirit, kFixtureEntryStride, 170000, 160000);
    stack.put(0x68, std::uintptr_t{0});
    commit_value(server_spirit, kFixtureEntryStride, 160000, 170000);
    Check(display(26, 170000) == 170000, "a refill from another caller does not trigger Spirit feedback");

    const auto recover_at = [&](std::uintptr_t entry, std::uint64_t start,
                                std::uint64_t sample_time, std::uint64_t native_deadline = 0) {
        cdal_context rate{};
        rate.rbx = entry;
        rate.rax = start;
        rate.rsi = sample_time;
        rate.r8 = native_deadline;
        rate.r9 = 150000;
        rate.r10 = 2000;
        rate.r11 = 110;
        OnRate(rate);
        return rate;
    };
    const auto set_spirit_tick = [&](std::uint64_t tick) {
        commit.rbp = tick;
        server_entries.put(kFixtureEntryStride + 0x38, tick);
    };
    g_spirit_recovery_lockout_ready.store(true);
    config.spirit.recovery_lockout_ms = 500;
    set_spirit_tick(1000);
    commit_value(server_spirit, kFixtureEntryStride, 170000, 160000);
    Check(recover_at(server_spirit, 1000, 1200).rax == 1000,
          "an unknown caller does not arm the Spirit lockout");
    stack.put(0x68, parent);
    commit_value(server_spirit, kFixtureEntryStride, 170000, 160000);
    Check(recover_at(server_spirit, 1000, 1200).rax == 1200,
          "verified Spirit spend blocks timed recovery within the configured window");
    Check(recover_at(server_spirit, 1000, 1700).rax == 1500,
          "Spirit recovery resumes at the deadline with no catch-up");
    const auto earlier_native_deadline = recover_at(server_spirit, 1000, 1700, 1300);
    Check(earlier_native_deadline.rax == 1500 && earlier_native_deadline.r9 == 2000,
          "an extended lockout preserves the native delay's floor basis");
    Check(recover_at(server_spirit, 1000, 1700, 1600).rax == 1000,
          "the original route handles a later native deadline");
    Check(recover_at(server_stamina, 1000, 1200).rax == 1000 &&
          recover_at(mp, 1000, 1200).rax == 1000, "lockout leaves Stamina and the client Spirit mirror untouched");
    cdal_context explicit_grant{};
    explicit_grant.rsi = server_spirit;
    explicit_grant.rbx = 8000;
    OnDelta(explicit_grant);
    Check(explicit_grant.rbx == 16000, "Spirit lockout preserves existing explicit grant scaling");
    set_spirit_tick(1250);
    commit_value(server_spirit, kFixtureEntryStride, 160000, 150000);
    Check(recover_at(server_spirit, 1250, 1800).rax == 1750,
          "a later confirmed Spirit spend renews its own recovery deadline");
    config.spirit.recovery_lockout_ms = 0;
    Check(recover_at(server_spirit, 1250, 1400).rax == 1250,
          "a zero lockout leaves native Spirit recovery in control");
    return failures ? 1 : 0;
}

namespace psm {
bool StockCodeMatches(std::uintptr_t) noexcept { return false; }
bool StockDataMatches(std::uintptr_t, const void*, std::size_t) noexcept { return false; }
void ObserveMountDeltaCommit(const cdal_context&, std::int64_t, std::int64_t) noexcept {}
void ObserveAtagNativeEntry(std::uintptr_t, std::uintptr_t) noexcept {}
void ObserveOwnedMountEntry(std::uintptr_t, std::uintptr_t) noexcept {}
bool PreserveOwnedMountStamina(std::uintptr_t, std::uintptr_t&, bool, std::uint64_t) noexcept { return false; }
void ObserveOwnedMountDeltaInput(const cdal_context&, std::int64_t) {}
void ObserveOwnedMountDeltaResult(const cdal_context&, const std::int64_t*) noexcept {}
void ObserveOwnedMountStoreInput(const cdal_context&) {}
void ObserveOwnedMountStoreResult(const cdal_context&) noexcept {}
void ObserveAtagNativeRate(std::uintptr_t, std::int64_t, std::uint64_t) noexcept {}
}
