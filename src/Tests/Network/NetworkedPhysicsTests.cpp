// NetworkedPhysicsSystem tests: the game protocol, prediction, reconciliation and remote interpolation.
//
// Most tests run deterministically against an in-process fake server that behaves like the Go server
// (server/sim.go): inputs are queued and consumed one per tick, characters move with the same Jolt
// character code (a second PhysicsSystem), and snapshots are sent every tick. Packets travel through
// NetworkedPhysicsSystem::ConnectWithTransport with a configurable delay and loss in each direction.
// One test runs over real UDP through NetworkManager.

#include "Haki/Core/CommandLine.h"
#include "Haki/Network/GameProtocol.h"
#include "Haki/Network/NetworkManager.h"
#include "Haki/Physics/PhysicsCore.h"
#include "Haki/Scene/Components.h"
#include "Haki/Scripting/ScriptSystem.h"
#include "Haki/Systems/NetworkedPhysicsSystem.h"
#include "Haki/Systems/PhysicsSystem.h"

#include <asio.hpp>
#include <entt/entt.hpp>
#include <glm/geometric.hpp>

#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <iostream>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace
{

using namespace Haki;
namespace Proto = Haki::GameProtocol;

constexpr float Step = 1.0f / 60.0f;
constexpr std::uint64_t SessionId = 1001;
constexpr std::uint32_t LocalPlayerId = 1;
constexpr std::uint32_t BotPlayerId = 2;
constexpr std::uint64_t Token = 9876543210123456ull;
constexpr float MoveSpeed = 5.0f;
const glm::vec3 Spawn{0.0f, 0.5f, 0.0f};
const glm::vec3 BotSpawn{-6.0f, 0.5f, 12.0f};

int failures = 0;

void Check(bool condition, const std::string &name)
{
    std::cout << (condition ? "[PASS] " : "[FAIL] ") << name << '\n';
    failures += condition ? 0 : 1;
}

std::string Vec(const glm::vec3 &v)
{
    return "(" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z) + ")";
}

// A 60 x 60 m floor (top at y = 0.5) and a wall at x = 4 the players can run into.
void AddLevel(entt::registry &registry)
{
    auto box = [&registry](glm::vec3 position, glm::vec3 halfExtents) {
        const entt::entity entity = registry.create();
        registry.emplace<TransformComponent>(entity).Translation = position;
        registry.emplace<RigidBodyComponent>(entity);
        ColliderComponent collider;
        collider.HalfExtents = halfExtents;
        registry.emplace<ColliderComponent>(entity, collider);
    };
    box({0.0f, 0.0f, 0.0f}, {30.0f, 0.5f, 30.0f});
    box({4.5f, 1.5f, 0.0f}, {0.5f, 1.0f, 3.0f});
}

entt::entity AddCharacter(entt::registry &registry, glm::vec3 position)
{
    const entt::entity entity = registry.create();
    registry.emplace<TransformComponent>(entity).Translation = position;
    registry.emplace<CharacterControllerComponent>(entity);
    return entity;
}

// Stands in for server/sim.go + server.go for one session.
class FakeServer
{
public:
    explicit FakeServer(bool withBot)
    {
        physics.Initialize(registry);
        AddLevel(registry);
        if (withBot)
        {
            Player &bot = players[BotPlayerId];
            bot.Connected = true;
            bot.Entity = AddCharacter(registry, BotSpawn);
            bot.Position = BotSpawn;
            bot.MoveX = 1.0f; // runs along +X forever
        }
        physics.Update(registry, 0.0f);
    }

