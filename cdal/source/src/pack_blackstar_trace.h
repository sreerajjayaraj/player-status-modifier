// Included by the unmounted mount diagnostic after the shared identity readers.
constexpr std::uint32_t kBlackstarCharacter = 1000799;
constexpr ULONGLONG kBlackstarRecordLifetime = 30000;
constexpr std::uintptr_t kTimerResultInCaller = 0x90;
constexpr std::uintptr_t kRemovalReturnInFrame = 0x48;

struct BlackstarRecord {
    std::uintptr_t world = 0, user = 0, player = 0;
    std::uint32_t owner_uid = 0, actor_uid = 0;
    std::uint64_t registration = 0;
    std::uint16_t ordinal = UINT16_MAX;
    bool operator==(const BlackstarRecord&) const = default;
};

struct BlackstarExpiry {
    BlackstarRecord record{};
    std::uintptr_t stack = 0, result = 0, clan = 0;
    std::uint64_t registration = 0, transaction = 0;
};

std::atomic<bool> blackstar_trace_ready{false};
std::atomic<std::uint64_t> blackstar_timer_calls{0}, blackstar_record_calls{0};
std::uintptr_t blackstar_timer_return = 0;
BlackstarRecord blackstar_owned{}, blackstar_timer_result{};
ULONGLONG blackstar_owned_at = 0, blackstar_result_at = 0;
std::uint64_t blackstar_result_transaction = 0;
unsigned blackstar_record_logs = 0, blackstar_timer_logs = 0;
thread_local BlackstarExpiry blackstar_expiry{};

bool ReadBlackstarOwner(std::uintptr_t owner, BlackstarRecord& out) noexcept {
    ControlledActor selected{};
    std::uint32_t selected_uid = 0;
    const auto uid = ship_addresses.offsets.uid;
    if (!ReadControlledActor(selected) || !owner || (owner != selected.actor && owner != selected.server_actor) ||
        !ReadField(owner, uid, out.owner_uid) || !out.owner_uid ||
        !ReadField(selected.actor, uid, selected_uid) || selected_uid != out.owner_uid ||
        !ReadField(mount_trace_world, 0, out.world) || !out.world) return false;
    out.user = selected.user;
    out.player = selected.actor;
    return true;
}

bool ReadBlackstarRecord(std::uintptr_t owner, std::uintptr_t record, BlackstarRecord& out) noexcept {
    std::uint32_t character = 0;
    return ReadField(record, 0x24, out.ordinal) &&
        ReadUnmountedCharacter(out.ordinal, character) == Kind::Blackstar &&
        ReadField(record, 0x28, out.registration) && out.registration && out.registration != UINT64_MAX &&
        ReadField(record, 0x50, out.actor_uid) && ReadBlackstarOwner(owner, out);
}

bool SameBlackstarRegistration(const BlackstarRecord& left, const BlackstarRecord& right) noexcept {
    return left.world && left.world == right.world && left.user == right.user && left.player == right.player &&
        left.owner_uid == right.owner_uid && left.registration == right.registration && left.ordinal == right.ordinal;
}

MtEvent BlackstarEvent(const char* stage, const char* detail, const BlackstarRecord& record) noexcept {
    MtEvent event{};
    event.stage = stage;
    event.detail = detail;
    event.kind = Kind::Blackstar;
    event.character = kBlackstarCharacter;
    event.ordinal = record.ordinal;
    event.ride = event.actor_uid = record.actor_uid;
    event.rider = event.membership_uid = record.owner_uid;
    event.registration = record.registration;
    event.subject = "mount-record";
    event.stat = "-";
    event.ownership = "native-owned-record";
    return event;
}

void ObserveBlackstarRecord(const BlackstarRecord& record, const char* route) noexcept {
    const auto now = GetTickCount64();
    if (SameBlackstarRegistration(blackstar_timer_result, record) &&
        now - blackstar_result_at <= kBlackstarRecordLifetime && record.actor_uid != blackstar_timer_result.actor_uid) {
        auto event = BlackstarEvent(record.actor_uid ? "blackstar-expiry-record-replaced" :
                                                     "blackstar-expiry-record-cleared",
                                    route, blackstar_timer_result);
        event.link_uid = record.actor_uid;
        event.transaction = blackstar_result_transaction;
        event.server = true;
        QueueMountEvent(event);
        blackstar_timer_result = {};
    }
    if (!record.actor_uid) {
        if (SameBlackstarRegistration(blackstar_owned, record)) blackstar_owned = {};
        return;
    }
    if (record != blackstar_owned && blackstar_record_logs < 32) {
        ++blackstar_record_logs;
        QueueMountEvent(BlackstarEvent("blackstar-owned-record", route, record));
    }
    blackstar_owned = record;
    blackstar_owned_at = now;
}

