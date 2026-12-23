#include "pack_vehicle.cpp"

#include <cstdarg>
#include <cstdio>
#include <string_view>

namespace {
ModConfig config;
psm::ControlledActor selected;
unsigned failures = 0;
std::string last_feature_refusal;
std::string last_ship_log;
unsigned ship_log_count = 0;

void Check(bool passed, const char* description) {
    std::printf("%s %s\n", passed ? "PASS" : "FAIL", description);
    failures += !passed;
}

template<std::size_t N>
struct Bytes {
    alignas(std::uintptr_t) std::array<std::uint8_t, N> data{};

    std::uintptr_t address() const { return reinterpret_cast<std::uintptr_t>(data.data()); }

    template<typename T>
    void set(std::size_t offset, T value) { std::memcpy(data.data() + offset, &value, sizeof(value)); }
};

struct Bank {
    Bytes<0x1C0> actor, components;
    Bytes<0x310> marker;
    Bytes<0xA0> owner;
    Bytes<0x120> entries;
    Bytes<0x10> metadata;

    Bank(std::uint32_t uid, std::uint8_t category, std::uint16_t character_row = 0) {
        actor.set(0x60, uid);
        actor.set(0x68, components.address());
        actor.set(0x88, metadata.address());
        metadata.set(1, category);
        components.set(0x20, marker.address());
        marker.set(0x08, actor.address());
        marker.set(0x18, owner.address());
        marker.set(0x30, character_row);
        owner.set(0, marker.address());
        owner.set(0x58, entries.address());
        entries.set(0x08, std::int64_t{100});
        entries.set(0x18, std::int64_t{1000});
        entries.set(0x90, std::uint16_t{1});
        entries.set(0x98, std::int64_t{70});
        entries.set(0xA8, std::int64_t{100});
    }
};

struct Catalog {
    Bytes<0x30> manager;
    Bytes<0x90> records;
    std::uintptr_t slot = manager.address();

    Catalog() {
        manager.set(0x18, records.address());
        manager.set(0x20, std::uint32_t{3});
    }

