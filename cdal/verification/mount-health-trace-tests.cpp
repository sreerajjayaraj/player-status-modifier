#include "mount_health_policy.h"
#include "atag_trace_policy.h"

#include <cstdio>

using namespace psm::mount_health;

int main() {
    unsigned failed = 0;
    const auto check = [&](bool condition, const char* description) {
        std::printf("%s %s\n", condition ? "PASS" : "FAIL", description);
        if (!condition) ++failed;
    };
    check(Identify(16960, 0xA50D2251, 1000070) == Kind::Horse, "ordinary horse definition");
    check(Identify(16988, 0x3F87111C, 1001984) == Kind::Atag &&
          Identify(16988, 0x3F87111C, 1003564) == Kind::Atag, "named A.T.A.G. variants");
    check(Identify(16984, 0x6C25C671, 1000799) == Kind::Blackstar, "named Blackstar");
    check(Identify(16975, 0xA9B3D781, 1004233) == Kind::Wyvern, "registered Wyvern definition");
    check(Identify(16979, 1, 1003917) == Kind::WhiteBear &&
          Identify(16966, 1, 1003918) == Kind::SilverFang,
          "ridden White Bear and Silver Fang are recognized by their linked catalogue rows");
    check(Identify(16988, 0x3F87111C, 1001467) == Kind::Other &&
          Identify(16984, 0x6C25C671, 60003) == Kind::Other &&
          Identify(16975, 0xA9B3D781, 30507) == Kind::Other &&
          Identify(16965, 0xA50D2251, 1000070) == Kind::Other &&
          Identify(16960, 0xA50D2251, 0) == Kind::Other, "wrong definition or missing CharacterInfo rejected");

    constexpr std::uint32_t rider = 0x123400DE, foreign = 0xA23400DE;
    check(CheckOwner(Kind::Horse, rider, 0, rider, 41) == Ownership::Accepted &&
          CheckOwner(Kind::Horse, rider, 0, rider, UINT64_MAX) == Ownership::Registration,
          "horse requires a valid matching registration");
    check(CheckOwner(Kind::Wyvern, rider, rider, rider, 41) == Ownership::Accepted &&
          CheckOwner(Kind::Wyvern, rider, rider, 0, 0) == Ownership::Registration,
          "Wyvern requires the driver and the registration");
    check(CheckOwner(Kind::Atag, rider, rider, 0, 0) == Ownership::Accepted &&
          CheckOwner(Kind::Blackstar, rider, 0, 0, 0) == Ownership::Driver,
          "A.T.A.G. and Blackstar require the driver, with optional registration");
    check(CheckOwner(Kind::Atag, rider, foreign, 0, 0) == Ownership::Foreign &&
          CheckOwner(Kind::Wyvern, rider, rider, foreign, 41) == Ownership::Foreign,
          "foreign actor and registration use full UID equality");
    check(CheckReadback(12, 12, 800, 780) == Readback::Waiting &&
          CheckReadback(12, 13, 780, 780) == Readback::Confirmed,
          "readback requires the exact next native write and expected HP");
    check(CheckReadback(12, 14, 780, 780) == Readback::Ambiguous &&
          CheckReadback(12, 13, 790, 780) == Readback::Ambiguous &&
          CheckReadback(UINT64_MAX, 0, 780, 780) == Readback::Ambiguous,
          "intervening writes, mismatches and wrap cannot confirm a request");
    using psm::atag_trace::SelectSubject;
    using psm::atag_trace::SelectStat;
    using psm::atag_trace::Subject;
    using psm::atag_trace::Stat;
    check(SelectSubject(0x20002, 0x20002, 0x10001) == Subject::Mount &&
          SelectSubject(0x10001, 0x20002, 0x10001) == Subject::Driver,
          "A.T.A.G. and driver retain distinct subject identities");
    check(SelectSubject(0x30002, 0x20002, 0x10001) == Subject::Unrelated &&
          SelectSubject(0x10001, 0x10001, 0x10001) == Subject::Unrelated &&
          SelectSubject(0, 0, 0x10001) == Subject::Unrelated,
          "wrong full UID, alias and missing ride are excluded");
    check(SelectStat(0) == Stat::Health && SelectStat(25) == Stat::Stamina &&
          SelectStat(26) == Stat::Other && SelectStat(UINT16_MAX) == Stat::Other,
          "3850 Health and Stamina selectors are separate from Spirit and missing entries");
    return failed != 0;
}
