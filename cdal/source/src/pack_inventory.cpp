#include "features.h"
#include "config.h"
#include "logger.h"
#include "native_access.h"
#include "pack_actor.h"
#include "inventory_public_contract.h"
#include "runtime/item_gain_math.h"

#include <cdal/hooks.hpp>
#include <cdal/ids.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <intrin.h>
#include <limits>
#include <optional>
#include <span>
#include <string>

namespace psm {
namespace {
namespace ids = cdal::ids;
namespace contract = inventory_contract;

constexpr uintptr_t kMinimumPointerAddress = 0x10000;
constexpr size_t kInventoryAlignment = alignof(int64_t);
constexpr uintptr_t kCatalogItemId = 0;

struct InventoryLayout {
    size_t item_stride;
    uintptr_t item_row;
    uintptr_t item_amount;
    uintptr_t max_stack_count;
};

std::optional<InventoryLayout> ValidateInventoryLayout(
    std::optional<uint64_t> stride, std::optional<uint64_t> row,
    std::optional<uint64_t> amount, std::optional<uint64_t> max_stack) noexcept {
    // Bound record copies and catalog reads. ItemNo occupies the first qword
    // of each item. The compact ItemInfo prefix also includes the numeric key,
    // static-info index and durability before the stack field.
    constexpr size_t kMaxItemStride = 0x200;
    constexpr size_t kItemInfoPrefixSize = 0x20;
    constexpr size_t kItemInfoFixedFieldsEnd = 0x0C;
    if (!stride || !row || !amount || !max_stack ||
        *stride > kMaxItemStride || *stride % kInventoryAlignment) return std::nullopt;

    const auto fits = [](uint64_t offset, size_t width, size_t alignment, uint64_t size) {
        return width <= size && offset <= size - width && offset % alignment == 0;
    };
    if (*row < sizeof(uint64_t) || *amount < sizeof(uint64_t) ||
        !fits(*row, sizeof(uint16_t), alignof(uint16_t), *stride) ||
        !fits(*amount, sizeof(int64_t), alignof(int64_t), *stride) ||
        (*row < *amount + sizeof(int64_t) && *amount < *row + sizeof(uint16_t)) ||
        *max_stack < kItemInfoFixedFieldsEnd ||
        !fits(*max_stack, sizeof(int64_t), alignof(int64_t), kItemInfoPrefixSize)) return std::nullopt;

    return InventoryLayout{*stride, *row, *amount, *max_stack};
}

bool HasAlignedInventorySpan(uintptr_t address, size_t bytes) noexcept {
    return address >= kMinimumPointerAddress && address % kInventoryAlignment == 0 &&
           bytes <= std::numeric_limits<uintptr_t>::max() - address;
}

using InventoryOwner = uintptr_t(__fastcall*)(uintptr_t);
using MetadataLookup = uintptr_t(__fastcall*)(uintptr_t, uint32_t);
using NativeMoveParent = uintptr_t(__fastcall*)(uintptr_t, uint32_t*, uintptr_t, uintptr_t,
                                               uint16_t, uintptr_t, uint8_t, uintptr_t);
using NativeItemPlanner = uintptr_t(__fastcall*)(uintptr_t, uint32_t*);

enum class InventoryObject { Push, Pop, Move };

constexpr size_t kMaxInventoryGroupStride = 0x80;
constexpr uintptr_t kGroupKey = 0;
constexpr uintptr_t kGroupCapacity = 0x14;
constexpr size_t kMaxNativeOperationSpan = 0x200;

struct OperationLayout {
    uintptr_t destination_actor, input_groups, input_count, planned_count, mode;
    uintptr_t source_actor, source_records, source_count;
    uintptr_t move_pop, move_push, standalone_pop;
    size_t group_stride;
    uintptr_t group_items, group_count;
};

struct ReceiptLayout {
    uintptr_t push, pop;
};

struct InventoryField {
    uintptr_t offset;
    size_t size;
    size_t alignment;
};

bool BoundedInventoryFields(std::initializer_list<InventoryField> fields, size_t span) noexcept {
    for (auto field = fields.begin(); field != fields.end(); ++field) {
        if (field->size > span || field->offset > span - field->size ||
            field->offset % field->alignment) return false;
        for (auto other = fields.begin(); other != field; ++other) {
            if (field->offset < other->offset + other->size &&
                other->offset < field->offset + field->size) return false;
        }
    }
    return true;
}

template <class T>
constexpr InventoryField Field(uintptr_t offset) noexcept {
    return {offset, sizeof(T), alignof(T)};
}

bool ValidateOperationLayout(const OperationLayout& l) noexcept {
    const auto push_end = (std::max)({
        l.destination_actor + sizeof(uintptr_t), l.input_groups + sizeof(uintptr_t),
        l.input_count + sizeof(uint32_t), l.planned_count + sizeof(uint32_t), l.mode + sizeof(uint16_t)});
    const auto pop_end = (std::max)({l.source_actor + sizeof(uintptr_t),
        l.source_records + sizeof(uintptr_t), l.source_count + sizeof(uint32_t)});
    return l.move_pop < l.move_push && l.group_stride <= kMaxInventoryGroupStride &&
        l.group_stride % kInventoryAlignment == 0 &&
        BoundedInventoryFields({Field<uintptr_t>(0), Field<uintptr_t>(l.destination_actor),
            Field<uintptr_t>(l.input_groups), Field<uint32_t>(l.input_count),
            Field<uint32_t>(l.planned_count), Field<uint16_t>(l.mode)}, kMaxNativeOperationSpan) &&
        BoundedInventoryFields({Field<uintptr_t>(0), Field<uintptr_t>(l.source_actor),
            Field<uintptr_t>(l.source_records), Field<uint32_t>(l.source_count)}, kMaxNativeOperationSpan) &&
        BoundedInventoryFields({Field<uintptr_t>(0), {l.move_pop, pop_end, kInventoryAlignment},
            {l.move_push, push_end, kInventoryAlignment}}, 2 * kMaxNativeOperationSpan) &&
        BoundedInventoryFields({{0, push_end, kInventoryAlignment},
            {l.standalone_pop, pop_end, kInventoryAlignment}}, 2 * kMaxNativeOperationSpan) &&
        BoundedInventoryFields({Field<uint16_t>(kGroupKey), Field<uintptr_t>(l.group_items),
            Field<uint32_t>(l.group_count), Field<uint32_t>(kGroupCapacity)}, l.group_stride);
}

bool ValidateReceiptLayout(const ReceiptLayout& l) noexcept {
    return BoundedInventoryFields({Field<uintptr_t>(0), Field<uintptr_t>(l.push),
        Field<uintptr_t>(l.pop)}, kMaxNativeOperationSpan);
}

std::optional<uint64_t> ExactInventoryOffset(uint32_t id) noexcept {
    if (!cdal_build_supports(id, 0)) return std::nullopt;
    return cdal::value(id);
}

template <class ReadOffset>
std::optional<OperationLayout> ReadOperationLayout(ReadOffset read_offset) {
    const auto offset = [&](uint32_t id) { return read_offset(id).value_or(std::numeric_limits<uintptr_t>::max()); };
    const OperationLayout result{
        offset(ids::ItemPushInventory::DestinationActor), offset(ids::ItemPushInventory::InputGroups),
        offset(ids::ItemPushInventory::InputGroupCount), offset(ids::ItemPushInventory::PlannedRecordCount),
        offset(ids::ItemPushInventory::Mode), offset(ids::ItemPopInventory::SourceActor),
        offset(ids::ItemPopInventory::SourceRecords), offset(ids::ItemPopInventory::SourceRecordCount),
        offset(ids::MoveItemBehavior_InventoryToOtherInventory::PopSubobject),
        offset(ids::MoveItemBehavior_InventoryToOtherInventory::PushSubobject),
        offset(ids::StandaloneStorageTransfer::PopFromPush), offset(ids::InventoryInsertInputGroup::Stride),
        offset(ids::InventoryInsertInputGroup::Items), offset(ids::InventoryInsertInputGroup::ItemCount)
    };
    if (!ValidateOperationLayout(result)) return std::nullopt;
    return result;
}

struct InventoryObjectTypes {
    uintptr_t push = 0;
    uintptr_t pop = 0;
    uintptr_t move = 0;
    uintptr_t destroy_push = 0;
    uintptr_t destroy_pop = 0;
};

struct Bindings {
    HMODULE game = nullptr;
    uintptr_t plan = 0;
    uintptr_t move_parent = 0;
    uintptr_t standalone_plan_return = 0;
    uintptr_t standalone_move_return = 0;
    uintptr_t move_plan_return = 0;
    uintptr_t catalog = 0;
    InventoryOwner owner = nullptr;
    MetadataLookup metadata = nullptr;
    contract::Build build = contract::Build::Steam3850;
    InventoryObjectTypes item_types;
    std::optional<InventoryLayout> layout;
    std::optional<OperationLayout> operations;
};

enum class ReceiptRoute : std::uint8_t { None, NativeMode, Catch, Shop, DirectShop, RetailShop, WorldTimer };
constexpr auto kReceiptRouteCount = static_cast<size_t>(ReceiptRoute::WorldTimer) + 1;
constexpr uint16_t kRetailBuyMode = 2;
constexpr uint16_t kWorldTimerMode = 0x20;
constexpr uint32_t kHoneyItemId = 750041;
constexpr uint32_t kHoneyScanLimit = 32;
constexpr unsigned kHoneyLogLimit = 12;

struct DirectShopLane {
    uintptr_t plan_return = 0;
    uintptr_t parent_return = 0;
};

bool MatchesDirectShopFrames(const DirectShopLane& lane, uintptr_t plan, uintptr_t parent) noexcept {
    return lane.plan_return && lane.parent_return && plan == lane.plan_return && parent == lane.parent_return;
}

struct CheckedReceiptBindings {
    uintptr_t plan_return = 0;
    uintptr_t catch_return = 0;
    uintptr_t reorder_return = 0;
    uintptr_t buy_return = 0;
    struct RetailLane {
        uintptr_t checked_return = 0;
        uintptr_t parent_return = 0;
        size_t submit_return_offset = 0;
        uintptr_t wrapped_submit_return = 0;
        uintptr_t wrapped_parent_return = 0;
        size_t wrapper_return_offset = 0;
    } retail;
    uintptr_t world_timer_return = 0;
    ReceiptLayout fields{};
};

struct RetailFrames {
    uintptr_t submit = 0;
    uintptr_t wrapper = 0;
    uintptr_t shop = 0;
};

struct ReceiptScope {
    uintptr_t push = 0;
    ReceiptRoute route = ReceiptRoute::None;
    bool active = true;
    uintptr_t checked_push = 0;
    uintptr_t checked_caller = 0;
};

Bindings g_binding;
CheckedReceiptBindings g_checked_receipt;
std::atomic<bool> g_ready{false};
std::atomic<bool> g_receipt_ready{false};
std::atomic<bool> g_checked_receipt_ready{false};
std::atomic<bool> g_direct_shop_ready{false};
std::array<DirectShopLane, 2> g_direct_shop_lanes{};
std::atomic<unsigned> g_direct_shop_unmatched{0};
std::array<std::atomic<unsigned>, kReceiptRouteCount> g_plan_samples{};
std::array<std::atomic<unsigned>, kReceiptRouteCount> g_plan_rejections{};
std::atomic<unsigned> g_move_observations{0};
std::atomic<unsigned> g_unknown_plan_callers{0};
std::atomic<unsigned> g_retail_samples{0};
std::atomic<unsigned> g_honey_prepare_samples{0};
std::atomic<unsigned> g_honey_lower_samples{0};
DWORD g_move_tls = TLS_OUT_OF_INDEXES;
DWORD g_plan_tls = TLS_OUT_OF_INDEXES;
DWORD g_checked_receipt_tls = TLS_OUT_OF_INDEXES;

struct HookGroup {
    cdal::hooks::FunctionHook<NativeMoveParent> move;
    cdal::hooks::FunctionHook<NativeItemPlanner> plan;
    cdal::hooks::FunctionHook<NativeItemPlanner> checked_receipt;
    cdal::hooks::MidHook honey_lower;
};
HookGroup* g_hooks = nullptr;

uintptr_t ReadInventoryPlayer(uintptr_t candidate = 0) noexcept {
    ControlledActor player{};
    return ReadControlledActorMatch(candidate, player) ? candidate : player.actor;
}

struct MetadataSnapshot {
    int64_t stack_size = 0;
    uint32_t item_id = 0;
};

bool LookupMetadata(const InventoryLayout& layout, uint16_t key, MetadataSnapshot& metadata) {
    // The verified lookup returns a borrowed ItemInfo row.
    uintptr_t catalog = 0;
    if (key == UINT16_MAX || !ReadField(g_binding.catalog, 0, catalog) || catalog < kMinimumPointerAddress) {
        return false;
    }
    const auto row = g_binding.metadata(catalog, key);
    return HasAlignedInventorySpan(row, layout.max_stack_count + sizeof(metadata.stack_size)) &&
           ReadField(row, kCatalogItemId, metadata.item_id) &&
           ReadField(row, layout.max_stack_count, metadata.stack_size);
}

struct MoveScope {
    uintptr_t parent = 0;
    uintptr_t player = 0;
    uintptr_t source = 0;
    uintptr_t destination = 0;
    uintptr_t requests = 0;
    uintptr_t data = 0;
    uint32_t count = 0;
    uint16_t container = UINT16_MAX;
    bool active = true;
};


bool VerifiesMoveLifecycle(HMODULE game, contract::Build build, uintptr_t table,
                           const InventoryObjectTypes& types) noexcept;

bool HasNativeType(uintptr_t object, uintptr_t base, InventoryObject type) noexcept {
    uintptr_t table = 0;
    if (!base || base != reinterpret_cast<uintptr_t>(g_binding.game) ||
        !HasAlignedInventorySpan(object, sizeof(table)) ||
        !ReadField(object, 0, table) || !table) return false;

    const auto& types = g_binding.item_types;
    switch (type) {
    case InventoryObject::Push: return table == types.push;
    case InventoryObject::Pop: return table == types.pop;
    case InventoryObject::Move:
        return table == types.move && (g_binding.build == contract::Build::Steam3850 ||
            VerifiesMoveLifecycle(g_binding.game, g_binding.build, table, types));
    }
    return false;
}

struct HoneySample {
    int64_t quantity = 0;
    int64_t stack_size = 0;
};

bool FindHoney(uintptr_t items, uint32_t count, HoneySample& sample) noexcept {
    if (!g_binding.layout || !count || count > kHoneyScanLimit) return false;
    const auto& layout = *g_binding.layout;
    if (!HasAlignedInventorySpan(items, size_t{count} * layout.item_stride)) return false;
    __try {
        for (uint32_t i = 0; i < count; ++i) {
            const auto item = items + size_t{i} * layout.item_stride;
            int64_t quantity = 0;
            uint16_t key = UINT16_MAX;
            MetadataSnapshot metadata{};
            if (ReadField(item, layout.item_amount, quantity) && quantity > 0 &&
                ReadField(item, layout.item_row, key) && LookupMetadata(layout, key, metadata) &&
                metadata.item_id == kHoneyItemId && metadata.stack_size > 1) {
                sample = {quantity, metadata.stack_size};
                return true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return false;
}

bool IsHoneyPlayerDestination(uintptr_t destination) noexcept {
    ControlledActor player{};
    // Use the existing authority snapshot without teaching it a new server actor.
    return destination >= kMinimumPointerAddress && ReadControlledActor(player) &&
        (destination == player.actor || destination == player.server_actor);
}

unsigned long long HoneyReturnRva(uintptr_t caller) noexcept {
    return ExecutableImageAddress(g_binding.game, caller) ?
        caller - reinterpret_cast<uintptr_t>(g_binding.game) : 0;
}

void TraceHoneyPrepare(uintptr_t push, uintptr_t caller, uintptr_t checked_caller) {
    if (!g_binding.operations) return;
    const auto& ops = *g_binding.operations;
    uintptr_t groups = 0, destination = 0;
    uint32_t count = 0;
    uint16_t mode = UINT16_MAX;
    if (!ReadField(push, ops.input_count, count) || !count || count > kHoneyScanLimit ||
        !HasNativeType(push, reinterpret_cast<uintptr_t>(g_binding.game), InventoryObject::Push) ||
        !ReadField(push, ops.destination_actor, destination) || !IsHoneyPlayerDestination(destination) ||
        !ReadField(push, ops.input_groups, groups) || !HasAlignedInventorySpan(groups, size_t{count} * ops.group_stride) ||
        !ReadField(push, ops.mode, mode)) return;

    uint32_t remaining = kHoneyScanLimit;
    for (uint32_t i = 0; i < count; ++i) {
        const auto offset = uintptr_t{i} * ops.group_stride;
        uintptr_t items = 0;
        uint32_t item_count = 0, capacity = 0;
        if (!ReadField(groups, offset + ops.group_count, item_count) || item_count > remaining ||
            !ReadField(groups, offset + kGroupCapacity, capacity) || item_count > capacity ||
            !ReadField(groups, offset + ops.group_items, items)) return;
        remaining -= item_count;

        HoneySample sample{};
        if (!FindHoney(items, item_count, sample)) continue;
        if (g_honey_prepare_samples.fetch_add(1, std::memory_order_relaxed) < kHoneyLogLimit) {
            Log("items: Wild Rock Honey prepare item=%u qty=%lld max-stack=%lld mode=%u caller-rva=0x%llX checked-return-rva=0x%llX",
                kHoneyItemId, static_cast<long long>(sample.quantity), static_cast<long long>(sample.stack_size),
                static_cast<unsigned>(mode), HoneyReturnRva(caller), HoneyReturnRva(checked_caller));
        }
        return;
    }
}

ReceiptScope ReadReceiptScope(uintptr_t transaction, uintptr_t caller, uintptr_t game,
                              uintptr_t parent = 0) noexcept {
    if (!caller || !g_binding.operations) return {};
    const auto& ops = *g_binding.operations;
    ReceiptRoute route = ReceiptRoute::None;
    if (caller == g_checked_receipt.catch_return) {
        route = ReceiptRoute::Catch;
    } else if (caller == g_checked_receipt.reorder_return || caller == g_checked_receipt.buy_return) {
        route = ReceiptRoute::Shop;
    } else if (parent && caller == g_checked_receipt.retail.checked_return &&
               (parent == g_checked_receipt.retail.parent_return ||
                parent == g_checked_receipt.retail.wrapped_parent_return)) {
        route = ReceiptRoute::RetailShop;
    } else if (caller == g_checked_receipt.world_timer_return) {
        route = ReceiptRoute::WorldTimer;
    }
    uintptr_t push = 0;
    if (route == ReceiptRoute::None ||
        !ReadField(transaction, g_checked_receipt.fields.push, push) ||
        !HasNativeType(push, game, InventoryObject::Push)) return {};
    if (route == ReceiptRoute::WorldTimer) {
        uint16_t mode = 0;
        if (!ReadField(push, ops.mode, mode) || mode != kWorldTimerMode) return {};
    }
    return {push, route};
}

ReceiptRoute ScopedReceiptRoute(const ReceiptScope& scope, uintptr_t push, uintptr_t caller) noexcept {
    return scope.active && push && scope.push == push && caller == g_checked_receipt.plan_return
        ? scope.route : ReceiptRoute::None;
}

uintptr_t ReadGameReturnCaller(uintptr_t expected) noexcept {
    void* frames[12]{};
    const auto count = CaptureStackBackTrace(0, ARRAYSIZE(frames), frames, nullptr);
    bool matched = false;
    for (USHORT i = 0; i < count; ++i) {
        const auto pc = reinterpret_cast<uintptr_t>(frames[i]);
        if (!ExecutableImageAddress(g_binding.game, pc)) continue;
        if (matched) return pc;
        if (pc != expected) return 0;
        matched = true;
    }
    return 0;
}

RetailFrames ReadRetailShopFrames(const CheckedReceiptBindings::RetailLane& lane, uintptr_t caller,
                                  uintptr_t return_slot) noexcept {
    RetailFrames frames;
    uintptr_t saved = 0;
    if (!caller || caller != lane.checked_return || !lane.submit_return_offset ||
        !ReadField(return_slot, 0, saved) || saved != caller ||
        !ReadField(return_slot, lane.submit_return_offset, frames.submit)) return {};
    if (frames.submit == lane.parent_return) {
        frames.shop = frames.submit;
    } else if (frames.submit == lane.wrapped_submit_return && lane.wrapper_return_offset &&
               ReadField(return_slot, lane.submit_return_offset + lane.wrapper_return_offset, frames.wrapper) &&
               frames.wrapper == lane.wrapped_parent_return) {
        frames.shop = frames.wrapper;
    }
    return frames;
}

__declspec(noinline) uintptr_t __fastcall OnCheckedReceipt(uintptr_t transaction, uint32_t* error) {
    const auto native = g_hooks->checked_receipt.original();
    if (!g_checked_receipt_ready.load(std::memory_order_acquire)) return native(transaction, error);

    const auto incoming_error = GetLastError();
    const auto caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const auto base = reinterpret_cast<uintptr_t>(g_binding.game);
    const auto& ops = *g_binding.operations;
    // Both submissions are shared. Only exact store-purchase returns may admit mode 2.
    RetailFrames frames;
    uintptr_t push = 0;
    uint16_t mode = UINT16_MAX;
    if (ReadField(transaction, g_checked_receipt.fields.push, push) && ReadField(push, ops.mode, mode) &&
        mode == kRetailBuyMode && HasNativeType(push, base, InventoryObject::Push)) {
        frames = ReadRetailShopFrames(g_checked_receipt.retail, caller,
                                      reinterpret_cast<uintptr_t>(_AddressOfReturnAddress()));
        if (g_retail_samples.fetch_add(1, std::memory_order_relaxed) < 20) {
            const auto rva = [base](uintptr_t address) {
                return ExecutableImageAddress(g_binding.game, address) ?
                    static_cast<unsigned long long>(address - base) : 0ull;
            };
            Log("items: retail mode=2 checked=0x%llX submit=0x%llX wrapper=0x%llX admitted=%d",
                rva(caller), rva(frames.submit), rva(frames.wrapper), frames.shop != 0);
        }
    }
    auto scope = ReadReceiptScope(transaction, caller, base, frames.shop);
    scope.checked_push = push;
    scope.checked_caller = caller;
    auto* previous = static_cast<ReceiptScope*>(TlsGetValue(g_checked_receipt_tls));
    const bool previous_active = previous && previous->active;
    if (previous) previous->active = false;
    const bool published = TlsSetValue(g_checked_receipt_tls, &scope) != FALSE;
    __try {
        SetLastError(incoming_error);
        return native(transaction, error);
    } __finally {
        const auto native_error = GetLastError();
        if (published) TlsSetValue(g_checked_receipt_tls, previous);
        if (previous) previous->active = previous_active;
        SetLastError(native_error);
    }
}

bool ReadMoveScope(MoveScope& scope,uintptr_t parent,uintptr_t player,uintptr_t source,uintptr_t destination,
                   uint16_t container,uintptr_t requests,uintptr_t base,uintptr_t caller){
 if(!caller||caller!=g_binding.standalone_move_return||player<kMinimumPointerAddress||source!=player||
    destination<kMinimumPointerAddress||destination==player||container==0xFFFF||
    requests<kMinimumPointerAddress||!HasNativeType(parent,base, InventoryObject::Move))return false;
 __try {
  const auto data=*reinterpret_cast<const uintptr_t*>(requests);const auto count=*reinterpret_cast<const uint32_t*>(requests+8);
  if(data<kMinimumPointerAddress||!count||count>256)return false;
  scope={parent,player,source,destination,requests,data,count,container};return true;
 }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct BorrowedItemPlan {
    void* allocation = nullptr;
    uintptr_t original_groups = 0;
    uintptr_t groups = 0;
    uint32_t scaled_items = 0;
    const char* reason = "plan-unqualified";
};
struct ActiveItemPlan { uintptr_t push; ActiveItemPlan* previous; };

// Current native capacity sums existing quantities and incoming quantities in
// signed qwords, divides by the stack cap, then narrows slot deltas to WORD.
// Validate that arithmetic domain before exposing any enlarged private request.
struct NativeGainDomain {
    uint32_t item_id = 0;
    int64_t incoming = 0;
    int64_t existing = 0;
    int64_t minimum_capacity = 0;
};

bool ValidateNativeGainDomains(const InventoryLayout& layout, const BorrowedItemPlan& plan,
                               const OperationLayout& ops, uint32_t groups_count, uintptr_t destination,
                               const char*& reason,
                               uintptr_t source_actor, uintptr_t sources, uint32_t source_count) {
    constexpr uint64_t kNativeSignedSlotLimit = std::numeric_limits<int16_t>::max();
    const auto positive_sum = [](int64_t& sum, int64_t amount) {
        if (amount < 0 || amount > std::numeric_limits<int64_t>::max() - sum) return false;
        sum += amount; return true;
    };
    const auto slots = [](int64_t amount, int64_t capacity) -> uint64_t {
        return static_cast<uint64_t>(amount / capacity) + (amount % capacity != 0);
    };
    reason = "plan-domain-owner";
    if (!g_binding.owner) return false;
    __try {
        // Same exact actor->inventory-owner resolver that native Plan calls.
        const auto owner = g_binding.owner(destination);
        if (owner < kMinimumPointerAddress) return false;
        const auto containers = *reinterpret_cast<const uintptr_t*>(owner + 0x18);
        const auto containers_count = *reinterpret_cast<const uint32_t*>(owner + 0x20);
        if (!containers_count || containers_count > 256 || containers < kMinimumPointerAddress) return false;
        for (uint32_t g = 0; g < groups_count; ++g) {
            const auto container_key = *reinterpret_cast<const uint16_t*>(plan.groups + uintptr_t{g} * ops.group_stride);
            bool visited = false;
            for (uint32_t h = 0; h < g; ++h)
                if (*reinterpret_cast<const uint16_t*>(plan.groups + uintptr_t{h} * ops.group_stride) == container_key) visited = true;
            if (visited) continue;
            uintptr_t container = 0;
            reason = "plan-domain-container";
            for (uint32_t i = 0; i < containers_count; ++i) {
                const auto candidate = *reinterpret_cast<const uintptr_t*>(containers + uintptr_t{i} * 8);
                if (candidate < kMinimumPointerAddress) return false;
                if (*reinterpret_cast<const uint16_t*>(candidate + 0x10) != container_key) continue;
                if (container) return false;
                container = candidate;
            }
            if (!container) return false;
            if(source_actor){
                // Distinct actors may proxy one effective inventory. Reject a
                // reorder of the same actual container, independent of actor IDs.
                reason="plan-transfer-container-alias";
                const auto source_owner=g_binding.owner(source_actor);
                if(source_owner<kMinimumPointerAddress)return false;
                const auto source_containers=*reinterpret_cast<const uintptr_t*>(source_owner+0x18);
                const auto source_containers_count=*reinterpret_cast<const uint32_t*>(source_owner+0x20);
                if(!source_containers_count||source_containers_count>256||source_containers<kMinimumPointerAddress)return false;
                for(uint32_t j=0;j<source_count;++j){
                    const auto source_key=*reinterpret_cast<const uint16_t*>(sources+uintptr_t{j}*0x28+0x10);
                    uintptr_t source_container=0;
                    for(uint32_t k=0;k<source_containers_count;++k){
                        const auto candidate=*reinterpret_cast<const uintptr_t*>(source_containers+uintptr_t{k}*8);
                        if(candidate<kMinimumPointerAddress)return false;
                        if(*reinterpret_cast<const uint16_t*>(candidate+0x10)==source_key){
                            if(source_container)return false;source_container=candidate;
                        }
                    }
                    if(!source_container||source_container==container)return false;
                }
            }
            // The underlying vector uses full DWORD count/capacity. Native
            // callers later consume signed WORD slots; never accept high-word aliases.
            const auto existing_count = *reinterpret_cast<const uint32_t*>(container + 8);
            const auto existing_capacity = *reinterpret_cast<const uint32_t*>(container + 0xC);
            const auto existing_items = *reinterpret_cast<const uintptr_t*>(container);
            reason = "plan-domain-vector";
            if (existing_count > kNativeSignedSlotLimit || existing_capacity < existing_count ||
                (existing_count && !HasAlignedInventorySpan(existing_items,
                    size_t{existing_count} * layout.item_stride))) return false;
            std::array<NativeGainDomain,256> domains{};
            uint32_t domain_count = 0;
            uint64_t incoming_slots_upper = 0;
            for (uint32_t h = 0; h < groups_count; ++h) {
                const auto group = plan.groups + uintptr_t{h} * ops.group_stride;
                if (*reinterpret_cast<const uint16_t*>(group) != container_key) continue;
                const auto items = *reinterpret_cast<const uintptr_t*>(group + ops.group_items);
                const auto count = *reinterpret_cast<const uint32_t*>(group + ops.group_count);
                for (uint32_t i = 0; i < count; ++i) {
                    const auto item = items + uintptr_t{i} * layout.item_stride;
                    const auto amount = *reinterpret_cast<const int64_t*>(item + layout.item_amount);
                    if (amount <= 0) continue; // Unchanged native removal/error path.
                    const auto key = *reinterpret_cast<const uint16_t*>(item + layout.item_row);
                    MetadataSnapshot metadata{};
                    reason = "plan-domain-metadata";
                    if (!LookupMetadata(layout, key, metadata)) return false;
                    // Zero/negative raw capacities are not a valid positive divisor.
                    // Native special cases do not guarantee an override for them.
                    if (metadata.stack_size <= 0) return false;
                    // For >1, exact native Capacity returns this field unchanged.
                    // Its <=1 special cases can only increase capacity; one is
                    // a conservative lower bound for unchanged singleton inputs.
                    const auto capacity = metadata.stack_size > 1 ? metadata.stack_size : int64_t{1};
                    uint32_t d = 0;
                    while (d < domain_count && domains[d].item_id != metadata.item_id) ++d;
                    if (d == domain_count) {
                        if (domain_count == domains.size()) return false;
                        domains[d].item_id = metadata.item_id;
                        domains[d].minimum_capacity = capacity;
                        ++domain_count;
                    }
                    if (capacity < domains[d].minimum_capacity) domains[d].minimum_capacity = capacity;
                    reason = "plan-domain-incoming-overflow";
                    if (!positive_sum(domains[d].incoming,amount)) return false;
                    const auto added_slots = slots(amount,capacity);
                    reason = "plan-domain-slot-sum";
                    if (added_slots > kNativeSignedSlotLimit - incoming_slots_upper) return false;
                    incoming_slots_upper += added_slots;
                }
            }
            reason = "plan-domain-slot-headroom";
            if (incoming_slots_upper > kNativeSignedSlotLimit - existing_count) return false;
            for (uint32_t i = 0; i < existing_count; ++i) {
                const auto item = existing_items + uintptr_t{i} * layout.item_stride;
                const auto key = *reinterpret_cast<const uint16_t*>(item + layout.item_row);
                const auto amount = *reinterpret_cast<const int64_t*>(item + layout.item_amount);
                if (key == 0xFFFF || amount <= 0) continue;
                MetadataSnapshot metadata{};
                reason = "plan-domain-existing-metadata";
                if (!LookupMetadata(layout, key, metadata)) return false;
                for (uint32_t d = 0; d < domain_count; ++d) if (domains[d].item_id == metadata.item_id) {
                    reason = "plan-domain-existing-overflow";
                    if (!positive_sum(domains[d].existing,amount)) return false;
                }
            }
            for (uint32_t d = 0; d < domain_count; ++d) {
                auto combined = domains[d].existing;
                reason = "plan-domain-combined-overflow";
                if (!positive_sum(combined,domains[d].incoming)) return false;
                reason = "plan-domain-quotient";
                if (slots(combined,domains[d].minimum_capacity) > kNativeSignedSlotLimit) return false;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { reason = "plan-domain-read-exception"; return false; }
}

bool IsItemReceiptMode(uint16_t mode) noexcept {
    // The d228 compact-catalog fixtures cover these loot and purchase modes.
    // Storage routes have their own verified debit and destination witnesses.
    return mode == 0 || mode == 7;
}

bool PrepareBorrowedItemPlan(uintptr_t push, uintptr_t base, uintptr_t player,
                            uintptr_t caller, uintptr_t standalone_caller,
                            double multiplier, BorrowedItemPlan& plan, ReceiptRoute route) {
    plan.reason = "plan-layout";
    if (!g_binding.layout || !g_binding.operations) return false;
    const auto& layout = *g_binding.layout;
    const auto& ops = *g_binding.operations;
    const bool native_receipt = route != ReceiptRoute::None;
    plan.reason = "plan-player";
    if (player < kMinimumPointerAddress || !std::isfinite(multiplier) || multiplier <= 0 || multiplier == 1)
        return false;
    plan.reason = "plan-object-type";
    if (!HasNativeType(push, base, InventoryObject::Push)) return false;
    __try {
        const auto destination_actor=*reinterpret_cast<const uintptr_t*>(push + ops.destination_actor);
        const bool external=destination_actor!=player;
        if(destination_actor<kMinimumPointerAddress){plan.reason="plan-destination";return false;}
        // A nonempty result means this transaction already has a native plan.
        // Never scale committed results or invoke a second destination plan.
        if (*reinterpret_cast<const uint32_t*>(push + ops.planned_count)) {
            plan.reason = "plan-already-built"; return false;
        }
        const auto count = *reinterpret_cast<const uint32_t*>(push + ops.input_count);
        const auto groups = *reinterpret_cast<const uintptr_t*>(push + ops.input_groups);
        plan.reason = "plan-group-bounds";
        constexpr uint32_t kMaxGroups = 64;
        const auto group_bytes = size_t{count} * ops.group_stride;
        if (!count || count > kMaxGroups || !HasAlignedInventorySpan(groups, group_bytes)) return false;
        uintptr_t pop = 0;MoveScope* move=nullptr;
        const auto mode = *reinterpret_cast<const uint16_t*>(push + ops.mode);
        if (native_receipt) {
            plan.reason = "plan-receipt-owner-or-mode";
            const bool storage_mode = mode == 0x18 || mode == 0x37 || mode == 0x38;
            if (external || storage_mode || (route == ReceiptRoute::NativeMode && !IsItemReceiptMode(mode)) ||
                (route == ReceiptRoute::RetailShop && mode != kRetailBuyMode) ||
                (route == ReceiptRoute::WorldTimer && mode != kWorldTimerMode)) return false;
        } else if (mode == 0x37 || mode == 0x38) {
            plan.reason = "plan-transfer-caller";
            if (!caller || caller != standalone_caller) return false;
            if (push <= std::numeric_limits<uintptr_t>::max() - ops.standalone_pop)
                pop = push + ops.standalone_pop;
        } else if (mode == 0x18) {
            plan.reason = "plan-transfer-parent";
            if (caller != g_binding.move_plan_return || push < kMinimumPointerAddress + ops.move_push ||
                !HasNativeType(push - ops.move_push, base, InventoryObject::Move)) return false;
            pop = push - ops.move_push + ops.move_pop;
            if(external){
                plan.reason="plan-external-fallback-scope";
                move=g_move_tls==TLS_OUT_OF_INDEXES?nullptr:static_cast<MoveScope*>(TlsGetValue(g_move_tls));
                if(!move||!move->active||caller!=g_binding.move_plan_return||move->parent!=push - ops.move_push||move->player!=player||
                   move->source!=player||move->destination!=destination_actor)return false;
            }
        }
        if (!pop && !native_receipt) { plan.reason = "plan-not-storage"; return false; }
        if(external&&mode!=0x38&&!(mode==0x18&&move)){plan.reason="plan-external-operation";return false;}
        uintptr_t sources = 0; uint32_t source_count = 0; bool same_actor = false;
        if (pop) {
            plan.reason = "plan-source-type";
            if (!HasNativeType(pop, base, InventoryObject::Pop)) return false;
            const auto source_actor = *reinterpret_cast<const uintptr_t*>(pop + ops.source_actor);
            plan.reason = "plan-source-actor";
            if (source_actor < kMinimumPointerAddress) return false;
            if(external&&source_actor!=player){plan.reason="plan-external-source";return false;}
            same_actor = source_actor == destination_actor;
            sources = *reinterpret_cast<const uintptr_t*>(pop + ops.source_records);
            source_count = *reinterpret_cast<const uint32_t*>(pop + ops.source_count);
            plan.reason = "plan-source-bounds";
            if (!source_count || source_count > 256 ||
                !HasAlignedInventorySpan(sources, size_t{source_count} * 0x28)) return false;
            if(move){
                plan.reason="plan-external-fallback-requests";
                if(source_count!=move->count||*reinterpret_cast<const uintptr_t*>(move->requests)!=move->data||
                   *reinterpret_cast<const uint32_t*>(move->requests+8)!=move->count||
                   std::memcmp(reinterpret_cast<const void*>(sources),reinterpret_cast<const void*>(move->data),size_t{source_count}*0x28))return false;
            }
        }
        // Use the same bounded headers for validation, allocation and copies.
        // Native continues to own the original headers and all their items.
        alignas(kInventoryAlignment) std::array<std::byte, kMaxGroups * kMaxInventoryGroupStride> headers;
        std::memcpy(headers.data(), reinterpret_cast<const void*>(groups), group_bytes);
        const auto original_headers = reinterpret_cast<uintptr_t>(headers.data());
        uint32_t item_count = 0;
        for (uint32_t g = 0; g < count; ++g) {
            const auto group = original_headers + size_t{g} * ops.group_stride;
            const auto key = *reinterpret_cast<const uint16_t*>(group);
            const auto items = *reinterpret_cast<const uintptr_t*>(group + ops.group_items);
            const auto n = *reinterpret_cast<const uint32_t*>(group + ops.group_count);
            const auto capacity = *reinterpret_cast<const uint32_t*>(group + kGroupCapacity);
            plan.reason = "plan-item-bounds";
            if (key == 0xFFFF || !n || n > 256 - item_count || capacity < n ||
                !HasAlignedInventorySpan(items, size_t{n} * layout.item_stride)) return false;
            item_count += n;
            if(move&&key!=move->container){plan.reason="plan-external-fallback-container";return false;}
            if (same_actor) for (uint32_t i = 0; i < source_count; ++i) {
                const auto source_key = *reinterpret_cast<const uint16_t*>(sources + uintptr_t{i} * 0x28 + 0x10);
                plan.reason = "plan-source-container";
                if (source_key == 0xFFFF) return false;
                if (source_key == key) { plan.reason = "same-container"; return false; }
            }
        }
        const auto size = group_bytes + size_t{item_count} * layout.item_stride;
        plan.allocation = HeapAlloc(GetProcessHeap(), 0, size);
        plan.reason = "plan-allocation";
        if (!plan.allocation) return false;
        plan.original_groups = groups;
        plan.groups = reinterpret_cast<uintptr_t>(plan.allocation);
        std::memcpy(plan.allocation, headers.data(), group_bytes);
        auto next = plan.groups + group_bytes;
        for (uint32_t g = 0; g < count; ++g) {
            const auto group = plan.groups + size_t{g} * ops.group_stride;
            const auto original_items = *reinterpret_cast<const uintptr_t*>(group + ops.group_items);
            const auto n = *reinterpret_cast<const uint32_t*>(group + ops.group_count);
            const auto item_bytes = size_t{n} * layout.item_stride;
            std::memcpy(reinterpret_cast<void*>(next), reinterpret_cast<const void*>(original_items), item_bytes);
            *reinterpret_cast<uintptr_t*>(group + ops.group_items) = next;
            *reinterpret_cast<uint32_t*>(group + kGroupCapacity) = n;
            for (uint32_t i = 0; i < n; ++i) {
                const auto item = next + uintptr_t{i} * layout.item_stride;
                const auto amount = *reinterpret_cast<const int64_t*>(item + layout.item_amount);
                if (amount <= 0) continue;
                const auto key = *reinterpret_cast<const uint16_t*>(item + layout.item_row);
                plan.reason = "plan-item-metadata";
                if (key == 0xFFFF) return false;
                MetadataSnapshot metadata{};
                if (!LookupMetadata(layout, key, metadata)) return false;
                if (metadata.stack_size <= 1) continue;
                if (pop) {
                    // Validate ORIGINAL transfer quantities before applying a
                    // destination-only gain. Never change the pending pop list.
                    int64_t source_total = 0, destination_total = 0;
                    plan.reason = "plan-transfer-quantity";
                    for (uint32_t j = 0; j < source_count; ++j) {
                        const auto source = sources + uintptr_t{j} * 0x28;
                        if (*reinterpret_cast<const uint16_t*>(source) != key) continue;
                        const auto q = *reinterpret_cast<const int64_t*>(source + 0x18);
                        if (q <= 0 || q > std::numeric_limits<int64_t>::max() - source_total) return false;
                        source_total += q;
                    }
                    for (uint32_t h = 0; h < count; ++h) {
                        const auto original_group = original_headers + size_t{h} * ops.group_stride;
                        const auto original_array = *reinterpret_cast<const uintptr_t*>(original_group + ops.group_items);
                        const auto original_count = *reinterpret_cast<const uint32_t*>(original_group + ops.group_count);
                        for (uint32_t j = 0; j < original_count; ++j) {
                            const auto original_item = original_array + uintptr_t{j} * layout.item_stride;
                            if (*reinterpret_cast<const uint16_t*>(original_item + layout.item_row) != key) continue;
                            const auto q = *reinterpret_cast<const int64_t*>(original_item + layout.item_amount);
                            if (q <= 0 || q > std::numeric_limits<int64_t>::max() - destination_total) return false;
                            destination_total += q;
                        }
                    }
                    if (!source_total || source_total != destination_total) return false;
                }
                // Use one frozen configuration value for the entire transaction.
                // Refuse overflow instead of saturating an enormous native request.
                plan.reason = "plan-quantity-range";
                int64_t target = amount;
                if (!psm::items::TryScaleDecimalQuantity(amount,multiplier,target)) return false;
                if (target == amount) continue;
                *reinterpret_cast<int64_t*>(item + layout.item_amount) = target;
                ++plan.scaled_items;
            }
            next += item_bytes;
        }
        if (plan.scaled_items && !ValidateNativeGainDomains(layout, plan, ops, count, destination_actor,
                plan.reason, external ? player : 0, sources, source_count)) return false;
        plan.reason = plan.scaled_items ? "plan-input-scaled" : "plan-input-unchanged";
        return plan.scaled_items != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { plan.reason = "plan-input-read-exception"; return false; }
}


uintptr_t ReadPlanPlayer(uintptr_t push, uintptr_t caller, bool native_receipt = false) noexcept {
    const auto base = reinterpret_cast<uintptr_t>(g_binding.game);
    if (!g_binding.operations) return 0;
    const auto& ops = *g_binding.operations;
    if (native_receipt) {
        uintptr_t destination = 0;
        ControlledActor player{};
        return ReadField(push, ops.destination_actor, destination) && ReadControlledActorMatch(destination, player)
            ? destination : 0;
    }
    if (!HasNativeType(push, base, InventoryObject::Push)) {
        return ReadInventoryPlayer();
    }
    uint16_t mode = 0;
    if (!ReadField(push, ops.mode, mode)) {
        return ReadInventoryPlayer();
    }
    uintptr_t pop = 0;
    if (caller == g_binding.standalone_plan_return && (mode == 0x37 || mode == 0x38)) {
        if (push <= std::numeric_limits<uintptr_t>::max() - ops.standalone_pop)
            pop = push + ops.standalone_pop;
    } else if (caller == g_binding.move_plan_return && mode == 0x18 &&
               push >= kMinimumPointerAddress + ops.move_push &&
               HasNativeType(push - ops.move_push, base, InventoryObject::Move)) {
        pop = push - ops.move_push + ops.move_pop;
    }
    if (!HasNativeType(pop, base, InventoryObject::Pop)) {
        return ReadInventoryPlayer();
    }

    uintptr_t destination = 0;
    uintptr_t source = 0;
    ControlledActor player{};
    if (ReadField(push, ops.destination_actor, destination) && ReadControlledActorMatch(destination, player)) {
        return destination;
    }
    if (ReadField(pop, ops.source_actor, source) && ReadControlledActorMatch(source, player)) {
        return source;
    }
    return player.actor;
}

uintptr_t RunMoveParent(uintptr_t parent, uint32_t* error, uintptr_t source,
                        uintptr_t destination, uint16_t container, uintptr_t requests,
                        uint8_t option, uintptr_t context, uintptr_t caller,
                        NativeMoveParent native) {
    const auto incoming_error = GetLastError();
    auto* previous = static_cast<MoveScope*>(TlsGetValue(g_move_tls));
    const bool previous_active = previous && previous->active;
    if (previous) previous->active = false;

    MoveScope scope;
    const auto player = ReadInventoryPlayer(source);
    const bool valid = ReadMoveScope(scope, parent, player, source, destination,
        container, requests, reinterpret_cast<uintptr_t>(g_binding.game), caller);
    if (g_move_observations.fetch_add(1, std::memory_order_relaxed) < 12) {
        Log("items: move observed caller-verified=%d player-bound=%d source-player=%d destination-player=%d scope=%d",
            caller == g_binding.standalone_move_return, player != 0, player && source == player,
            player && destination == player, valid);
    }
    const bool published = TlsSetValue(g_move_tls, valid ? &scope : nullptr) != 0;
    uintptr_t result = 0;
    __try {
        SetLastError(incoming_error);
        result = native(parent, error, source, destination, container, requests, option, context);
    } __finally {
        const auto native_error = GetLastError();
        if (published) TlsSetValue(g_move_tls, previous);
        if (previous) previous->active = previous_active;
        SetLastError(native_error);
    }
    return result;
}

__declspec(noinline) uintptr_t __fastcall OnMoveParent(
    uintptr_t parent, uint32_t* error, uintptr_t source, uintptr_t destination,
    uint16_t container, uintptr_t requests, uint8_t option, uintptr_t context) {
    const auto native = g_hooks->move.original();
    if (!g_ready.load(std::memory_order_acquire)) {
        return native(parent, error, source, destination, container, requests, option, context);
    }
    return RunMoveParent(parent, error, source, destination, container, requests, option,
                         context, reinterpret_cast<uintptr_t>(_ReturnAddress()), native);
}

uintptr_t RunPlan(uintptr_t push, uint32_t* error, uintptr_t caller,
                  double multiplier, NativeItemPlanner native, ReceiptRoute route) {
    const auto incoming_error = GetLastError();
    if (!g_binding.operations) return native(push, error);
    const auto& ops = *g_binding.operations;
    const bool native_receipt = route != ReceiptRoute::None;
    const auto sample_index = static_cast<size_t>(route);
    const auto* route_name = route == ReceiptRoute::Catch ? "catch" : route == ReceiptRoute::Shop ? "shop" :
        route == ReceiptRoute::DirectShop ? "shop-direct" : route == ReceiptRoute::RetailShop ? "shop-retail" :
        route == ReceiptRoute::WorldTimer ? "world-timer" : native_receipt ? "receipt" :
        caller == g_binding.move_plan_return ? "move" : "standalone";
    auto* previous = static_cast<ActiveItemPlan*>(TlsGetValue(g_plan_tls));
    for (auto* active = previous; active; active = active->previous) {
        if (active->push == push) {
            SetLastError(incoming_error);
            return native(push, error);
        }
    }
    ActiveItemPlan active{push, previous};
    if (!TlsSetValue(g_plan_tls, &active)) {
        SetLastError(incoming_error);
        return native(push, error);
    }

    BorrowedItemPlan plan;
    bool substituted = false;
    uintptr_t result = 0;
    __try {
        const auto player = ReadPlanPlayer(push, caller, native_receipt);
        const auto base = reinterpret_cast<uintptr_t>(g_binding.game);
        const bool prepared = PrepareBorrowedItemPlan(push, base, player, caller,
            g_binding.standalone_plan_return, multiplier, plan, route);
        if (prepared && ReadPlanPlayer(push, caller, native_receipt) == player) {
            __try {
                auto** field = reinterpret_cast<void**>(push + ops.input_groups);
                substituted = InterlockedCompareExchangePointer(field, reinterpret_cast<void*>(plan.groups),
                    reinterpret_cast<void*>(plan.original_groups)) == reinterpret_cast<void*>(plan.original_groups);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                substituted = false;
            }
        }
        if (substituted && g_plan_samples[sample_index].fetch_add(1, std::memory_order_relaxed) < 32) {
            if (native_receipt) {
                uint16_t mode = UINT16_MAX;
                ReadField(push, ops.mode, mode);
                Log("items: native receipt preplan route=%s mode=%u scaled-items=%u multiplier=%.6g; original spend quantities",
                    route_name, static_cast<unsigned>(mode), plan.scaled_items, multiplier);
            } else {
                Log("items: storage preplan scaled-items=%u multiplier=%.6g; original source quantities",
                    plan.scaled_items, multiplier);
            }
        } else if (!substituted && g_plan_rejections[sample_index].fetch_add(1, std::memory_order_relaxed) < 24) {
            Log("items: plan unchanged route=%s reason=%s scaled-items=%u",
                route_name,
                !player ? "controlled-actor-unavailable" : prepared ? "plan-not-substituted" : plan.reason,
                plan.scaled_items);
        }
        SetLastError(incoming_error);
        result = native(push, error);
    } __finally {
        const auto native_error = GetLastError();
        if (substituted) {
            InterlockedCompareExchangePointer(reinterpret_cast<void**>(push + ops.input_groups),
                reinterpret_cast<void*>(plan.original_groups), reinterpret_cast<void*>(plan.groups));
        }
        if (plan.allocation) HeapFree(GetProcessHeap(), 0, plan.allocation);
        TlsSetValue(g_plan_tls, previous);
        SetLastError(native_error);
    }
    return result;
}

uintptr_t NativeBranch(HMODULE game, uintptr_t site, uint8_t opcode) noexcept;

bool IsNativeReceiptCall(uintptr_t push, uintptr_t caller, uint16_t& mode) noexcept {
    const auto game = g_binding.game;
    const auto base = reinterpret_cast<uintptr_t>(game);
    if (!g_binding.operations || !HasNativeType(push, base, InventoryObject::Push) ||
        !ReadField(push, g_binding.operations->mode, mode) || !IsItemReceiptMode(mode) || caller < 5 ||
        !ExecutableImageAddress(game, caller)) return false;

    const auto call = caller - 5;
    DWORD64 image = 0;
    const auto* owner = RtlLookupFunctionEntry(call, &image, nullptr);
    return owner && image == base && call >= image + owner->BeginAddress &&
           caller < image + owner->EndAddress && NativeBranch(game, call, 0xe8) == g_binding.plan;
}

bool IsDirectShopCall(uintptr_t caller) noexcept {
    if (!g_direct_shop_ready.load(std::memory_order_acquire)) return false;

    const DirectShopLane* lane = nullptr;
    for (const auto& candidate : g_direct_shop_lanes) {
        if (caller == candidate.plan_return) {
            lane = &candidate;
            break;
        }
    }
    if (!lane) return false;

    // The buy worker is also used by unrelated transactions. The first two
    // game-image return PCs must be the verified planner and shop caller.
    const bool matched = MatchesDirectShopFrames(*lane, caller, ReadGameReturnCaller(caller));
    if (!matched && g_direct_shop_unmatched.fetch_add(1, std::memory_order_relaxed) < 8) {
        Log("items: shop-direct candidate kept native input because the parent call did not match");
    }
    return matched;
}

__declspec(noinline) uintptr_t __fastcall OnPlan(uintptr_t push, uint32_t* error) {
    const auto native = g_hooks->plan.original();
    if (!g_ready.load(std::memory_order_acquire)) return native(push, error);

    const auto incoming_error = GetLastError();
    const auto caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const bool storage = caller == g_binding.standalone_plan_return || caller == g_binding.move_plan_return;
    uint16_t mode = UINT16_MAX;
    auto route = ReceiptRoute::None;
    uintptr_t checked_caller = 0;
    if (!storage && g_checked_receipt_ready.load(std::memory_order_acquire)) {
        const auto* scope = static_cast<const ReceiptScope*>(TlsGetValue(g_checked_receipt_tls));
        if (scope) {
            route = ScopedReceiptRoute(*scope, push, caller);
            if (scope->active && scope->checked_push == push && caller == g_checked_receipt.plan_return) {
                checked_caller = scope->checked_caller;
            }
        }
    }
    if (g_honey_prepare_samples.load(std::memory_order_relaxed) < kHoneyLogLimit) {
        const auto fp = _mm_getcsr();
        try {
            TraceHoneyPrepare(push, caller, checked_caller);
        } catch (...) {
            // A diagnostic failure must not interrupt native planning.
        }
        _mm_setcsr(fp);
        SetLastError(incoming_error);
    }
    if (!storage && route == ReceiptRoute::None && IsDirectShopCall(caller)) {
        route = ReceiptRoute::DirectShop;
    }
    if (!storage && route == ReceiptRoute::None && g_receipt_ready.load(std::memory_order_acquire) &&
        IsNativeReceiptCall(push, caller, mode)) {
        route = ReceiptRoute::NativeMode;
    }
    if (!storage && route == ReceiptRoute::None) {
        if (g_unknown_plan_callers.fetch_add(1, std::memory_order_relaxed) < 24) {
            const auto native_rva = ExecutableImageAddress(g_binding.game, caller) ?
                caller - reinterpret_cast<uintptr_t>(g_binding.game) : 0;
            Log("items: planner kept native input mode=%u native-rva=0x%llX",
                static_cast<unsigned>(mode), static_cast<unsigned long long>(native_rva));
        }
        SetLastError(incoming_error);
        return native(push, error);
    }
    const auto config = GetConfig();
    SetLastError(incoming_error);
    if (!config.general.enabled || config.items.gain_multiplier == 1.0) return native(push, error);
    return RunPlan(push, error, caller, config.items.gain_multiplier, native, route);
}

uintptr_t NativeBranch(HMODULE game, uintptr_t site, uint8_t opcode) noexcept {
    uint8_t actual = 0;
    int32_t relative = 0;
    if (!ExecutableImageAddress(game, site) || !ExecutableImageAddress(game, site + 4) ||
        !ReadField(site, 0, actual) ||
        actual != opcode || !ReadField(site, 1, relative)) {
        return 0;
    }
    const auto address = static_cast<uintptr_t>(static_cast<int64_t>(site) + 5 + relative);
    return ExecutableImageAddress(game, address) ? address : 0;
}

bool VerifiesCall(HMODULE game, uintptr_t owner, uintptr_t call, uintptr_t callee,
                  bool follow = true) noexcept {
    if (!callee || !InsideNativeFunction(game, owner, call) ||
        !InsideNativeFunction(game, owner, call + 5)) {
        return false;
    }
    auto target = NativeBranch(game, call, 0xe8);
    for (unsigned step = 0; follow && step < 4 && target && target != callee; ++step) {
        target = NativeBranch(game, target, 0xe9);
    }
    return target == callee;
}

bool IsInventoryHost(HMODULE game) noexcept {
    wchar_t path[32768];
    const auto length = GetModuleFileNameW(game, path, ARRAYSIZE(path));
    if (!game || !length || length >= ARRAYSIZE(path)) return false;
    const wchar_t* name = path;
    for (DWORD i = 0; i < length; ++i) {
        if (path[i] == L'\\' || path[i] == L'/') name = path + i + 1;
    }
    if (CompareStringOrdinal(name, -1, L"CrimsonDesert.exe", -1, TRUE) != CSTR_EQUAL) {
        return false;
    }

    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 pe{};
    const auto base = reinterpret_cast<uintptr_t>(game);
    if (!ReadField(base, 0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < static_cast<LONG>(sizeof dos) || !ReadField(base, dos.e_lfanew, pe) ||
        pe.Signature != IMAGE_NT_SIGNATURE || pe.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        pe.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;

    return cdal_build_matched() != 0;
}

// GetHolder is a callee, never a PSM hook site. Keep calling its public
// entry through CDAL. A saved original alone cannot establish who owns it.
bool IsKaehoticHolder(const cdal_hook_info& hook, uintptr_t entry) noexcept {
    return hook.target == entry && hook.id == ids::Inventory::GetHolder &&
        hook.kind == CDAL_HOOK_FUNCTION && hook.handle && hook.chain_index == 0 &&
        hook.owner && std::strcmp(hook.owner, "Kaehotic Creation") == 0 &&
        hook.foreign && !*hook.foreign;
}

bool SharedHolderVerified(uintptr_t entry, std::span<const uint8_t> original) noexcept {
    if (entry != cdal::address(ids::Inventory::GetHolder) ||
        !StockDataMatches(entry, original.data(), original.size())) return false;

    // Only the entry may be shared. Reject other chain members, patches,
    // mid hooks and changes elsewhere, including abandoned CDAL sites.
    constexpr size_t entry_window = 16;
    std::array<uint8_t, 256> scratch{};
    uint32_t head = 0, tail = 0;
    if (original.size() <= entry_window || original.size() > scratch.size() ||
        cdal_read_original(entry, scratch.data(), 1, &head) != CDAL_OK || !head ||
        cdal_read_original(entry + entry_window, scratch.data(), original.size() - entry_window,
                           &tail) != CDAL_OK || tail) return false;

    // Another plugin may be registering unrelated sites during startup.
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const auto count = cdal_hook_count();
        bool found = false, valid = true;
        for (uint32_t i = 0; i < count; ++i) {
            cdal_hook_info hook{};
            hook.struct_size = sizeof hook;
            if (cdal_hook_at(i, &hook) != CDAL_OK) { valid = false; break; }
            if (hook.target < entry || hook.target - entry >= original.size()) continue;
            if (found || !IsKaehoticHolder(hook, entry)) { valid = false; break; }
            found = true;
        }
        if (count == cdal_hook_count()) return found && valid;
    }
    return false;
}

bool MatchesLiveCodeBlock(HMODULE game, uintptr_t owner, uintptr_t block,
                          contract::CodeShape shape, uint32_t public_id = 0) noexcept {
    if (!owner || !block || !shape.size) return false;
    const auto tail = block + shape.size - 1;
    DWORD64 image = 0;
    const auto* extent = RtlLookupFunctionEntry(block, &image, nullptr);
    if (!extent || image != reinterpret_cast<uintptr_t>(game) ||
        image + extent->BeginAddress != block || image + extent->EndAddress != tail + 1 ||
        !InsideNativeFunction(game, owner, block) || !ExecutableImageAddress(game, tail)) return false;

    // All these .pdata spans were checked for image relocations offline.
    // Only a full, stock GetHolder behind a verified CDAL chain may be shared.
    bool shared = false;
    std::uint64_t hash = 14695981039346656037ull;
    std::array<std::uint8_t, 256> bytes{};
    for (std::uint32_t offset = 0; offset < shape.size;) {
        const auto count = (std::min)(static_cast<size_t>(shape.size - offset), bytes.size());
        std::uint32_t changed = 0;
        if (cdal_read_original(block + offset, bytes.data(), count, &changed) != CDAL_OK) return false;
        if (changed) {
            if (public_id != ids::Inventory::GetHolder || block != owner ||
                offset != 0 || count != shape.size) return false;
            shared = true;
        }
        for (const auto byte : std::span{bytes}.first(count)) {
            hash = (hash ^ byte) * 1099511628211ull;
        }
        offset += static_cast<std::uint32_t>(count);
    }
    if (hash != shape.fnv1a) return false;
    if (shared) {
        if (!SharedHolderVerified(block, std::span{bytes}.first(shape.size))) {
            Log("items: GetHolder sharing refused, CDAL ownership or original span did not verify");
            return false;
        }
        static std::atomic<bool> reported{false};
        if (!reported.exchange(true)) Log("items: shared GetHolder verified through CDAL (Kaehotic Creation)");
    }
    return true;
}

bool VerifyCodeBlock(HMODULE game, uintptr_t owner, uintptr_t block,
                     contract::CodeShape shape, uint32_t public_id = 0) noexcept {
    return block && StockCodeMatches(block) && MatchesLiveCodeBlock(game, owner, block, shape, public_id);
}

uintptr_t ExactInventoryAddress(uint32_t id) noexcept {
    return cdal_build_supports(id, 0) ? cdal::address(id) : 0;
}

uintptr_t ResolvePublicOwner(HMODULE game, contract::Build build, std::uint32_t id,
                            contract::CodeShape* matched = nullptr) noexcept {
    for (const auto& owner : contract::kOwners) {
        if (owner.id != id) continue;
        const auto entry = ExactInventoryAddress(id);
        const auto shape = owner.body.For(build);
        if (!VerifyCodeBlock(game, entry, entry, shape, id)) return 0;
        if (matched) *matched = shape;
        return entry;
    }
    return 0;
}

uintptr_t VerifyCallSite(HMODULE game, uintptr_t owner, uintptr_t site, uintptr_t callee,
                         bool via_thunk = false) noexcept {
    if (!callee || !InsideNativeFunction(game, owner, site) || !InsideNativeFunction(game, owner, site + 5) ||
        !StockCodeMatches(site)) return 0;

    const auto target = NativeBranch(game, site, 0xe8);
    if (target == callee) return site;
    return via_thunk && target && StockCodeMatches(target) &&
        NativeBranch(game, target, 0xe9) == callee ? site : 0;
}

uintptr_t VerifyPublicCall(HMODULE game, uintptr_t owner, uint32_t site_id, uintptr_t callee) noexcept {
    return VerifyCallSite(game, owner, ExactInventoryAddress(site_id), callee);
}

// Unpublished witnesses remain offsets from independently verified public owners.
uintptr_t ResolveCall(HMODULE game, uintptr_t owner, uintptr_t offset, uintptr_t callee,
                      bool via_thunk = false) noexcept {
    return VerifyCallSite(game, owner, owner + offset, callee, via_thunk);
}

bool MatchesCallBytes(HMODULE game, uintptr_t owner, uintptr_t start,
                      std::span<const std::uint8_t> expected) noexcept {
    std::array<std::uint8_t, 16> actual{};
    uint32_t changed = 0;
    return !expected.empty() && expected.size() <= actual.size() &&
        InsideNativeFunction(game, owner, start) &&
        InsideNativeFunction(game, owner, start + expected.size() - 1) &&
        StockCodeMatches(start) &&
        cdal_read_original(start, actual.data(), expected.size(), &changed) == CDAL_OK && !changed &&
        std::memcmp(expected.data(), actual.data(), expected.size()) == 0;
}

bool VerifyShortBranchTo(HMODULE game, uintptr_t owner, uintptr_t branch,
                         uint8_t opcode, uintptr_t target) noexcept {
    const auto delta = static_cast<int64_t>(target) - static_cast<int64_t>(branch + 2);
    if (delta < INT8_MIN || delta > INT8_MAX || !InsideNativeFunction(game, owner, target)) return false;
    return MatchesCallBytes(game, owner, branch, std::array{opcode, static_cast<uint8_t>(delta)});
}

DirectShopLane ResolveDirectShopLane(std::uint32_t worker_id, std::uint32_t parent_id,
                                    std::uint32_t plan_id, std::uint32_t delivery_id,
                                    std::uint32_t dispatch_id, uintptr_t apply) noexcept {
    const auto game = g_binding.game;
    const auto worker = ResolvePublicOwner(game, g_binding.build, worker_id);
    const auto parent = ExactInventoryAddress(parent_id);
    if (!InsideNativeFunction(game, parent, parent) || !StockCodeMatches(parent)) return {};
    const auto plan = VerifyPublicCall(game, worker, plan_id, g_binding.plan);
    const auto delivery = VerifyPublicCall(game, worker, delivery_id, apply);
    const auto dispatch = VerifyPublicCall(game, parent, dispatch_id, worker);
    constexpr std::array<uint8_t, 5> plan_result{0x8b, 0x08, 0x85, 0xc9, 0x75};
    constexpr std::array<uint8_t, 5> delivery_result{0x8b, 0x18, 0x85, 0xdb, 0x75};
    constexpr std::array<uint8_t, 10> reorder_arguments{0x48, 0x8d, 0x95, 0xd0, 0, 0, 0, 0x49, 0x8b, 0xcd};
    constexpr std::array<uint8_t, 8> buy_arguments{0x48, 0x8d, 0x55, 0x80, 0x48, 0x8b, 0x4d, 0xf0};
    constexpr std::array<uint8_t, 6> reorder_result{0x8b, 0x00, 0x85, 0xc0, 0x74, 0x29};
    constexpr std::array<uint8_t, 6> buy_result{0x8b, 0x00, 0x85, 0xc0, 0x0f, 0x84};
    const bool reorder = dispatch_id == ids::DirectShop::DispatchReorder_ExecuteCall;
    const auto arguments = reorder ? std::span<const uint8_t>{reorder_arguments}
                                   : std::span<const uint8_t>{buy_arguments};
    if (!plan || !delivery || !dispatch || plan >= delivery ||
        !MatchesCallBytes(game, worker, plan + 5, plan_result) ||
        !MatchesCallBytes(game, worker, delivery + 5, delivery_result) ||
        !MatchesCallBytes(game, parent, dispatch - arguments.size(), arguments) ||
        !MatchesCallBytes(game, parent, dispatch + 5, reorder ? reorder_result : buy_result)) return {};
    return {plan + 5, dispatch + 5};
}

bool VerifyStorageOperands(HMODULE game, uintptr_t plan, uintptr_t move, uintptr_t standalone,
                           uintptr_t debit, const OperationLayout& ops) noexcept {
    if (ops.destination_actor > INT8_MAX || ops.input_groups > INT8_MAX || ops.input_count > INT8_MAX ||
        ops.planned_count > INT8_MAX || ops.mode > INT8_MAX || ops.move_pop > INT8_MAX ||
        ops.group_items > INT8_MAX || ops.group_count > INT8_MAX) return false;

    const std::array<uint8_t, 4> input_count{0x83, 0x79, static_cast<uint8_t>(ops.input_count), 0};
    const std::array<uint8_t, 4> destination{0x48, 0x8b, 0x49, static_cast<uint8_t>(ops.destination_actor)};
    const std::array<uint8_t, 4> mode{0x0f, 0xb7, 0x47, static_cast<uint8_t>(ops.mode)};
    const std::array<uint8_t, 4> groups{0x48, 0x8b, 0x5f, static_cast<uint8_t>(ops.input_groups)};
    const std::array<uint8_t, 4> item_pointer{0x48, 0x8b, 0x4b, static_cast<uint8_t>(ops.group_items)};
    const std::array<uint8_t, 3> item_count{0x8b, 0x4b, static_cast<uint8_t>(ops.group_count)};
    const std::array<uint8_t, 4> next_group{0x48, 0x83, 0xc3, static_cast<uint8_t>(ops.group_stride)};
    const std::array<uint8_t, 4> planned_count{0x83, 0x7f, static_cast<uint8_t>(ops.planned_count), 0};
    const std::array<uint8_t, 5> move_pop{0x49, 0x8d, 0x4c, 0x24, static_cast<uint8_t>(ops.move_pop)};
    std::array<uint8_t, 7> move_push{0x48, 0x8d, 0x98};
    std::array<uint8_t, 7> standalone_pop{0x48, 0x8d, 0x8f};
    const auto move_displacement = static_cast<uint32_t>(ops.move_push);
    const auto standalone_displacement = static_cast<uint32_t>(ops.standalone_pop);
    std::memcpy(move_push.data() + 3, &move_displacement, sizeof move_displacement);
    std::memcpy(standalone_pop.data() + 3, &standalone_displacement, sizeof standalone_displacement);

    // These private witnesses sit inside the verified planner and storage owners.
    return MatchesCallBytes(game, plan, plan + 0x16, input_count) &&
        MatchesCallBytes(game, plan, plan + 0x26, destination) &&
        MatchesCallBytes(game, plan, plan + 0x48, mode) &&
        MatchesCallBytes(game, plan, plan + 0x6d, groups) &&
        MatchesCallBytes(game, plan, plan + 0x90, item_pointer) &&
        MatchesCallBytes(game, plan, plan + 0xb5, item_count) &&
        MatchesCallBytes(game, plan, plan + 0xd7, next_group) &&
        MatchesCallBytes(game, plan, plan + 0xe0, planned_count) &&
        MatchesCallBytes(game, move, move + 0xe8, move_pop) &&
        MatchesCallBytes(game, move, move + 0x263, move_push) &&
        MatchesCallBytes(game, standalone, debit - 14, standalone_pop);
}

bool VerifyRemovalPlanner(HMODULE game, uintptr_t planner, const OperationLayout& ops) noexcept {
    // This private planner borrows the pop request descriptor and resolves its
    // actor's holder before forming the separate native removal plan.
    if (ops.source_actor > INT8_MAX || ops.source_records > INT8_MAX ||
        ops.source_count > INT8_MAX || !InsideNativeFunction(game, planner, planner)) return false;
    const auto actor = static_cast<uint8_t>(ops.source_actor);
    const auto records = static_cast<uint8_t>(ops.source_records);
    const auto count = static_cast<uint8_t>(ops.source_count);
    const std::array<uint8_t, 4> actor_load{0x48, 0x8b, 0x49, actor};
    const std::array<uint8_t, 11> descriptor{0x48, 0x8b, 0x47, records, 0x48, 0x89, 0x45, 0xf0,
        0x8b, 0x47, count};
    const auto holder = ResolvePublicOwner(game, g_binding.build, ids::Inventory::GetHolder);
    return MatchesCallBytes(game, planner, planner + 0x45, actor_load) &&
        ResolveCall(game, planner, 0x49, holder) &&
        MatchesCallBytes(game, planner, planner + 0x69, descriptor);
}

uintptr_t ResolveCheckedReceipt(CheckedReceiptBindings& result, ReceiptLayout fields) noexcept {
    const auto game = g_binding.game;
    const auto build = g_binding.build;
    const auto transaction = ExactInventoryAddress(ids::InventoryReceipt::PrepareCheckedTransaction);
    if (!InsideNativeFunction(game, transaction, transaction) || !StockCodeMatches(transaction) ||
        fields.push > INT8_MAX || fields.pop > INT8_MAX) return 0;
    const auto catch_worker = ResolvePublicOwner(game, build, ids::LootCatch::ProcessCatchReceipt);
    const auto reorder = ResolvePublicOwner(game, build, ids::Shop::ProcessReorderReceipt);
    const auto buy = ResolvePublicOwner(game, build, ids::Shop::ProcessBuyReceipt);
    const auto plan_call = VerifyPublicCall(game, transaction,
        ids::InventoryReceipt::PrepareCheckedTransaction_PlanCall, g_binding.plan);
    const auto remove_site = ExactInventoryAddress(ids::InventoryReceipt::PrepareCheckedTransaction_RemovePlanCall);
    const auto remove_planner = NativeBranch(game, remove_site, 0xe8);
    const auto remove_call = VerifyCallSite(game, transaction, remove_site, remove_planner);
    const auto catch_call = VerifyPublicCall(game, catch_worker, ids::LootCatch::ProcessCatchReceipt_CheckedReceiptCall,
        transaction);
    const auto reorder_call = VerifyPublicCall(game, reorder, ids::Shop::ProcessReorderReceipt_CheckedReceiptCall,
        transaction);
    const auto buy_call = VerifyPublicCall(game, buy, ids::Shop::ProcessBuyReceipt_CheckedReceiptCall, transaction);
    if (!plan_call || !remove_call || !catch_call || !reorder_call || !buy_call ||
        !VerifyRemovalPlanner(game, remove_planner, *g_binding.operations)) return 0;

    // Preserve the original transaction in RDI. A successful pop plan reaches
    // the push plan with a shared result slot. A failure returns the native code.
    constexpr std::array<uint8_t, 13> entry_setup{0x48, 0x89, 0x5c, 0x24, 0x18, 0x57, 0x48, 0x83,
        0xec, 0x60, 0x48, 0x8b, 0xda};
    const std::array<uint8_t, 12> pop_arguments{0x48, 0x8b, 0xf9, 0x48, 0x8b, 0x49,
        static_cast<uint8_t>(fields.pop), 0x48, 0x8d, 0x54, 0x24, 0x70};
    const std::array<uint8_t, 9> push_arguments{0x48, 0x8b, 0x4f, static_cast<uint8_t>(fields.push),
        0x48, 0x8d, 0x54, 0x24, 0x70};
    constexpr std::array<uint8_t, 4> result_test{0x8b, 0x00, 0x85, 0xc0};
    constexpr std::array<uint8_t, 13> error_return_value{0x89, 0x03, 0x48, 0x8b, 0xc3, 0x48, 0x8b, 0x9c,
        0x24, 0x80, 0x00, 0x00, 0x00};
    constexpr std::array<uint8_t, 6> error_epilogue{0x48, 0x83, 0xc4, 0x60, 0x5f, 0xc3};
    const auto reject = remove_call + 11;
    const auto quantity = cdal::address(ids::LootCatch::QuantityReady);
    if (!InsideNativeFunction(game, catch_worker, quantity) || !StockCodeMatches(quantity) ||
        !MatchesCallBytes(game, transaction, transaction, entry_setup) ||
        !MatchesCallBytes(game, transaction, remove_call - pop_arguments.size(), pop_arguments) ||
        !MatchesCallBytes(game, transaction, plan_call - push_arguments.size(), push_arguments) ||
        !MatchesCallBytes(game, transaction, remove_call + 5, result_test) ||
        !MatchesCallBytes(game, transaction, plan_call + 5, result_test) ||
        !VerifyShortBranchTo(game, transaction, remove_call + 9, 0x74, plan_call - push_arguments.size()) ||
        !VerifyShortBranchTo(game, transaction, plan_call + 9, 0x75, reject) ||
        !MatchesCallBytes(game, transaction, reject, error_return_value) ||
        !MatchesCallBytes(game, transaction, reject + error_return_value.size(), error_epilogue)) return 0;

    result.plan_return = plan_call + 5;
    result.catch_return = catch_call + 5;
    result.reorder_return = reorder_call + 5;
    result.buy_return = buy_call + 5;
    result.fields = fields;
    return transaction;
}

bool VerifySettlement(HMODULE game, contract::Build build, uintptr_t commit) noexcept {
    const auto pop = ResolvePublicOwner(game, build, ids::InventoryOperation::RemoveSlotRecords);
    const auto push = ResolvePublicOwner(game, build, ids::InventoryTransfer::ApplyInsertRecords);
    const auto debit = VerifyPublicCall(game, commit, ids::RetailShop::CommitPurchase_DebitCall, pop);
    const auto delivery = VerifyPublicCall(game, commit, ids::RetailShop::CommitPurchase_DeliveryCall, push);
    const auto fields = g_checked_receipt.fields;
    const auto planned_count = g_binding.operations->planned_count;
    if (!debit || !delivery || debit >= delivery || fields.push > INT8_MAX ||
        fields.pop > INT8_MAX || planned_count > INT8_MAX) return false;

    // Native debit must succeed before delivery, which consumes the planned
    // records for the push operation of the same transaction.
    const std::array<uint8_t, 12> debit_arguments{0x48, 0x8b, 0x49, static_cast<uint8_t>(fields.pop),
        0x48, 0x8d, 0x94, 0x24, 0xb0, 0, 0, 0};
    const std::array<uint8_t, 8> planned_test{0x48, 0x8b, 0x4f, static_cast<uint8_t>(fields.push),
        0x83, 0x79, static_cast<uint8_t>(planned_count), 0};
    constexpr std::array<uint8_t, 8> result_address{0x48, 0x8d, 0x94, 0x24, 0xb0, 0, 0, 0};
    constexpr std::array<uint8_t, 4> result_test{0x8b, 0x00, 0x85, 0xc0};
    const auto planned = delivery - 18;
    return MatchesCallBytes(game, commit, debit - debit_arguments.size(), debit_arguments) &&
        MatchesCallBytes(game, commit, debit + 5, result_test) &&
        VerifyShortBranchTo(game, commit, debit + 9, 0x74, planned) &&
        MatchesCallBytes(game, commit, planned, planned_test) &&
        VerifyShortBranchTo(game, commit, planned + 8, 0x74, delivery + 11) &&
        MatchesCallBytes(game, commit, delivery - result_address.size(), result_address) &&
        MatchesCallBytes(game, commit, delivery + 5, result_test) &&
        VerifyShortBranchTo(game, commit, delivery + 9, 0x75, debit + 11);
}

uintptr_t ResolveWorldTimerReceipt(uintptr_t checked) noexcept {
    const auto game = g_binding.game;
    const auto build = g_binding.build;
    const auto worker = ResolvePublicOwner(game, build, cdal::ids::WorldPickup::ProcessTimerReceipt);
    const auto commit_worker = ResolvePublicOwner(game, build, cdal::ids::RetailShop::CommitPurchase);
    const auto call = VerifyPublicCall(game, worker, ids::WorldPickup::ProcessTimerReceipt_CheckedReceiptCall, checked);
    const auto commit = VerifyPublicCall(game, worker, ids::WorldPickup::ProcessTimerReceipt_CommitCall, commit_worker);
    if (!call || !commit || call >= commit || !VerifySettlement(game, build, commit_worker)) return 0;

    // Both calls take the same checked transaction in RCX and separate local
    // result slots in RDX. 3999 relocated the transaction and prepare result.
    constexpr std::array<uint8_t, 11> prepare_3850{
        0x48, 0x8d, 0x55, 0x68, 0x48, 0x8b, 0x8d, 0x98, 0x00, 0x00, 0x00
    };
    constexpr std::array<uint8_t, 11> commit_3850{
        0x48, 0x8d, 0x55, 0x84, 0x48, 0x8b, 0x8d, 0x98, 0x00, 0x00, 0x00
    };
    constexpr std::array<uint8_t, 8> prepare_3999{0x48, 0x8d, 0x55, 0x70, 0x48, 0x8b, 0x4d, 0x60};
    constexpr std::array<uint8_t, 8> commit_3999{0x48, 0x8d, 0x55, 0x84, 0x48, 0x8b, 0x4d, 0x60};
    constexpr std::array<uint8_t, 4> result_test{0x8b, 0x00, 0x85, 0xc0};
    const auto same_transaction = [&](std::span<const uint8_t> prepare, std::span<const uint8_t> settle) {
        return MatchesCallBytes(game, worker, call - prepare.size(), prepare) &&
            MatchesCallBytes(game, worker, commit - settle.size(), settle);
    };
    if ((!same_transaction(prepare_3850, commit_3850) && !same_transaction(prepare_3999, commit_3999)) ||
        !MatchesCallBytes(game, worker, call + 5, result_test)) return 0;

    return call + 5;
}

size_t FixedStackReturnOffset(std::span<const uint16_t> codes) noexcept {
    // Supported Windows x64 unwind operations for the verified fixed-RSP workers.
    constexpr unsigned push_nonvolatile = 0, allocate_large = 1, allocate_small = 2, save_nonvolatile = 4;
    size_t offset = sizeof(uintptr_t);
    for (size_t i = 0; i < codes.size(); ++i) {
        const unsigned op = (codes[i] >> 8) & 0xf;
        const unsigned info = codes[i] >> 12;
        switch (op) {
        case push_nonvolatile: offset += sizeof(uintptr_t); break;
        case allocate_small: offset += 8 * (info + 1); break;
        case allocate_large:
            if (info || ++i >= codes.size()) return 0;
            offset += 8 * codes[i];
            break;
        case save_nonvolatile:
            if (++i >= codes.size()) return 0;
            break;
        default: return 0;
        }
    }
    return offset > sizeof(uintptr_t) && offset <= 0x4000 ? offset : 0;
}

size_t ReadFixedStackReturnOffset(uintptr_t worker, uintptr_t continuation) noexcept {
    DWORD64 image = 0;
    const auto* extent = RtlLookupFunctionEntry(continuation, &image, nullptr);
    if (!extent || image != reinterpret_cast<uintptr_t>(g_binding.game) ||
        worker != image + extent->BeginAddress || continuation >= image + extent->EndAddress) return 0;
    std::array<uint8_t, 4> header{};
    std::array<uint16_t, 32> codes{};
    if (!ReadField(image, extent->UnwindData, header) ||
        (header[0] & 7) != 1 || (header[0] & 0x20) || header[3] ||
        header[2] > codes.size() || continuation - worker < header[1]) return 0;
    for (size_t i = 0; i < header[2]; ++i) {
        if (!ReadField(image, extent->UnwindData + header.size() + i * sizeof(uint16_t), codes[i])) return 0;
    }
    return FixedStackReturnOffset(std::span{codes}.first(header[2]));
}

std::array<unsigned long long, 3> HoneyLowerReturns(uintptr_t slot, uintptr_t caller) noexcept {
    std::array<unsigned long long, 3> returns{};
    const auto game = g_binding.game;
    returns[0] = HoneyReturnRva(caller);
    // Follow verified fixed frames or the checked detour's captured caller.
    for (size_t i = 1; i < returns.size() && returns[i - 1]; ++i) {
        if (i == 2 && g_checked_receipt_ready.load(std::memory_order_acquire) &&
            caller == g_checked_receipt.plan_return) {
            // The checked worker may still be inside its unwind prologue here.
            const auto* scope = static_cast<const ReceiptScope*>(TlsGetValue(g_checked_receipt_tls));
            if (scope && scope->active) {
                returns[i] = HoneyReturnRva(scope->checked_caller);
                break;
            }
        }
        DWORD64 image = 0;
        const auto* child = RtlLookupFunctionEntry(caller, &image, nullptr);
        if (!child || image != reinterpret_cast<uintptr_t>(game)) break;
        const auto worker = image + child->BeginAddress;
        const auto offset = ReadFixedStackReturnOffset(worker, caller);
        if (!offset || !ReadField(slot, offset, caller) || !HoneyReturnRva(caller)) break;
        const auto* parent = RtlLookupFunctionEntry(caller - 5, &image, nullptr);
        if (!parent || image != reinterpret_cast<uintptr_t>(game) ||
            !VerifiesCall(game, image + parent->BeginAddress, caller - 5, worker)) break;
        returns[i] = caller - image;
        slot += offset;
    }
    return returns;
}

void OnHoneyLower(cdal_context& ctx) noexcept {
    if (g_honey_lower_samples.load(std::memory_order_relaxed) >= kHoneyLogLimit) return;
    const auto incoming_error = GetLastError();
    const auto fp = _mm_getcsr();
    try {
        uintptr_t items = 0, destination = 0, caller = 0;
        uint32_t count = 0;
        HoneySample sample{};
        // Entry ABI: inventory in RCX, item span in R8 and the return at [RSP].
        if (ReadField(ctx.r8, 8, count) && count && count <= kHoneyScanLimit &&
            ReadField(ctx.r8, 0, items) &&
            ReadField(ctx.rcx, 8, destination) && IsHoneyPlayerDestination(destination) &&
            ReadField(ctx.rsp, 0, caller) && HoneyReturnRva(caller) && FindHoney(items, count, sample) &&
            g_honey_lower_samples.fetch_add(1, std::memory_order_relaxed) < kHoneyLogLimit) {
            const auto returns = HoneyLowerReturns(ctx.rsp, caller);
            Log("items: Wild Rock Honey lower plan item=%u qty=%lld max-stack=%lld caller-rva=0x%llX returns-rva=0x%llX/0x%llX",
                kHoneyItemId, static_cast<long long>(sample.quantity), static_cast<long long>(sample.stack_size),
                returns[0], returns[1], returns[2]);
        }
    } catch (...) {
        // A diagnostic failure must not interrupt native planning.
    }
    _mm_setcsr(fp);
    SetLastError(incoming_error);
}

void InstallHoneyLowerTrace() {
    constexpr auto id = ids::Inventory::PlanAndInsertItems;
    cdal::Feature honey_feature{"PSM", "Wild Rock Honey lower receipt trace"};
    std::string reason;
    if (!honey_feature.require({ids::Inventory::PlanAndInsertItems}, &reason)) {
        Disable(honey_feature, reason);
        return;
    }
    const auto site = ResolvePublicOwner(g_binding.game, g_binding.build, id);
    if (!site || !StockCodeMatches(site)) {
        Disable(honey_feature, "destination planner function extent or live original entry did not verify");
        return;
    }
    g_hooks->honey_lower = cdal::hooks::MidHook::create(id, OnHoneyLower, {"PSM", 0}, &reason);
    if (!g_hooks->honey_lower) {
        Disable(honey_feature, reason);
        return;
    }
    Log("items: Wild Rock Honey lower receipt trace active at game+0x%llX (item=%u, max samples=%u)",
        HoneyReturnRva(site), kHoneyItemId, kHoneyLogLimit);
}

CheckedReceiptBindings::RetailLane ResolveRetailShop(uintptr_t checked) noexcept {
    const auto game = g_binding.game;
    const auto build = g_binding.build;
    const auto buy = ResolvePublicOwner(game, build, cdal::ids::RetailShop::ExecuteBuy);
    const auto submit = ResolvePublicOwner(game, build, cdal::ids::RetailShop::SubmitPurchase);
    const auto commit = ResolvePublicOwner(game, build, cdal::ids::RetailShop::CommitPurchase);
    const auto stock = ResolvePublicOwner(game, build, cdal::ids::RetailShop::UpdateVendorStock);
    const auto submit_call = VerifyPublicCall(game, buy, ids::RetailShop::ExecuteBuy_SubmitCall, submit);
    const auto checked_call = VerifyPublicCall(game, submit, ids::RetailShop::SubmitPurchase_CheckedReceiptCall, checked);
    const auto commit_call = VerifyPublicCall(game, submit, ids::RetailShop::SubmitPurchase_CommitCall, commit);
    const auto stock_call = VerifyPublicCall(game, buy, ids::RetailShop::ExecuteBuy_VendorStockCall, stock);
    // Mode 2, the success-dependent debit and delivery, and the stock update
    // from the unmodified purchase request are covered by these owner bodies.
    // Both calls pass the same transaction from RBP. The exact submit body
    // covers acquisition and release of the planning guard and the separate
    // native lock context before debit and settlement.
    constexpr std::array<uint8_t, 11> transaction_arguments{0x48, 0x8d, 0x94, 0x24, 0xf8, 0, 0, 0,
        0x48, 0x8b, 0xcd};
    if (!submit_call || !checked_call || !commit_call || !stock_call ||
        commit_call <= checked_call || stock_call <= submit_call ||
        !MatchesCallBytes(game, submit, checked_call - transaction_arguments.size(), transaction_arguments) ||
        !MatchesCallBytes(game, submit, commit_call - transaction_arguments.size(), transaction_arguments) ||
        !VerifySettlement(game, build, commit)) return {};

    const auto submit_offset = ReadFixedStackReturnOffset(submit, checked_call + 5);
    if (submit_offset != 0xd0) return {};
    return {checked_call + 5, submit_call + 5, submit_offset};
}

bool ResolveWrappedRetailShop(CheckedReceiptBindings::RetailLane& lane) noexcept {
    const auto game = g_binding.game;
    const auto build = g_binding.build;
    const auto parent = ResolvePublicOwner(game, build, ids::DirectShop::DispatchBuy);
    const auto wrapper = ResolvePublicOwner(game, build, ids::pa::ServerGimmickActorComponent::Slot99_Callee);
    const auto submit = ResolvePublicOwner(game, build, ids::RetailShop::SubmitPurchase);
    const auto stock = ResolvePublicOwner(game, build, ids::RetailShop::UpdateVendorStock);
    const auto buy_call = VerifyPublicCall(game, parent, ids::DirectShop::DispatchBuy_WrappedRetailCall, wrapper);
    const auto submit_call = VerifyPublicCall(game, wrapper, ids::pa::ServerGimmickActorComponent::Slot99_Callee_SubmitCall,
        submit);
    const auto stock_call = VerifyPublicCall(game, parent, ids::DirectShop::DispatchBuy_WrappedRetailStockCall, stock);
    if (!buy_call || !submit_call || !stock_call || stock_call <= buy_call ||
        ReadFixedStackReturnOffset(wrapper, submit_call + 5) != 0x100) return false;
    lane.wrapped_submit_return = submit_call + 5;
    lane.wrapped_parent_return = buy_call + 5;
    lane.wrapper_return_offset = 0x100;
    return true;
}

bool VerifiesCatalog(HMODULE game, uintptr_t instruction, uintptr_t slot) noexcept {
    DWORD32 opcode = 0;
    int32_t relative = 0;
    MEMORY_BASIC_INFORMATION region{};
    return slot && slot % alignof(uintptr_t) == 0 &&
        ExecutableImageAddress(game, instruction) && ReadField(instruction, 0, opcode) &&
        (opcode & 0xffffff) == 0x0d8b48 && ReadField(instruction, 3, relative) &&
        static_cast<uintptr_t>(static_cast<int64_t>(instruction) + 7 + relative) == slot &&
        VirtualQuery(reinterpret_cast<const void*>(slot), &region, sizeof region) &&
        region.AllocationBase == game && region.Type == MEM_IMAGE && region.State == MEM_COMMIT &&
        !(region.Protect & PAGE_GUARD) &&
        ((region.Protect & 0xff) == PAGE_READWRITE || (region.Protect & 0xff) == PAGE_WRITECOPY);
}

bool VerifyCatalogUse(HMODULE game, uintptr_t owner, uintptr_t offset, uintptr_t consumer_delta,
                      uintptr_t catalog, uintptr_t metadata) noexcept {
    const auto load = owner + offset;
    return InsideNativeFunction(game, owner, load) && InsideNativeFunction(game, owner, load + 6) &&
        StockCodeMatches(load) && VerifiesCatalog(game, load, catalog) &&
        ResolveCall(game, owner, offset + consumer_delta, metadata);
}

bool ReadOnlyInventoryTable(HMODULE game, uintptr_t address) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    constexpr auto table_bytes = 2 * sizeof(uintptr_t);
    return game && address % alignof(uintptr_t) == 0 &&
           VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof region) &&
           region.AllocationBase == game && region.Type == MEM_IMAGE && region.State == MEM_COMMIT &&
           region.Protect == PAGE_READONLY && region.RegionSize >= table_bytes &&
           address - reinterpret_cast<uintptr_t>(region.BaseAddress) <= region.RegionSize - table_bytes;
}

// The verified functions load a RIP-relative vtable and store it at offset zero.
uintptr_t ReadStoredVtable(HMODULE game, uintptr_t site) noexcept {
    constexpr std::array<std::uint8_t, 3> lea_rax{0x48, 0x8d, 0x05};
    constexpr std::array<std::uint8_t, 3> mov_rcx_rax{0x48, 0x89, 0x01};
    constexpr std::array<std::uint8_t, 3> lea_rdx{0x48, 0x8d, 0x15};
    constexpr std::array<std::uint8_t, 3> mov_rax_rdx{0x48, 0x89, 0x10};
    std::array<std::uint8_t, 10> bytes{};
    if (!ReadField(site, 0, bytes)) return 0;

    const bool stores_at_rcx = std::equal(lea_rax.begin(), lea_rax.end(), bytes.begin()) &&
        std::equal(mov_rcx_rax.begin(), mov_rcx_rax.end(), bytes.begin() + 7);
    const bool stores_at_rax = std::equal(lea_rdx.begin(), lea_rdx.end(), bytes.begin()) &&
        std::equal(mov_rax_rdx.begin(), mov_rax_rdx.end(), bytes.begin() + 7);
    if (!stores_at_rcx && !stores_at_rax) return 0;

    std::int32_t displacement = 0;
    std::memcpy(&displacement, bytes.data() + 3, sizeof displacement);
    const auto table = static_cast<uintptr_t>(static_cast<int64_t>(site) + 7 + displacement);
    return ReadOnlyInventoryTable(game, table) ? table : 0;
}

uintptr_t ResolveInventoryCallee(HMODULE game, uintptr_t caller, uintptr_t offset,
                                contract::CodeShape shape) noexcept {
    const auto site = caller + offset;
    if (!InsideNativeFunction(game, caller, site) || !StockCodeMatches(site)) return 0;
    const auto entry = NativeBranch(game, site, 0xe8);
    return VerifyCodeBlock(game, entry, entry, shape) ? entry : 0;
}

uintptr_t ResolveItemDestructor(HMODULE game, uintptr_t table,
                                contract::CodeShape deleting_shape, contract::CodeShape body_shape,
                                contract::CodeShape second_slot_shape) noexcept {
    uintptr_t deleting = 0, second = 0;
    if (!ReadField(table, 0, deleting) || !ReadField(table, sizeof(uintptr_t), second) ||
        !VerifyCodeBlock(game, deleting, deleting, deleting_shape) ||
        !VerifyCodeBlock(game, second, second, second_slot_shape)) return 0;

    const auto destroy = ResolveInventoryCallee(game, deleting, 0x0f, body_shape);
    return destroy && ReadStoredVtable(game, destroy + 0x12) == table ? destroy : 0;
}

bool VerifiesMoveLifecycle(HMODULE game, contract::Build build, uintptr_t table,
                           const InventoryObjectTypes& types) noexcept {
    uintptr_t destroy = 0, dispatch = 0;
    // The destructor restores the public move vptr and destroys the verified push and pop subobjects.
    return types.destroy_push && types.destroy_pop && ReadOnlyInventoryTable(game, table) &&
           ReadField(table, 0, destroy) && ReadField(table, sizeof(uintptr_t), dispatch) &&
           MatchesLiveCodeBlock(game, destroy, destroy, contract::kDestroyMove.For(build)) &&
           MatchesLiveCodeBlock(game, dispatch, dispatch, contract::kMoveSecondSlot.For(build)) &&
           ReadStoredVtable(game, destroy + 0x14) == table &&
           NativeBranch(game, destroy + 0x25, 0xe8) == types.destroy_push &&
           NativeBranch(game, destroy + 0x2f, 0xe8) == types.destroy_pop;
}

InventoryObjectTypes ResolveInventoryTypes(HMODULE game, contract::Build build, uintptr_t standalone) noexcept {
    InventoryObjectTypes types{
        cdal::address(ids::pa::ItemPushInventory::vftable),
        cdal::address(ids::pa::ItemPopInventory::vftable),
        cdal::address(ids::pa::MoveItemBehavior_InventoryToOtherInventory::vftable)
    };
    if (types.push == types.pop || types.push == types.move || types.pop == types.move) return {};
    for (const auto table : {types.push, types.pop, types.move}) {
        uintptr_t first = 0, second = 0;
        if (!ReadOnlyInventoryTable(game, table) ||
            !ReadField(table, 0, first) || !ReadField(table, sizeof(uintptr_t), second) ||
            !ExecutableImageAddress(game, first) || !ExecutableImageAddress(game, second)) return {};
    }
    if (build == contract::Build::Steam3850) return types;

    // Corroborate the public identities against the stock factory and lifecycle.
    const auto get_pair = ResolveInventoryCallee(game, standalone, 0x35c, contract::kStorageGetPair.For(build));
    const auto allocate = ResolveInventoryCallee(game, get_pair, 0x26, contract::kStorageAllocatePair.For(build));
    const auto construct = ResolveInventoryCallee(game, allocate, 0x9d, contract::kStorageConstructPair.For(build));
    if (!construct || ReadStoredVtable(game, construct + 0x1b) != types.push ||
        ReadStoredVtable(game, construct + 0x9e) != types.pop) return {};

    types.destroy_push = ResolveItemDestructor(game, types.push, contract::kDeletePush.For(build),
        contract::kDestroyPush.For(build), contract::kPushSecondSlot.For(build));
    types.destroy_pop = ResolveItemDestructor(game, types.pop, contract::kDeletePop.For(build),
        contract::kDestroyPop.For(build), contract::kPopSecondSlot.For(build));
    return VerifiesMoveLifecycle(game, build, types.move, types) ? types : InventoryObjectTypes{};
}

bool ResolveBindings(const InventoryLayout& layout, const OperationLayout& operations, Bindings& result) noexcept {
    const auto game = GetModuleHandleW(nullptr);
    if (!IsInventoryHost(game)) return false;

    // The private storage and borrowing witnesses still need a known code
    // profile. Select it from stock planner code on an exact CDAL match.
    contract::Build build{};
    uintptr_t plan = 0;
    for (const auto profile : {contract::Build::Steam3850, contract::Build::Steam3999,
                               contract::Build::Steam4014, contract::Build::Steam4090}) {
        plan = ResolvePublicOwner(game, profile, ids::InventoryTransfer::PrepareInsertRecords);
        if (plan) {
            build = profile;
            break;
        }
    }
    if (!plan) return false;
    const auto move = ResolvePublicOwner(game, build, ids::InventoryTransfer::DispatchStorageItemMove);
    const auto metadata = ResolvePublicOwner(game, build, cdal::ids::ItemInfo::Lookup);
    const auto catalog = cdal::address(ids::ItemInfoManager::sInstance);
    const auto destination = ResolvePublicOwner(game, build, ids::Inventory::PlanAndInsertItems);
    const auto standalone = ResolvePublicOwner(game, build, ids::InventoryTransfer::ApplyNonType2Branch);
    const auto owner = ResolvePublicOwner(game, build, ids::Inventory::GetHolder);
    const auto insert = ResolvePublicOwner(game, build, ids::Inventory::InsertIntoHolder);
    const auto push = ResolvePublicOwner(game, build, ids::InventoryTransfer::ApplyInsertRecords);
    const auto pop = ResolvePublicOwner(game, build, ids::InventoryOperation::RemoveSlotRecords);
    contract::CodeShape receipt_head{};
    const auto receipt = ResolvePublicOwner(game, build, ids::InventoryBucket::WriteOrMergeItem, &receipt_head);
    constexpr size_t kCatalogLoadToMiddle = 9;
    if (!receipt || receipt_head.size < kCatalogLoadToMiddle) return false;
    const auto receipt_middle = receipt + receipt_head.size;
    const auto middle_shape = contract::kReceiptMiddle.For(build);
    const auto receipt_tail = receipt_middle + middle_shape.size;
    if (!VerifyCodeBlock(game, receipt, receipt_middle, middle_shape) ||
        !VerifyCodeBlock(game, receipt, receipt_tail, contract::kReceiptTail.For(build))) return false;

    const auto move_call = VerifyCallSite(game, standalone,
        cdal::address(ids::InventoryTransfer::ApplyNonType2Branch_MoveDispatchCall), move);
    const auto plan_call = VerifyCallSite(game, standalone,
        cdal::address(ids::InventoryTransfer::ApplyNonType2Branch_PlanCall), plan);
    const auto move_plan_call = VerifyCallSite(game, move,
        cdal::address(ids::InventoryTransfer::DispatchStorageItemMove_PlanCall), plan);
    const auto pop_call = ResolveCall(game, standalone, 0x1962, pop);
    const auto push_call = ResolveCall(game, standalone, 0x197c, push);
    if (!move_call || !plan_call || !move_plan_call || !pop_call || !push_call ||
        !VerifyStorageOperands(game, plan, move, standalone, pop_call, operations) ||
        !(plan_call < pop_call && pop_call < push_call) ||
        !ResolveCall(game, plan, 0x2a, owner) ||
        !ResolveCall(game, plan, 0xc8, destination) ||
        !ResolveCall(game, destination, 0x4a5, insert) ||
        !ResolveCall(game, push, 0x579, receipt, true) ||
        !VerifyCatalogUse(game, destination, 0xae, 7, catalog, metadata) ||
        !VerifyCatalogUse(game, insert, build == contract::Build::Steam3850 ? 0x4ff : 0x503, 7, catalog, metadata) ||
        !VerifyCatalogUse(game, push, 0x1f5, 7, catalog, metadata) ||
        !VerifyCatalogUse(game, receipt, receipt_head.size - kCatalogLoadToMiddle, 18, catalog, metadata)) return false;

    const auto item_types = ResolveInventoryTypes(game, build, standalone);
    if (!item_types.push) {
        Log("items: public push, pop, and move inventory vtables could not be verified");
        return false;
    }
    result = Bindings{
        game, plan, move, plan_call + 5, move_call + 5, move_plan_call + 5, catalog,
        reinterpret_cast<InventoryOwner>(owner), reinterpret_cast<MetadataLookup>(metadata),
        build, item_types, layout, operations
    };
    return true;
}

}  // namespace

bool PackedItemGainAvailable() noexcept {
    return g_ready.load(std::memory_order_acquire) ||
        g_receipt_ready.load(std::memory_order_acquire) ||
        g_checked_receipt_ready.load(std::memory_order_acquire) ||
        g_direct_shop_ready.load(std::memory_order_acquire);
}

void InstallPackedStorage() {
    cdal::Feature storage_feature{"PSM", "Native storage transfer gain"};
    std::string reason;
    if (!storage_feature.require({
        ids::InventoryTransfer::DispatchStorageItemMove, ids::InventoryTransfer::PrepareInsertRecords,
        ids::Inventory::PlanAndInsertItems, ids::Inventory::GetHolder, ids::Inventory::InsertIntoHolder,
        ids::ItemInfo::Lookup, ids::ItemInfoManager::sInstance, ids::ItemInfo::MaxStackCount,
        ids::InventoryItem::Stride, ids::InventoryItem::Row, ids::InventoryItem::Amount,
        ids::ItemPushInventory::DestinationActor, ids::ItemPushInventory::InputGroups,
        ids::ItemPushInventory::InputGroupCount, ids::ItemPushInventory::PlannedRecordCount,
        ids::ItemPushInventory::Mode, ids::ItemPopInventory::SourceActor,
        ids::ItemPopInventory::SourceRecords, ids::ItemPopInventory::SourceRecordCount,
        ids::MoveItemBehavior_InventoryToOtherInventory::PopSubobject,
        ids::MoveItemBehavior_InventoryToOtherInventory::PushSubobject,
        ids::StandaloneStorageTransfer::PopFromPush, ids::InventoryInsertInputGroup::Stride,
        ids::InventoryInsertInputGroup::Items, ids::InventoryInsertInputGroup::ItemCount,
        ids::InventoryTransfer::ApplyNonType2Branch, ids::InventoryOperation::RemoveSlotRecords,
        ids::InventoryTransfer::ApplyInsertRecords, ids::InventoryBucket::WriteOrMergeItem,
        ids::InventoryTransfer::ApplyNonType2Branch_PlanCall,
        ids::InventoryTransfer::ApplyNonType2Branch_MoveDispatchCall,
        ids::InventoryTransfer::DispatchStorageItemMove_PlanCall,
        ids::pa::ItemPushInventory::vftable, ids::pa::ItemPopInventory::vftable,
        ids::pa::MoveItemBehavior_InventoryToOtherInventory::vftable
    }, &reason)) {
        Disable(storage_feature, reason);
        return;
    }
    if (!PackedActorAvailable()) {
        Disable(storage_feature, "the controlled actor authority group is unavailable");
        return;
    }
    const auto layout = ValidateInventoryLayout(
        ExactInventoryOffset(ids::InventoryItem::Stride), ExactInventoryOffset(ids::InventoryItem::Row),
        ExactInventoryOffset(ids::InventoryItem::Amount), ExactInventoryOffset(ids::ItemInfo::MaxStackCount));
    const auto operations = ReadOperationLayout(ExactInventoryOffset);
    if (!layout || !operations) {
        Disable(storage_feature, "public inventory item or operation layout is missing or invalid in the exact CDAL database");
        return;
    }
    if (!ResolveBindings(*layout, *operations, g_binding)) {
        Disable(storage_feature, "storage planner, debit, and catalog contracts could not be verified");
        return;
    }

    g_move_tls = TlsAlloc();
    g_plan_tls = TlsAlloc();
    if (g_move_tls == TLS_OUT_OF_INDEXES || g_plan_tls == TLS_OUT_OF_INDEXES) {
        if (g_move_tls != TLS_OUT_OF_INDEXES) TlsFree(g_move_tls);
        if (g_plan_tls != TLS_OUT_OF_INDEXES) TlsFree(g_plan_tls);
        Disable(storage_feature, "storage transaction scope unavailable");
        return;
    }

    // CDAL may have an in-flight detour during rollback. Keep originals and
    // transaction TLS process-resident once either detour can be reached.
    g_hooks = new HookGroup;
    if (ResolvePublicOwner(g_binding.game, g_binding.build, ids::Inventory::GetHolder) !=
            reinterpret_cast<uintptr_t>(g_binding.owner) ||
        !StockCodeMatches(g_binding.move_parent) ||
        !g_hooks->move.install(ids::InventoryTransfer::DispatchStorageItemMove,
                               &OnMoveParent, {"PSM", 0}, &reason) ||
        !StockCodeMatches(g_binding.plan) ||
        !g_hooks->plan.install(ids::InventoryTransfer::PrepareInsertRecords, &OnPlan, {"PSM", 0}, &reason)) {
        g_hooks->plan.reset();
        g_hooks->move.reset();
        Disable(storage_feature, reason.empty() ? "live original storage entry did not verify" : reason);
        return;
    }
    g_ready.store(true, std::memory_order_release);
    Log("items: CDAL storage planner and native move scope installed");
    Log("items: public push, pop, and move inventory vtables verified");
    Log("items: Wild Rock Honey prepare receipt trace active (item=%u, max samples=%u)",
        kHoneyItemId, kHoneyLogLimit);
    InstallHoneyLowerTrace();
}

void InstallPackedReceipts() {
    cdal::Feature loot_feature{"PSM", "Loot and purchases"};
    std::string reason;
    if (!loot_feature.require({ids::Inventory::GetHolder, ids::Inventory::InsertIntoHolder,
                               ids::InventoryTransfer::PrepareInsertRecords}, &reason)) {
        Disable(loot_feature, reason);
        return;
    }
    if (!g_ready.load(std::memory_order_acquire)) {
        Disable(loot_feature, "the verified native item planner and ownership group is unavailable");
        return;
    }
    g_receipt_ready.store(true, std::memory_order_release);
    Log("items: CDAL native loot and purchase receipt policy enabled");
}

void InstallPackedCheckedReceipts() {
    cdal::Feature checked_receipts_feature{"PSM", "Bug catch and shop delivery contexts"};
    std::string reason;
    if (!checked_receipts_feature.require({
        ids::InventoryReceipt::PrepareCheckedTransaction, ids::InventoryReceipt::PrepareCheckedTransaction_PlanCall,
        ids::InventoryReceipt::PrepareCheckedTransaction_RemovePlanCall,
        ids::InventoryReceipt::PushOperation, ids::InventoryReceipt::PopOperation,
        ids::LootCatch::ProcessCatchReceipt, ids::LootCatch::ProcessCatchReceipt_CheckedReceiptCall,
        ids::Shop::ProcessReorderReceipt, ids::Shop::ProcessReorderReceipt_CheckedReceiptCall,
        ids::Shop::ProcessBuyReceipt, ids::Shop::ProcessBuyReceipt_CheckedReceiptCall,
        ids::LootCatch::QuantityReady, ids::Inventory::GetHolder, ids::Inventory::InsertIntoHolder,
        ids::InventoryTransfer::PrepareInsertRecords
    }, &reason)) {
        Disable(checked_receipts_feature, reason);
        return;
    }
    if (!g_receipt_ready.load(std::memory_order_acquire)) {
        Disable(checked_receipts_feature, "the native destination planner is unavailable");
        return;
    }
    const auto receipt_push = ExactInventoryOffset(ids::InventoryReceipt::PushOperation);
    const auto receipt_pop = ExactInventoryOffset(ids::InventoryReceipt::PopOperation);
    if (!receipt_push || !receipt_pop || !ValidateReceiptLayout({*receipt_push, *receipt_pop})) {
        Disable(checked_receipts_feature, "checked inventory receipt layout is missing or invalid");
        return;
    }
    const auto transaction = ResolveCheckedReceipt(g_checked_receipt, {*receipt_push, *receipt_pop});
    if (!transaction) {
        Disable(checked_receipts_feature, "native catch and shop transaction call graph did not verify");
        return;
    }

    cdal::Feature retail_feature{"PSM", "Retail shop delivery"};
    std::string retail_reason;
    if (retail_feature.require({cdal::ids::RetailShop::ExecuteBuy, cdal::ids::RetailShop::SubmitPurchase,
            ids::RetailShop::SubmitPurchase_CheckedReceiptCall, ids::RetailShop::SubmitPurchase_CommitCall,
            ids::RetailShop::ExecuteBuy_SubmitCall, ids::RetailShop::ExecuteBuy_VendorStockCall,
            ids::RetailShop::CommitPurchase_DebitCall, ids::RetailShop::CommitPurchase_DeliveryCall,
            cdal::ids::InventoryReceipt::PrepareCheckedTransaction, cdal::ids::RetailShop::CommitPurchase, cdal::ids::RetailShop::UpdateVendorStock,
            ids::InventoryOperation::RemoveSlotRecords, ids::InventoryTransfer::ApplyInsertRecords}, &retail_reason)) {
        g_checked_receipt.retail = ResolveRetailShop(transaction);
    }
    if (g_checked_receipt.retail.checked_return) {
        cdal::Feature wrapped_feature{"PSM", "Wrapped retail shop delivery"};
        std::string wrapped_reason;
        if (!wrapped_feature.require({cdal::ids::DirectShop::DispatchBuy, cdal::ids::RetailShop::SubmitPurchase,
                ids::RetailShop::UpdateVendorStock, ids::pa::ServerGimmickActorComponent::Slot99_Callee,
                ids::DirectShop::DispatchBuy_WrappedRetailCall, ids::DirectShop::DispatchBuy_WrappedRetailStockCall,
                ids::pa::ServerGimmickActorComponent::Slot99_Callee_SubmitCall}, &wrapped_reason) ||
            !ResolveWrappedRetailShop(g_checked_receipt.retail)) {
            Disable(wrapped_feature, wrapped_reason.empty() ? "wrapped retail caller or frame did not verify" : wrapped_reason);
        }
    }

    cdal::Feature world_feature{"PSM", "World-timer item gain"};
    std::string world_reason;
    if (world_feature.require({cdal::ids::WorldPickup::ProcessTimerReceipt,
            ids::WorldPickup::ProcessTimerReceipt_CheckedReceiptCall, ids::WorldPickup::ProcessTimerReceipt_CommitCall,
            ids::InventoryReceipt::PrepareCheckedTransaction, ids::RetailShop::CommitPurchase,
            ids::RetailShop::CommitPurchase_DebitCall, ids::RetailShop::CommitPurchase_DeliveryCall,
            ids::InventoryOperation::RemoveSlotRecords,
            ids::InventoryTransfer::ApplyInsertRecords}, &world_reason)) {
        g_checked_receipt.world_timer_return = ResolveWorldTimerReceipt(transaction);
    }

    g_checked_receipt_tls = TlsAlloc();
    if (g_checked_receipt_tls == TLS_OUT_OF_INDEXES) {
        Disable(checked_receipts_feature, "checked receipt scope unavailable");
        return;
    }
    if (ResolvePublicOwner(g_binding.game, g_binding.build, ids::Inventory::GetHolder) !=
            reinterpret_cast<uintptr_t>(g_binding.owner) ||
        !StockCodeMatches(transaction) ||
        !g_hooks->checked_receipt.install(cdal::ids::InventoryReceipt::PrepareCheckedTransaction, &OnCheckedReceipt, {"PSM", 0}, &reason)) {
        TlsFree(g_checked_receipt_tls);
        g_checked_receipt_tls = TLS_OUT_OF_INDEXES;
        Disable(checked_receipts_feature, reason.empty() ? "live original checked receipt entry did not verify" : reason);
        return;
    }
    g_checked_receipt_ready.store(true, std::memory_order_release);
    Log("items: CDAL checked catch and shop receipt contexts installed");
    if (!g_checked_receipt.retail.checked_return) {
        Disable(retail_feature, retail_reason.empty() ? "retail call graph or submit frame did not verify" : retail_reason);
    } else {
        Log("items: CDAL retail shop delivery context enabled; wrapped purchase=%d",
            g_checked_receipt.retail.wrapped_parent_return != 0);
    }
    if (g_checked_receipt.world_timer_return) {
        Log("items: CDAL world-timer receipt context active mode=%u checked-return-rva=0x%llX",
            static_cast<unsigned>(kWorldTimerMode),
            static_cast<unsigned long long>(g_checked_receipt.world_timer_return -
                                            reinterpret_cast<uintptr_t>(g_binding.game)));
    } else {
        Disable(world_feature, world_reason.empty() ? "world-timer receipt or settlement did not verify" : world_reason);
    }
}

void InstallPackedDirectShopReceipts() {
    cdal::Feature direct_shop_feature{"PSM", "Direct shop delivery"};
    std::string reason;
    if (!direct_shop_feature.require({
        cdal::ids::DirectShop::ExecuteReorder, cdal::ids::DirectShop::DispatchReorder, cdal::ids::DirectShop::ExecuteBuy,
        ids::DirectShop::DispatchBuy, ids::InventoryTransfer::PrepareInsertRecords,
        ids::InventoryTransfer::ApplyInsertRecords,
        ids::DirectShop::ExecuteReorder_PrepareCall, ids::DirectShop::ExecuteReorder_DeliveryCall,
        ids::DirectShop::DispatchReorder_ExecuteCall, ids::DirectShop::ExecuteBuy_PrepareCall,
        ids::DirectShop::ExecuteBuy_DeliveryCall, ids::DirectShop::DispatchBuy_ExecuteCall
    }, &reason)) {
        Disable(direct_shop_feature, reason);
        return;
    }
    if (!g_receipt_ready.load(std::memory_order_acquire)) {
        Disable(direct_shop_feature, "the native destination planner is unavailable");
        return;
    }

    const auto apply = ResolvePublicOwner(g_binding.game, g_binding.build, ids::InventoryTransfer::ApplyInsertRecords);
    g_direct_shop_lanes = {
        ResolveDirectShopLane(ids::DirectShop::ExecuteReorder, ids::DirectShop::DispatchReorder,
                              ids::DirectShop::ExecuteReorder_PrepareCall, ids::DirectShop::ExecuteReorder_DeliveryCall,
                              ids::DirectShop::DispatchReorder_ExecuteCall, apply),
        ResolveDirectShopLane(ids::DirectShop::ExecuteBuy, ids::DirectShop::DispatchBuy,
                              ids::DirectShop::ExecuteBuy_PrepareCall, ids::DirectShop::ExecuteBuy_DeliveryCall,
                              ids::DirectShop::DispatchBuy_ExecuteCall, apply)
    };
    if (!g_direct_shop_lanes[0].plan_return || !g_direct_shop_lanes[1].plan_return) {
        Disable(direct_shop_feature, "direct shop planner, native commit and parent call did not verify");
        return;
    }
    g_direct_shop_ready.store(true, std::memory_order_release);
    Log("items: CDAL direct shop delivery contexts enabled");
}
}  // namespace psm