    // Client -> server.
    void Receive(const std::vector<std::uint8_t> &packet)
    {
        const auto header = Proto::DecodeHeader(packet.data(), packet.size());
        if (!header || header->SessionId != SessionId) return;
        if (header->Type == Proto::PacketType::ConnectRequest)
        {
            const auto request = Proto::DecodeConnectRequest(packet.data(), packet.size());
            if (!request || request->PlayerId != LocalPlayerId || request->JoinToken != Token) return; // silent, like Go
            Player &p = players[LocalPlayerId];
            p.Connected = true;
            Outgoing.push_back(Proto::EncodeConnectAccept(SessionId, {true, 60}));
            ++connectRequests;
        }
        else if (header->Type == Proto::PacketType::PlayerInput)
        {
            const auto input = Proto::DecodePlayerInput(packet.data(), packet.size());
            auto found = players.find(LocalPlayerId);
            if (!input || found == players.end() || !found->second.Connected) return;
            Player &p = found->second;
            const std::uint32_t newest = p.Queue.empty() ? p.LastInputSeq : p.Queue.back().first;
            if (header->Sequence <= newest && newest != 0) return;
            p.Queue.emplace_back(header->Sequence, *input);
            while (p.Queue.size() > 8) p.Queue.pop_front();
        }
    }

    // One server tick: consume one input per player, step, snapshot.
    void Tick()
    {
        ++tick;
        for (auto &[id, p] : players)
        {
            if (!p.Connected) continue;
            if (p.Entity == entt::null)
            {
                p.Entity = AddCharacter(registry, Spawn);
                p.Position = Spawn;
            }
            if (!p.Queue.empty())
            {
                const auto [seq, input] = p.Queue.front();
                p.Queue.pop_front();
                p.LastInputSeq = seq;
                p.MoveX = input.MoveX;
                p.MoveZ = input.MoveZ;
            }
            registry.get<CharacterControllerComponent>(p.Entity).DesiredVelocity =
                glm::vec3(p.MoveX * MoveSpeed, 0.0f, p.MoveZ * MoveSpeed);
        }
        physics.Update(registry, Step);

        Proto::Snapshot snapshot;
        snapshot.ServerTick = tick;
        for (auto &[id, p] : players)
        {
            if (p.Entity == entt::null || !p.InSnapshots) continue;
            const glm::vec3 position = registry.get<TransformComponent>(p.Entity).Translation;
            const auto &controller = registry.get<CharacterControllerComponent>(p.Entity);
            const glm::vec3 velocity = (position - p.Position) / Step;
            p.Position = position;
            p.History[tick] = position;
            Proto::SnapshotPlayer sp;
            sp.PlayerId = id;
            sp.PosX = position.x, sp.PosY = position.y, sp.PosZ = position.z;
            sp.VelX = velocity.x, sp.VelZ = velocity.z;
            sp.Yaw = std::atan2(-p.MoveX, -p.MoveZ);
            sp.Flags = controller.Grounded ? Proto::SnapshotFlagGrounded : 0;
            sp.LastInputSeq = p.LastInputSeq;
            snapshot.Players.push_back(sp);
        }
        Outgoing.push_back(Proto::EncodeSnapshot(SessionId, tick, snapshot));
    }

    void Teleport(std::uint32_t id, glm::vec3 position)
    {
        Player &p = players[id];
        registry.get<TransformComponent>(p.Entity).Translation = position; // PhysicsSystem treats it as a teleport
        p.Position = position;
    }

    glm::vec3 PositionOf(std::uint32_t id) { return registry.get<TransformComponent>(players[id].Entity).Translation; }

    struct Player
    {
        bool Connected = false;
        bool InSnapshots = true;
        entt::entity Entity = entt::null;
        std::deque<std::pair<std::uint32_t, Proto::PlayerInput>> Queue;
        std::uint32_t LastInputSeq = 0;
        float MoveX = 0.0f, MoveZ = 0.0f;
        glm::vec3 Position{0.0f};
        std::map<std::uint32_t, glm::vec3> History;
    };

    entt::registry registry;
    PhysicsSystem physics;
    std::map<std::uint32_t, Player> players;
    std::uint32_t tick = 0;
    int connectRequests = 0;
    std::vector<std::vector<std::uint8_t>> Outgoing;
};

// The client scene: the same level, the local player with a visual child, and NetworkedPhysicsSystem.
struct Client
{
    explicit Client(NetworkedPhysicsSettings settings = {}) : physics(settings)
    {
        physics.Initialize(registry);
        AddLevel(registry);
        player = AddCharacter(registry, Spawn);
        registry.emplace<PlayerInputComponent>(player).MoveSpeed = MoveSpeed;
        registry.emplace<EntityIdComponent>(player, "player");
        visual = registry.create();
        registry.emplace<EntityIdComponent>(visual, "player-mesh");
        registry.emplace<NameComponent>(visual, "Mesh");
        registry.emplace<TransformComponent>(visual);
        registry.emplace<ParentTransformComponent>(visual).ParentId = "player";
        physics.Update(registry, 0.0f);
    }

