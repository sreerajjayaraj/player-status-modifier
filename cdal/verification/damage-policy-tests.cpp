#include "pack_damage_policy.h"

#include <cstdint>
#include <cstdio>
#include <limits>

using psm::damage::ScaleIncomingDamage;
using psm::damage::ScaleOutgoingDamage;

int main() {
    unsigned failures = 0;
    const auto check = [&](const char* name, std::int64_t actual, std::int64_t expected) {
        if (actual != expected) {
            std::printf("FAIL %s actual=%lld expected=%lld\n", name,
                        static_cast<long long>(actual), static_cast<long long>(expected));
            ++failures;
        }
    };
    check("incoming uses one component of fall composition", ScaleIncomingDamage(-1650000, 0.1, 1.0, 1.0, false), -165000);
    check("incoming damage and existing resistance compose", ScaleIncomingDamage(-100000, 0.1, 1.0, 0.25, false), -2500);
    check("incoming leaves positive refill alone", ScaleIncomingDamage(500, 0.1, 1.0, 1.0, false), 500);
    check("incoming zero is immunity", ScaleIncomingDamage(-123, 0.0, 1.0, 1.0, false), 0);
    check("invalid multiplier leaves incoming native", ScaleIncomingDamage(-123, -0.1, 1.0, 1.0, false), -123);
    check("incoming extreme multiplier saturates safely", ScaleIncomingDamage(-100, 1e300, 1.0, 1.0, false),
          (std::numeric_limits<std::int64_t>::min)());
    check("player damage source scales ordinary hit", ScaleOutgoingDamage(1000, 0, -100, 1.2, false), -120);
    check("amplification cannot manufacture native zero", ScaleOutgoingDamage(1000, 0, -250, 10, false), -999);
    check("amplification cannot manufacture a phase floor hit", ScaleOutgoingDamage(1000, 500, -250, 10, false), -499);
    check("natural boss lethal hit remains lethal", ScaleOutgoingDamage(1000, 0, -1000, 0.2, false), -1000);
    check("natural native phase transition remains native", ScaleOutgoingDamage(1000, 500, -500, 0.2, false), -500);
    check("native overkill preserved", ScaleOutgoingDamage(1000, 0, -2000, 0.2, false), -2000);
    check("unchanged or invalid native read remains native", ScaleOutgoingDamage(499, 500, -100, 10, false), -100);
    check("incoming remains signed", ScaleIncomingDamage(-3, 0.5, 1.0, 1.0, false), -2);
    check("live fall composition", ScaleIncomingDamage(-1650000, 0.1, 0.1, 1.0, false), -16500);
    check("fallback composes once", ScaleIncomingDamage(-1000, 0.1, 0.1, 1.0, true), -10);
    check("fallback retains positive rounding", ScaleOutgoingDamage(1000, 0, -3, 0.5, true), -1);
    check("verified downstream player HP allows incoming with a foreign dispatcher",
          psm::damage::CanScalePreparedDamage(true, true, false, true), true);
    check("unverified downstream call leaves environmental damage native",
          psm::damage::CanScalePreparedDamage(true, true, false, false), false);
    check("foreign dispatcher retains ownership of outgoing damage",
          psm::damage::CanScalePreparedDamage(false, true, false, true), false);
    check("proven stock dispatcher supports ordinary outgoing damage",
          psm::damage::CanScalePreparedDamage(false, true, true, true), true);
    check("direct HP worker path keeps its native receipt rule",
          psm::damage::CanScalePreparedDamage(true, false, false, false), true);
    if (failures == 0) std::puts("Passed 22 damage-policy checks");
    return failures != 0;
}