    std::uintptr_t address() const { return reinterpret_cast<std::uintptr_t>(&slot); }
    void set(std::uint16_t index, std::uintptr_t row) { records.set(index * 0x30 + 0x20, row); }
};

constexpr psm::ActorOffsets kOffsets{0x68, 0x20, 0x18, 0x60, 0x293, 0x30, 0x58, 0x08, 0x18, 0x20, 0x28};
constexpr std::uintptr_t kServerNormal = 0x16000, kServerChild = 0x17000, kServerStatus = 0x18000;

void CheckVehicleInfoLayout() {
    Bytes<0xB0> character;
    Bytes<0x60> row;
    Catalog characters, vehicles;
    character.set(0, std::uint32_t{1001984});
    character.set(0x9E, std::uint16_t{2});
    characters.set(0, character.address());
    vehicles.set(2, row.address());
    psm::ship_addresses = {kOffsets, characters.address(), 0, vehicles.address(), kServerNormal, kServerChild};
    psm::Vessel ride{};
    ride.source_index = 0;
    ride.category = 4;
    row.set(0, std::uint16_t{16988});
    row.set(0x09, std::uint8_t{71});
    row.set(0x0D, std::uint8_t{11});
    row.set(0x40, std::uint32_t{0x3F87111C});
    psm::MountDefinition mount{};
    const char* reason = "";
    Check(psm::ReadMountDefinition(ride, 2, row.address(), mount, &reason) &&
          mount.kind == psm::Kind::Atag && mount.vehicle_key == 16988,
          "3850 A.T.A.G. row ignores crew audio and minimum platform hit impulse");
    row.set(0x08, std::uint8_t{1});
    Check(!psm::ReadMountDefinition(ride, 2, row.address(), mount, &reason) &&
          std::strcmp(reason, "vehicle-row-blocked") == 0, "3850 blocked byte refuses mounts");
    row.set(0x08, std::uint8_t{0});
    row.set(0x0B, std::uint8_t{1});
    Check(!psm::ReadMountDefinition(ride, 2, row.address(), mount, &reason) &&
          std::strcmp(reason, "vehicle-row-is-platform") == 0, "3850 platform byte refuses mounts");

    row.set(0, std::uint16_t{16970});
    row.set(0x0A, std::uint8_t{1});
    row.set(0x40, std::uint32_t{0x4798223F});
    psm::VesselMetadata vessel{};
    Check(psm::ReadVesselMetadata(ride, 2, row.address(), vessel) && vessel.key == 16970,
          "3850 platform vessel row ignores HUD count and minimum platform hit impulse");
    row.set(0x08, std::uint8_t{1});
    Check(!psm::ReadVesselMetadata(ride, 2, row.address(), vessel), "3850 blocked byte refuses platforms");
}

void CheckShip() {
    Bank player(10, 1), hud_ship(20, 4), hull(20, 4), npc(30, 4);
    Bytes<0x400> controller, frame;
    Bytes<0x28> component, ride_record;
    Bytes<0xB0> source;
    Bytes<0x60> vehicle;
    Catalog chars, gimmicks, vehicles;
    player.components.set(0x48, component.address());
    component.set(0x18, ride_record.address());
    ride_record.set(0x10, std::uint32_t{20});
    controller.set(0x370, std::uint32_t{20});
    source.set(0x9E, std::uint16_t{1});
    vehicle.set(0, std::uint16_t{16970});
    vehicle.set(0x40, std::uint32_t{0x4798223F});
    vehicle.set(0x0B, std::uint8_t{1});
    chars.set(0, source.address());
    vehicles.set(1, vehicle.address());
    frame.set(0x1A0, std::uint16_t{1});
    hull.actor.set(0, kServerNormal);
    npc.actor.set(0, kServerChild);
    selected = {0x19000, player.actor.address(), 0, player.owner.address(), 0};
    psm::ship_addresses = {kOffsets, chars.address(), gimmicks.address(), vehicles.address(), kServerNormal, kServerChild};
    psm::ship_ready.store(true);

    cdal_context context{};
    const auto select_ship = [&] {
        context.rbp = frame.address();
        context.rsi = controller.address();
        context.r13 = hud_ship.actor.address();
        context.rcx = vehicle.address();
        psm::ObserveMounted(context);
        psm::ObserveVehicleInfo(context);
    };
    select_ship();
    const auto query = [&](const Bank& bank, std::uintptr_t selector = 0) {
        context.rsi = bank.owner.address();
        context.rax = bank.entries.address();
        context.rbx = selector;
        psm::ObserveShipHealth(context);
    };
    query(npc);
    Check(psm::ship_entry.load() == 0, "an unrelated native hull query cannot bind");

    query(hull);
    Check(psm::ship_entry.load() == hull.entries.address(), "current occupied ship binds its separate server entry");

    auto commit = [&](std::uintptr_t entry, std::uintptr_t request) {
        context.rdi = entry;
        context.rbx = request;
        psm::ScaleOccupiedShip(context);
        return context.rbx;
    };
    hull.entries.set(0x48, std::uint64_t{20});
    Check(commit(hull.entries.address(), 101) == 200, "occupied ship positive native heal scales once");
    Check(last_ship_log.starts_with("ship-healing: request id=1 ") &&
          last_ship_log.find("before=100 native=101 adjusted=200 after=unobserved") != std::string::npos,
          "a scaled request logs the adjusted argument while native Health remains unobserved");
    const auto request_count = ship_log_count;
    query(hull);
    Check(ship_log_count == request_count, "a typed query with the same sequence waits for the native write");
    hull.entries.set(0x08, std::int64_t{200});
    hull.entries.set(0x48, std::uint64_t{21});
    query(npc);
    query(hull, 1);
    Check(ship_log_count == request_count, "only the bound hull's typed Health query can settle a request");
    query(hull);
    Check(ship_log_count == request_count + 1 && last_ship_log.starts_with("ship-healing: settled id=1 ") &&
          last_ship_log.find("after=200") != std::string::npos,
          "one native sequence advance confirms the scaled balance on the exact typed server entry");
    query(hull);
    Check(ship_log_count == request_count + 1, "a settled request logs only once");

    Check(commit(hull.entries.address(), 201) == 300, "a later positive ship heal still scales");
    hull.entries.set(0x08, std::int64_t{300});
    hull.entries.set(0x48, std::uint64_t{23});
    query(hull);
    Check(last_ship_log.starts_with("ship-healing: readback-ambiguous id=2 "),
          "the expected value after two native writes cannot establish settlement");

    Check(commit(hull.entries.address(), 90) == 90, "occupied ship damage passes through");
    Check(commit(player.entries.address(), 101) == 101 && commit(npc.entries.address(), 101) == 101,
          "player and unrelated vessel entries pass through");
    Check(commit(hull.entries.address(), 301) == 400, "a third native heal is awaiting readback");
    controller.set(0x370, std::uint32_t{0});
    ride_record.set(0x10, std::uint32_t{0});
    Check(commit(hull.entries.address(), 301) == 301 && psm::ship_entry.load() == 0,
          "dismount revokes a stale hull even before the next HUD callback");
    Check(last_ship_log.starts_with("ship-healing: readback-revoked id=3 "),
          "loss of live ownership revokes the pending ship readback");
    const auto revoked_count = ship_log_count;
    hull.entries.set(0x08, std::int64_t{400});
    hull.entries.set(0x48, std::uint64_t{24});
    query(hull);
    Check(ship_log_count == revoked_count, "the old hull cannot settle after ownership revocation");

    controller.set(0x370, std::uint32_t{20});
    ride_record.set(0x10, std::uint32_t{20});
    select_ship();
    query(hull);
    Check(commit(hull.entries.address(), 401) == 500, "the hull can be bound again on a fresh ride");
    psm::ship_readback.tick = GetTickCount64() - psm::kShipReadbackLifetime;
    hull.entries.set(0x08, std::int64_t{500});
    hull.entries.set(0x48, std::uint64_t{25});
    query(hull);
    Check(last_ship_log.starts_with("ship-healing: readback-revoked id=4 ") &&
          last_ship_log.ends_with("reason=expired") && psm::ship_entry.load() == hull.entries.address(),
          "an expired request cannot settle and its readback expiry leaves ship ownership intact");

    Check(commit(hull.entries.address(), 501) == 600, "an expired observation does not affect later scaling");
    hull.entries.set(0x08, std::int64_t{501});
    hull.entries.set(0x48, std::uint64_t{26});
    query(hull);
    Check(last_ship_log.starts_with("ship-healing: readback-ambiguous id=5 ") &&
          last_ship_log.find("observed=501") != std::string::npos,
          "one native write with a different balance still cannot confirm the adjusted request");

    Check(commit(hull.entries.address(), 502) == 601, "the next pending request is scaled");
    Check(commit(hull.entries.address(), 450) == 450 &&
          last_ship_log.starts_with("ship-healing: readback-revoked id=6 ") &&
          last_ship_log.ends_with("reason=superseded-by-setter"),
          "an intervening native damage setter revokes the observation and keeps its original value");

    Check(commit(hull.entries.address(), 502) == 601, "a pending request exists before the dismount callback");
    context.rsi = controller.address();
    psm::ObserveUnridden(context);
    Check(last_ship_log.starts_with("ship-healing: readback-revoked id=7 ") && psm::ship_entry.load() == 0,
          "the dismount callback immediately drops the pending request and binding");

    select_ship();
    query(hull);
    Check(commit(hull.entries.address(), 502) == 601, "a fresh binding observes the next scaled request");
    auto replacement = hull.entries;
    replacement.set(0x08, std::int64_t{601});
    replacement.set(0x48, std::uint64_t{27});
    hull.owner.set(0x58, replacement.address());
    context.rax = replacement.address();
    context.rbx = 0;
    psm::ObserveShipHealth(context);
    Check(last_ship_log.starts_with("ship-healing: readback-revoked id=8 ") && psm::ship_entry.load() == 0,
          "even the expected balance and sequence in a replacement entry cannot settle the request");

    hull.owner.set(0x58, hull.entries.address());
    select_ship();
    query(hull);
    psm::ship_healing_logs = psm::kShipHealingLogLimit;
    const auto capped_count = ship_log_count;
    Check(commit(hull.entries.address(), 502) == 601, "the ship log cap leaves positive scaling active");
    hull.entries.set(0x08, std::int64_t{601});
    hull.entries.set(0x48, std::uint64_t{27});
    query(hull);
    Check(ship_log_count == capped_count && psm::ship_entry.load() == hull.entries.address(),
          "the ship log cap suppresses both request and readback while ownership remains active");
    context.rsi = controller.address();
    psm::ObserveUnridden(context);
}

void CheckMountTrace() {
    constexpr std::uint32_t rider = 0x10001, ride = 0x20002;
    Bank player(rider, 1), hud(ride, 4), server(ride, 4), unrelated(0x30002, 4);
    Bytes<0x400> controller, frame;
    Bytes<0x28> component, ride_record, registration;
    Bytes<0xB0> character;
    Bytes<0x60> vehicle;
    Bytes<0x200> stack;
    Catalog chars, vehicles;
    std::uintptr_t world_slot = frame.address();
    player.components.set(0x48, component.address());
    component.set(0x18, ride_record.address());
    ride_record.set(0x10, ride);
    controller.set(0x370, ride);
    registration.set(0x18, rider);
    registration.set(0x20, std::uint64_t{123});
    hud.components.set(0x118, registration.address());
    server.actor.set(0, kServerNormal);
    unrelated.actor.set(0, kServerNormal);
    character.set(0, std::uint32_t{1000070});
    character.set(0x9E, std::uint16_t{1});
    vehicle.set(0, std::uint16_t{16960});
    vehicle.set(0x40, std::uint32_t{0xA50D2251});
    chars.set(0, character.address());
    vehicles.set(1, vehicle.address());
    frame.set(0x1A0, std::uint16_t{1});
    selected = {0x19000, player.actor.address(), 0, player.owner.address(), 0};
    psm::ship_addresses = {kOffsets, chars.address(), 0, vehicles.address(), kServerNormal, kServerChild};
    psm::mount_trace_world = reinterpret_cast<std::uintptr_t>(&world_slot);
    psm::mount_delta_return = 0x11000;
    psm::mount_trace_ready.store(true);

    cdal_context native{};
    native.rsi = controller.address();
    native.r13 = hud.actor.address();
    native.r15 = player.actor.address();
    native.rbp = frame.address();
    native.rax = 0;
    native.rcx = vehicle.address();
    ride_record.set(0x10, 0x30002u);
    psm::TraceMountMounted(native);
    const auto& refused = psm::mount_events[psm::mount_event_count - 1];
    Check(std::strcmp(refused.detail, "hud-and-native-ride-uid-differ") == 0 &&
          refused.hud_uid == ride && refused.link_uid == 0x30002 && refused.actor_uid == ride,
          "a first-gate HUD rejection retains the exact guard and both observed UIDs");
    ride_record.set(0x10, ride);
    psm::TraceMountMounted(native);
    psm::TraceMountVehicleInfo(native);
    Check(!psm::mount_binding.generation, "the game fallback VehicleInfo row cannot open a mount trace");
    native.rax = native.rcx;
    psm::TraceMountMounted(native);
    psm::TraceMountVehicleInfo(native);
    Check(psm::mount_binding.definition.kind == psm::Kind::Horse, "registered horse opens read-only trace");

    const auto query = [](const Bank& bank) {
        cdal_context call{};
        call.rsi = bank.owner.address();
        call.rax = bank.entries.address();
        psm::TraceMountHealthQuery(call);
    };
    query(unrelated);
    Check(!psm::mount_entries[1].load(), "same low UID bits cannot bind server Health");
    query(hud);
    query(server);
    Check(psm::mount_entries[0].load() == hud.entries.address() &&
          psm::mount_entries[1].load() == server.entries.address(), "HUD and exact same-UID server banks stay distinct");

    cdal_context request{};
    request.rdi = server.entries.address();
    request.rsp = stack.address();
    request.r8 = 80;
    request.rbx = 80;
    stack.set(0x68, reinterpret_cast<std::uintptr_t>(&CheckMountTrace));
    const auto entry_before = server.entries.data;
    const auto context_before = request;
    psm::TraceMountBoundedWrite(request);
    Check(server.entries.data == entry_before &&
          std::memcmp(&request, &context_before, sizeof(request)) == 0 &&
          psm::mount_binding.pending_writes[1].event.transaction != 0,
          "bounded request is observed without changing the game context or Health entry");
    query(server);
    Check(psm::mount_binding.pending_writes[1].event.transaction != 0,
          "a query before the native write cannot confirm the request");
    server.entries.set(0x08, std::int64_t{80});
    server.entries.set(0x48, std::uint64_t{1});
    query(server);
    const auto& settled = psm::mount_events[psm::mount_event_count - 1];
    Check(std::strcmp(settled.stage, "bounded-readback-confirmed") == 0 &&
          settled.before == 100 && settled.after == 80 && settled.server, "same-entry write sequence confirms server loss");

    cdal_context hp{};
    hp.rdx = 0;
    hp.rdi = std::bit_cast<std::uintptr_t>(std::int64_t{-10});
    hp.rbx = server.owner.address();
    hp.rax = server.entries.address();
    hp.r14 = 80;
    hp.rbp = frame.address();
    hp.rsp = stack.address() + 0x180;
    frame.set(0x118, reinterpret_cast<std::uintptr_t>(&CheckMountTrace));
    frame.set(0x120, server.owner.address());
    frame.set(0x150, std::uint8_t{1});
    psm::TraceMountHpRequest(hp, 0, 0x22000);
    stack.set(0x178, std::uintptr_t{0x22000});
    cdal_context commit{};
    commit.rsi = server.entries.address();
    commit.rsp = stack.address() + 0x100;
    psm::TraceMountDeltaCommit(commit, 80, 70);
    const auto& typed = psm::mount_events[psm::mount_event_count - 1];
    Check(std::strcmp(typed.stage, "hp-committed") == 0 && typed.request == -10 && typed.forced == 1,
          "native stack lifetime attributes typed settlement and its terminal flag to the exact HP request");
    stack.set(0x178, std::uintptr_t{0x23000});
    psm::TraceMountDeltaCommit(commit, 70, 75);
    const auto& unpaired = psm::mount_events[psm::mount_event_count - 1];
    Check(std::strcmp(unpaired.stage, "delta-committed") == 0,
          "an expired request cannot claim an unrelated typed settlement");

    world_slot = controller.address();
    query(server);
    Check(!psm::mount_entries[0].load() && !psm::mount_entries[1].load() && !psm::mount_binding.generation,
          "world changes revoke both mount banks");

    Bytes<0xF0> driver_seat;
    driver_seat.set(0xEB, std::uint8_t{1});
    driver_seat.set(0x48, rider);
    hud.components.set(0x48, driver_seat.address());
    character.set(0, std::uint32_t{1004233});
    vehicle.set(0, std::uint16_t{16975});
    vehicle.set(0x40, std::uint32_t{0xA9B3D781});
    psm::TraceMountMounted(native);
    psm::TraceMountVehicleInfo(native);
    Check(psm::mount_binding.definition.kind == psm::Kind::Wyvern, "registered ridden Wyvern binds the same typed path");
    psm::mount_binding.event_count = 32;
    psm::mount_event_count = psm::mount_events.size() - 2;
    stack.set(0x178, std::uintptr_t{0x22000});
    psm::TraceMountHpRequest(hp, 0, 0x22000);
    psm::TraceMountDeltaCommit(commit, 80, 70);
    const auto& wyvern_before = psm::mount_events[psm::mount_events.size() - 2];
    const auto& wyvern_after = psm::mount_events.back();
    Check(psm::mount_event_count == psm::mount_events.size() &&
          std::strcmp(wyvern_before.stage, "hp-request") == 0 &&
          std::strcmp(wyvern_after.stage, "hp-committed") == 0 &&
          wyvern_after.kind == psm::Kind::Wyvern && wyvern_before.transaction == wyvern_after.transaction,
          "ridden Wyvern transactions use the two reserved queue slots even after ordinary event saturation");
    psm::ClearMountBinding("fixture complete");
    psm::mount_event_count = 0;
    psm::mount_trace_ready.store(false);
}

void CheckUnmountedTrace() {
    constexpr std::uint32_t player_uid = 0x10001, target_uid = 0x30004;
    Bank player(player_uid, 1), bear(target_uid, 4, 1);
    Bytes<0xB0> character;
    Bytes<0x28> membership;
    Bytes<0xF0> seat;
    Bytes<0x200> stack, frame;
    Catalog characters;
    std::uintptr_t world = frame.address();
    bear.actor.set(0, kServerNormal);
    bear.components.set(0x118, membership.address());
    bear.components.set(0x48, seat.address());
    membership.set(0x18, player_uid);
    membership.set(0x20, std::uint64_t{0x123400000123});
    character.set(0, std::uint32_t{1003917});
    characters.set(1, character.address());
    psm::ship_addresses = {kOffsets, characters.address(), 0, 0, kServerNormal, kServerChild};
    selected = {0x19000, player.actor.address(), 0, player.owner.address(), 0};
    psm::mount_trace_world = reinterpret_cast<std::uintptr_t>(&world);
    psm::mount_event_count = 0;
    psm::unmounted_trace_ready.store(true);

    cdal_context hit{};
    hit.rax = bear.entries.address();
    hit.rbx = bear.owner.address();
    hit.rdi = std::bit_cast<std::uintptr_t>(std::int64_t{-20});
    hit.r14 = 100;
    hit.rbp = frame.address();
    hit.rsp = stack.address() + 0x180;
    frame.set(0x118, reinterpret_cast<std::uintptr_t>(&CheckUnmountedTrace));
    frame.set(0x120, bear.owner.address());
    const auto context_before = hit;
    const auto entries_before = bear.entries.data;
    psm::ObserveMountHpRequest(hit, 0, 0x22000);
    Check(bear.entries.data == entries_before && std::memcmp(&hit, &context_before, sizeof(hit)) == 0,
          "the unmounted HP observer preserves the original native arguments and balance");
    const auto has = [](const char* stage, std::uint32_t character_key, std::int64_t before, std::int64_t after) {
        return std::any_of(psm::mount_events.begin(), psm::mount_events.begin() + psm::mount_event_count,
            [&](const auto& event) {
                return std::strcmp(event.stage, stage) == 0 && event.character == character_key &&
                    event.before == before && event.after == after && event.ride == target_uid && event.server;
            });
    };
    Check(psm::unmounted_request.event.character == 1003917 && !has("unmounted-hp-request", 1003917, 100, 100),
          "owned White Bear's verified request stays private until it can be paired");

    cdal_context commit{};
    commit.rsi = bear.entries.address();
    commit.rsp = stack.address() + 0x100;
    stack.set(0x178, std::uintptr_t{0x22000});
    bear.entries.set(0x08, std::int64_t{80});
    psm::ObserveMountDeltaCommit(commit, 100, 80);
    Check(has("unmounted-hp-request", 1003917, 100, 100) && has("unmounted-hp-committed", 1003917, 100, 80),
          "the exact native frame and Health entry confirm unmounted settlement");

    auto sample = std::find_if(psm::unmounted_samples.begin(), psm::unmounted_samples.end(), [&](const auto& item) {
        return item.identity.bank.actor.entries == bear.entries.address();
    });
    Check(sample != psm::unmounted_samples.end(), "the known unmounted entry has a bounded sample");
    if (sample != psm::unmounted_samples.end()) {
        sample->events = 23;
        bear.entries.set(0x08, std::int64_t{100});
        psm::mount_event_count = 0;
        psm::ObserveMountHpRequest(hit, 0, 0x22000);
        bear.entries.set(0x08, std::int64_t{80});
        psm::ObserveMountDeltaCommit(commit, 100, 80);
        Check(has("unmounted-hp-request", 1003917, 100, 100) &&
              has("unmounted-hp-committed", 1003917, 100, 80),
              "the recovery event cap cannot split a White Bear Health pair");

        sample->events = 0;
        bear.entries.set(0x08, std::int64_t{100});
        psm::mount_event_count = psm::mount_events.size() - 1;
        psm::mount_events.back() = {};
        psm::ObserveMountHpRequest(hit, 0, 0x22000);
        bear.entries.set(0x08, std::int64_t{80});
        psm::ObserveMountDeltaCommit(commit, 100, 80);
        Check(psm::mount_event_count == psm::mount_events.size() - 1 && !psm::mount_events.back().transaction,
              "one shared queue slot cannot publish half of a White Bear Health pair");
        psm::mount_event_count = 0;
    }

    for (const auto character_key : {1003918u, 1000392u, 1000799u, 1004233u}) {
        character.set(0, character_key);
        bear.entries.set(0x08, std::int64_t{100});
        psm::mount_event_count = 0;
        psm::ObserveMountHpRequest(hit, 0, 0x22000);
        bear.entries.set(0x08, std::int64_t{80});
        psm::ObserveMountDeltaCommit(commit, 100, 80);
        Check(has("unmounted-hp-request", character_key, 100, 100),
              "each named unmounted definition preserves its own character key");
    }
    bear.entries.set(0x08, std::int64_t{100});

    character.set(0, std::uint32_t{30507});
    psm::mount_event_count = 0;
    psm::ObserveMountHpRequest(hit, 0, 0x22000);
    Check(psm::mount_event_count == 0, "the wild wyvern cannot use the registered wyvern's Health route");
    character.set(0, std::uint32_t{1003917});

    Bytes<0x28> player_vehicle, ride_record;
    player.components.set(0x48, player_vehicle.address());
    player_vehicle.set(0x18, ride_record.address());
    ride_record.set(0x10, target_uid);
    psm::mount_event_count = 0;
    psm::ObserveMountHpRequest(hit, 0, 0x22000);
    Check(!has("unmounted-hp-request", 1003917, 100, 100),
          "the player's live ride cannot enter the unmounted diagnostic");
    ride_record.set(0x10, std::uint32_t{0x90002});
    psm::ObserveMountHpRequest(hit, 0, 0x22000);
    bear.entries.set(0x08, std::int64_t{80});
    psm::ObserveMountDeltaCommit(commit, 100, 80);
    Check(has("unmounted-hp-request", 1003917, 100, 100),
          "the owned target qualifies while the player rides a different actor");
    bear.entries.set(0x08, std::int64_t{100});

    seat.set(0xEB, std::uint8_t{1});
    seat.set(0x48, player_uid);
    psm::mount_event_count = 0;
    psm::ObserveMountHpRequest(hit, 0, 0x22000);
    Check(!has("unmounted-hp-request", 1003917, 100, 100),
          "an occupied seat independently stops unmounted attribution");
    seat.set(0xEB, std::uint8_t{0});

    cdal_context query{};
    query.rsi = bear.owner.address();
    query.rax = bear.entries.address();
    psm::TraceUnmountedHealthQuery(query);
    cdal_context setter{};
    setter.rdi = bear.entries.address();
    setter.rsp = stack.address();
    setter.r8 = setter.rbx = 85;
    stack.set(0x68, reinterpret_cast<std::uintptr_t>(&CheckUnmountedTrace));
    const auto setter_before = setter;
    psm::TraceUnmountedBoundedWrite(setter);
    Check(!has("unmounted-bounded-request", 1003917, 100, 85) &&
          std::memcmp(&setter_before, &setter, sizeof(setter)) == 0 && bear.entries.data == entries_before,
          "an unmounted direct setter candidate observes the value and preserves native state");
    psm::TraceUnmountedHealthQuery(query);
    Check(!has("unmounted-bounded-readback-confirmed", 1003917, 100, 85),
          "the initial query cannot confirm an unmounted setter candidate");
    bear.entries.set(0x08, std::int64_t{85});
    bear.entries.set(0x48, std::uint64_t{1});
    psm::TraceUnmountedHealthQuery(query);
    Check(has("unmounted-bounded-request", 1003917, 100, 85) &&
          has("unmounted-bounded-readback-confirmed", 1003917, 100, 85),
          "the same typed entry confirms the unmounted setter after one native write");

    Bytes<0x60> record;
    record.set(0x24, std::uint16_t{1});
    record.set(0x28, std::uint64_t{0x123400000123});
    record.set(0x50, target_uid);
    cdal_context reserve{};
    reserve.rsp = stack.address();
    reserve.r14 = record.address();
    reserve.rsi = 1;
    reserve.rdi = 0x123400000123;
    stack.set(0x58, player.actor.address());
    psm::ObserveUnmountedReserve(reserve);
    Check(std::any_of(psm::mount_events.begin(), psm::mount_events.begin() + psm::mount_event_count,
        [&](const auto& event) {
            return std::strcmp(event.stage, "unmounted-reserve-record") == 0 &&
                event.registration == reserve.rdi && event.ride == target_uid &&
                event.membership_uid == player_uid && event.entry == 0;
        }),
          "reserve observation copies full native identity and establishes no Health entry");

    membership.set(0x18, std::uint32_t{0x20001});
    bear.entries.set(0x08, std::int64_t{100});
    psm::mount_event_count = 0;
    psm::ObserveMountHpRequest(hit, 0, 0x22000);
    Check(!has("unmounted-hp-request", 1003917, 100, 100),
          "a foreign full owner UID cannot trace the unmounted HP request");
    psm::ObserveMountDeltaCommit(commit, 100, 80);
    Check(!has("unmounted-hp-committed", 1003917, 100, 80) &&
          !has("unmounted-delta-committed", 1003917, 100, 80),
          "a change in native ownership immediately revokes unmounted settlement");
    psm::unmounted_trace_ready.store(false);
}

void CheckOwnedMountControls() {
    constexpr std::uint32_t player_uid = 0xA0100001, mount_uid = 0xB0300004, attacker_uid = 0xB0300005;
    constexpr std::uintptr_t dispatcher = 0x23000;
    const auto previous_config = config;
    config.general.enabled = config.mount.enabled = config.mount.special_enabled = true;
    config.mount.lock_health = config.mount.lock_special_health = true;
    config.mount.lock_stamina = config.mount.lock_special_stamina = true;
    Bank player(player_uid, 1), server_player(player_uid, 1), mount(mount_uid, 4, 1), attacker(attacker_uid, 4);
    Bytes<0xB0> character;
    Bytes<0x60> vehicle_info;
    Bytes<0x100> ride_vehicle, player_vehicle, server_vehicle;
    Bytes<0x28> link, server_link, membership;
    Bytes<0x190> damage;
    Catalog characters, vehicles;
    std::uintptr_t world = damage.address();
    selected = {0x19000, player.actor.address(), 0, player.owner.address(), 0};
    psm::mount_trace_world = reinterpret_cast<std::uintptr_t>(&world);
    psm::ship_addresses = {kOffsets, characters.address(), 0, vehicles.address(), kServerNormal, kServerChild};
    psm::mount_controls_ready.store(true);
    psm::mount_event_count = 0;
    mount.actor.set(0, kServerNormal);
    mount.components.set(0x48, ride_vehicle.address());
    mount.components.set(0x118, membership.address());
    mount.entries.set(0x90, std::uint16_t{25});
    player.entries.set(0x90, std::uint16_t{25});
    player.components.set(0x48, player_vehicle.address());
    player_vehicle.set(0x18, link.address());
    server_player.actor.set(0, kServerNormal);
    server_player.components.set(0x48, server_vehicle.address());
    server_vehicle.set(0x18, server_link.address());
    membership.set(0x18, player_uid);
    membership.set(0x20, std::uint64_t{0x123400000001});
    character.set(0x9E, std::uint16_t{2});
    characters.set(1, character.address());
    vehicles.set(2, vehicle_info.address());
    damage.set(0x118, dispatcher);
    damage.set(0x120, mount.owner.address());
    damage.set(0x138, attacker.actor.address());
    cdal_context hit{};
    hit.rbp = damage.address();
    hit.rbx = mount.owner.address();
    hit.rax = mount.entries.address();
    hit.r14 = 100;
    const auto native_debit = std::bit_cast<std::uintptr_t>(std::int64_t{-35});
    const auto incoming = [&] {
        hit.rdi = native_debit;
        return psm::ScaleOwnedMountDamage(hit, dispatcher);
    };
    const auto stamina = mount.entries.address() + 0x90;

    struct Definition { std::uint16_t vehicle; std::uint32_t type, character; };
    for (auto definition : {Definition{16960, 0xA50D2251, 1003120},
             Definition{16979, 1, 1003917}, Definition{16966, 1, 1003918},
             Definition{16975, 0xA9B3D781, 1004233}, Definition{16984, 0x6C25C671, 1000799},
             Definition{16988, 0x3F87111C, 1001984}, Definition{16988, 0x3F87111C, 1001467},
             Definition{16965, 1, 1000070}}) {
        character.set(0, definition.character);
        vehicle_info.set(0, definition.vehicle);
        vehicle_info.set(0x40, definition.type);
        for (bool ridden : {false, true}) {
            link.set(0x10, ridden ? mount_uid : 0u);
            ride_vehicle.set(0xEB, static_cast<std::uint8_t>(ridden));
            ride_vehicle.set(0x48, ridden ? player_uid : 0u);
            psm::ObserveOwnedMountEntry(mount.owner.address(), stamina);
            auto cost = native_debit;
            Check(incoming() && hit.rdi == 0 &&
                  psm::PreserveOwnedMountStamina(stamina, cost) && cost == 0,
                  "verified owned mount Health and Stamina locks work in the current seat state");
            cost = 20;
            Check(!psm::PreserveOwnedMountStamina(stamina, cost) && cost == 20,
                  "positive native Stamina recovery is preserved");
        }
    }
    for (auto definition : {Definition{16960, 0xA50D2251, 1003120},
             Definition{16975, 0xA9B3D781, 1004233}, Definition{16984, 0x6C25C671, 1000799},
             Definition{16979, 0xBAAB8995, 1003917}, Definition{16966, 0x70591C10, 1003918},
             Definition{16988, 0x3F87111C, 1001467}}) {
        character.set(0, definition.character);
        vehicle_info.set(0, definition.vehicle);
        vehicle_info.set(0x40, definition.type);
        link.set(0x10, 0u);
        ride_vehicle.set(0xEB, std::uint8_t{1});
        ride_vehicle.set(0x48, 0u);
        psm::ObserveOwnedMountEntry(mount.owner.address(), stamina);
        const auto lethal = std::bit_cast<std::uintptr_t>(std::int64_t{-374000});
        hit.rdi = lethal;
        auto cost = native_debit;
        const bool protected_health = psm::ScaleOwnedMountDamage(hit, dispatcher) && hit.rdi == 0;
        const bool protected_stamina = psm::PreserveOwnedMountStamina(stamina, cost) && cost == 0;
        Check(protected_health && protected_stamina,
              "a registered empty seat stays protected with the native vehicle component enabled");
    }

    character.set(0, std::uint32_t{1000799});
    vehicle_info.set(0, std::uint16_t{16984});
    vehicle_info.set(0x40, std::uint32_t{0x6C25C671});
    selected.server_actor = server_player.actor.address();
    selected.server_container = server_player.owner.address();
    link.set(0x10, mount_uid);
    server_link.set(0x10, mount_uid);
    ride_vehicle.set(0x48, player_uid);
    psm::ObserveOwnedMountEntry(mount.owner.address(), stamina);
    link.set(0x10, 0u);
    server_link.set(0x10, 0u);
    auto detached_cost = native_debit;
    Check(incoming() && hit.rdi == 0 &&
          psm::PreserveOwnedMountStamina(stamina, detached_cost) && detached_cost == 0,
          "a retained Blackstar driver with both live ride links cleared keeps both locks active");
    server_link.set(0x10, mount_uid);
    detached_cost = native_debit;
    Check(!incoming() && hit.rdi == native_debit &&
          !psm::PreserveOwnedMountStamina(stamina, detached_cost) && detached_cost == native_debit,
          "conflicting live client and server player links block stale-seat protection");
    selected.server_actor = 0;
    selected.server_container = 0;

    link.set(0x10, 0u);
    ride_vehicle.set(0xEB, std::uint8_t{0});
    ride_vehicle.set(0x48, 0u);
    config.mount.lock_special_health = false;
    config.mount.special_incoming_damage_multiplier = 0.5;
    Check(incoming() && std::bit_cast<std::int64_t>(hit.rdi) == -18,
          "the special incoming multiplier applies once without affecting the horse setting");
    config.mount.special_incoming_damage_multiplier = 100;
    Check(incoming() && std::bit_cast<std::int64_t>(hit.rdi) == -100,
          "an amplified mount hit stays within the proven native Health bounds");
    const auto ignore_hit = [&] { return !incoming() && hit.rdi == native_debit; };
    damage.set(0x150, std::uint8_t{1});
    Check(ignore_hit(), "forced terminal Health transactions pass through");
    damage.set(0x150, std::uint8_t{0});
    damage.set(0x138, mount.actor.address());
    Check(ignore_hit(), "self-sourced spawn or lifecycle Health changes pass through");
    damage.set(0x138, std::uintptr_t{0});
    Check(ignore_hit(), "unattributed Health changes pass through");
    damage.set(0x138, attacker.actor.address());
    damage.set(0x118, dispatcher + 5);
    Check(ignore_hit(), "an unverified native HP caller cannot apply the mount option");
    damage.set(0x118, dispatcher);
    config.mount.special_enabled = false;
    auto cost = native_debit;
    Check(ignore_hit() && !psm::PreserveOwnedMountStamina(stamina, cost) && cost == native_debit,
          "the special master switch leaves existing native inputs intact");
    config.mount.special_enabled = true;
    psm::ObserveOwnedMountEntry(player.owner.address(), player.entries.address() + 0x90);
    Check(!psm::PreserveOwnedMountStamina(player.entries.address() + 0x90, cost),
          "mount Stamina settings cannot bind the controlled character's Stamina");
    psm::ObserveOwnedMountEntry(mount.owner.address(), stamina);
    membership.set(0x18, attacker_uid);
    Check(ignore_hit() && !psm::PreserveOwnedMountStamina(stamina, cost),
          "ownership changes revoke previously observed mount targets");
    membership.set(0x18, player_uid);
    ride_vehicle.set(0xEB, std::uint8_t{1});
    ride_vehicle.set(0x48, attacker_uid);
    Check(ignore_hit(), "a foreign native driver cannot qualify as an unmounted owned mount");
    ride_vehicle.set(0xEB, std::uint8_t{0});
    vehicle_info.set(0x0B, std::uint8_t{1});
    Check(ignore_hit(), "registered platform vehicles keep their independent policy");
    vehicle_info.set(0x0B, std::uint8_t{0});
    vehicle_info.set(0, std::uint16_t{16975});
    vehicle_info.set(0x40, std::uint32_t{0xA9B3D781});
    character.set(0, std::uint32_t{30507});
    Check(ignore_hit(), "a wild Wyvern cannot take the registered Wyvern path");
    vehicle_info.set(0, std::uint16_t{16988});
    vehicle_info.set(0x40, std::uint32_t{0x3F87111C});
    character.set(0, std::uint32_t{1001467});
    link.set(0x10, mount_uid);
    ride_vehicle.set(0xEB, std::uint8_t{1});
    ride_vehicle.set(0x48, player_uid);
    membership.set(0x20, std::uint64_t{0});
    Check(ignore_hit(), "a generic WarMachine requires full registration even with the player in its seat");

    config.general.log_enabled = true;
    config.mount.lock_special_health = true;
    membership.set(0x20, std::uint64_t{6064});
    damage.set(0x118, dispatcher);
    hit.rsp = damage.address();
    Check(incoming(), "owned ridden A.T.A.G. qualifies for Health policy");
    const auto first = psm::mount_settlements.count;
    psm::ObserveOwnedMountHpInput(hit, -35);
    auto returned = hit;
    psm::ObserveOwnedMountHpResult(returned);
    Check(psm::mount_settlements.count == first + 1 &&
          psm::mount_settlements.events[first].before == 100 &&
          psm::mount_settlements.events[first].after == 100 &&
          psm::mount_settlements.events[first].request == -35 &&
          psm::mount_settlements.events[first].applied == 0,
          "HP return records a settled unchanged Health balance with the requested and applied deltas");

    const auto player_stamina = player.entries.address() + 0x90;
    psm::ObserveOwnedMountEntry(mount.owner.address(), mount.entries.address());
    psm::ObserveOwnedMountEntry(mount.owner.address(), stamina);
    auto evidence_before = psm::mount_evidence.count;
    for (unsigned sample = 0; sample < 2 * psm::kMountSettlementLines; ++sample) {
        auto rate = native_debit;
        psm::PreserveOwnedMountStamina(stamina, rate, true, 17);
    }
    auto immediate = native_debit;
    Check(psm::PreserveOwnedMountStamina(stamina, immediate) && immediate == 0 &&
          psm::mount_evidence.count == evidence_before + psm::kMountSettlementLines + 1 &&
          psm::mount_settlements.count == first + 1 &&
          psm::mount_evidence.events[evidence_before].evidence == psm::MountEvidence::Rate &&
          psm::mount_evidence.events[evidence_before].elapsed == 17 &&
          psm::mount_evidence.events[psm::mount_evidence.count - 1].evidence == psm::MountEvidence::Protection,
          "a saturated evaluated-rate allowance still permits immediate policy and settlement records");
    psm::ObserveOwnedMountEntry(player.owner.address(), player_stamina);
    cdal_context driver_delta{};
    driver_delta.rsi = player_stamina;
    driver_delta.rsp = damage.address();
    driver_delta.rbx = native_debit;
    psm::ObserveOwnedMountDeltaInput(driver_delta, -35);
    player.entries.set(0x98, std::int64_t{35});
    player.entries.set(0xD8, std::uint64_t{1});
    const std::int64_t native_before = 70;
    psm::ObserveOwnedMountDeltaResult(driver_delta, &native_before);
    const auto& driver_result = psm::mount_settlements.events[first + 1];
    Check(psm::mount_settlements.count == first + 2 && driver_result.ride == mount_uid &&
          driver_result.actor_uid == player_uid && std::strcmp(driver_result.subject, "driver") == 0 &&
          driver_result.before == 70 && driver_result.after == 35,
          "the driver's settled Stamina is attributed to the driver entry and its proven ride");

    cdal_context mount_delta{};
    mount_delta.rsi = stamina;
    mount_delta.rsp = damage.address();
    psm::ObserveOwnedMountDeltaInput(mount_delta, -35);
    psm::ObserveOwnedMountDeltaResult(mount_delta, nullptr);
    const auto& mount_result = psm::mount_settlements.events[first + 2];
    Check(psm::mount_settlements.count == first + 3 && mount_result.actor_uid == mount_uid &&
          std::strcmp(mount_result.subject, "mount") == 0 && mount_result.before == 70 && mount_result.after == 70,
          "the native early return records the mount's unchanged Stamina and keeps driver and mount separate");

    psm::ObserveOwnedMountDeltaInput(mount_delta, -35);
    link.set(0x10, 0u);
    ride_vehicle.set(0xEB, std::uint8_t{0});
    ride_vehicle.set(0x48, 0u);
    psm::ObserveOwnedMountDeltaResult(mount_delta, nullptr);
    Check(psm::mount_settlements.count == first + 3, "a seat change discards an in-flight settlement");
    evidence_before = psm::mount_evidence.count;
    psm::ObserveRecentMountDismounts(GetTickCount64());
    psm::ObserveRecentMountDismounts(GetTickCount64());
    Check(psm::mount_evidence.count == evidence_before + 2 &&
          psm::mount_evidence.events[evidence_before].evidence == psm::MountEvidence::Dismount &&
          psm::mount_evidence.events[evidence_before].actor_uid == mount_uid &&
          !std::strcmp(psm::mount_evidence.events[evidence_before].detail, "unmounted") &&
          psm::mount_evidence.events[evidence_before + 1].evidence == psm::MountEvidence::Dismount &&
          psm::mount_evidence.events[evidence_before].selector != psm::mount_evidence.events[evidence_before + 1].selector,
          "a verified dismount reads both mount stats once without consuming settlement capacity");
    psm::ObserveOwnedMountEntry(mount.owner.address(), stamina);
    cdal_context mount_store{};
    mount_store.rdi = stamina;
    mount_store.r8 = mount_store.rbx = 90;
    mount_store.rsp = damage.address();
    psm::ObserveOwnedMountStoreInput(mount_store);
    mount.entries.set(0x98, std::int64_t{90});
    mount.entries.set(0xD8, std::uint64_t{1});
    psm::ObserveOwnedMountStoreResult(mount_store);
    const auto& store_result = psm::mount_settlements.events[first + 3];
    Check(psm::mount_settlements.count == first + 4 && store_result.before == 70 && store_result.after == 90 &&
          std::strcmp(store_result.detail, "unmounted") == 0,
          "a verified unmounted Stamina store records the balance after the native store");
    psm::mount_controls_ready.store(false);
    config = previous_config;
}

void CheckBlackstarIdleDismount() {
    constexpr std::uint32_t owner_uid = 2685403137, dragon_uid = 2953838631;
    constexpr std::uint64_t registration = 7209;
    const auto previous_config = config;
    config.general.enabled = config.general.log_enabled = true;
    Bank player(owner_uid, 1), server_player(owner_uid, 1), dragon(dragon_uid, 4, 1);
    Bytes<0xB0> character;
    Bytes<0x60> vehicle_info;
    Bytes<0x100> dragon_vehicle, player_vehicle, server_player_vehicle;
    Bytes<0x28> link, server_link, membership;
    Catalog characters, vehicles;
    std::uintptr_t world = character.address();
    selected = {0x19000, player.actor.address(), server_player.actor.address(),
        player.owner.address(), server_player.owner.address()};
    psm::mount_trace_world = reinterpret_cast<std::uintptr_t>(&world);
    psm::ship_addresses = {kOffsets, characters.address(), 0, vehicles.address(), kServerNormal, kServerChild};
    psm::mount_controls_ready.store(true);
    dragon.actor.set(0, kServerNormal);
    server_player.actor.set(0, kServerNormal);
    dragon.components.set(0x48, dragon_vehicle.address());
    dragon.components.set(0x118, membership.address());
    dragon.entries.set(0x08, std::int64_t{2500000});
    dragon.entries.set(0x18, std::int64_t{2500000});
    dragon.entries.set(0x90, std::uint16_t{25});
    dragon.entries.set(0x98, std::int64_t{300000});
    dragon.entries.set(0xA8, std::int64_t{300000});
    player.components.set(0x48, player_vehicle.address());
    player_vehicle.set(0x18, link.address());
    server_player.components.set(0x48, server_player_vehicle.address());
    server_player_vehicle.set(0x18, server_link.address());
    membership.set(0x18, owner_uid);
    membership.set(0x20, registration);
    character.set(0, std::uint32_t{1000799});
    character.set(0x9E, std::uint16_t{2});
    vehicle_info.set(0, std::uint16_t{16984});
    vehicle_info.set(0x40, std::uint32_t{0x6C25C671});
    characters.set(1, character.address());
    vehicles.set(2, vehicle_info.address());
    link.set(0x10, dragon_uid);
    server_link.set(0x10, dragon_uid);
    dragon_vehicle.set(0xEB, std::uint8_t{1});
    dragon_vehicle.set(0x48, owner_uid);

    psm::ObserveOwnedMountEntry(dragon.owner.address(), dragon.entries.address());
    psm::ObserveOwnedMountEntry(dragon.owner.address(), dragon.entries.address() + 0x90);
    const auto stamina_binding = std::find_if(psm::mount_entry_bindings.begin(), psm::mount_entry_bindings.end(),
        [&](const auto& slot) { return slot.entry == dragon.entries.address() + 0x90; });
    const auto stamina_lookup = stamina_binding != psm::mount_entry_bindings.end() ? stamina_binding->seen : 0;
    const auto first = psm::mount_evidence.count;
    const auto started = GetTickCount64();
    for (const auto elapsed : {10000ull, 20000ull, 30000ull, 37000ull}) {
        psm::ObserveRecentMountDismounts(started + elapsed);
    }
    Check(stamina_lookup && stamina_binding->seen == stamina_lookup,
          "live ride checks do not extend the typed Stamina policy lookup");
    // The player's record still names Blackstar after the native seat clears.
    dragon_vehicle.set(0xEB, std::uint8_t{0});
    dragon_vehicle.set(0x48, 0u);
    dragon.entries.set(0x08, std::int64_t{2500001});
    psm::ObserveRecentMountDismounts(started + 38000);
    dragon.entries.set(0x08, std::int64_t{2500000});
    psm::ObserveRecentMountDismounts(started + 39000);
    psm::ObserveRecentMountDismounts(started + 40000);
    unsigned health = 0, stamina = 0;
    for (auto i = first; i < psm::mount_evidence.count; ++i) {
        const auto& event = psm::mount_evidence.events[i];
        if (event.kind != psm::Kind::Blackstar || event.evidence != psm::MountEvidence::Dismount ||
            event.actor_uid != dragon_uid || event.registration != registration ||
            std::strcmp(event.source, "player-ride-link-retained-after-seat-cleared") != 0) continue;
        health += event.selector == 0 && event.before == 2500000;
        stamina += event.selector == 25 && event.before == 300000;
    }
    Check(health == 1 && stamina == 1, "Blackstar idle dismount reads both stats with a stale linked ride UID");

    const auto watch_ridden = [&] {
        player_vehicle.set(0x18, link.address());
        link.set(0x10, dragon_uid);
        server_link.set(0x10, dragon_uid);
        dragon_vehicle.set(0xEB, std::uint8_t{1});
        dragon_vehicle.set(0x48, owner_uid);
        psm::ObserveOwnedMountEntry(dragon.owner.address(), dragon.entries.address());
        psm::ObserveOwnedMountEntry(dragon.owner.address(), dragon.entries.address() + 0x90);
        return GetTickCount64();
    };
    const auto unreadable_start = watch_ridden();
    const auto unreadable_first = psm::mount_evidence.count;
    player_vehicle.set(0x18, std::uintptr_t{0xF0});
    dragon_vehicle.set(0xEB, std::uint8_t{0});
    // The inactive seat wins even if its old driver field still contains the player UID.
    psm::ObserveRecentMountDismounts(unreadable_start + 1000);
    const auto unreadable_begin = psm::mount_evidence.events.begin() + unreadable_first;
    const auto unreadable_end = psm::mount_evidence.events.begin() + psm::mount_evidence.count;
    Check(unreadable_end - unreadable_begin == 2 &&
        std::all_of(unreadable_begin, unreadable_end, [](const auto& event) {
            return event.evidence == psm::MountEvidence::Dismount &&
                std::strcmp(event.source, "player-ride-link-unreadable") == 0;
        }), "the verified empty Blackstar seat permits both stat readbacks with an unreadable player link");

    const auto occupied_start = watch_ridden();
    const auto occupied_first = psm::mount_evidence.count;
    link.set(0x10, 0u);
    psm::ObserveRecentMountDismounts(occupied_start + 1000);
    psm::ObserveRecentMountDismounts(occupied_start + 16000);
    const auto occupied_begin = psm::mount_evidence.events.begin() + occupied_first;
    const auto occupied_end = psm::mount_evidence.events.begin() + psm::mount_evidence.count;
    Check(occupied_end - occupied_begin == 2 && std::all_of(occupied_begin, occupied_end, [&](const auto& event) {
        return event.evidence == psm::MountEvidence::DismountRefused &&
            std::strcmp(event.operation, "native-seat-still-occupied") == 0 &&
            event.blackstar_seat.driver_uid == owner_uid && event.blackstar_seat.client_ride_uid == 0 &&
            event.blackstar_seat.server_ride_uid == dragon_uid;
    }), "Blackstar readback waits while the authoritative player still links to the mount");

    const auto detached_start = watch_ridden();
    const auto detached_first = psm::mount_evidence.count;
    link.set(0x10, 0u);
    server_link.set(0x10, 0u);
    // The active component and driver key are retained after both player links clear.
    psm::ObserveRecentMountDismounts(detached_start + 1000);
    psm::ObserveRecentMountDismounts(detached_start + 2000);
    const auto detached_begin = psm::mount_evidence.events.begin() + detached_first;
    const auto detached_end = psm::mount_evidence.events.begin() + psm::mount_evidence.count;
    Check(detached_end - detached_begin == 2 &&
        std::count_if(detached_begin, detached_end, [&](const auto& event) {
            return event.evidence == psm::MountEvidence::Dismount &&
                event.blackstar_seat.driver_uid == owner_uid &&
                event.blackstar_seat.driver_actor == server_player.actor.address() &&
                event.blackstar_seat.client_ride_uid == 0 && event.blackstar_seat.server_ride_uid == 0 &&
                ((event.selector == 0 && event.before == 2500000) ||
                 (event.selector == 25 && event.before == 300000));
        }) == 2, "Blackstar reads both stats when the retained driver no longer links to Blackstar in either realm");

    const auto empty_start = watch_ridden();
    const auto empty_first = psm::mount_evidence.count;
    link.set(0x10, 0u);
    server_link.set(0x10, 0u);
    dragon_vehicle.set(0x48, 0u);
    psm::ObserveRecentMountDismounts(empty_start + 1000);
    psm::ObserveRecentMountDismounts(empty_start + 2000);
    const auto empty_begin = psm::mount_evidence.events.begin() + empty_first;
    const auto empty_end = psm::mount_evidence.events.begin() + psm::mount_evidence.count;
    Check(empty_end - empty_begin == 2 &&
        std::all_of(empty_begin, empty_end, [](const auto& event) {
            return event.evidence == psm::MountEvidence::Dismount &&
                event.blackstar_seat.enabled == 1 && event.blackstar_seat.driver_uid == 0;
        }), "Blackstar reads both stats with an enabled native component and a zero driver UID");

    const auto foreign_start = watch_ridden();
    const auto foreign_first = psm::mount_evidence.count;
    link.set(0x10, 0u);
    server_link.set(0x10, 0u);
    dragon_vehicle.set(0x48, owner_uid + 1);
    psm::ObserveRecentMountDismounts(foreign_start + 1000);
    psm::ObserveRecentMountDismounts(foreign_start + 16000);
    const auto foreign_begin = psm::mount_evidence.events.begin() + foreign_first;
    const auto foreign_end = psm::mount_evidence.events.begin() + psm::mount_evidence.count;
    Check(foreign_end - foreign_begin == 2 &&
        std::all_of(foreign_begin, foreign_end, [&](const auto& event) {
            return event.evidence == psm::MountEvidence::DismountRefused &&
                event.blackstar_seat.driver_uid == owner_uid + 1 && !event.blackstar_seat.driver_actor;
        }), "Blackstar logs a foreign driver UID and refuses both stat readbacks");

    const auto retry_start = watch_ridden();
    const auto rejected = psm::mount_evidence.count;
    link.set(0x10, 0u);
    dragon_vehicle.set(0xEB, std::uint8_t{0});
    membership.set(0x18, owner_uid + 1);
    psm::ObserveRecentMountDismounts(retry_start + 1000);
    psm::ObserveRecentMountDismounts(retry_start + 16000);
    membership.set(0x18, owner_uid);
    psm::ObserveRecentMountDismounts(retry_start + 17000);
    const auto rejected_begin = psm::mount_evidence.events.begin() + rejected;
    const auto rejected_end = psm::mount_evidence.events.begin() + psm::mount_evidence.count;
    Check(rejected_end - rejected_begin == 2 && std::all_of(rejected_begin, rejected_end, [](const auto& event) {
        return event.evidence == psm::MountEvidence::DismountRefused &&
            std::strcmp(event.operation, "mount-owner-uid-mismatch") == 0;
    }), "an unverified Blackstar owner expires the watch with a refusal and no stat readback");
    psm::mount_controls_ready.store(false);
    config = previous_config;
}

void CheckBlackstarLifecycleInstaller() {
    last_feature_refusal.clear();
    psm::InstallBlackstarTrace();
    Check(last_feature_refusal.starts_with("Blackstar lifecycle detours") &&
          !psm::blackstar_trace_ready.load(std::memory_order_acquire),
          "comparison build skips all four Blackstar detours before resolving their sites");
}

void CheckBlackstarTrace() {
    constexpr std::uint32_t owner_uid = 0xA0100001, dragon_uid = 0xB0300004;
    constexpr std::uint64_t registration = 0x1234000001;
    Bank player(owner_uid, 1), dragon(dragon_uid, 4, 1);
    Bytes<0xB0> character;
    Bytes<0x60> record;
    Bytes<0x28> clan, membership;
    Bytes<0x200> stack, frame;
    Catalog characters;
    std::uintptr_t world = frame.address();
    dragon.actor.set(0, kServerNormal);
    character.set(0, std::uint32_t{1000799});
    characters.set(1, character.address());
    player.components.set(0x110, clan.address());
    clan.set(8, player.actor.address());
    record.set(0x24, std::uint16_t{1});
    record.set(0x28, registration);
    record.set(0x50, dragon_uid);
    frame.set(0x47, player.actor.address());
    psm::ship_addresses = {kOffsets, characters.address(), 0, 0, kServerNormal, kServerChild};
    selected = {0x19000, player.actor.address(), 0, player.owner.address(), 0};
    psm::mount_trace_world = reinterpret_cast<std::uintptr_t>(&world);
    psm::mount_event_count = 0;
    psm::unmounted_trace_ready.store(true);

    const auto find = [](const char* stage) {
        return std::find_if(psm::mount_events.begin(), psm::mount_events.begin() + psm::mount_event_count,
            [&](const auto& event) { return std::strcmp(event.stage, stage) == 0; });
    };
    const auto present = [&](const char* stage) {
        return find(stage) != psm::mount_events.begin() + psm::mount_event_count;
    };
    cdal_context reserve{};
    reserve.rsp = stack.address();
    reserve.r14 = record.address();
    reserve.rsi = 1;
    reserve.rdi = registration;
    stack.set(0x58, player.actor.address());
    psm::ObserveUnmountedReserve(reserve);
    Check(!psm::blackstar_trace_ready.load(std::memory_order_acquire) &&
          present("blackstar-owned-record") && psm::blackstar_owned.actor_uid == dragon_uid,
          "the existing reserve hook can still observe Blackstar ownership with lifecycle detours disabled");
    const auto previous_reserve_logs = psm::unmounted_reserve_logs;
    psm::unmounted_reserve_logs = 32;
    psm::blackstar_owned = {};
    psm::ObserveUnmountedReserve(reserve);
    Check(psm::blackstar_owned.actor_uid == dragon_uid && psm::blackstar_owned.registration == registration &&
          psm::unmounted_reserve_logs == 32,
          "Blackstar reserve ownership still refreshes after the reserve log cap");
    psm::unmounted_reserve_logs = previous_reserve_logs;
    cdal_context query{};
    query.rsi = dragon.owner.address();
    query.rax = dragon.entries.address();
    psm::TraceUnmountedHealthQuery(query);
    const auto reserve_bound = find("unmounted-health-bound");
    Check(present("unmounted-health-bound") && std::strcmp(reserve_bound->ownership, "native-owned-record") == 0 &&
          reserve_bound->entry == dragon.entries.address(),
          "reserve-only Blackstar corroboration still requires and binds the reciprocal Health entry");
    psm::unmounted_samples = {};
    for (auto& entry : psm::unmounted_entries) entry.store(0);
    psm::mount_event_count = 0;
    psm::blackstar_owned = {};
    psm::blackstar_trace_ready.store(true);
    psm::blackstar_timer_return = 0x38000;

    cdal_context roster{};
    roster.rbp = frame.address() + 0x60;
    roster.rax = record.address();
    const auto roster_before = roster;
    const auto record_before = record.data;
    psm::TraceBlackstarSummonedRecord(roster);
    Check(present("blackstar-owned-record") && psm::blackstar_owned.actor_uid == dragon_uid &&
          psm::blackstar_owned.registration == registration && record.data == record_before &&
          std::memcmp(&roster, &roster_before, sizeof(roster)) == 0,
          "Blackstar roster observes the live actor and full registration without modifying native state");

    psm::TraceUnmountedHealthQuery(query);
    const auto bound = find("unmounted-health-bound");
    Check(present("unmounted-health-bound") && std::strcmp(bound->ownership, "native-owned-record") == 0 &&
          bound->entry == dragon.entries.address() && bound->actor_uid == dragon_uid,
          "Blackstar roster can join a reciprocal live Health bank when membership is absent");

    cdal_context hit{};
    hit.rax = dragon.entries.address();
    hit.rbx = dragon.owner.address();
    hit.rdi = std::bit_cast<std::uintptr_t>(std::int64_t{-30});
    hit.r14 = 100;
    hit.rbp = frame.address();
    hit.rsp = stack.address() + 0x180;
    frame.set(0x118, reinterpret_cast<std::uintptr_t>(&CheckBlackstarTrace));
    frame.set(0x120, dragon.owner.address());
    psm::ObserveMountHpRequest(hit, 0, 0x22000);
    cdal_context commit{};
    commit.rsi = dragon.entries.address();
    commit.rsp = stack.address() + 0x100;
    stack.set(0x178, std::uintptr_t{0x22000});
    dragon.entries.set(0x08, std::int64_t{70});
    psm::ObserveMountDeltaCommit(commit, 100, 70);
    Check(present("unmounted-hp-request") && present("unmounted-hp-committed") &&
          find("unmounted-hp-committed")->after == 70 && !present("blackstar-expiry-result"),
          "Blackstar Health settlement is attributed independently of any timed unspawn");

    dragon.components.set(0x118, membership.address());
    membership.set(0x18, std::uint32_t{0xC0100001});
    membership.set(0x20, registration);
    psm::TraceUnmountedHealthQuery(query);
    Check(!psm::KnownUnmountedEntry(dragon.entries.address()),
          "a conflicting full membership owner invalidates Blackstar even with a known roster");
    dragon.components.set(0x118, std::uintptr_t{0});

    cdal_context timer{};
    Bytes<0x28> timer_input;
    Bytes<0x10> timer_payload;
    timer_input.set(0, player.actor.address());
    timer_input.set(0x18, timer_payload.address());
    timer_payload.set(3, registration);
    timer.rsp = stack.address() + 0x100;
    timer.rdx = timer.rsp + psm::kTimerResultInCaller;
    timer.rdi = player.actor.address();
    timer.r8 = timer_input.address();
    psm::TraceBlackstarTimerStart(timer);
    cdal_context remover{};
    remover.rsp = timer.rsp - 0x50;
    remover.rcx = record.address();
    remover.rdi = timer.rdx;
    remover.rsi = clan.address();
    remover.rbx = registration;
    stack.set(0xF8, std::uintptr_t{0x39000});
    psm::TraceBlackstarRemovalRecord(remover);
    Check(!present("blackstar-expiry-attempt"), "an unrelated native removal caller cannot claim Blackstar expiry");
    stack.set(0xF8, psm::blackstar_timer_return);
    psm::TraceBlackstarRemovalRecord(remover);
    Check(present("blackstar-expiry-attempt") && !present("blackstar-expiry-result"),
          "the matching timer frame observes Blackstar removal before its native result");
    cdal_context result{};
    result.rsp = timer.rsp;
    result.rax = timer.rdx;
    stack.set(0x190, std::int32_t{7});
    const auto original_stack = stack.data;
    psm::TraceBlackstarTimerResult(result);
    const auto observed = find("blackstar-expiry-result");
    Check(present("blackstar-expiry-result") && observed->native_status == 7 &&
          observed->transaction == find("blackstar-expiry-attempt")->transaction &&
          stack.data == original_stack && !present("blackstar-expiry-record-cleared"),
          "the timer's raw result is logged separately from actor removal and left read-only");
    record.set(0x50, std::uint32_t{0});
    psm::TraceBlackstarSummonedRecord(roster);
    Check(present("blackstar-expiry-record-cleared") && !psm::blackstar_owned.actor_uid &&
          find("blackstar-expiry-record-cleared")->transaction == observed->transaction,
          "a later same-registration record clear supplies distinct expiry evidence");
    psm::blackstar_trace_ready.store(false);
    psm::unmounted_trace_ready.store(false);
    psm::mount_event_count = 0;
}

void CheckAtagTrace() {
    constexpr std::uint32_t pilot_uid = 0x10001, atag_uid = 0x20002;
    Bank pilot(pilot_uid, 1), server_pilot(pilot_uid, 1), mount(atag_uid, 4, 1), npc(0x30002, 4, 1);
    Bytes<0x100> seats;
    Bytes<0xB0> character;
    Bytes<0x60> vehicle;
    Bytes<0x30> requests;
    Bytes<0x10> list;
    Catalog chars, vehicles;
    std::uintptr_t world_slot = seats.address();
    mount.actor.set(0, kServerNormal);
    server_pilot.actor.set(0, kServerChild);
    mount.components.set(0x48, seats.address());
    seats.set(0xEB, std::uint8_t{1});
    seats.set(0x48, pilot_uid);
    character.set(0, std::uint32_t{1001984});
    character.set(0x9E, std::uint16_t{2});
    vehicle.set(0, std::uint16_t{16988});
    vehicle.set(0x09, std::uint8_t{71});
    vehicle.set(0x0D, std::uint8_t{11});
    vehicle.set(0x40, std::uint32_t{0x3F87111C});
    chars.set(1, character.address());
    vehicles.set(2, vehicle.address());
    for (Bank* bank : {&mount, &server_pilot, &npc}) bank->entries.set(0x90, std::uint16_t{25});
    selected = {0x19000, pilot.actor.address(), server_pilot.actor.address(),
                pilot.owner.address(), server_pilot.owner.address()};
    psm::ship_addresses = {kOffsets, chars.address(), 0, vehicles.address(), kServerNormal, kServerChild};
    psm::mount_trace_world = reinterpret_cast<std::uintptr_t>(&world_slot);
    psm::atag_sites = {0, 0, 2, 4, 8};
    psm::atag_trace_ready.store(true);
    psm::mount_event_count = 0;
    psm::ClearAtagRide("fixture reset");
    requests.set(0x02, std::uint16_t{0});
    requests.set(0x08, std::int64_t{-12});
    requests.set(0x1A, std::uint16_t{25});
    requests.set(0x1C, std::uint8_t{1});
    requests.set(0x20, std::int64_t{-20});
    list.set(0, requests.address());
    list.set(8, std::uint32_t{2});
    const std::uint16_t skill = 250;

    cdal_context args{};
    args.rsi = mount.marker.address();
    args.rcx = mount.owner.address();
    args.rdx = reinterpret_cast<std::uintptr_t>(&skill);
    args.r8 = list.address();
    args.r9 = 1;
    const auto owner_args = args;
    psm::ObserveAtagSkillCall<psm::Subject::Mount>(args);
    Check(std::memcmp(&args, &owner_args, sizeof(args)) == 0 && psm::atag_ride.mount.uid == atag_uid &&
          !psm::mount_binding.generation, "native A.T.A.G. skill owner binds independently of the HUD");
    args.rcx = server_pilot.owner.address();
    args.r15 = server_pilot.actor.address();
    args.r9 = 0;
    const auto driver_args = args;
    psm::ObserveAtagSkillCall<psm::Subject::Driver>(args);
    Check(std::memcmp(&args, &driver_args, sizeof(args)) == 0, "driver observation preserves native call arguments");
    const auto find = [&](const char* stage, const char* subject, const char* stat) {
        return std::find_if(psm::mount_events.begin(), psm::mount_events.begin() + psm::mount_event_count,
            [&](const psm::MtEvent& row) { return std::strcmp(row.stage, stage) == 0 &&
                std::strcmp(row.subject, subject) == 0 && std::strcmp(row.stat, stat) == 0; });
    };
    const auto end = psm::mount_events.begin() + psm::mount_event_count;
    const auto m_hp = find("atag-skill-request", "mount", "Health");
    const auto m_st = find("atag-skill-request", "mount", "Stamina");
    const auto d_hp = find("atag-skill-request", "driver", "Health");
    const auto d_st = find("atag-skill-request", "driver", "Stamina");
    Check(m_hp != end && m_st != end && d_hp != end && d_st != end &&
          m_hp->owner == mount.owner.address() && d_st->owner == server_pilot.owner.address() &&
          m_st->skill == skill && m_st->request == -20 && std::strcmp(d_st->operation, "remove-rate") == 0,
          "both native lists identify mount and driver Health and Stamina independently");

    for (const Bank* bank : {&mount, &server_pilot, &npc}) {
        psm::TraceAtagEntry(bank->owner.address(), bank->entries.address());
        psm::TraceAtagEntry(bank->owner.address(), bank->entries.address() + 0x90);
    }
    Check(psm::KnownAtagEntry(mount.entries.address()) &&
          psm::KnownAtagEntry(server_pilot.entries.address() + 0x90) &&
          !psm::KnownAtagEntry(npc.entries.address()), "only matching native mount and driver banks bind");
    psm::TraceAtagDelta(mount.entries.address(), 100, 80, 0, 0);
    psm::TraceAtagDelta(server_pilot.entries.address() + 0x90, 70, 60, 0, 0);
    const auto committed_end = psm::mount_events.begin() + psm::mount_event_count;
    Check(find("atag-delta-committed", "mount", "Health") != committed_end &&
          find("atag-delta-committed", "driver", "Stamina") != committed_end,
          "typed commits retain their distinct resource and actor");
    seats.set(0x48, 0x40001u);
    psm::TraceAtagDelta(mount.entries.address(), 80, 70, 0, 0);
    Check(!psm::atag_ride.generation && !psm::KnownAtagEntry(server_pilot.entries.address() + 0x90),
          "driver change immediately invalidates both resource subjects");
    psm::atag_trace_ready.store(false);
}

void CheckBreath(std::uint32_t hero) {
    unsigned const category = hero == 1 ? 1 : 4;
    Bank player(10, static_cast<std::uint8_t>(category)), server(10, static_cast<std::uint8_t>(category)), npc(99, 4);
    Bytes<0x80> world, manager;
    Bytes<0x200> widget;
    Bytes<0x100> gauge;
    Bytes<0x400> character;
    Bytes<0x60> group, status;
    Bytes<16> map, selectors;
    Catalog chars, groups, statuses;
    std::uintptr_t world_slot = world.address();
    world.set(0x30, manager.address());
    manager.set(0x58, std::uintptr_t{0x19000});
    player.actor.set(0xA0, std::uintptr_t{0x19000});
    player.actor.set(0x94, std::uint8_t{1});
    player.actor.set(0x5E, std::uint8_t{0x10});
    widget.set(0x1B0, gauge.address());
    gauge.set(0xE2, std::uint16_t{1});
    character.set(8, hero);
    character.set(0x3A6, std::uint16_t{0});
    chars.set(0, character.address());
    group.set(8, std::uint32_t{1000001});
    group.set(0x50, map.address());
    group.set(0x58, std::uint32_t{2});
    group.set(0x10, selectors.address());
    group.set(0x18, std::uint32_t{2});
    groups.set(0, group.address());
    map.set(4, std::int32_t{1});
    selectors.set(2, std::uint16_t{1});
    status.set(8, std::uint32_t{1000078});
    status.set(0x16, std::uint8_t{2});
    status.set(0x28, std::uint32_t{1});
    statuses.set(1, status.address());
    server.marker.set(0, kServerStatus);
    npc.marker.set(0, kServerStatus);
    selected = {0x19000, player.actor.address(), server.actor.address(), player.owner.address(), server.owner.address()};
    psm::breath_addresses = {kOffsets, reinterpret_cast<std::uintptr_t>(&world_slot), 0x30, chars.address(),
                            groups.address(), statuses.address(), kServerStatus, 0x16, 0x28, 0x3A6, 0x50};
    psm::ResetBreath();
    psm::next_gauge_sample = 0;
    psm::breath_ready.store(true);

    cdal_context ctx{};
    ctx.rsi = widget.address();
    ctx.rbx = player.actor.address();
    psm::ObserveBreathGauge(ctx);
    Check(psm::breath_local_entry.load() == player.entries.address() + 0x90, "native HUD binds local Breath");
    ctx.rsi = npc.owner.address();
    ctx.rax = npc.entries.address() + 0x90;
    psm::ObserveBreathQuery(ctx);
    Check(psm::breath_server_entry.load() == 0, "wrong UID cannot bind server Breath");
    ctx.rsi = server.owner.address();
    ctx.rax = server.entries.address() + 0x90;
    psm::ObserveBreathQuery(ctx);
    Check(psm::breath_server_entry.load() == ctx.rax, "reciprocal matching server bank binds Breath");

    ctx.rbx = player.entries.address() + 0x90;
    ctx.r11 = std::bit_cast<std::uintptr_t>(std::int64_t{-1});
    psm::ScaleBreathRate(ctx);
    Check(ctx.r11 == 0, "local Breath native negative rate is suppressed");
    ctx.rsi = server.entries.address() + 0x90;
    ctx.rbx = std::bit_cast<std::uintptr_t>(std::int64_t{-3});
    psm::ScaleBreathDelta(ctx);
    Check(ctx.rbx == 0, "server Breath native negative delta is suppressed");
    ctx.rdi = server.entries.address() + 0x90;
    ctx.rbx = 0;
    psm::PreserveBreathWrite(ctx);
    Check(ctx.rbx == 70, "native minimum write is suppressed for the controlled server bank");
    ctx.rbx = 99;
    psm::PreserveBreathWrite(ctx);
    Check(ctx.rbx == 99, "natural server refill passes through");
    selected = {};
    ctx.rbx = 0;
    psm::PreserveBreathWrite(ctx);
    Check(ctx.rbx == 0 && psm::breath_local_entry.load() == 0 && psm::breath_server_entry.load() == 0,
          "loss of local control revokes old bank identities before mutation");
}
}  // namespace