    void SetMove(glm::vec3 direction)
    {
        registry.get<CharacterControllerComponent>(player).DesiredVelocity = direction * MoveSpeed;
    }
    glm::vec3 Position() const { return registry.get<TransformComponent>(player).Translation; }

    entt::registry registry;
    NetworkedPhysicsSystem physics;
    entt::entity player = entt::null;
    entt::entity visual = entt::null;
};

// Delivers packets between a Client and a FakeServer with fixed latency (in ticks) and optional loss.
class Link
{
public:
    Link(Client &client, FakeServer &server, int upTicks, int downTicks, float upLoss = 0.0f)
        : client_(client), server_(server), up_(upTicks), down_(downTicks), upLoss_(upLoss)
    {
        NetJoinParams params;
        params.Session = SessionId;
        params.Player = LocalPlayerId;
        params.Token = Token;
        client.physics.ConnectWithTransport(params, [this](const std::vector<std::uint8_t> &packet) {
            if (upLoss_ > 0.0f && std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) < upLoss_) return;
            uplink_.push_back({frame_ + up_, packet});
        });
    }

    // One frame: server receives due inputs and ticks, the client receives due packets, then the
    // gameplay "script" sets its input and the client ticks.
    void Frame(glm::vec3 move)
    {
        ++frame_;
        Deliver(uplink_, [this](auto &packet) { server_.Receive(packet); });
        if (client_.physics.GetState() == NetPhysicsState::Connected) server_.Tick();
        for (auto &packet : server_.Outgoing) downlink_.push_back({frame_ + down_, std::move(packet)});
        server_.Outgoing.clear();
        Deliver(downlink_, [this](auto &packet) { client_.physics.ReceivePacket(packet); });
        client_.SetMove(move);
        client_.physics.Update(client_.registry, Step);
    }

    void Run(int frames, glm::vec3 move)
    {
        for (int i = 0; i < frames; ++i) Frame(move);
    }

    // Connected and past the startup snaps (the server has applied our inputs).
    bool Join(int maxFrames = 120)
    {
        for (int i = 0; i < maxFrames; ++i)
        {
            Frame(glm::vec3(0.0f));
            if (client_.physics.GetStats().AckedInput > 0) return true;
        }
        return false;
    }

private:
    struct InFlight
    {
        int Due;
        std::vector<std::uint8_t> Packet;
    };
    template <typename Fn> void Deliver(std::deque<InFlight> &queue, Fn fn)
    {
        while (!queue.empty() && queue.front().Due <= frame_)
        {
            fn(queue.front().Packet);
            queue.pop_front();
        }
    }

    Client &client_;
    FakeServer &server_;
    int up_, down_;
    float upLoss_;
    int frame_ = 0;
    std::deque<InFlight> uplink_, downlink_;
    std::mt19937 random_{1234};
};

