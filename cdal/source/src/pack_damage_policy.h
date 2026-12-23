#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace psm::damage {

inline bool CanScalePreparedDamage(bool incoming, bool dispatcher_fed,
                                   bool stock_dispatcher, bool native_worker_call) noexcept {
    return !dispatcher_fed || stock_dispatcher || (incoming && native_worker_call);
}

inline bool ValidMultiplier(double multiplier) {
    return std::isfinite(multiplier) && multiplier >= 0.0;
}

inline std::int64_t ScaleNegative(std::int64_t delta, double multiplier, bool truncate_magnitude) {
    if (delta == 0 || multiplier == 1.0) {
        return delta;
    }
    const auto product = static_cast<double>(delta) * multiplier;
    const auto scaled = truncate_magnitude ? std::ceil(product) : std::floor(product);
    constexpr auto minimum = (std::numeric_limits<std::int64_t>::min)();
    return scaled <= static_cast<double>(minimum) ? minimum : static_cast<std::int64_t>(scaled);
}

inline std::int64_t ScaleIncomingDamage(std::int64_t delta, double incoming, double health,
                                        double resistance, bool fallback) {
    if (delta >= 0 || !ValidMultiplier(incoming) || !ValidMultiplier(health) ||
        !ValidMultiplier(resistance)) {
        return delta;
    }
    const auto health_factor = health * resistance;
    if (fallback) {
        return ScaleNegative(delta, incoming * health_factor, true);
    }
    // d228's dispatcher rounds the signed input down. Its health commit
    // rounds the magnitude down, so each configured factor is applied once.
    return ScaleNegative(ScaleNegative(delta, incoming, false), health_factor, true);
}

inline std::int64_t ScaleOutgoingDamage(std::int64_t current, std::int64_t native_floor,
                                        std::int64_t delta, double multiplier, bool fallback) {
    if (delta >= 0 || native_floor < 0 || current <= native_floor ||
        multiplier == 1.0 || !ValidMultiplier(multiplier)) {
        return delta;
    }
    const auto damage_to_floor = current - native_floor;
    if (delta <= -damage_to_floor) {
        return delta;
    }

    // Keep nonterminal writes strictly above the native floor. A hit that
    // already reached that floor remains owned by the game's encounter logic.
    const auto maximum_damage = damage_to_floor - 1;
    auto scaled = ScaleNegative(delta, multiplier, fallback);
    if (fallback && scaled == 0 && multiplier > 0.0) {
        scaled = -1;
    }
    return (std::max)(scaled, -maximum_damage);
}

}  // namespace psm::damage
