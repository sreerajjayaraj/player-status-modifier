#include "pack_actor.cpp"

#include <array>
#include <cstdio>
#include <cstring>

namespace {
struct Object {
    alignas(std::uintptr_t) std::array<std::uint8_t, 0x180> bytes{};
    std::uintptr_t address() const { return reinterpret_cast<std::uintptr_t>(bytes.data()); }
    template <typename T> void field(std::size_t offset, T value) {
        std::memcpy(bytes.data() + offset, &value, sizeof value);
    }
};

// The synthetic layout keeps the old slots empty. Using a stale public offset
// must fail the ownership fixture even when the actor graph is otherwise valid.
struct ActorBank {
    Object actor, components, status, owner, metadata, entries;

    ActorBank(std::uintptr_t type, std::uint32_t uid, std::uintptr_t user) {
        actor.field(0, type);
        actor.field(0x64, uid);
        actor.field(0x68, components.address());
        actor.field(0x88, metadata.address());
        metadata.field(1, std::uint8_t{1});
        entries.field(0, std::uint16_t{0});
        entries.field(0x10, std::int64_t{400});
        entries.field(0x28, std::int64_t{1000});
        actor.field(0x9C, std::uint8_t{1});
        actor.field(0xA8, user);
        components.field(0x20, status.address());
        status.field(0x08, actor.address());
        status.field(0x18, owner.address());
        owner.field(0, status.address());
        owner.field(0x70, entries.address());
    }
};
}

void Log(const char*, ...) {}
void psm::Disable(cdal::Feature&, const std::string&) {}
bool psm::StockCodeMatches(std::uintptr_t) noexcept { return false; }

int main() {
    using namespace psm;
    constexpr std::uintptr_t user_type = 1, client_child_type = 2, client_normal_type = 3, server_type = 4;
    Object world, manager, user;
    auto world_slot = world.address();
    world.field(0x30, manager.address());
    manager.field(0x58, user.address());
    user.field(0, user_type);
    g_sites = {
        reinterpret_cast<std::uintptr_t>(&world_slot), 0x30, 0x38, 0x68, 0x20, 0x18,
        0x64, 0x70, 0x10, 0x28, 0x38, 0xA8, 0x9C,
        user_type, client_child_type, client_normal_type, server_type
    };
    g_ready.store(true);
    ActorBank client(client_normal_type, 31, user.address());
    ActorBank mirror(server_type, 31, user.address());
    ActorBank npc(server_type, 45, user.address());
    ActorBank other_client(client_child_type, 47, user.address());
    user.field(0x38, client.actor.address());

    unsigned failures = 0;
    const auto check = [&](bool pass, const char* message) {
        std::printf("%s %s\n", pass ? "PASS" : "FAIL", message);
        failures += !pass;
    };
    ControlledActor current{};
    check(ReadControlledActor(current) && current.actor == client.actor.address() && !current.server_actor,
          "the controlled normal client type binds before any server observation");
    check(!ReadControlledStatusOwner(npc.owner.address(), current), "different authoritative UID does not bind");
    mirror.status.field(0x18, npc.owner.address());
    check(!ReadControlledStatusOwner(mirror.owner.address(), current), "nonreciprocal authoritative owner does not bind");
    mirror.status.field(0x18, mirror.owner.address());
    check(ReadControlledStatusOwner(mirror.owner.address(), current) && current.server_actor == mirror.actor.address(),
          "native status owner binds the matching authoritative mirror without a state-counter event");
    check(ReadControlledActor(current) && current.server_container == mirror.owner.address(),
          "validated mirror is available to later stat and damage callbacks");
    g_server_candidate.store(0);
    std::uintptr_t fast_owner = 0;
    mirror.owner.field(0x70, std::uintptr_t{0});
    check(ReadServer(mirror.actor.address(), user.address(), client.actor.address(), fast_owner) &&
          fast_owner == mirror.owner.address(),
          "relocated public token and local flag allow the native fast owner path");
    mirror.actor.field(0x9C, std::uint8_t{0});
    check(!ReadServer(mirror.actor.address(), user.address(), client.actor.address(), fast_owner),
          "local control must still be present when no reciprocal health fallback exists");
    mirror.actor.field(0x9C, std::uint8_t{1});
    mirror.owner.field(0x70, mirror.entries.address());
    mirror.actor.field(0xA8, npc.actor.address());
    mirror.entries.field(0x10, std::int64_t{1200});
    mirror.entries.field(0x38, std::int64_t{500});
    check(ReadControlledStatusOwner(mirror.owner.address(), current) && current.server_actor == mirror.actor.address(),
          "same typed playable bank binds with a distinct server control token");
    mirror.metadata.field(1, std::uint8_t{4});
    check(!ReadControlledStatusOwner(mirror.owner.address(), current), "different playable category fails mirror admission");
    mirror.metadata.field(1, std::uint8_t{1});
    mirror.owner.field(0x70, client.entries.address());
    check(!ReadControlledStatusOwner(mirror.owner.address(), current), "aliased client and server Health entries fail admission");
    mirror.owner.field(0x70, mirror.entries.address());
    user.field(0x38, other_client.actor.address());
    check(!ReadControlledStatusOwner(mirror.owner.address(), current) && current.actor == other_client.actor.address(),
          "switching characters revokes the earlier authoritative mirror");
    return failures ? 1 : 0;
}