void TestProtocol()
{
    const auto connect = Proto::EncodeConnectRequest(SessionId, 7, LocalPlayerId, Token);
    Check(connect.size() == 29, "ConnectRequest is 29 bytes (17-byte header + u32 + u64)");
    Check(connect[0] == 0x45 && connect[1] == 0x4D && connect[2] == 0x41 && connect[3] == 0x47 && connect[4] == 1,
          "header starts with little-endian magic and the packet type");
    const auto request = Proto::DecodeConnectRequest(connect.data(), connect.size());
    Check(request && request->PlayerId == LocalPlayerId && request->JoinToken == Token, "ConnectRequest round trip");

    Proto::PlayerInput input{42, Proto::ButtonWalk, 0.25f, -1.0f, 1.5f};
    const auto inputPacket = Proto::EncodePlayerInput(SessionId, 9, input);
    const auto decodedInput = Proto::DecodePlayerInput(inputPacket.data(), inputPacket.size());
    Check(inputPacket.size() == 17 + 18 && decodedInput && decodedInput->InputTick == 42 &&
              decodedInput->Buttons == Proto::ButtonWalk && decodedInput->MoveX == 0.25f && decodedInput->MoveZ == -1.0f,
          "PlayerInput is 35 bytes and round-trips");

    Proto::Snapshot snapshot;
    snapshot.ServerTick = 77;
    snapshot.Players.push_back({1, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 0.5f, Proto::SnapshotFlagGrounded, 11});
    snapshot.Players.push_back({2, -1.0f, 0.0f, 9.0f, 0.0f, 0.0f, 0.0f, 0, 0});
    const auto snapPacket = Proto::EncodeSnapshot(SessionId, 77, snapshot);
    Check(snapPacket.size() == 17 + 5 + 2 * Proto::SnapshotPlayerSize, "snapshot is header + 5 + 33 bytes per player");
    const auto decoded = Proto::DecodeSnapshot(snapPacket.data(), snapPacket.size());
    Check(decoded && decoded->ServerTick == 77 && decoded->Players.size() == 2 && decoded->Players[0].PosZ == 3.0f &&
              decoded->Players[0].LastInputSeq == 11 && decoded->Players[1].PlayerId == 2,
          "snapshot round trip");
    Check(!Proto::DecodeSnapshot(snapPacket.data(), snapPacket.size() - 1), "a truncated snapshot is rejected");
    auto badMagic = snapPacket;
    badMagic[0] ^= 0xff;
    Check(!Proto::DecodeHeader(badMagic.data(), badMagic.size()), "a wrong magic is rejected");
    Check(!Proto::DecodeConnectAccept(snapPacket.data(), snapPacket.size()), "decoders check the packet type");
}

void TestOfflineMatchesLocalPhysics()
{
    Client networked;
    entt::registry registry;
    PhysicsSystem local;
    local.Initialize(registry);
    AddLevel(registry);
    const entt::entity player = AddCharacter(registry, Spawn);
    local.Update(registry, 0.0f);
    for (int i = 0; i < 90; ++i)
    {
        const glm::vec3 move = i < 45 ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, -1.0f);
        networked.SetMove(move);
        registry.get<CharacterControllerComponent>(player).DesiredVelocity = move * MoveSpeed;
        networked.physics.Update(networked.registry, Step);
        local.Update(registry, Step);
    }
    Check(networked.physics.GetState() == NetPhysicsState::Offline &&
              glm::distance(networked.Position(), registry.get<TransformComponent>(player).Translation) < 1e-6f,
          "offline, the networked system moves characters exactly like PhysicsSystem");
}

void TestPrediction()
{
    FakeServer server(false);
    Client client;
    Link link(client, server, 3, 3); // 100 ms round trip
    Check(link.Join(), "client connects and the server acknowledges its inputs");
    Check(server.connectRequests == 1, "one ConnectRequest is enough on a lossless link");

    const glm::vec3 before = client.Position();
    const glm::vec3 serverBefore = server.PositionOf(LocalPlayerId);
    link.Frame({1.0f, 0.0f, 0.0f});
    Check(client.Position().x - before.x > 0.05f &&
              glm::distance(server.PositionOf(LocalPlayerId), serverBefore) < 1e-5f,
          "the local player moves on the same tick, before the server has seen the input");

    // Run around, into the wall at x = 4 and along it: the prediction must match the server exactly.
    link.Run(60, {1.0f, 0.0f, 0.0f});
    link.Run(40, glm::normalize(glm::vec3(1.0f, 0.0f, 1.0f)));
    link.Run(40, {0.0f, 0.0f, -0.25f}); // walk speed
    link.Run(40, {-1.0f, 0.0f, 0.0f});
    const NetPhysicsStats &stats = client.physics.GetStats();
    Check(stats.Corrections == 0, "no corrections when the prediction matches (got " + std::to_string(stats.Corrections) + ")");
    Check(stats.PendingInputs >= 5 && stats.PendingInputs <= 8,
          "about one round trip of inputs is pending (" + std::to_string(stats.PendingInputs) + ")");
    Check(client.Position().x < 4.0f - 0.3f, "the predicted player was stopped by the wall like on the server");

    link.Run(20, glm::vec3(0.0f));
    Check(glm::distance(client.Position(), server.PositionOf(LocalPlayerId)) < 1e-4f,
          "after settling, client and server agree: " + Vec(client.Position()) + " vs " +
              Vec(server.PositionOf(LocalPlayerId)));
}