ModConfig GetConfig() { return config; }
void Log(const char* format, ...) {
    if (!std::string_view(format).starts_with("ship-healing:")) return;
    char message[512]{};
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    last_ship_log = message;
    ++ship_log_count;
}
void psm::Disable(cdal::Feature&, const std::string& reason) { last_feature_refusal = reason; }
bool psm::ReadControlledActor(ControlledActor& current) noexcept { current = selected; return current.actor != 0; }
bool psm::PackedActorAvailable() noexcept { return true; }

void CheckMountSettlementBudget() {
    psm::MountSettlementQueue trace{};
    psm::MtEvent sample{};
    sample.kind = psm::Kind::Atag;
    sample.character = 1001467;
    sample.actor_uid = 101;
    sample.membership_uid = 201;
    sample.registration = 6064;
    for (unsigned i = 0; i < 100; ++i) trace.Push(sample, true);
    Check(trace.count == psm::kMountSettlementLines, "one mounted Health series reaches only its own limit");
    sample.selector = 25;
    trace.Push(sample, true);
    trace.Push(sample, false);
    sample.subject = "driver";
    trace.Push(sample, true);
    sample.kind = psm::Kind::Blackstar;
    sample.character = 1000799;
    sample.registration = 7209;
    sample.actor_uid = 102;
    sample.subject = "mount";
    trace.Push(sample, true);
    Check(trace.count == psm::kMountSettlementLines + 4,
          "mount, seat, stat and driver settlement allowances remain independent");
}

