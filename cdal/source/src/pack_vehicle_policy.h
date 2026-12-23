#pragma once

#include <cmath>
#include <cstdint>

namespace psm::vehicle {
struct BlackstarSummonSelection {
    std::uintptr_t frame = 0;
    std::uintptr_t owner = 0;
    std::uint64_t registration = 0;
    std::uint16_t character_row = UINT16_MAX;

    bool operator==(const BlackstarSummonSelection&) const = default;
};

inline bool MatchesBlackstarSelection(const BlackstarSummonSelection& selected,
                                      const BlackstarSummonSelection& current) noexcept {
    return selected.frame && selected.owner && selected.registration &&
        selected.registration != UINT64_MAX && selected.character_row != UINT16_MAX && selected == current;
}

inline std::uint64_t BlackstarVillageBranchFlags(std::uint64_t flags, std::uint8_t restricted,
                                               const BlackstarSummonSelection& selected,
                                               const BlackstarSummonSelection& current) noexcept {
    constexpr std::uint64_t zero_flag = 1ull << 6;
    return restricted == 1 && MatchesBlackstarSelection(selected, current) ? flags | zero_flag : flags;
}

inline std::uint32_t BlackstarRoofGateResult(std::uint32_t native_error, std::uint32_t roof_error,
                                           const BlackstarSummonSelection& selected,
                                           const BlackstarSummonSelection& current) noexcept {
    if (roof_error && roof_error != UINT32_MAX && native_error == roof_error &&
        MatchesBlackstarSelection(selected, current)) return 0;
    return native_error;
}

struct BlackstarPlacementTrace {
    BlackstarSummonSelection selected{};
    std::uint64_t attempt = 0;
    std::uint32_t first_result = 0;
    std::uint32_t continuation = 0;

    bool MatchesPlacement(const BlackstarSummonSelection& current) const noexcept {
        return attempt && !continuation && MatchesBlackstarSelection(selected, current);
    }
};

inline bool IdentifiesBlackstarTownActor(std::uintptr_t actor, std::uintptr_t rider,
                                         std::uintptr_t server_rider, std::uintptr_t mount,
                                         std::uintptr_t server_mount) noexcept {
    return actor && (actor == rider || actor == server_rider || actor == mount || actor == server_mount);
}

struct BoundedValue {
    std::int64_t current;
    std::int64_t minimum;
    std::int64_t maximum;

    bool contains(std::int64_t value) const noexcept {
        return minimum >= 0 && minimum <= value && value <= maximum;
    }

    bool operator==(const BoundedValue&) const = default;
};

inline std::int64_t ScaleShipHealing(const BoundedValue& bounds, std::int64_t native,
                                     double multiplier) noexcept {
    if (!bounds.contains(bounds.current) || !bounds.contains(native) || native <= bounds.current ||
        !std::isfinite(multiplier) || multiplier < 0 || multiplier == 1) return native;

    const auto missing = bounds.maximum - bounds.current;
    const auto delta = native - bounds.current;
    const auto scaled = std::floor(static_cast<double>(delta) * multiplier);
    if (!std::isfinite(scaled) || scaled >= static_cast<double>(missing)) return bounds.maximum;
    return bounds.current + static_cast<std::int64_t>(scaled);
}

inline std::int64_t PreserveBreath(const BoundedValue& bounds, std::int64_t native) noexcept {
    return bounds.contains(bounds.current) && bounds.contains(native) && native < bounds.current
        ? bounds.current : native;
}
}  // namespace psm::vehicle
