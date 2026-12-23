#pragma once

#include <cstdint>

namespace psm::atag_trace {
enum class Subject { Unrelated, Mount, Driver };
enum class Stat { Other, Health, Stamina };

constexpr Subject SelectSubject(std::uint32_t uid, std::uint32_t mount, std::uint32_t driver) noexcept {
    if (!uid || !mount || !driver || mount == driver) return Subject::Unrelated;
    if (uid == mount) return Subject::Mount;
    return uid == driver ? Subject::Driver : Subject::Unrelated;
}

constexpr Stat SelectStat(std::uint16_t selector) noexcept {
    if (selector == 0) return Stat::Health;
    return selector == 25 ? Stat::Stamina : Stat::Other;
}
}