void TestReconciliation()
{
    FakeServer server(false);
    Client client;
    Link link(client, server, 3, 3);
    link.Join();
    link.Run(30, {0.0f, 0.0f, 1.0f});
    const std::uint32_t correctionsBefore = client.physics.GetStats().Corrections;

    // The server moves the player somewhere the client could not predict (a knock-back, a respawn).
    server.Teleport(LocalPlayerId, server.PositionOf(LocalPlayerId) + glm::vec3(-2.0f, 0.0f, 0.0f));
    link.Run(30, {0.0f, 0.0f, 1.0f});
    const NetPhysicsStats &stats = client.physics.GetStats();
    Check(stats.Corrections == correctionsBefore + 1,
          "one divergence causes exactly one correction (got " + std::to_string(stats.Corrections - correctionsBefore) + ")");
    Check(stats.LastCorrection > 1.9f && stats.LastCorrection < 2.1f,
          "the correction moved the player by the teleport distance (" + std::to_string(stats.LastCorrection) + " m)");

    link.Run(20, glm::vec3(0.0f));
    Check(glm::distance(client.Position(), server.PositionOf(LocalPlayerId)) < 1e-4f,
          "after replaying, the client ends where the server is: " + Vec(client.Position()) + " vs " +
              Vec(server.PositionOf(LocalPlayerId)));
}

void TestPacketLoss()
{
    FakeServer server(false);
    Client client;
    Link link(client, server, 2, 2, 0.1f); // 10% of inputs lost: the server repeats the last input
    link.Join(240);
    for (int i = 0; i < 6; ++i)
    {
        link.Run(30, i % 2 ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, -0.5f));
    }
    link.Run(30, glm::vec3(0.0f));
    Check(client.physics.GetStats().Corrections > 0, "lost inputs make the server diverge and the client correct");
    Check(glm::distance(client.Position(), server.PositionOf(LocalPlayerId)) < 1e-3f,
          "with 10% input loss the client still converges to the server: " + Vec(client.Position()) + " vs " +
              Vec(server.PositionOf(LocalPlayerId)));
}

void TestRemoteInterpolation()
{
    FakeServer server(true);
    NetworkedPhysicsSettings settings;
    settings.InterpolationDelayTicks = 6;
    Client client(settings);
    Link link(client, server, 2, 2);
    link.Join();
    link.Run(60, glm::vec3(0.0f));

    const entt::entity proxy = client.physics.FindProxy(BotPlayerId);
    Check(proxy != entt::null && client.registry.all_of<NetworkProxyComponent>(proxy), "a proxy entity is spawned for the remote player");
    Check(client.physics.FindProxy(LocalPlayerId) == entt::null, "the local player gets no proxy");

    bool visualCopied = false;
    for (const entt::entity e : client.registry.view<ParentTransformComponent>())
    {
        visualCopied = visualCopied || client.registry.get<ParentTransformComponent>(e).ParentId == "net-proxy-2";
    }
    Check(visualCopied, "the proxy carries a copy of the local player's visual child");

    // The proxy sits on the server's path at the render tick, a little in the past.
    double maxError = 0.0;
    int samples = 0;
    const auto &history = server.players[BotPlayerId].History;
    for (int i = 0; i < 30; ++i)
    {
        link.Frame(glm::vec3(0.0f));
        const double renderTick = client.physics.GetStats().RenderTick;
        const auto from = history.find(static_cast<std::uint32_t>(std::floor(renderTick)));
        const auto to = history.find(static_cast<std::uint32_t>(std::floor(renderTick)) + 1);
        if (from == history.end() || to == history.end()) continue;
        const glm::vec3 expected = glm::mix(from->second, to->second, static_cast<float>(renderTick - std::floor(renderTick)));
        ++samples;
        maxError = std::max(maxError, static_cast<double>(glm::distance(expected, client.registry.get<TransformComponent>(proxy).Translation)));
    }
    Check(samples == 30 && maxError < 1e-3, std::to_string(samples) + " samples: the proxy follows the interpolated server path (max error " + std::to_string(maxError) + " m)");
    const double behind = server.tick - client.physics.GetStats().RenderTick;
    Check(behind > 6.0 && behind < 12.0, "remote players are shown about delay + latency ticks behind (" + std::to_string(behind) + ")");
    const auto &controller = client.registry.get<CharacterControllerComponent>(proxy);
    Check(std::abs(controller.Velocity.x - MoveSpeed) < 0.05f, "the proxy's controller velocity drives its run animation");

    // The bot leaves: the proxy and its visual are removed after the timeout.
    server.players[BotPlayerId].InSnapshots = false;
    link.Run(static_cast<int>(settings.ProxyTimeoutSeconds * 60) + 10, glm::vec3(0.0f));
    bool visualLeft = false;
    for (const entt::entity e : client.registry.view<ParentTransformComponent>())
    {
        visualLeft = visualLeft || client.registry.get<ParentTransformComponent>(e).ParentId == "net-proxy-2";
    }
    Check(client.physics.FindProxy(BotPlayerId) == entt::null && !client.registry.valid(proxy) && !visualLeft,
          "a player missing from snapshots is removed with its visuals");

    client.physics.Disconnect();
    Check(client.physics.GetState() == NetPhysicsState::Offline, "Disconnect returns to offline physics");
}