int main() {
    psm::g_vehicle_stat_stride = 0x90;
    constexpr std::array<std::uint8_t, 10> compact_vehicle_key{
        0x0f,0xb7,0x81,0x9e,0,0,0,0x66,0x89,0x03};
    constexpr std::array<std::uint8_t, 10> expanded_vehicle_key{
        0x0f,0xb7,0x81,0xa0,0,0,0,0x66,0x89,0x03};
    const auto compact_vehicle = psm::DecodeShipVehicleLayout(compact_vehicle_key);
    const auto expanded_vehicle = psm::DecodeShipVehicleLayout(expanded_vehicle_key);
    Check(compact_vehicle.character_link == 0x9e && compact_vehicle.loader_store_call == 0x112,
          "compact stock vehicle-key reader selects its matching catalog loader call");
    Check(expanded_vehicle.character_link == 0xa0 && expanded_vehicle.loader_store_call == 0x147,
          "expanded stock vehicle-key reader selects the 3999 and 4014 catalog ABI");
    auto unsupported_vehicle_key = expanded_vehicle_key;
    unsupported_vehicle_key[3] = 0xa2;
    Check(!psm::DecodeShipVehicleLayout(unsupported_vehicle_key).loader_store_call,
          "a different CharacterInfo field cannot authorize a vehicle catalog");
    unsupported_vehicle_key = expanded_vehicle_key;
    unsupported_vehicle_key[9] = 0x0b;
    Check(!psm::DecodeShipVehicleLayout(unsupported_vehicle_key).loader_store_call,
          "a different native output register cannot authorize a vehicle catalog");
    config.general.enabled = true;
    config.ship_healing.enabled = true;
    config.ship_healing.multiplier = 100;
    config.oxygen_unlimited = true;
    Check(psm::KnownBreathGroup(true, 0x3A6) && psm::KnownBreathGroup(true, 0x3AE),
          "Oxygen accepts both proven exact CDAL group offsets");
    Check(!psm::KnownBreathGroup(false, 0x3AE) && !psm::KnownBreathGroup(true, 0x3AF) &&
          !psm::KnownBreathGroup(true, 0x1000003AEull),
          "Oxygen rejects inferred, changed and truncated group offsets");
    Check(psm::ReserveFrameSlot(true, 0x1000, 0x1284) == 0xA8 &&
          psm::ReserveFrameSlot(true, 0x1000, 0x1285) == 0x88,
          "Reserve actor uses the frame paired to its exact owner and return");
    Check(!psm::ReserveFrameSlot(false, 0x1000, 0x1284) &&
          !psm::ReserveFrameSlot(true, 0x1000, 0x1286) &&
          !psm::ReserveFrameSlot(true, 0, 0x284) &&
          !psm::ReserveFrameSlot(true, UINTPTR_MAX - 3, 0x280),
          "Reserve frame rejects unmatched, unknown, absent and wrapped owners");
    CheckVehicleInfoLayout();
    CheckShip();
    CheckMountTrace();
    CheckUnmountedTrace();
    CheckOwnedMountControls();
    CheckBlackstarIdleDismount();
    CheckMountSettlementBudget();
    CheckBlackstarLifecycleInstaller();
    CheckBlackstarTrace();
    CheckAtagTrace();
    for (auto hero : {1u, 4u, 6u}) {
        std::printf("Hero %u\n", hero);
        CheckBreath(hero);
    }
    return failures == 0 ? 0 : 1;
}

namespace psm {
bool StockCodeMatches(std::uintptr_t) noexcept { return false; }
bool PackedDamageTraceAvailable() noexcept { return false; }
bool PackedResourceCommitTraceAvailable() noexcept { return false; }
bool PackedStaminaPathAvailable() noexcept { return true; }
}
