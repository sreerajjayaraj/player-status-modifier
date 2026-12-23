#include "pack_vehicle_policy.h"

#include <cstdint>
#include <limits>

int main() {
    using psm::vehicle::BlackstarRoofGateResult;
    using psm::vehicle::BlackstarVillageBranchFlags;
    using psm::vehicle::BoundedValue;
    using psm::vehicle::PreserveBreath;
    using psm::vehicle::ScaleShipHealing;
    using psm::vehicle::BlackstarSummonSelection;
    const BoundedValue value{100, 0, 1000};
    if (ScaleShipHealing(value, 101, 100) != 200 ||
        ScaleShipHealing(value, 120, 100) != 1000 ||
        ScaleShipHealing(value, 100, 100) != 100 ||
        ScaleShipHealing(value, 90, 100) != 90 ||
        ScaleShipHealing(value, 120, 0) != 100 ||
        ScaleShipHealing(value, 120, 1) != 120 ||
        ScaleShipHealing(value, 103, 0.5) != 101 ||
        ScaleShipHealing(value, 1001, 100) != 1001 ||
        ScaleShipHealing(value, 101, std::numeric_limits<double>::infinity()) != 101) return 1;
    if (PreserveBreath(value, 15) != 100 || PreserveBreath(value, 100) != 100 ||
        PreserveBreath(value, 150) != 150 || PreserveBreath({-1, 0, 1000}, 0) != 0) return 2;

    constexpr std::uint64_t flags = 0x202, zero = 1ull << 6;
    const BlackstarSummonSelection selected{0x1000, 0x2000, 7209, 175};
    if (BlackstarVillageBranchFlags(flags, 1, selected, selected) != (flags | zero)) return 3;
    if (BlackstarVillageBranchFlags(flags | zero, 0, selected, selected) != (flags | zero) ||
        BlackstarVillageBranchFlags(flags, 2, selected, selected) != flags ||
        BlackstarVillageBranchFlags(flags, 1, {}, {}) != flags ||
        BlackstarVillageBranchFlags(flags, 1, selected, {0x3000, 0x2000, 7209, 175}) != flags ||
        BlackstarVillageBranchFlags(flags, 1, selected, {0x1000, 0x3000, 7209, 175}) != flags ||
        BlackstarVillageBranchFlags(flags, 1, selected, {0x1000, 0x2000, 7210, 175}) != flags ||
        BlackstarVillageBranchFlags(flags, 1, selected, {0x1000, 0x2000, 7209, 176}) != flags) return 4;

    constexpr std::uint32_t roof_error = 7024, other_error = 7025;
    if (BlackstarRoofGateResult(roof_error, roof_error, selected, selected) != 0) return 5;
    if (BlackstarRoofGateResult(other_error, roof_error, selected, selected) != other_error ||
        BlackstarRoofGateResult(0, roof_error, selected, selected) != 0 ||
        BlackstarRoofGateResult(roof_error, 0, selected, selected) != roof_error ||
        BlackstarRoofGateResult(UINT32_MAX, UINT32_MAX, selected, selected) != UINT32_MAX ||
        BlackstarRoofGateResult(roof_error, roof_error, {}, {}) != roof_error ||
        BlackstarRoofGateResult(roof_error, roof_error, selected, {0x3000, 0x2000, 7209, 175}) != roof_error ||
        BlackstarRoofGateResult(roof_error, roof_error, selected, {0x1000, 0x3000, 7209, 175}) != roof_error ||
        BlackstarRoofGateResult(roof_error, roof_error, selected, {0x1000, 0x2000, 7210, 175}) != roof_error ||
        BlackstarRoofGateResult(roof_error, roof_error, selected, {0x1000, 0x2000, 7209, 176}) != roof_error) return 6;
    using psm::vehicle::BlackstarPlacementTrace;
    const BlackstarPlacementTrace redirected{selected, 1, roof_error, 0};
    if (!redirected.MatchesPlacement(selected) || redirected.MatchesPlacement({0x3000, 0x2000, 7209, 175}) ||
        redirected.MatchesPlacement({0x1000, 0x2000, 7210, 175}) ||
        redirected.MatchesPlacement({0x1000, 0x2000, 7209, 176})) return 7;
    const BlackstarPlacementTrace refused{selected, 2, other_error, other_error};
    const BlackstarPlacementTrace stock{selected, 3, 0, 0};
    if (refused.MatchesPlacement(selected) || !stock.MatchesPlacement(selected) ||
        BlackstarPlacementTrace{}.MatchesPlacement(selected)) return 8;
    using psm::vehicle::IdentifiesBlackstarTownActor;
    if (!IdentifiesBlackstarTownActor(0x2000, 0x1000, 0x2000, 0x3000, 0x4000) ||
        !IdentifiesBlackstarTownActor(0x4000, 0x1000, 0x2000, 0x3000, 0x4000) ||
        IdentifiesBlackstarTownActor(0x5000, 0x1000, 0x2000, 0x3000, 0x4000) ||
        IdentifiesBlackstarTownActor(0, 0x1000, 0, 0x3000, 0)) return 9;
    return 0;
}
