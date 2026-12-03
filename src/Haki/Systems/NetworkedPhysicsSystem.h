#pragma once

#include "Haki/Network/GameProtocol.h"
#include "Haki/Systems/PhysicsSystem.h"

#include <glm/vec3.hpp>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Haki
{

class NetworkManager;

struct NetworkedPhysicsSettings
{
    float ReconcileEpsilon = 0.05f;     // metres: a larger prediction error snaps to the server and replays
    int InterpolationDelayTicks = 6;    // remote players are shown this many server ticks in the past
    int MaxExtrapolationTicks = 6;      // when snapshots run dry, remote players keep moving this long, then hold
    std::size_t MaxBufferedInputs = 128;
    std::size_t MaxBufferedSnapshots = 64;
    float ConnectRetrySeconds = 0.5f;   // ConnectRequest is resent at this interval until accepted
    float ConnectTimeoutSeconds = 10.0f;
    float ProxyTimeoutSeconds = 2.0f;   // a remote player missing from snapshots this long is removed
};

struct NetJoinParams
{
    std::string Host = "127.0.0.1";
    std::uint16_t Port = 9000;
    std::uint64_t Session = 0;
    std::uint32_t Player = 0;
    std::uint64_t Token = 0;
};

enum class NetPhysicsState : std::uint8_t
{
    Offline,    // not connected: plain local physics
    Connecting, // ConnectRequest sent, waiting for ConnectAccept (still simulating locally)
    Connected,  // predicting the local player, interpolating remote players
    Error       // see GetStateReason(); local physics keeps running
};

const char *ToString(NetPhysicsState state);

struct NetPhysicsStats
{
    std::uint32_t ServerTick = 0;     // newest snapshot received
    std::uint32_t AckedInput = 0;     // newest input the server has applied
    std::uint32_t LastInput = 0;      // newest input sent
    std::size_t PendingInputs = 0;    // sent, not yet acknowledged (replayed on a correction)
    std::uint32_t Corrections = 0;    // reconciliation snaps so far
    float LastCorrection = 0.0f;      // metres the local player moved on the latest snap
    std::size_t Snapshots = 0;        // buffered for interpolation
    std::size_t RemotePlayers = 0;
    double RenderTick = 0.0;          // server tick remote players are currently shown at
};

// Server-authoritative physics for online play. Same interface as PhysicsSystem plus a connection.
//  - Offline it is exactly a PhysicsSystem.
//  - Connected, the local player (the entity with PlayerInputComponent + CharacterControllerComponent) is
//    predicted: each tick its CharacterController.DesiredVelocity is quantized to what the server will
//    compute, sent as an input and simulated immediately. Inputs are buffered with the predicted state.
//  - Every new snapshot acknowledges an input. If the server's state for it differs from the prediction
//    by more than ReconcileEpsilon, the character snaps to the server state and the newer inputs are
//    replayed (character sweeps only; the rest of the world is not re-stepped).
//  - Remote players get proxy entities (a copy of the local player's visuals, NetworkProxyComponent, no
//    physics character) placed by interpolating buffered snapshots InterpolationDelayTicks in the past.
// Messages arrive through NetworkManager::Update, which must run on this thread before Update.
class NetworkedPhysicsSystem final : public PhysicsSystem
{
public:
    explicit NetworkedPhysicsSystem(NetworkedPhysicsSettings settings = {}, PhysicsSettings physics = {});
    ~NetworkedPhysicsSystem() override;

    void Shutdown() override;
    void Update(entt::registry &registry, float deltaTime) override;

    // Starts joining a server session. Uses NetworkManager::Active() when network is null. The manager
    // must outlive the connection (Disconnect or Shutdown). Returns false when there is no manager.
    bool Connect(const NetJoinParams &params, NetworkManager *network = nullptr);
    // Joins over a custom transport instead of UDP (tests with simulated latency, relays, replays):
    // outgoing packets go to send, incoming packets are handed to ReceivePacket.
    using PacketSender = std::function<void(const std::vector<std::uint8_t> &packet)>;
    bool ConnectWithTransport(const NetJoinParams &params, PacketSender send);
    // Queues an incoming server packet; it is processed on the next Update.
    void ReceivePacket(std::vector<std::uint8_t> packet);
    // Leaves the session, removes remote proxies and returns to local physics.
    void Disconnect();

    NetPhysicsState GetState() const { return state_; }
    const std::string &GetStateReason() const { return stateReason_; }
    const NetPhysicsStats &GetStats() const { return stats_; }
    const NetworkedPhysicsSettings &GetNetworkSettings() const { return netSettings_; }
    const NetJoinParams &GetJoinParams() const { return join_; }
    // The proxy entity of a remote player, or entt::null.
    entt::entity FindProxy(std::uint32_t playerId) const;

private:
    struct InputRecord
    {
        std::uint32_t Seq = 0;
        glm::vec3 Desired{0.0f};  // quantized exactly as the server computes it
        glm::vec3 Position{0.0f}; // predicted state after applying this input
        glm::vec3 Velocity{0.0f};
    };
    struct Proxy
    {
        entt::entity Root = entt::null;
        std::vector<entt::entity> Children;
    };
    struct Inbox
    {
        std::deque<std::vector<std::uint8_t>> Packets;
    };

    void DrainInbox();
    void SetState(NetPhysicsState state, std::string reason = {});
    entt::entity FindLocalPlayer(entt::registry &registry) const;
    void Reconcile(entt::registry &registry, entt::entity local, float deltaTime);
    void SampleAndSendInput(entt::registry &registry, entt::entity local);
    void UpdateRemotePlayers(entt::registry &registry, float deltaTime);
    entt::entity SpawnProxy(entt::registry &registry, std::uint32_t playerId);
    void DestroyProxy(entt::registry &registry, Proxy &proxy);
    void DestroyAllProxies();
    void Send(const std::vector<std::uint8_t> &packet);
    void BeginJoin(const NetJoinParams &params);

    NetworkedPhysicsSettings netSettings_;
    NetJoinParams join_;
    NetworkManager *network_ = nullptr;
    std::string connectionName_;
    std::shared_ptr<Inbox> inbox_;
    PacketSender sender_;

    NetPhysicsState state_ = NetPhysicsState::Offline;
    std::string stateReason_;
    float connectRetry_ = 0.0f;
    float connectElapsed_ = 0.0f;
    float heartbeat_ = 0.0f;
    int tickRate_ = 60;

    std::uint32_t inputSeq_ = 0;
    std::uint32_t localTick_ = 0;
    std::deque<InputRecord> pending_;
    std::uint32_t lastReconciledTick_ = 0;
    bool reconciledAny_ = false;

    std::deque<GameProtocol::Snapshot> snapshots_; // sorted by ServerTick
    double renderTick_ = 0.0;
    bool renderTickValid_ = false;
    std::unordered_map<std::uint32_t, Proxy> proxies_;

    NetPhysicsStats stats_;
};

} // namespace Haki
