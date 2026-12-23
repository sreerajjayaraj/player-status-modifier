#pragma once

#include <cdal/ids.hpp>

#include <cstdint>

namespace psm::inventory_contract {

enum class Build { Steam3850, Steam3999, Steam4014, Steam4090 };

struct CodeShape {
    std::uint32_t size;
    std::uint64_t fnv1a;
};

struct BuildShapes {
    CodeShape steam3850;
    CodeShape steam3999;
    CodeShape steam4014;
    CodeShape steam4090;

    constexpr CodeShape For(Build build) const noexcept {
        switch (build) {
        case Build::Steam3850: return steam3850;
        case Build::Steam3999: return steam3999;
        case Build::Steam4014: return steam4014;
        case Build::Steam4090: return steam4090;
        }
        return {};
    }
};

struct PublicOwner {
    std::uint32_t id;
    BuildShapes body;
};

// Exact .pdata bodies from Steam 3850 (08D72C2B...), 3999 (9A3C2EA9...)
// 4014 (99663EED...) and 4090 (0B51531C...). No base relocations. The
// resolver also verifies their live owners and call and catalog relationships.
inline constexpr PublicOwner kOwners[]{
    {cdal::ids::Inventory::GetHolder, {{0x9d, 0xA870DCA96E43102Dull}, {0x9d, 0x6E89F33C89330751ull}, {0x9d, 0xA5D5FF331FE66298ull}, {0x9d, 0x3B84466D83C360B2ull}}},
    {cdal::ids::Inventory::InsertIntoHolder, {{0x8e3, 0x6A9310E80FC1E097ull}, {0x8e3, 0xD90BB1E05787E6AEull}, {0x8e3, 0xE184E2B2CEE405BCull}, {0x8e3, 0x46A109799F2E96E4ull}}},
    {cdal::ids::InventoryBucket::WriteOrMergeItem, {{0xe7, 0xB317518A76373378ull}, {0xed, 0x8447B517F6D9A072ull}, {0xe7, 0xC67476A660DE32A6ull}, {0xe7, 0x54608FD1EA7243F2ull}}},
    {cdal::ids::InventoryOperation::RemoveSlotRecords, {{0x11c, 0xFB691D2A7957957Dull}, {0x13b, 0xB4D0B4EFD08180E9ull}, {0x13b, 0x561D50D4D8959406ull}, {0x13b, 0x0B4948A9E30CF741ull}}},
    {cdal::ids::InventoryTransfer::ApplyNonType2Branch, {{0x245c, 0x0A655BAFE88EE722ull}, {0x245c, 0xD34CADBB23C2C4CDull}, {0x245c, 0xA03CCF70A208BC87ull}, {0x245c, 0xF7BE0E40271FC391ull}}},
    {cdal::ids::InventoryTransfer::ApplyInsertRecords, {{0x716, 0x368BA491CF4FC0CAull}, {0x716, 0x0A0D1751ACAF4EF6ull}, {0x716, 0xD75918ED5F985C93ull}, {0x716, 0xEAE0FA86B883C220ull}}},
    {cdal::ids::pa::ServerGimmickActorComponent::Slot99_Callee, {{0x137, 0x9C22A7809F55B8D3ull}, {0x137, 0x1130732BF777637Bull}, {0x137, 0x1130732BF777637Bull}, {0x137, 0x848847F5053BEDBCull}}},
    {cdal::ids::Inventory::PlanAndInsertItems, {{0x606, 0x0B5B21E3B6B4C405ull}, {0x606, 0x77A2FB26FB564E35ull}, {0x606, 0x81A7FF706E15C507ull}, {0x606, 0x93336D4B9858C281ull}}},
    {cdal::ids::InventoryTransfer::PrepareInsertRecords, {{0x126, 0x0A2B9D764CAE8D74ull}, {0x126, 0x69113EB7E5DF5701ull}, {0x126, 0xC26A02ADF4DCD36Cull}, {0x126, 0x02CA37538AA94EFBull}}},
    {cdal::ids::InventoryTransfer::DispatchStorageItemMove, {{0x3fd, 0x97563ABAE0520227ull}, {0x3fd, 0x5257A5AAF1E50FB9ull}, {0x3fd, 0xF643C35F4C719BAAull}, {0x3fd, 0xCEE6377A388D5704ull}}},
    {cdal::ids::ItemInfo::Lookup, {{0x147, 0xA65E2C8D2DCEBFABull}, {0x147, 0x7B5B655958B041CDull}, {0x147, 0x2022379D69F3FF72ull}, {0x147, 0x4FDD3A4C6472D2D6ull}}},
    {cdal::ids::WorldPickup::ProcessTimerReceipt, {{0x1d55, 0x467D83BC43528A9Bull}, {0x1dd5, 0xAF4E0DADC661154Dull}, {0x1dd5, 0x12101A62FF4999EFull}, {0x1dd5, 0x4C4626519DB3C392ull}}},
    {cdal::ids::LootCatch::ProcessCatchReceipt, {{0x1975, 0xFD0E8F1988211220ull}, {0x1975, 0xA50A22A667622812ull}, {0x1975, 0x7C267DE685B0F894ull}, {0x1975, 0x53B8F4A698242E36ull}}},
    {cdal::ids::Shop::ProcessReorderReceipt, {{0xd0c, 0x715A409523F97F26ull}, {0xcec, 0xFB8D13500AFC2265ull}, {0xcec, 0xAE2ABE22EB2AA12Eull}, {0xcec, 0x9E967944BE11621Aull}}},
    {cdal::ids::Shop::ProcessBuyReceipt, {{0xd7a, 0xEE0CD4143151A8E4ull}, {0xd7a, 0xBC366212331B1C96ull}, {0xd7a, 0x77648A87DC60C54Eull}, {0xd7a, 0xF5F10BDB6BEAE861ull}}},
    {cdal::ids::DirectShop::ExecuteReorder, {{0xb08, 0x795FF0B72F7C35F9ull}, {0xb08, 0x97F97A2F7E497843ull}, {0xb08, 0x49D4633B5DA2137Full}, {0xb08, 0xDC108229105A0BC9ull}}},
    {cdal::ids::DirectShop::ExecuteBuy, {{0x2ed, 0x1E1D31A0CF9C2A19ull}, {0x2ed, 0xBC4F7DDF745C6C70ull}, {0x2ed, 0x6B7CC82F3374F226ull}, {0x2ed, 0x745BDE798BC65946ull}}},
    {cdal::ids::DirectShop::DispatchBuy, {{0xb13, 0x39A5A26F918BC4F0ull}, {0xb23, 0x523D2B6570B03561ull}, {0xb23, 0xA949ABB3B998458Aull}, {0xb23, 0xCA233DD9F34A0DCEull}}},
    {cdal::ids::RetailShop::ExecuteBuy, {{0x7da, 0xD9BE09B391C9E77Dull}, {0x7da, 0x63B6AC4764A62A34ull}, {0x7da, 0x9DDE99C0ABEF8B36ull}, {0x7da, 0xDEA490C5FFB5C7E4ull}}},
    {cdal::ids::RetailShop::SubmitPurchase, {{0x2e9, 0x7CA88E24FA547F2Aull}, {0x2e9, 0x81BA877033A4BC95ull}, {0x2e9, 0x42CE9B260B7C4897ull}, {0x2e9, 0x14577169957F5B8Full}}},
    {cdal::ids::RetailShop::CommitPurchase, {{0x2a4, 0x82E8387A722868F4ull}, {0x2a4, 0xF1268649FBEA0AE9ull}, {0x2a4, 0x31AEEC1B4AB4245Full}, {0x2a4, 0xC1D628E70E764F54ull}}},
    {cdal::ids::RetailShop::UpdateVendorStock, {{0x177, 0xEA0DF8160DEAC616ull}, {0x177, 0xF220B1411E9C94C5ull}, {0x177, 0x1C0BF73CED402E11ull}, {0x177, 0x5B5564F261772BA6ull}}},
};

// WriteOrMergeItem has two additional contiguous chained unwind blocks.
inline constexpr BuildShapes kReceiptMiddle{{0x124, 0x101C7DB5E49D9FDDull}, {0x132, 0x338CD90DDB8069F1ull}, {0x124, 0x93A5F2272D517F42ull}, {0x12c, 0xFB8BCC05E5C25086ull}};
inline constexpr BuildShapes kReceiptTail{{0xa0, 0x4A890B3E73935830ull}, {0xa0, 0xD19881C739B32319ull}, {0xa0, 0x8C414265E8EFB834ull}, {0xa8, 0xBB072A65C998E65Bull}};

// The stripped Steam builds use the verified paired constructor and virtual
// lifecycle to corroborate the public inventory vtables.
struct StrippedBuildShapes {
    CodeShape steam3999;
    CodeShape steam4014;
    CodeShape steam4090;

