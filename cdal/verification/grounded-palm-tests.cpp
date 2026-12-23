#include "pack_grounded_palm.cpp"

#include <cstdio>

ModConfig GetConfig() { return {}; }
void Log(const char*, ...) {}
void psm::Disable(cdal::Feature&, const std::string&) {}
bool psm::PackedActorAvailable() noexcept { return true; }
bool psm::ReadControlledActor(ControlledActor&) noexcept { return false; }
bool psm::ReadPackedSpiritServerEntry(std::uintptr_t, ControlledActor&) noexcept { return false; }
bool psm::ReadPackedSpiritServerBinding(std::uintptr_t&, std::uint16_t&, ControlledActor&) noexcept { return false; }
bool psm::ReadPackedSpiritSelector(std::uint16_t) noexcept { return false; }
bool psm::StockCodeMatches(std::uintptr_t) noexcept { return false; }

int main() {
    using namespace psm;
    const Player player{{1, 2, 3, 4, 5}, nullptr, 6, 7, 8, 9};
    auto next_player = player;
    next_player.owner.actor = 10;
    int failures = 0;
    const auto expect = [&](bool pass, const char* message) {
        std::printf("%s %s\n", pass ? "PASS" : "FAIL", message);
        failures += !pass;
    };
    const std::array<std::uint8_t, 0x54> ground_3850{
        0x48, 0x8B, 0x41, 0x68, 0x48, 0x8B, 0x48, 0x40, 0x48, 0x8B, 0x81, 0xC8,
        0x00, 0x00, 0x00, 0x48, 0x8B, 0x48, 0x60, 0x48, 0x8B, 0x81, 0xD8, 0x00,
        0x00, 0x00, 0x80, 0xB8, 0xA0, 0x10, 0x00, 0x00, 0x00, 0x74, 0x09, 0x83,
        0xB8, 0x80, 0x10, 0x00, 0x00, 0xFF, 0x75, 0x25, 0x80, 0xB8, 0xA1, 0x10,
        0x00, 0x00, 0x00, 0x75, 0x19, 0x48, 0x8B, 0x81, 0x40, 0x01, 0x00, 0x00,
        0x80, 0xB8, 0x70, 0x04, 0x00, 0x00, 0x01, 0x74, 0x0C, 0x80, 0xB8, 0xFE,
        0x02, 0x00, 0x00, 0x00, 0x74, 0x03, 0x32, 0xC0, 0xC3, 0xB0, 0x01, 0xC3
    };
    const std::array<std::uint8_t, 0x54> ground_3999{
        0x48, 0x8B, 0x41, 0x68, 0x48, 0x8B, 0x48, 0x40, 0x48, 0x8B, 0x81, 0xC8,
        0x00, 0x00, 0x00, 0x48, 0x8B, 0x48, 0x60, 0x48, 0x8B, 0x81, 0xD8, 0x00,
        0x00, 0x00, 0x80, 0xB8, 0xC8, 0x10, 0x00, 0x00, 0x00, 0x74, 0x09, 0x83,
        0xB8, 0xA8, 0x10, 0x00, 0x00, 0xFF, 0x75, 0x25, 0x80, 0xB8, 0xC9, 0x10,
        0x00, 0x00, 0x00, 0x75, 0x19, 0x48, 0x8B, 0x81, 0x40, 0x01, 0x00, 0x00,
        0x80, 0xB8, 0x60, 0x04, 0x00, 0x00, 0x01, 0x74, 0x0C, 0x80, 0xB8, 0xFE,
        0x02, 0x00, 0x00, 0x00, 0x74, 0x03, 0x32, 0xC0, 0xC3, 0xB0, 0x01, 0xC3
    };
    const auto compact_ground = DecodeGroundingLayout(ground_3850);
    const auto expanded_ground = DecodeGroundingLayout(ground_3999);
    expect(compact_ground && compact_ground->support_enabled == 0x10A0 &&
           compact_ground->support_id == 0x1080 && compact_ground->alternate == 0x10A1 &&
           compact_ground->touching == 0x470 && compact_ground->contact_state == 0x2FE &&
           compact_ground->support_object == 0xD8 && compact_ground->contact_object == 0x140,
           "stock 3850 grounding leaf supplies the support and contact operands");
    expect(expanded_ground && expanded_ground->support_enabled == 0x10C8 &&
           expanded_ground->support_id == 0x10A8 && expanded_ground->alternate == 0x10C9 &&
           expanded_ground->touching == 0x460 && expanded_ground->contact_state == 0x2FE &&
           expanded_ground->support_object == 0xD8 && expanded_ground->contact_object == 0x140,
           "stock 3999 grounding leaf supplies the moved support and contact operands");
    auto wrong_ground = ground_3999;
    wrong_ground[0x21] = 0x75;
    expect(!DecodeGroundingLayout(wrong_ground), "changed native grounding branch is refused");
    wrong_ground = ground_3999;
    wrong_ground[0x25] = 0xC8;
    expect(!DecodeGroundingLayout(wrong_ground), "overlapping support ID and flag are refused");
    auto relocated_owners = ground_3999;
    relocated_owners[0x16] = 0xE0;
    relocated_owners[0x38] = 0x48;
    const auto relocated = DecodeGroundingLayout(relocated_owners);
    expect(relocated && relocated->support_object == 0xE0 && relocated->contact_object == 0x148,
           "stock witness supports both published owner pointers moving");
    relocated_owners[0x38] = 0x49;
    expect(!DecodeGroundingLayout(relocated_owners), "unaligned contact pointer offset is refused");
    g_sites.grounding = relocated.value_or(GroundingLayout{});
    alignas(8) std::array<std::byte, 0x108> motion{};
    alignas(8) std::array<std::byte, 0x150> physics{};
    alignas(8) std::array<std::byte, 0x10D0> ground{};
    alignas(8) std::array<std::byte, 0x478> contact{};
    const auto store = [](auto& buffer, std::size_t offset, auto value) {
        std::memcpy(buffer.data() + offset, &value, sizeof value);
    };
    store(motion, 0x60, physics.data());
    store(physics, 0xE0, ground.data());
    store(physics, 0x148, contact.data());
    store(ground, 0x10C8, std::uint8_t{1});
    store(ground, 0x10A8, std::int32_t{7});
    store(contact, 0x2FE, std::uint8_t{1});
    expect(IsGrounded(reinterpret_cast<std::uintptr_t>(motion.data())),
           "grounding uses the moved 3999 support flag");
    store(ground, 0x10A8, std::int32_t{-1});
    expect(!IsGrounded(reinterpret_cast<std::uintptr_t>(motion.data())),
           "no active support or contact keeps an aerial palm outside the grounded tracker");
    store(contact, 0x460, std::uint8_t{1});
    expect(IsGrounded(reinterpret_cast<std::uintptr_t>(motion.data())),
           "grounding reads the moved 3999 contact byte");
    store(ground, 0x10C9, std::uint8_t{1});
    expect(!IsGrounded(reinterpret_cast<std::uintptr_t>(motion.data())),
           "the alternate flag still blocks the contact branch");

    const auto start = [&] {
        g_state = {};
        ObserveSample(player, Action::Idle, 100);
        ObserveSample(player, Action::FirstPalm, 132);
        ObserveSample(player, Action::FirstPalm, 292);
    };
    const auto finish = [&] {
        start();
        ObserveSample(player, Action::Idle, 324);
    };

    const NativeAction upper_palm{kFirstSkill, kFirstAction, 2, true};
    const NativeAction lower_follow_up{kFirstSkill + 2, 1, 1, true};
    auto upper_idle = upper_palm;
    upper_idle.active = false;
    expect(ClassifyAction(upper_palm, lower_follow_up) == Action::FirstPalm,
           "upper state 2 suppresses a competing raw lower slot during the first palm");
    expect(ClassifyAction(upper_idle, lower_follow_up) == Action::Idle,
           "upper state 2 suppresses a retained raw lower slot at idle");
    expect(ClassifyAction(NativeAction{}, lower_follow_up) == Action::Other,
           "a native follow-up in the selected lower slot remains visible");
    expect(ClassifyAction(NativeAction{kFirstSkill, 0x37FA1191, 2, true}, lower_follow_up) ==
               Action::FirstPalm &&
           ClassifyAction(NativeAction{kFirstSkill, 0x7834C606, 2, true}, lower_follow_up) ==
               Action::FirstPalm,
           "both verified first-palm clip variants enter the isolated cast tracker");
    expect(ClassifyAction(NativeAction{kFirstSkill, 0x9134A0C8, 2, true}, lower_follow_up) == Action::Other,
           "the aerial palm clip cannot enter the grounded cast tracker");
    const NativeAction upper_locomotion{0, 0x25DC7FB9, 3, true};
    const NativeAction lower_wait{10009, 0x26107D3C, 2, true};
    expect(IsNativeWaitPair(upper_locomotion, lower_wait),
           "the published locomotion and wait pair can authorize the early server debit");
    expect(IsNativeWaitPair(upper_locomotion, NativeAction{10009, 0xB1AF75E3, 2, true}),
           "the verified weapon wait pair remains eligible for the early debit");
    expect(!IsNativeWaitPair(NativeAction{0, 0xA95C2395, 2, true}, lower_wait),
           "the skill-zero palm recovery branch still allows a combo and cannot authorize a debit");
    expect(!IsNativeWaitPair(NativeAction{0, 0x958B6C5F, 2, true}, lower_wait),
           "a second skill-zero combo branch also remains ineligible");
    expect(!IsNativeWaitPair(upper_idle, lower_wait) &&
           !IsNativeWaitPair(upper_locomotion, NativeAction{10009, 0x26107D3C, 2, false}),
           "an inactive slot cannot prove the neutral pair");
    expect(ClassifyAction(upper_locomotion, lower_wait) == Action::Idle,
           "the live locomotion and Skill_Wait pair is idle");
    expect(ClassifyAction(NativeAction{}, lower_wait) == Action::Idle,
           "Skill_Wait is idle when the native lower lane is selected");
    start();
    ObserveSample(player, ClassifyAction(upper_locomotion, lower_wait), 324);
    expect(g_state.phase == Phase::Completed,
           "returning to the native wait lane completes the isolated palm");

    finish();
    ObserveSample(player, Action::Idle, 474);
    ObserveSample(player, Action::Idle, 600);
    expect(!ReadyForServerDebit(g_state, 600), "an idle-looking cast without the neutral pair cannot spend early");
    ObserveSample(player, Action::Idle, 620, {}, true);
    ObserveSample(player, Action::Idle, 820, {}, true);
    expect(!ReadyForServerDebit(g_state, 879) && ReadyForServerDebit(g_state, 880),
           "the early debit becomes eligible only after the full neutral wait");
    ObserveSample(player, Action::Other, 884);
    expect(!ReadyForServerDebit(g_state, 884), "a newly observed combo cancels an early debit before dispatch");

    finish();
    expect(g_state.phase == Phase::Completed && g_state.complete == 324 && g_state.cast,
           "one fully observed grounded palm creates a completed candidate");
    ObserveSample(player, Action::Other, 356);
    expect(g_state.phase == Phase::NeedIdle && !g_state.cast,
           "a combo continuation cancels the isolated candidate");

    auto published_palm = upper_palm;
    published_palm.instance = {11, 12};
    g_state = {};
    ObserveSample(player, Action::Idle, 100);
    ObserveSample(player, Action::FirstPalm, 132, published_palm);
    ObserveSample(player, Action::FirstPalm, 292, published_palm);
    ObserveSample(player, Action::Idle, 324);
    const auto cast = g_state.cast;
    ObserveSample(player, Action::FirstPalm, 375, published_palm);
    expect(g_state.phase == Phase::Casting && g_state.cast == cast,
           "the same published cast resumes without replacing the candidate after a 51-ms idle sample");
    ObserveSample(player, Action::Idle, 430);
    expect(g_state.phase == Phase::Completed && g_state.complete == 430 && g_state.cast == cast,
           "the original cast must settle from its last return to idle");
    published_palm.instance.publication = 13;
    ObserveSample(player, Action::FirstPalm, 470, published_palm);
    expect(g_state.phase == Phase::NeedIdle && !g_state.cast,
           "a distinct publication cancels the still-unsettled isolated candidate");

    start();
    CancelForDebit(300);
    ObserveSample(player, Action::Idle, 324);
    expect(g_state.phase == Phase::Idle && g_state.spent == 300,
           "a native debit during the cast prevents fallback at idle");

    start();
    ObserveSample(player, Action::Unavailable, 324);
    ObserveSample(player, Action::Idle, 356);
    expect(g_state.phase == Phase::Idle && !g_state.cast,
           "losing the grounded or focused context discards the cast");

    finish();
    ObserveSample(next_player, Action::Idle, 356);
    expect(g_state.phase == Phase::Idle && !g_state.cast,
           "a changed controlled actor discards the completed cast");

    start();
    ObserveSample(player, Action::Idle, 524);
    expect(g_state.phase == Phase::Idle && !g_state.cast,
           "a missing observation interval cannot complete a cast");

    g_state = {};
    ObserveSample(player, Action::FirstPalm, 132);
    ObserveSample(player, Action::FirstPalm, 292);
    ObserveSample(player, Action::Idle, 324);
    expect(g_state.phase == Phase::Idle && !g_state.cast,
           "a cast already in progress at first observation cannot be charged");

    return failures ? 1 : 0;
}
