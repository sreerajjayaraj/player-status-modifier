#pragma once

#include <cstdint>

namespace psm::mount_health {
enum class Kind { Other, Horse, Atag, Blackstar, Wyvern, WhiteBear, SilverFang, RegisteredSpecial };
enum class Ownership { Accepted, Registration, Driver, Foreign };
enum class Readback { Waiting, Confirmed, Ambiguous };

constexpr Kind Identify(std::uint32_t vehicle, std::uint32_t type, std::uint32_t character) noexcept {
    if (!character) return Kind::Other;
    if (vehicle == 16960 && type == 0xA50D2251) return Kind::Horse;
    if (vehicle == 16988 && type == 0x3F87111C &&
        ((character >= 1001984 && character <= 1001986) || character == 1000017 ||
         (character >= 1003562 && character <= 1003564))) return Kind::Atag;
    if (vehicle == 16984 && type == 0x6C25C671 && character == 1000799) return Kind::Blackstar;
    if (vehicle == 16975 && type == 0xA9B3D781 && character == 1004233) return Kind::Wyvern;
    if (vehicle == 16979 && type && character == 1003917) return Kind::WhiteBear;
    if (vehicle == 16966 && type && character == 1003918) return Kind::SilverFang;
    return Kind::Other;
}

constexpr Ownership CheckOwner(Kind kind, std::uint32_t rider, std::uint32_t driver,
                               std::uint32_t owner, std::uint64_t registration) noexcept {
    if (!rider || kind == Kind::Other || (owner && owner != rider) || (driver && driver != rider)) {
        return Ownership::Foreign;
    }
    if ((kind == Kind::Horse || kind == Kind::Wyvern || kind == Kind::WhiteBear ||
         kind == Kind::SilverFang || kind == Kind::RegisteredSpecial) &&
        (owner != rider || !registration || registration == UINT64_MAX)) return Ownership::Registration;
    if (kind != Kind::Horse && driver != rider) return Ownership::Driver;
    return Ownership::Accepted;
}

constexpr Readback CheckReadback(std::uint64_t starting_sequence, std::uint64_t observed_sequence,
                                std::int64_t observed, std::int64_t expected) noexcept {
    if (observed_sequence == starting_sequence) return Readback::Waiting;
    if (starting_sequence != UINT64_MAX && observed_sequence == starting_sequence + 1 &&
        observed == expected) return Readback::Confirmed;
    return Readback::Ambiguous;
}
}