    constexpr CodeShape For(Build build) const noexcept {
        if (build == Build::Steam3999) return steam3999;
        if (build == Build::Steam4014) return steam4014;
        if (build == Build::Steam4090) return steam4090;
        return {};
    }
};
inline constexpr StrippedBuildShapes kStorageGetPair{{0x3e, 0xBE41F63CBBA69BE9ull}, {0x3e, 0xBE41F63CBBA69BE9ull}, {0x3e, 0xBE41F63CBBA69BE9ull}};
inline constexpr StrippedBuildShapes kStorageAllocatePair{{0x193, 0xBA9CFC6E04B26E49ull}, {0x193, 0xA93D19C932A3A358ull}, {0x193, 0xC07AAFA60D770EBEull}};
inline constexpr StrippedBuildShapes kStorageConstructPair{{0xca, 0xF956A3DA1CF2EE7Aull}, {0xca, 0xD5A386E02D657FFDull}, {0xca, 0xCB70E77B71A68707ull}};
inline constexpr StrippedBuildShapes kDeletePush{{0x5e, 0x988A50D4B53CF6B8ull}, {0x5e, 0x988A50D4B53CF6B8ull}, {0x5e, 0x197DB9008F2CA24Full}};
inline constexpr StrippedBuildShapes kDestroyPush{{0x9a, 0x4166CA5C9EEB4A92ull}, {0x9a, 0xE4F93816871AC888ull}, {0x9a, 0x2C95DE47C8DE2740ull}};
inline constexpr StrippedBuildShapes kPushSecondSlot{{0x172, 0xD7AB40A83B9790E7ull}, {0x172, 0x109EA24A892BE8A3ull}, {0x172, 0x55FB02DD98834B21ull}};
inline constexpr StrippedBuildShapes kDeletePop{{0x5e, 0xA8DB074BCD21CEBCull}, {0x5e, 0xA8DB074BCD21CEBCull}, {0x5e, 0xB6FEA55D458F0E1Eull}};
inline constexpr StrippedBuildShapes kDestroyPop{{0x9a, 0x8AEE70AE793F9BCDull}, {0x9a, 0xC8BC8EBA8D13CC81ull}, {0x9a, 0x210E6C65612BA639ull}};
inline constexpr StrippedBuildShapes kPopSecondSlot{{0x153, 0xA17F4BD66304868Bull}, {0x153, 0x191CD936DE0D99E5ull}, {0x153, 0xB2843C92F7315760ull}};
inline constexpr StrippedBuildShapes kDestroyMove{{0xb9, 0xE3AA7FB6838FDD10ull}, {0xb9, 0x0DBC4558A2204946ull}, {0xb9, 0xBC6716466409E309ull}};
inline constexpr StrippedBuildShapes kMoveSecondSlot{{0xbe, 0xCE407BC39C18876Full}, {0xbe, 0xCE407BC39C18876Full}, {0xbe, 0xCE407BC39C18876Full}};

}  // namespace psm::inventory_contract