void TestRejectAndTimeout()
{
    FakeServer server(false);
    Client client;
    NetJoinParams params;
    params.Session = SessionId;
    params.Player = LocalPlayerId;
    params.Token = Token + 1; // wrong token: the server stays silent
    int sent = 0;
    client.physics.ConnectWithTransport(params, [&](const std::vector<std::uint8_t> &packet) {
        ++sent;
        server.Receive(packet);
    });
    for (int i = 0; i < 11 * 60; ++i)
    {
        client.SetMove({1.0f, 0.0f, 0.0f});
        client.physics.Update(client.registry, Step);
    }
    Check(sent >= 19 && sent <= 21, "ConnectRequest is retried every 0.5 s (" + std::to_string(sent) + " sent in 10 s)");
    Check(client.physics.GetState() == NetPhysicsState::Error, "no answer within 10 s is an error");
    Check(client.Position().x > Spawn.x + 1.0f, "local physics keeps running while connecting and after an error");
}

// Over real UDP: a tiny Asio server accepts and answers each input with a snapshot.
void TestUdpTransport()
{
    asio::io_context io;
    asio::ip::udp::socket socket(io, asio::ip::udp::endpoint(asio::ip::make_address("127.0.0.1"), 0));
    socket.non_blocking(true);
    const std::uint16_t port = socket.local_endpoint().port();

    NetworkManager network;
    Client client;
    NetJoinParams params;
    params.Host = "127.0.0.1";
    params.Port = port;
    params.Session = SessionId;
    params.Player = LocalPlayerId;
    params.Token = Token;
    Check(client.physics.Connect(params, &network), "Connect over UDP starts");

    std::uint32_t tick = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < deadline && client.physics.GetStats().AckedInput < 10)
    {
        std::array<std::uint8_t, 1500> buffer{};
        asio::ip::udp::endpoint from;
        std::error_code ec;
        while (std::size_t size = socket.receive_from(asio::buffer(buffer), from, 0, ec))
        {
            if (ec) break;
            const auto header = Proto::DecodeHeader(buffer.data(), size);
            if (!header) continue;
            if (header->Type == Proto::PacketType::ConnectRequest)
            {
                socket.send_to(asio::buffer(Proto::EncodeConnectAccept(SessionId, {true, 60})), from, 0, ec);
            }
            else if (header->Type == Proto::PacketType::PlayerInput)
            {
                Proto::Snapshot snapshot;
                snapshot.ServerTick = ++tick;
                snapshot.Players.push_back({LocalPlayerId, Spawn.x, Spawn.y, Spawn.z, 0, 0, 0, 1, header->Sequence});
                socket.send_to(asio::buffer(Proto::EncodeSnapshot(SessionId, tick, snapshot)), from, 0, ec);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        network.Update();
        client.physics.Update(client.registry, Step);
    }
    Check(client.physics.GetState() == NetPhysicsState::Connected && client.physics.GetStats().AckedInput >= 10,
          "over UDP the client connects, sends inputs and reads acknowledging snapshots");
    client.physics.Disconnect();
}

void TestLua()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path();
    auto run = [](ScriptSystem &scripts, const std::string &code) {
        const bool ok = scripts.Execute(code, "test");
        if (!ok && !scripts.GetErrors().empty()) std::cout << "  lua error: " << scripts.GetErrors().back() << '\n';
        scripts.ClearErrors();
        return ok;
    };

    {
        entt::registry registry;
        PhysicsSystem local;
        local.Initialize(registry);
        ScriptSystem scripts;
        scripts.Initialize(registry, &local, root);
        Check(run(scripts, "assert(physics.is_networked() == false and physics.net_status() == 'offline')"),
              "lua: local scenes report not networked");
        Check(!run(scripts, "physics.connect{ port = 9000, session = 1, player = 1, token = 1 }"),
              "lua: physics.connect on a local scene raises an error");
        scripts.Shutdown();
    }

    Client client;
    ScriptSystem scripts;
    scripts.Initialize(client.registry, &client.physics, root);
    Check(run(scripts, "assert(physics.is_networked())"), "lua: networked scenes report it");
    Check(!run(scripts, "physics.connect{ port = 9000, session = 1001, player = 1, token = 9876543210123456 }"),
          "lua: physics.connect without an active NetworkManager raises an error");
    Check(!run(scripts, "physics.connect{ port = 9000, session = 1.5, player = 1, token = 1 }"),
          "lua: non-integer ids are rejected");

    NetworkManager network;
    NetworkManager::SetActive(&network);
    Check(run(scripts, "physics.connect{ host = '127.0.0.1', port = 9, session = 1001, player = 1, token = 9876543210123456 }\n"
                       "assert(physics.net_status() == 'connecting')"),
          "lua: physics.connect starts joining");
    Check(client.physics.GetJoinParams().Token == Token, "lua: 64-bit join tokens keep full precision");
    Check(run(scripts, "local s = physics.net_stats() assert(s.corrections == 0 and s.pending_inputs == 0)\n"
                       "assert(physics.remote_player(2) == nil)\n"
                       "physics.disconnect() assert(physics.net_status() == 'offline')"),
          "lua: net_stats, remote_player and disconnect");

    // Launch options pick the identity of each game instance (Engine --player 2).
    const char *argv[] = {"Engine", "--player", "2", "--token=1234567890987654", "--windowed", "--session", "1001"};
    CommandLine::Set(7, argv);
    Check(CommandLine::Get("player") == "2" && CommandLine::Get("token") == "1234567890987654" &&
              CommandLine::Get("windowed") == "" && CommandLine::Get("session") == "1001" && !CommandLine::Get("missing"),
          "command line: --name value, --name=value and bare flags");
    Check(run(scripts, "assert(app.arg('player') == '2' and app.arg('windowed') == '' and app.arg('missing') == nil)\n"
                       "assert(math.tointeger(tonumber(app.arg('token'))) == 1234567890987654)"),
          "lua: app.arg reads launch options with full 64-bit tokens");
    CommandLine::Clear();
    scripts.Shutdown();
    NetworkManager::SetActive(nullptr);
}

} // namespace

int main(int argc, char **argv)
{
    PhysicsCore::Initialize();
    const std::string which = argc > 1 ? argv[1] : "all";
    if (which == "protocol" || which == "all") TestProtocol();
    if (which == "prediction" || which == "all")
    {
        TestOfflineMatchesLocalPhysics();
        TestPrediction();
        TestReconciliation();
        TestPacketLoss();
        TestRejectAndTimeout();
    }
    if (which == "interpolation" || which == "all") TestRemoteInterpolation();
    if (which == "udp" || which == "all") TestUdpTransport();
    if (which == "lua" || which == "all") TestLua();
    PhysicsCore::Shutdown();
    std::cout << (failures == 0 ? "all networked physics tests passed" : "networked physics tests failed") << '\n';
    return failures == 0 ? 0 : 1;
}
