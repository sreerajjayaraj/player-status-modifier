#include "pack_inventory.cpp"

ModConfig GetConfig() { return {}; }
void Log(const char*, ...) {}
void psm::Disable(cdal::Feature&, const std::string&) {}
bool psm::PackedActorAvailable() noexcept { return true; }
static psm::ControlledActor inventory_actor{};
bool psm::ReadControlledActor(ControlledActor& out) noexcept {
    out = inventory_actor;
    return out.actor != 0;
}
bool psm::ReadControlledActorMatch(std::uintptr_t candidate, ControlledActor& out) noexcept {
    out = inventory_actor;
    return candidate && (candidate == out.actor || candidate == out.server_actor);
}

#include <cstdio>
#include <string_view>
namespace {
template<class T> void Put(void* p,size_t off,T v){std::memcpy(static_cast<std::byte*>(p)+off,&v,sizeof(v));}
template<class T> T Read(uintptr_t p,size_t off){T v{};std::memcpy(&v,reinterpret_cast<void*>(p+off),sizeof(v));return v;}
struct Fixture {
 alignas(16) std::array<std::byte,0x4000> image{};
 alignas(16) std::array<std::byte,0x400> behavior{};
 std::array<std::byte,0x30> groups{};
 std::array<std::array<std::byte,0xE0>,4> items{};
 std::array<std::byte,0x28> removal{};
 std::array<std::byte,0x500> metadata{};
 std::array<std::byte,0x120> owner{};
 std::array<std::byte,0x20> container{};
 std::array<std::array<std::byte,0xE0>,2> existing{};
 uintptr_t container_pointer=0,entries_override=0;
 uint32_t count_override=0,capacity_override=2;
 bool owner_available=true;
 uintptr_t expected_owner_actor=0,owner_seen=0;
 std::array<std::byte,0x120> source_owner{};std::array<std::byte,0x20> source_container{};
 std::array<uintptr_t,2> shared_containers{};uintptr_t source_container_pointer=0;
 bool owner_alias=false,container_alias=false;
 int64_t current_second=0,singleton_stack=1;
 size_t stack_offset=0x10;
 void SyncOwner(){
  container_pointer=reinterpret_cast<uintptr_t>(container.data());Put(owner.data(),0x18,&container_pointer);Put(owner.data(),0x20,uint32_t{1});
  Put(container.data(),0x10,Read<uint16_t>(reinterpret_cast<uintptr_t>(groups.data()),0));
  source_container_pointer=reinterpret_cast<uintptr_t>(source_container.data());Put(source_container.data(),0x10,Read<uint16_t>(reinterpret_cast<uintptr_t>(removal.data()),0x10));
  Put(source_owner.data(),0x18,&source_container_pointer);Put(source_owner.data(),0x20,uint32_t{1});
  if(container_alias){source_container_pointer=container_pointer;}
  if(owner_alias){shared_containers={container_pointer,source_container_pointer};Put(owner.data(),0x18,shared_containers.data());Put(owner.data(),0x20,uint32_t{container_pointer==source_container_pointer?1u:2u});}

  const uint32_t count=count_override?count_override:(current_second>0?2:current>0?1:0);
  Put(container.data(),0,entries_override?entries_override:reinterpret_cast<uintptr_t>(existing.data()));
  Put(container.data(),8,count);Put(container.data(),0xC,capacity_override);
  Put(existing[0].data(),8,uint16_t{42});Put(existing[0].data(),0x10,current);
  Put(existing[1].data(),8,uint16_t{45});Put(existing[1].data(),0x10,current_second);
 }
 std::array<std::array<std::byte,0xE0>,8> outputs{};
 uintptr_t player=0x20000000;
 uint32_t output_count=0,available_slots=8;
 int64_t stack=100,current=0,charge=7,source=50,observed=0;
 uintptr_t borrowed_groups=0,borrowed_items=0;
 bool nested=false,raise=false,fail=false;
 Fixture* child=nullptr;
 size_t push_offset=0;
 uintptr_t push(){return reinterpret_cast<uintptr_t>(behavior.data())+push_offset;}
 uintptr_t parent(){return reinterpret_cast<uintptr_t>(behavior.data());}
 void Fallback(){
  Reset(0x18,false);std::memmove(behavior.data()+0x98,behavior.data(),0x80);std::memset(behavior.data(),0,0x98);push_offset=0x98;
  Type(0,0x1800,".?AVMoveItemBehavior_InventoryToOtherInventory@pa@@");
  Type(0x30,0x1000,".?AVItemPopInventory@pa@@");
  Put(behavior.data(),0x40,player);Put(behavior.data(),0x80,removal.data());Put(behavior.data(),0x88,uint32_t{1});
  Put(removal.data(),0,uint16_t{42});Put(removal.data(),0x10,uint16_t{1});Put(removal.data(),0x18,int64_t{1});
  Put(behavior.data(),0xA8,uintptr_t{0x30000000});expected_owner_actor=0x30000000;
 }
 uintptr_t base(){return reinterpret_cast<uintptr_t>(image.data());}
 void Type(size_t object,uint32_t rva,const char* name){
  Put(behavior.data(),object,base()+rva);Put(image.data(),rva-8,base()+rva+0x20);
  Put(image.data(),rva+0x20,uint32_t{1});Put(image.data(),rva+0x2C,rva+0x40);
  std::memcpy(image.data()+rva+0x50,name,std::strlen(name)+1);
 }
 void Reset(uint16_t mode=0x37,bool transfer=true){
  push_offset=0;image={};behavior={};groups={};items={};removal={};outputs={};metadata={};owner={};container={};existing={};entries_override=0;count_override=0;capacity_override=2;owner_available=true;current_second=0;singleton_stack=1;
  stack_offset=0x10;
  expected_owner_actor=player;owner_seen=0;owner_alias=container_alias=false;source_owner={};source_container={};
  output_count=0;available_slots=8;stack=100;current=0;charge=7;source=50;observed=0;
  nested=raise=fail=false;child=nullptr;borrowed_groups=borrowed_items=0;
  Put(image.data(),offsetof(IMAGE_DOS_HEADER,e_lfanew),int32_t{0x100});
  reinterpret_cast<IMAGE_NT_HEADERS64*>(image.data()+0x100)->OptionalHeader.SizeOfImage=DWORD(image.size());
  Type(0,0x800,".?AVItemPushInventory@pa@@");
  Put(behavior.data(),0x10,player);Put(behavior.data(),0x48,groups.data());Put(behavior.data(),0x50,uint32_t{1});
  Put(behavior.data(),0x68,mode);Put(groups.data(),0,uint16_t{15});Put(groups.data(),8,items.data());
  Put(groups.data(),0x10,uint32_t{1});Put(groups.data(),0x14,uint32_t{4});
  Put(items[0].data(),8,uint16_t{42});Put(items[0].data(),0x10,int64_t{1});Put(items[0].data(),0,std::numeric_limits<uint64_t>::max());
  Put(metadata.data(),0x10,int64_t{100});
  if(transfer){
   Type(0x80,0x1000,".?AVItemPopInventory@pa@@");Put(behavior.data(),0x90,player);
   Put(behavior.data(),0xD0,removal.data());Put(behavior.data(),0xD8,uint32_t{1});
   Put(removal.data(),0,uint16_t{42});Put(removal.data(),0x10,uint16_t{1});Put(removal.data(),0x18,int64_t{1});
  }
 }
};
Fixture* active=nullptr;
uintptr_t __fastcall Lookup(uintptr_t,uint32_t key){
 if(!active)return 0;
 Put(active->metadata.data(),8,uint32_t{key==45?10042u:10000u+key});
 Put(active->metadata.data(),active->stack_offset,key==43?active->singleton_stack:active->stack);
 return reinterpret_cast<uintptr_t>(active->metadata.data());
}
uintptr_t __fastcall Lookup3840(uintptr_t catalog,uint32_t key) {
 if(catalog!=reinterpret_cast<uintptr_t>(active))return 0;
 const auto info=Lookup(0,key);
 if(info)Put(active->metadata.data(),0,uint32_t{key==45?10042u:key==46?1001321u:key==47?750041u:10000u+key});
 return info;
}
uintptr_t __fastcall OwnerLookup(uintptr_t actor){
 if(!active||!active->owner_available)return 0;
 active->SyncOwner();
 if(actor==active->player&&active->expected_owner_actor!=active->player)return reinterpret_cast<uintptr_t>(active->owner_alias?active->owner.data():active->source_owner.data());
 if(actor!=active->expected_owner_actor)return 0;
 active->owner_seen=actor;return reinterpret_cast<uintptr_t>(active->owner.data());
}

constexpr psm::OperationLayout kStockOperations{
    0x10, 0x48, 0x50, 0x60, 0x68, 0x10, 0x50, 0x58, 0x30, 0x98, 0x80, 0x18, 8, 0x10
};
constexpr psm::ReceiptLayout kStockReceipt{0x30, 0x38};

struct FixtureLayouts {
    psm::InventoryLayout items;
    psm::OperationLayout operations;
    psm::ReceiptLayout receipt;
};

std::optional<FixtureLayouts> ReadPublishedLayout(const wchar_t* path, std::string_view build,
                                                   uint32_t timestamp, uint32_t image_size) {
    const auto db = cdal::Database::load(path);
    if (!db || db->header().build != build || db->header().pe_timestamp != timestamp ||
        db->header().size_of_image != image_size || !db->header().has_values()) return std::nullopt;

    const auto entry_value = [&](uint32_t id, cdal::Kind kind) -> std::optional<uint64_t> {
        const auto* entry = db->find(id);
        if (!entry || entry->kind != kind ||
            (entry->status != cdal::Status::Resolved && entry->status != cdal::Status::Verified)) {
            return std::nullopt;
        }
        return entry->value;
    };
    const auto offset = [&](uint32_t id) { return entry_value(id, cdal::Kind::Offset); };
    constexpr std::array<uint64_t, 16> expected{
        0x10, 0x48, 0x50, 0x60, 0x68, 0x10, 0x50, 0x58,
        0x30, 0x38, 0x30, 0x98, 0x80, 0x18, 8, 0x10};
    for (size_t i = 0; i < expected.size(); ++i) {
        if (offset(6434 + static_cast<uint32_t>(i)) != expected[i]) return std::nullopt;
    }
    for (uint32_t id = 6451; id <= 6467; ++id) {
        const auto site = entry_value(id, cdal::Kind::Code);
        if (!site || !*site || *site >= image_size) return std::nullopt;
    }

    namespace ids = cdal::ids;
    const auto stride = offset(ids::InventoryItem::Stride);
    const auto row = offset(ids::InventoryItem::Row);
    const auto amount = offset(ids::InventoryItem::Amount);
    const auto max_stack = offset(ids::ItemInfo::MaxStackCount);
    if (stride != 0xC8 || row != 8 || amount != 0x10 || max_stack != 0x10) return std::nullopt;
    const auto items = psm::ValidateInventoryLayout(stride, row, amount, max_stack);
    const auto operations = psm::ReadOperationLayout(offset);
    const auto push = offset(ids::InventoryReceipt::PushOperation);
    const auto pop = offset(ids::InventoryReceipt::PopOperation);
    if (!items || !operations || !push || !pop || !psm::ValidateReceiptLayout({*push, *pop})) return std::nullopt;
    return FixtureLayouts{*items, *operations, {*push, *pop}};
}

void Log(const char*, ...) {}
ModConfig GetConfig() { return {}; }
}
int wmain(int argc, wchar_t** argv) {
    if (argc != 1 && argc != 3 && argc != 4) return 20;
    const auto items = psm::ValidateInventoryLayout(0xC8, 8, 0x10, 0x10);
    if (!items || !psm::ValidateOperationLayout(kStockOperations) || !psm::ValidateReceiptLayout(kStockReceipt)) return 24;
    const auto fixture_layout = FixtureLayouts{*items, kStockOperations, kStockReceipt};
    const auto layout_3850 = argc >= 3
        ? ReadPublishedLayout(argv[1], "1.0.0.3850", 0x6B0D18E9, 0x142F3000) : fixture_layout;
    const bool steam4014 = argc >= 3 && std::wstring_view(argv[2]).ends_with(L"1.0.0.4014.cdal");
    const bool steam4090 = argc >= 3 && std::wstring_view(argv[2]).ends_with(L"1.0.0.4090.cdal");
    const auto layout_recent = steam4090
        ? ReadPublishedLayout(argv[2], "1.0.0.4090", 0x6B2386B5, 0x13C1F000)
        : steam4014
        ? ReadPublishedLayout(argv[2], "1.0.0.4014", 0x6B1B65C1, 0x1349D000)
        : argc >= 3
        ? ReadPublishedLayout(argv[2], "1.0.0.3999", 0x6B196C20, 0x13BA7000) : fixture_layout;
    const auto layout_3840 = argc == 4
        ? ReadPublishedLayout(argv[3], "1.0.0.3840", 0x6B07E5E9, 0x13D05000) : fixture_layout;
    if (!layout_3850 || !layout_recent || !layout_3840) {
        std::puts("FAIL published exact Steam inventory layouts or call sites");
        return 21;
    }
    if (argc >= 3) std::printf("PASS exact Steam 3850 and %s published inventory roles\n", steam4090 ? "4090" : steam4014 ? "4014" : "3999");
    if (argc == 4) std::puts("PASS exact Steam 3840 published inventory roles");
    psm::g_binding.layout = layout_3850->items;
    psm::g_binding.operations = layout_3850->operations;
    psm::g_checked_receipt.fields = layout_3850->receipt;
    psm::g_move_tls=TlsAlloc();
    psm::g_binding.standalone_move_return=0x234567;
    psm::g_binding.move_plan_return=0x456789;
    psm::g_binding.owner=OwnerLookup;
    psm::g_binding.metadata=Lookup3840;
    uintptr_t metadata_root=0;
    psm::g_binding.catalog=reinterpret_cast<uintptr_t>(&metadata_root);
    unsigned failed=0;
    const auto verify=[&](Fixture& f, int64_t amount, const char* name, double factor=3, uintptr_t caller=0x123456, bool native_receipt=false, psm::ReceiptRoute scoped=psm::ReceiptRoute::None){
        active=&f;
        metadata_root=reinterpret_cast<uintptr_t>(active);
        const auto source=f.removal; const auto fixture_items=f.items;
        psm::BorrowedItemPlan plan{};
        const bool scaled=psm::PrepareBorrowedItemPlan(f.push(),f.base(),f.player,caller,0x123456,factor,plan,native_receipt?psm::ReceiptRoute::NativeMode:scoped);
        const auto items=scaled?Read<uintptr_t>(plan.groups,8):Read<uintptr_t>(reinterpret_cast<uintptr_t>(f.groups.data()),8);
        const bool ok=Read<int64_t>(items,0x10)==amount&&f.removal==source&&f.items==fixture_items&&
                      Read<uintptr_t>(f.push(),0x48)==reinterpret_cast<uintptr_t>(f.groups.data());
        if(plan.allocation)HeapFree(GetProcessHeap(),0,plan.allocation);
        std::printf("%s %s\n",ok?"PASS":"FAIL",name);
        failed+=!ok;
    };
    Fixture f;
    f.Reset(0x37);
    const auto server = f.player;
    const auto client = std::uintptr_t{0x30000000};
    inventory_actor.actor = client;
    inventory_actor.server_actor = server;
    psm::g_binding.game = reinterpret_cast<HMODULE>(f.base());
    psm::g_binding.item_types = {f.base() + 0x800, f.base() + 0x1000, f.base() + 0x1800};
    psm::g_binding.standalone_plan_return = 0x123456;
    const auto owned_player = psm::ReadPlanPlayer(f.push(), 0x123456);
    if (owned_player != server) return 3;
    verify(f,3,"native same-actor chest transfer recognizes the authoritative player");
    if (psm::ReadPlanPlayer(f.push(), 0x654321) != client) return 4;
    inventory_actor = {};
    f.Reset(0x37); verify(f,3,"same actor cross-container transfer scales once and leaves debit records unchanged");
    f.Reset(0x38); Put(f.behavior.data(),0x10,uintptr_t{0x30000000}); f.expected_owner_actor=0x30000000;
    verify(f,3,"player-origin external storage deposit scales destination only");
    f.Reset(0x37); Put(f.behavior.data(),0x90,uintptr_t{0x30000000});
    verify(f,3,"external storage withdrawal scales destination only");
    f.Reset(0x37); Put(f.behavior.data(),0x90,uintptr_t{0x30000000});
    Put(f.items[0].data(),0x10,int64_t{5}); Put(f.removal.data(),0x18,int64_t{5});
    verify(f,6,"decimal 1.2 multiplication retains quantity 5 in source",1.2);
    f.Reset(0x37); verify(f,1,"unproved caller passes through",3,0x654321);
    f.Reset(0x37); verify(f,1,"neutral multiplier passes through",1);
    f.Reset(0x37); Put(f.items[0].data(),8,uint16_t{43}); Put(f.removal.data(),0,uint16_t{43});
    verify(f,1,"singleton passes through");
    constexpr uintptr_t native_receipt_call = 0x654321;
    f.Reset(0,false);
    verify(f,3,"stackable loot credits the scaled delivery",3,native_receipt_call,true);
    f.Reset(7,false); Put(f.removal.data(),0x18,int64_t{7});
    verify(f,3,"purchase delivery scales while source requests stay native",3,native_receipt_call,true);
    f.Reset(7,false);
    verify(f,1,"purchase receipt through an unproved call stays native",3,native_receipt_call);
    f.Reset(7,false); Put(f.items[0].data(),0x10,int64_t{-1});
    verify(f,-1,"consumed amount remains a single native deduction",3,native_receipt_call,true);
    f.Reset(0x18,false);
    verify(f,1,"unproved placement or move mode does not become receipt gain",3,native_receipt_call,true);
    f.Reset(7,false); Put(f.items[0].data(),8,uint16_t{43});
    verify(f,1,"singleton shop delivery stays native",3,native_receipt_call,true);
    f.Reset(7,false); f.expected_owner_actor=0x30000000;
    Put(f.behavior.data(),0x10,uintptr_t{0x30000000});
    verify(f,1,"another actor's receipt stays native",3,native_receipt_call,true);

    constexpr uintptr_t checked_plan_return = 0x654325;
    constexpr uintptr_t catch_commit_return = 0x654330;
    constexpr uintptr_t shop_commit_return = 0x654335;
    psm::g_checked_receipt.plan_return = checked_plan_return;
    psm::g_checked_receipt.catch_return = catch_commit_return;
    psm::g_checked_receipt.buy_return = shop_commit_return;
    std::array<std::byte, 0x48> checked_transaction{};
    const auto transaction = reinterpret_cast<uintptr_t>(checked_transaction.data());

    f.Reset(46,false);
    Put(checked_transaction.data(),0x30,f.push());
    const auto catch_scope = psm::ReadReceiptScope(transaction,catch_commit_return,f.base());
    const auto catch_route = psm::ScopedReceiptRoute(catch_scope,f.push(),checked_plan_return);
    if(catch_route != psm::ReceiptRoute::Catch) return 5;
    verify(f,3,"checked catch delivery scales the caught item",3,checked_plan_return,false,catch_route);

    f.Reset(14,false);
    Put(f.removal.data(),0x18,int64_t{7});
    Put(checked_transaction.data(),0x38,f.removal.data());
    const auto shop_scope = psm::ReadReceiptScope(transaction,shop_commit_return,f.base());
    const auto shop_route = psm::ScopedReceiptRoute(shop_scope,f.push(),checked_plan_return);
    if(shop_route != psm::ReceiptRoute::Shop) return 6;
    verify(f,3,"checked shop delivery scales the item and preserves quoted payment",3,checked_plan_return,false,shop_route);
    if(Read<int64_t>(reinterpret_cast<uintptr_t>(f.removal.data()),0x18)!=7) return 7;

    const auto other_scope = psm::ReadReceiptScope(transaction,shop_commit_return+8,f.base());
    if(psm::ScopedReceiptRoute(other_scope,f.push(),checked_plan_return)!=psm::ReceiptRoute::None ||
       psm::ScopedReceiptRoute(shop_scope,f.push()+8,checked_plan_return)!=psm::ReceiptRoute::None ||
       psm::ScopedReceiptRoute(shop_scope,f.push(),checked_plan_return+8)!=psm::ReceiptRoute::None) return 8;
    verify(f,1,"unrelated checked transaction cannot scale incidental item credit",3,checked_plan_return);

    constexpr uintptr_t world_checked_return = 0x654360;
    constexpr uint16_t world_timer_mode = 0x20;
    const auto world_route_at = [&](uintptr_t checked_caller, uintptr_t prepare_caller, uintptr_t push) {
        const auto scope = psm::ReadReceiptScope(transaction, checked_caller, f.base());
        return psm::ScopedReceiptRoute(scope, push, prepare_caller);
    };
    const auto world_route = [&] {
        return world_route_at(world_checked_return, checked_plan_return, f.push());
    };

    f.Reset(world_timer_mode, false);
    Put(f.items[0].data(), 8, uint16_t{47});
    f.stack = 50;
    Put(checked_transaction.data(), 0x38, f.removal.data());
    Put(f.removal.data(), 0x18, int64_t{7});
    verify(f, 1, "world pickup stays native without the verified worker binding", 3, checked_plan_return,
           false, world_route());
    psm::g_checked_receipt.world_timer_return = world_checked_return;
    verify(f, 3, "world timer delivers three Wild Rock Honey from one item", 3, checked_plan_return,
           false, world_route());

    f.Reset(world_timer_mode, false);
    Put(f.items[0].data(), 0x10, int64_t{2});
    verify(f, 6, "world timer scales a different stackable item", 3, checked_plan_return, false, world_route());
    verify(f, 2, "mode 32 from an unrelated checked caller stays native", 3, checked_plan_return, false,
           world_route_at(world_checked_return + 1, checked_plan_return, f.push()));
    verify(f, 2, "world scope cannot authorize a different native prepare return", 3, checked_plan_return + 1,
           false, world_route_at(world_checked_return, checked_plan_return + 1, f.push()));
    verify(f, 2, "world scope cannot authorize a different push object", 3, checked_plan_return, false,
           world_route_at(world_checked_return, checked_plan_return, f.push() + 8));
    verify(f, 2, "mode 32 remains outside generic native receipt modes", 3, checked_plan_return, true);

    const auto bound_world_route = world_route();
    f.Reset(35, false);
    verify(f, 1, "world worker in a different mode stays native", 3, checked_plan_return, false, world_route());
    verify(f, 1, "world plan rechecks the mode before borrowing input", 3, checked_plan_return,
           false, bound_world_route);
    f.Reset(world_timer_mode, false);
    Put(f.items[0].data(), 8, uint16_t{43});
    verify(f, 1, "world timer preserves singleton delivery", 3, checked_plan_return, false, world_route());
    Put(f.items[0].data(), 8, uint16_t{42});
    Put(f.items[0].data(), 0x10, int64_t{-1});
    verify(f, -1, "world timer preserves a native deduction", 3, checked_plan_return, false, world_route());
    f.Reset(world_timer_mode, false);
    Put(f.behavior.data(), 0x10, uintptr_t{0x30000000});
    verify(f, 1, "world timer preserves delivery to a different actor", 3, checked_plan_return, false, world_route());
    f.Reset(world_timer_mode, false);
    psm::g_plan_tls = TlsAlloc();
    if (psm::g_plan_tls == TLS_OUT_OF_INDEXES) return 18;
    inventory_actor.actor = f.player;
    const auto original_groups = Read<uintptr_t>(f.push(), 0x48);
    const auto original_items = f.items;
    const auto native_world = +[](uintptr_t push, uint32_t*) -> uintptr_t {
        const auto groups = Read<uintptr_t>(push, 0x48);
        active->observed = Read<int64_t>(Read<uintptr_t>(groups, 8), 0x10);
        return 1;
    };
    const auto result = psm::RunPlan(f.push(), nullptr, checked_plan_return, 3, native_world, world_route());
    const bool borrowed_once = result == 1 && f.observed == 3 && f.items == original_items &&
                               Read<uintptr_t>(f.push(), 0x48) == original_groups;
    std::printf("%s world timer supplies scaled input to the native planner and restores the original span\n",
                borrowed_once ? "PASS" : "FAIL");
    failed += !borrowed_once;
    TlsFree(psm::g_plan_tls);
    psm::g_plan_tls = TLS_OUT_OF_INDEXES;
    inventory_actor = {};
    psm::g_checked_receipt.world_timer_return = 0;

    constexpr uintptr_t retail_checked_return = 0x654340;
    constexpr uintptr_t retail_shop_return = 0x654345;
    constexpr uintptr_t wrapped_submit_return = 0x654350;
    constexpr uintptr_t wrapped_shop_return = 0x654355;
    constexpr std::array<uint16_t, 11> submit_codes{
        0x641b, 0x1c, 0x541b, 0x1b, 0x341b, 0x1a, 0x011b, 0x16, 0xf014, 0xe012, 0x7010
    };
    constexpr std::array<uint16_t, 9> wrapper_codes{
        0x741b, 0x22, 0x641b, 0x21, 0x341b, 0x20, 0x011b, 0x1e, 0x5010
    };
    const auto submit_offset = psm::FixedStackReturnOffset(submit_codes);
    const auto wrapper_offset = psm::FixedStackReturnOffset(wrapper_codes);
    if(submit_offset != 0xd0 || wrapper_offset != 0x100 ||
       psm::FixedStackReturnOffset(std::span{submit_codes}.first(7)) != 0) return 13;
    psm::g_checked_receipt.retail = {
        retail_checked_return, retail_shop_return, submit_offset,
        wrapped_submit_return, wrapped_shop_return, wrapper_offset
    };
    std::array<std::byte, 0x200> native_stack{};
    auto saved_return = reinterpret_cast<uintptr_t>(native_stack.data());
    Put(native_stack.data(), 0, retail_checked_return);
    Put(native_stack.data(), submit_offset, retail_shop_return);
    auto frames = psm::ReadRetailShopFrames(psm::g_checked_receipt.retail, retail_checked_return, saved_return);
    if(frames.shop != retail_shop_return) return 14;
    Put(native_stack.data(), submit_offset, wrapped_submit_return);
    Put(native_stack.data(), submit_offset + wrapper_offset, wrapped_shop_return);
    frames = psm::ReadRetailShopFrames(psm::g_checked_receipt.retail, retail_checked_return, saved_return);
    if(frames.shop != wrapped_shop_return) return 15;
    Put(native_stack.data(), submit_offset + wrapper_offset, wrapped_shop_return + 8);
    if(psm::ReadRetailShopFrames(psm::g_checked_receipt.retail, retail_checked_return, saved_return).shop ||
       psm::ReadRetailShopFrames(psm::g_checked_receipt.retail, retail_checked_return + 8, saved_return).shop) return 16;
    f.Reset(2,false);
    Put(f.items[0].data(),8,uint16_t{46});
    Put(f.removal.data(),0x18,int64_t{7});
    const auto retail_scope = psm::ReadReceiptScope(transaction,retail_checked_return,f.base(),retail_shop_return);
    const auto retail_route = psm::ScopedReceiptRoute(retail_scope,f.push(),checked_plan_return);
    if(retail_route != psm::ReceiptRoute::RetailShop) return 11;
    verify(f,3,"retail purchase delivers three last-stock arrows from a one-item request",
        3,checked_plan_return,false,retail_route);
    const auto wrapped_scope = psm::ReadReceiptScope(transaction,retail_checked_return,f.base(),wrapped_shop_return);
    if(psm::ScopedReceiptRoute(wrapped_scope,f.push(),checked_plan_return)!=psm::ReceiptRoute::RetailShop) return 17;
    if(Read<int64_t>(reinterpret_cast<uintptr_t>(f.removal.data()),0x18)!=7) return 12;
    const auto unrelated_retail_scope = psm::ReadReceiptScope(
        transaction,retail_checked_return,f.base(),retail_shop_return+8);
    if(psm::ScopedReceiptRoute(unrelated_retail_scope,f.push(),checked_plan_return)!=psm::ReceiptRoute::None) return 13;
    verify(f,1,"mode 2 through another transaction worker keeps the original credit",3,checked_plan_return);
    f.Reset(2,false);
    verify(f,3,"retail purchase also scales a different stackable item",3,checked_plan_return,false,retail_route);
    f.Reset(2,false); Put(f.items[0].data(),8,uint16_t{43});
    verify(f,1,"retail purchase preserves nonstackable items",3,checked_plan_return,false,retail_route);
    f.Reset(14,false);
    verify(f,1,"retail purchase frames with another mode keep the original credit",3,checked_plan_return,false,retail_route);
    f.Reset(2,false); Put(f.items[0].data(),0x10,int64_t{-1});
    verify(f,-1,"retail receipt keeps a native deduction",3,checked_plan_return,false,retail_route);

    f.Reset(14,false); Put(f.items[0].data(),0x10,int64_t{-1});
    verify(f,-1,"receipt scope does not enlarge a deduction",3,checked_plan_return,false,shop_route);
    f.Reset(14,false); Put(f.items[0].data(),8,uint16_t{43});
    verify(f,1,"shop scope preserves nonstackable purchased goods",3,checked_plan_return,false,shop_route);
    f.Reset(0x37);
    verify(f,1,"purchase scope cannot replace the chest transfer policy",3,checked_plan_return,false,shop_route);
    constexpr psm::DirectShopLane direct_shop{0x654355,0x65435a};
    if(!psm::MatchesDirectShopFrames(direct_shop,0x654355,0x65435a) ||
       psm::MatchesDirectShopFrames(direct_shop,0x654355,0x654399) ||
       psm::MatchesDirectShopFrames(direct_shop,0x654399,0x65435a)) return 9;
    f.Reset(46,false); Put(f.removal.data(),0x18,int64_t{7});
    verify(f,3,"direct shop commit scales delivery while preserving the source amount",
        3,direct_shop.plan_return,false,psm::ReceiptRoute::DirectShop);
    if(Read<int64_t>(reinterpret_cast<uintptr_t>(f.removal.data()),0x18)!=7) return 10;
    f.Reset(46,false); Put(f.items[0].data(),0x10,int64_t{-1});
    verify(f,-1,"direct shop delivery policy leaves negative quantities unchanged",
        3,direct_shop.plan_return,false,psm::ReceiptRoute::DirectShop);
    f.Fallback(); verify(f,1,"external fallback without exact move scope passes through",3,0x456789);
    f.Fallback();
    std::array<std::byte,16> requests{};
    Put(requests.data(),0,f.removal.data()); Put(requests.data(),8,uint32_t{1});
    psm::MoveScope scope{};
    const bool owned=psm::ReadMoveScope(scope,f.parent(),f.player,f.player,0x30000000,15,
        reinterpret_cast<uintptr_t>(requests.data()),f.base(),0x234567);
    if(!owned||!TlsSetValue(psm::g_move_tls,&scope)) return 2;
    verify(f,3,"verified native move scope permits external fallback deposit",3,0x456789);
    TlsSetValue(psm::g_move_tls,nullptr);
    f.Reset();
    f.Type(0, 0x2000, ".?AVItemPushInventory@pa@@");
    verify(f, 1, "Steam 3850 rejects matching RTTI on a different push vtable", 2);

    psm::g_binding.build = steam4090 ? psm::contract::Build::Steam4090 : steam4014 ? psm::contract::Build::Steam4014 : psm::contract::Build::Steam3999;
    psm::g_binding.layout = layout_recent->items;
    psm::g_binding.operations = layout_recent->operations;
    psm::g_checked_receipt.fields = layout_recent->receipt;
    psm::g_checked_receipt.world_timer_return = world_checked_return;
    f.Reset(world_timer_mode, false);
    Put(f.image.data(), 0x7f8, f.base() + 0x2200);
    Put(f.items[0].data(), 8, std::uint16_t{47});
    verify(f, 2, "Wild Rock Honey scales through its checked receipt",
           2, checked_plan_return, false, world_route());
    Put(f.behavior.data(), 0, f.base() + 0x1000);
    verify(f, 1, "world receipt refuses the wrong object vtable",
           2, checked_plan_return, false, world_route());

    f.Reset(0x37);
    Put(f.image.data(), 0x7f8, f.base() + 0x2200);
    Put(f.image.data(), 0xff8, f.base() + 0x2210);
    verify(f, 2, "chest withdrawal scales only the destination gain", 2);
    Put(f.behavior.data(), 0x80, f.base() + 0x800);
    verify(f, 1, "storage refuses a mismatched source object", 2);
    f.Fallback();
    Put(f.image.data(), 0x7f8, f.base() + 0x2200);
    verify(f, 1, "storage refuses an unverified move parent", 2, 0x456789);
    f.Reset(7, false);
    alignas(8) std::array<std::byte, 0xC9> unaligned_items{};
    Put(unaligned_items.data() + 1, 8, std::uint16_t{42});
    Put(unaligned_items.data() + 1, 0x10, std::int64_t{1});
    Put(f.groups.data(), 8, unaligned_items.data() + 1);
    verify(f, 1, "misaligned destination item array stays native", 2, native_receipt_call, true);

    const auto check = [&](bool ok, const char* name) {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
        failed += !ok;
    };
    struct InvalidLayout {
        std::optional<uint64_t> stride, row, amount, max_stack;
        const char* name;
    };
    const InvalidLayout invalid_layouts[]{
        {std::nullopt, 8, 0x10, 0x10, "missing public item stride"},
        {0xC8, std::nullopt, 0x10, 0x10, "missing public item row"},
        {0xC8, 8, std::nullopt, 0x10, "missing public item amount"},
        {0xC8, 8, 0x10, std::nullopt, "missing public stack capacity"},
        {0, 8, 0x10, 0x10, "zero stride"},
        {0x208, 8, 0x10, 0x10, "oversized stride"},
        {0xCA, 8, 0x10, 0x10, "misaligned stride"},
        {0xC8, 9, 0x10, 0x10, "misaligned item row"},
        {0xC8, 0xC8, 0x10, 0x10, "row outside its item"},
        {0xC8, 8, 0x12, 0x10, "misaligned item amount"},
        {0xC8, 8, std::numeric_limits<uint64_t>::max(), 0x10, "overflowing item amount offset"},
        {0xC8, 8, 0xC8, 0x10, "amount outside its item"},
        {0xC8, 0x0A, 8, 0x10, "overlapping row and amount"},
        {0xC8, 6, 0x10, 0x10, "row overlaps the item identity"},
        {0xC8, 8, 0, 0x10, "amount overlaps the item identity"},
        {0xC8, 8, 0x10, 8, "capacity overlaps the fixed ItemInfo header"},
        {0xC8, 8, 0x10, 0x12, "misaligned catalog capacity"},
        {0xC8, 8, 0x10, 0x20, "out-of-range catalog capacity"},
    };
    for (const auto& test : invalid_layouts) {
        check(!psm::ValidateInventoryLayout(test.stride, test.row, test.amount, test.max_stack), test.name);
    }
    psm::g_binding.layout.reset();
    f.Reset(7, false);
    verify(f, 1, "missing layout keeps inventory gain inactive", 2, native_receipt_call, true);

    // Move all four fields in a synthetic layout. Keep the source as a native
    // 0x28-byte debit record and check the original headers and items afterward.
    constexpr size_t stride = 0xD8, row = 0x0C, amount = 0x20, max_stack = 0x18;
    psm::g_binding.layout = psm::ValidateInventoryLayout(stride, row, amount, max_stack);
    if (!psm::g_binding.layout) return 22;
    f.Reset();
    f.stack_offset = max_stack;
    active = &f;
    metadata_root = reinterpret_cast<uintptr_t>(active);
    alignas(8) std::array<std::byte, 3 * stride> moved_items{};
    const auto init_item = [](std::byte* item, int64_t quantity) {
        Put(item, 0, std::numeric_limits<uint64_t>::max());
        Put(item, row, std::uint16_t{47});
        Put(item, amount, quantity);
    };
    init_item(moved_items.data() + stride, 2);
    init_item(moved_items.data() + 2 * stride, 3);
    Put(f.behavior.data(), 0x50, std::uint32_t{2});
    Put(f.groups.data(), 8, moved_items.data());
    Put(f.groups.data(), 0x10, std::uint32_t{2});
    Put(f.groups.data(), 0x18, std::uint16_t{15});
    Put(f.groups.data(), 0x20, moved_items.data() + 2 * stride);
    Put(f.groups.data(), 0x28, std::uint32_t{1});
    Put(f.groups.data(), 0x2C, std::uint32_t{1});
    Put(f.removal.data(), 0, std::uint16_t{47});
    Put(f.removal.data(), 0x18, std::int64_t{5});
    const auto original_headers = f.groups;
    const auto original_destination = moved_items;
    const auto original_source = f.removal;

    psm::HoneySample honey{};
    check(psm::FindHoney(reinterpret_cast<uintptr_t>(moved_items.data()), 2, honey) &&
          honey.quantity == 2 && honey.stack_size == 100,
          "honey scan reads the second item and relocated metadata capacity");

    psm::g_plan_tls = TlsAlloc();
    if (psm::g_plan_tls == TLS_OUT_OF_INDEXES) return 23;
    inventory_actor.actor = f.player;
    const auto native_moved = +[](uintptr_t push, uint32_t*) -> uintptr_t {
        const auto groups = Read<uintptr_t>(push, 0x48);
        const auto first = Read<uintptr_t>(groups, 8);
        const auto second = Read<uintptr_t>(groups, 0x20);
        return Read<uint32_t>(push, 0x50) == 2 && Read<uint32_t>(push, 0xD8) == 1 &&
               Read<uint32_t>(groups, 0x10) == 2 && Read<uint32_t>(groups, 0x28) == 1 &&
               second == first + 2 * stride &&
               Read<int64_t>(first, amount) == 0 &&
               Read<int64_t>(first + stride, amount) == 4 && Read<int64_t>(second, amount) == 6 &&
               Read<uint64_t>(second, 0) == std::numeric_limits<uint64_t>::max() &&
               Read<int64_t>(Read<uintptr_t>(push, 0xD0), 0x18) == 5;
    };
    const auto moved_result = psm::RunPlan(f.push(), nullptr, 0x123456, 2, native_moved, psm::ReceiptRoute::None);
    check(moved_result == 1 && f.removal == original_source && moved_items == original_destination &&
          f.groups == original_headers && Read<uintptr_t>(f.push(), 0x48) == reinterpret_cast<uintptr_t>(f.groups.data()) &&
          Read<uint32_t>(f.push(), 0x50) == 2 && Read<uint32_t>(f.push(), 0xD8) == 1,
          "native planner consumes relocated item fields and preserves both original counts and spans");
    TlsFree(psm::g_plan_tls);
    psm::g_plan_tls = TLS_OUT_OF_INDEXES;
    inventory_actor = {};

    alignas(8) std::array<std::byte, 2 * stride> moved_existing{};
    init_item(moved_existing.data() + stride, std::numeric_limits<int64_t>::max());
    f.entries_override = reinterpret_cast<uintptr_t>(moved_existing.data());
    f.count_override = 2;
    psm::BorrowedItemPlan refused{};
    const bool accepted = psm::PrepareBorrowedItemPlan(f.push(), f.base(), f.player, 0x123456,
        0x123456, 2, refused, psm::ReceiptRoute::None);
    check(!accepted && std::string_view(refused.reason) == "plan-domain-combined-overflow",
          "capacity guard includes the second existing item at the relocated stride and amount");
    if (refused.allocation) HeapFree(GetProcessHeap(), 0, refused.allocation);
    auto invalid_ops = kStockOperations;
    invalid_ops.input_count = invalid_ops.input_groups;
    check(!psm::ValidateOperationLayout(invalid_ops), "push count cannot overlap the borrowed group pointer");
    invalid_ops = kStockOperations;
    invalid_ops.group_count = 0x14;
    check(!psm::ValidateOperationLayout(invalid_ops), "group count cannot overlap private capacity");
    invalid_ops = kStockOperations;
    invalid_ops.move_pop = 0x58;
    check(!psm::ValidateOperationLayout(invalid_ops), "embedded push and pop fields cannot overlap");
    check(!psm::ValidateReceiptLayout({0x30, 0x30}), "receipt push and debit slots must be distinct");

    auto shifted_ops = kStockOperations;
    shifted_ops.input_groups = 0x18;
    shifted_ops.input_count = 0x20;
    shifted_ops.planned_count = 0x24;
    shifted_ops.mode = 0x28;
    shifted_ops.standalone_pop = 0x100;
    shifted_ops.source_actor = 0x18;
    shifted_ops.source_records = 0x30;
    shifted_ops.source_count = 0x38;
    shifted_ops.group_stride = 0x28;
    shifted_ops.group_items = 0x18;
    shifted_ops.group_count = 0x20;
    if (!psm::ValidateOperationLayout(shifted_ops)) return 25;
    f.Reset();
    psm::g_binding.layout = layout_recent->items;
    psm::g_binding.operations = shifted_ops;
    auto push_address = f.behavior.data();
    auto pop_address = push_address + 0x100;
    alignas(8) std::array<std::byte, 0x28> shifted_group{};
    Put(shifted_group.data(), 0, std::uint16_t{15});
    Put(shifted_group.data(), 0x14, std::uint32_t{1});
    Put(shifted_group.data(), 0x18, f.items.data());
    Put(shifted_group.data(), 0x20, std::uint32_t{1});
    Put(push_address, 0x18, shifted_group.data());
    Put(push_address, 0x20, std::uint32_t{1});
    Put(push_address, 0x28, std::uint16_t{0x37});
    Put(pop_address, 0, f.base() + 0x1000);
    Put(pop_address, 0x18, f.player);
    Put(pop_address, 0x30, f.removal.data());
    Put(pop_address, 0x38, std::uint32_t{1});
    const auto shifted_source = f.removal;
    const auto shifted_header = shifted_group;
    psm::BorrowedItemPlan shifted{};
    const bool shifted_ok = psm::PrepareBorrowedItemPlan(f.push(), f.base(), f.player, 0x123456,
        0x123456, 3, shifted, psm::ReceiptRoute::None);
    check(shifted_ok && shifted.scaled_items == 1 &&
          Read<int64_t>(Read<uintptr_t>(shifted.groups, 0x18), 0x10) == 3 &&
          f.removal == shifted_source && shifted_group == shifted_header &&
          Read<uint32_t>(reinterpret_cast<uintptr_t>(pop_address), 0x38) == 1,
          "relocated push, paired pop and group fields feed a native storage plan");
    if (shifted.allocation) HeapFree(GetProcessHeap(), 0, shifted.allocation);

    const psm::ReceiptLayout shifted_receipt{0x20, 0x28};
    psm::g_checked_receipt.fields = shifted_receipt;
    psm::g_checked_receipt.catch_return = 0x234678;
    alignas(8) std::array<std::byte, 0x40> moved_receipt{};
    Put(moved_receipt.data(), shifted_receipt.push, f.push());
    Put(moved_receipt.data(), shifted_receipt.pop, reinterpret_cast<uintptr_t>(pop_address));
    const auto receipt = psm::ReadReceiptScope(reinterpret_cast<uintptr_t>(moved_receipt.data()),
        0x234678, f.base());
    check(psm::ValidateReceiptLayout(shifted_receipt) && receipt.push == f.push() &&
          receipt.route == psm::ReceiptRoute::Catch, "checked receipt reads its relocated push field");
    TlsFree(psm::g_move_tls);
    return failed?1:0;
}


// No stock image is available in the synthetic transaction fixture.
// The separate inventory-startup tests use the real stock witness.
namespace psm {
bool StockCodeMatches(std::uintptr_t) noexcept { return false; }
bool StockDataMatches(std::uintptr_t, const void*, std::size_t) noexcept { return false; }
}