bool MatchBlackstarOwnedRecord(UnmountedIdentity& identity) noexcept {
    if (identity.kind != Kind::Blackstar ||
        identity.world != blackstar_owned.world || identity.player.user != blackstar_owned.user ||
        identity.player.actor != blackstar_owned.player || identity.player_uid != blackstar_owned.owner_uid ||
        identity.ordinal != blackstar_owned.ordinal || identity.bank.actor.uid != blackstar_owned.actor_uid ||
        !blackstar_owned.actor_uid || GetTickCount64() - blackstar_owned_at > kBlackstarRecordLifetime ||
        (identity.membership.owner && identity.membership.owner != identity.player_uid) ||
        (identity.membership.registration && identity.membership.registration != UINT64_MAX &&
         identity.membership.registration != blackstar_owned.registration)) return false;
    identity.membership.owner = blackstar_owned.owner_uid;
    identity.membership.registration = blackstar_owned.registration;
    identity.owned_record = true;
    return true;
}

[[maybe_unused]] void TraceBlackstarSummonedRecord(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    if (!blackstar_trace_ready.load(std::memory_order_acquire) || ctx.rbp < 0x10019) return;
    blackstar_record_calls.fetch_add(1, std::memory_order_relaxed);
    std::uintptr_t owner = 0, components = 0, clan = 0, reciprocal = 0;
    BlackstarRecord record{};
    if (!ReadField(ctx.rbp - 0x19, 0, owner) || !ReadBlackstarRecord(owner, ctx.rax, record) ||
        !ReadField(owner, ship_addresses.offsets.components, components) || !ReadField(components, 0x110, clan) ||
        !ReadField(clan, 8, reciprocal) || reciprocal != owner) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (lock) ObserveBlackstarRecord(record, "summoned-by-info owned record");
}

[[maybe_unused]] void TraceBlackstarTimerStart(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    if (!blackstar_trace_ready.load(std::memory_order_acquire)) return;
    blackstar_expiry = {};
    blackstar_timer_calls.fetch_add(1, std::memory_order_relaxed);
    std::uintptr_t owner = 0, payload = 0, components = 0, clan = 0, reciprocal = 0;
    std::uint64_t registration = 0;
    if (!ReadField(ctx.r8, 0, owner) || owner != ctx.rdi ||
        !ReadField(ctx.r8, 0x18, payload) || !ReadField(payload, 3, registration) ||
        !registration || registration == UINT64_MAX ||
        !ReadField(owner, ship_addresses.offsets.components, components) ||
        !ReadField(components, 0x110, clan) || !ReadField(clan, 8, reciprocal) || reciprocal != owner) return;
    blackstar_expiry.stack = ctx.rsp;
    blackstar_expiry.result = ctx.rsp + kTimerResultInCaller;
    blackstar_expiry.clan = clan;
    blackstar_expiry.registration = registration;
}

[[maybe_unused]] void TraceBlackstarRemovalRecord(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    auto& attempt = blackstar_expiry;
    if (!blackstar_trace_ready.load(std::memory_order_acquire) || !attempt.stack ||
        ctx.rsp + kRemovalReturnInFrame + sizeof(std::uintptr_t) != attempt.stack ||
        ctx.rdi != attempt.result || ctx.rsi != attempt.clan || ctx.rbx != attempt.registration) return;
    std::uintptr_t owner = 0, return_pc = 0;
    BlackstarRecord record{};
    if (!ReadField(ctx.rsp, kRemovalReturnInFrame, return_pc) || return_pc != blackstar_timer_return ||
        !ReadField(ctx.rsi, 8, owner) || !ReadBlackstarRecord(owner, ctx.rcx, record) ||
        !record.actor_uid || record.registration != attempt.registration) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock || blackstar_timer_logs >= 24) return;
    ++blackstar_timer_logs;
    attempt.record = record;
    attempt.transaction = ++mount_transaction;
    auto event = BlackstarEvent("blackstar-expiry-attempt", "native timed-unspawn owned record", record);
    event.transaction = attempt.transaction;
    event.server = true;
    QueueMountEvent(event);
}

[[maybe_unused]] void TraceBlackstarTimerResult(cdal_context& ctx) noexcept {
    const PreserveCallbackStatus status;
    if (!blackstar_trace_ready.load(std::memory_order_acquire)) return;
    const auto attempt = std::exchange(blackstar_expiry, {});
    if (!attempt.transaction || attempt.stack != ctx.rsp || attempt.result != ctx.rax) return;
    std::int32_t native_status = 0;
    if (!ReadField(attempt.result, 0, native_status)) return;
    std::unique_lock lock(mount_trace_mutex, std::try_to_lock);
    if (!lock) return;
    blackstar_timer_result = attempt.record;
    blackstar_result_at = GetTickCount64();
    blackstar_result_transaction = attempt.transaction;
    auto event = BlackstarEvent("blackstar-expiry-result", "native timed-unspawn returned status", attempt.record);
    event.transaction = attempt.transaction;
    event.server = true;
    event.native_status = native_status;
    QueueMountEvent(event);
}

void InstallBlackstarTrace() {
    cdal::Feature blackstar_feature{"PSM", "Blackstar ownership and expiry diagnostic"};
    Disable(blackstar_feature, "Blackstar lifecycle detours disabled for the summon combat comparison");
}
