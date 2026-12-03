#include "Haki/Systems/NetworkedPhysicsSystem.h"

#include "Haki/Logging/Logger.h"
#include "Haki/Network/NetworkManager.h"
#include "Haki/Scene/Components.h"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>

namespace Haki
{
namespace
{

namespace Proto = GameProtocol;

std::atomic<std::uint32_t> s_nextConnectionId{1};

glm::vec3 PositionOf(const Proto::SnapshotPlayer &p)
{
    return {p.PosX, p.PosY, p.PosZ};
}

const Proto::SnapshotPlayer *FindPlayer(const Proto::Snapshot &snapshot, std::uint32_t playerId)
{
    for (const Proto::SnapshotPlayer &p : snapshot.Players)
    {
        if (p.PlayerId == playerId)
        {
            return &p;
        }
    }
    return nullptr;
}

// Shortest-arc interpolation between two yaw angles (radians).
float LerpAngle(float from, float to, float t)
{
    float delta = std::fmod(to - from, glm::two_pi<float>());
    if (delta > glm::pi<float>()) delta -= glm::two_pi<float>();
    if (delta < -glm::pi<float>()) delta += glm::two_pi<float>();
    return from + delta * t;
}

// Same convention as the server and quat.look_rotation: yaw 0 faces -Z.
glm::quat FromYaw(float yaw)
{
    return glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
}

float YawOf(const glm::quat &rotation)
{
    const glm::vec3 forward = rotation * glm::vec3(0.0f, 0.0f, -1.0f);
    return std::atan2(-forward.x, -forward.z);
}

template <typename Component> void CopyIfPresent(entt::registry &registry, entt::entity from, entt::entity to)
{
    if (const auto *component = registry.try_get<Component>(from))
    {
        registry.emplace_or_replace<Component>(to, Component(*component));
    }
}

} // namespace

const char *ToString(NetPhysicsState state)
{
    switch (state)
    {
    case NetPhysicsState::Offline: return "offline";
    case NetPhysicsState::Connecting: return "connecting";
    case NetPhysicsState::Connected: return "connected";
    case NetPhysicsState::Error: return "error";
    }
    return "error";
}

NetworkedPhysicsSystem::NetworkedPhysicsSystem(NetworkedPhysicsSettings settings, PhysicsSettings physics)
    : PhysicsSystem(physics), netSettings_(settings)
{
}

NetworkedPhysicsSystem::~NetworkedPhysicsSystem()
{
    Shutdown();
}

void NetworkedPhysicsSystem::Shutdown()
{
    Disconnect();
    PhysicsSystem::Shutdown();
}

bool NetworkedPhysicsSystem::Connect(const NetJoinParams &params, NetworkManager *network)
{
    Disconnect();
    network_ = network ? network : NetworkManager::Active();
    if (!network_)
    {
        SetState(NetPhysicsState::Error, "networking is not available (no active NetworkManager)");
        return false;
    }

    connectionName_ = "physics:net:" + std::to_string(s_nextConnectionId++);
    inbox_ = std::make_shared<Inbox>();
    // Runs on the main thread inside NetworkManager::Update. The inbox outlives this system if needed.
    network_->Connect(connectionName_, Protocol::UDP, params.Host, params.Port,
                      [inbox = inbox_](const std::vector<std::uint8_t> &data) {
                          if (inbox->Packets.size() < 1024) inbox->Packets.push_back(data);
                      });
    BeginJoin(params);
    Logger::Info() << "Networked physics: joining session " << params.Session << " as player " << params.Player
                   << " at " << params.Host << ":" << params.Port;
    return true;
}

bool NetworkedPhysicsSystem::ConnectWithTransport(const NetJoinParams &params, PacketSender send)
{
    Disconnect();
    if (!send)
    {
        SetState(NetPhysicsState::Error, "no transport");
        return false;
    }
    sender_ = std::move(send);
    inbox_ = std::make_shared<Inbox>();
    BeginJoin(params);
    return true;
}

void NetworkedPhysicsSystem::ReceivePacket(std::vector<std::uint8_t> packet)
{
    if (inbox_ && inbox_->Packets.size() < 1024)
    {
        inbox_->Packets.push_back(std::move(packet));
    }
}

void NetworkedPhysicsSystem::BeginJoin(const NetJoinParams &params)
{
    join_ = params;
    connectRetry_ = 0.0f;
    connectElapsed_ = 0.0f;
    SetState(NetPhysicsState::Connecting);
}

void NetworkedPhysicsSystem::Disconnect()
{
    if (network_ && !connectionName_.empty())
    {
        network_->Disconnect(connectionName_);
    }
    network_ = nullptr;
    sender_ = nullptr;
    connectionName_.clear();
    inbox_.reset();
    DestroyAllProxies();
    pending_.clear();
    snapshots_.clear();
    inputSeq_ = 0;
    localTick_ = 0;
    lastReconciledTick_ = 0;
    reconciledAny_ = false;
    renderTickValid_ = false;
    stats_ = {};
    if (state_ != NetPhysicsState::Offline)
    {
        SetState(NetPhysicsState::Offline);
    }
}

void NetworkedPhysicsSystem::SetState(NetPhysicsState state, std::string reason)
{
    if (state == state_ && reason == stateReason_)
    {
        return;
    }
    state_ = state;
    stateReason_ = std::move(reason);
    if (state == NetPhysicsState::Error)
    {
        Logger::Warning() << "Networked physics: " << stateReason_;
    }
    else if (state == NetPhysicsState::Connected)
    {
        Logger::Info() << "Networked physics: connected (server tick rate " << tickRate_ << " Hz)";
    }
}

void NetworkedPhysicsSystem::Send(const std::vector<std::uint8_t> &packet)
{
    if (sender_)
    {
        sender_(packet);
    }
    else if (network_ && !connectionName_.empty())
    {
        network_->Send(connectionName_, packet);
    }
}

entt::entity NetworkedPhysicsSystem::FindProxy(std::uint32_t playerId) const
{
    const auto found = proxies_.find(playerId);
    return found == proxies_.end() ? entt::null : found->second.Root;
}

entt::entity NetworkedPhysicsSystem::FindLocalPlayer(entt::registry &registry) const
{
    auto view = registry.view<TransformComponent, CharacterControllerComponent, PlayerInputComponent>(
        entt::exclude<NetworkProxyComponent>);
    for (const entt::entity entity : view)
    {
        return entity;
    }
    return entt::null;
}

void NetworkedPhysicsSystem::DrainInbox()
{
    if (!inbox_)
    {
        return;
    }
    std::deque<std::vector<std::uint8_t>> packets;
    packets.swap(inbox_->Packets);
    for (const std::vector<std::uint8_t> &packet : packets)
    {
        const auto header = Proto::DecodeHeader(packet.data(), packet.size());
        if (!header || header->SessionId != join_.Session)
        {
            continue;
        }
        if (header->Type == Proto::PacketType::ConnectAccept)
        {
            const auto accept = Proto::DecodeConnectAccept(packet.data(), packet.size());
            if (!accept || state_ != NetPhysicsState::Connecting)
            {
                continue;
            }
            if (!accept->Accepted)
            {
                SetState(NetPhysicsState::Error, "the server rejected the connection");
                continue;
            }
            tickRate_ = accept->TickRate > 0 ? accept->TickRate : 60;
            SetState(NetPhysicsState::Connected);
        }
        else if (header->Type == Proto::PacketType::WorldSnapshot && state_ == NetPhysicsState::Connected)
        {
            auto snapshot = Proto::DecodeSnapshot(packet.data(), packet.size());
            if (!snapshot)
            {
                continue;
            }
            // Keep the buffer sorted by tick; drop duplicates and anything older than the whole buffer.
            const auto at = std::lower_bound(snapshots_.begin(), snapshots_.end(), snapshot->ServerTick,
                                             [](const Proto::Snapshot &s, std::uint32_t tick) { return s.ServerTick < tick; });
            if (at != snapshots_.end() && at->ServerTick == snapshot->ServerTick)
            {
                continue;
            }
            if (at == snapshots_.begin() && snapshots_.size() >= netSettings_.MaxBufferedSnapshots)
            {
                continue;
            }
            snapshots_.insert(at, std::move(*snapshot));
            while (snapshots_.size() > netSettings_.MaxBufferedSnapshots)
            {
                snapshots_.pop_front();
            }
        }
    }
}

void NetworkedPhysicsSystem::Update(entt::registry &registry, float deltaTime)
{
    const bool ticking = deltaTime > 0.0f && std::isfinite(deltaTime);
    if (!IsInitialized() || !ticking || state_ == NetPhysicsState::Offline || state_ == NetPhysicsState::Error)
    {
        PhysicsSystem::Update(registry, deltaTime);
        return;
    }

    DrainInbox();
    if (network_ && network_->Status(connectionName_).State == ConnectionState::Error)
    {
        SetState(NetPhysicsState::Error, "connection failed: " + network_->Status(connectionName_).Reason);
    }

    if (state_ == NetPhysicsState::Connecting)
    {
        connectElapsed_ += deltaTime;
        connectRetry_ -= deltaTime;
        if (connectElapsed_ > netSettings_.ConnectTimeoutSeconds)
        {
            SetState(NetPhysicsState::Error, "no answer from the server (wrong session, player or join token?)");
        }
        else if (connectRetry_ <= 0.0f)
        {
            Send(Proto::EncodeConnectRequest(join_.Session, 0, join_.Player, join_.Token));
            connectRetry_ = netSettings_.ConnectRetrySeconds;
        }
    }
    if (state_ != NetPhysicsState::Connected)
    {
        PhysicsSystem::Update(registry, deltaTime);
        return;
    }

    ++localTick_;
    const entt::entity local = FindLocalPlayer(registry);
    if (local != entt::null)
    {
        Reconcile(registry, local, deltaTime);
        SampleAndSendInput(registry, local);
    }
    else
    {
        // Nothing to send inputs for: keep the server from timing us out.
        heartbeat_ -= deltaTime;
        if (heartbeat_ <= 0.0f)
        {
            Send(Proto::EncodeHeartbeat(join_.Session, 0));
            heartbeat_ = 1.0f;
        }
    }

    PhysicsSystem::Update(registry, deltaTime);

    if (local != entt::null && !pending_.empty())
    {
        pending_.back().Position = registry.get<TransformComponent>(local).Translation;
        pending_.back().Velocity = registry.get<CharacterControllerComponent>(local).Velocity;
    }
    UpdateRemotePlayers(registry, deltaTime);

    stats_.PendingInputs = pending_.size();
    stats_.Snapshots = snapshots_.size();
    stats_.RemotePlayers = proxies_.size();
    stats_.LastInput = inputSeq_;
}

void NetworkedPhysicsSystem::Reconcile(entt::registry &registry, entt::entity local, float deltaTime)
{
    if (snapshots_.empty())
    {
        return;
    }
    const Proto::Snapshot &newest = snapshots_.back();
    stats_.ServerTick = newest.ServerTick;
    if (reconciledAny_ && newest.ServerTick <= lastReconciledTick_)
    {
        return;
    }
    const Proto::SnapshotPlayer *me = FindPlayer(newest, join_.Player);
    if (!me)
    {
        return; // not spawned on the server yet
    }
    reconciledAny_ = true;
    lastReconciledTick_ = newest.ServerTick;

    const std::uint32_t acked = me->LastInputSeq;
    stats_.AckedInput = acked;
    const glm::vec3 serverPosition = PositionOf(*me);
    auto &transform = registry.get<TransformComponent>(local);
    auto &controller = registry.get<CharacterControllerComponent>(local);

    // The prediction stored for the acknowledged input. Missing when the server has not applied any input
    // yet (spawn), or applied the same input again because ours arrived late: both need a snap.
    const auto record = std::find_if(pending_.begin(), pending_.end(),
                                     [acked](const InputRecord &r) { return r.Seq == acked; });
    const bool havePrediction = record != pending_.end();
    const bool mismatch = !havePrediction || glm::distance(record->Position, serverPosition) > netSettings_.ReconcileEpsilon;
    // Snapshots carry no vertical velocity: keep the predicted one, or rest on the ground.
    float verticalVelocity = havePrediction ? record->Velocity.y : controller.Velocity.y;

    // Inputs the server has applied are done with (this invalidates `record`).
    pending_.erase(pending_.begin(), std::find_if(pending_.begin(), pending_.end(),
                                                  [acked](const InputRecord &r) { return r.Seq > acked; }));
    if (!mismatch)
    {
        return;
    }

    if (!havePrediction && (me->Flags & Proto::SnapshotFlagGrounded) != 0)
    {
        verticalVelocity = std::min(verticalVelocity, 0.0f);
    }

    const glm::vec3 before = transform.Translation;
    SetCharacterState(registry, local, serverPosition, glm::vec3(me->VelX, verticalVelocity, me->VelZ));
    for (InputRecord &input : pending_)
    {
        StepCharacter(registry, local, input.Desired, deltaTime);
        input.Position = transform.Translation;
        input.Velocity = controller.Velocity;
    }

    const float moved = glm::distance(before, transform.Translation);
    if (moved > netSettings_.ReconcileEpsilon)
    {
        ++stats_.Corrections;
        stats_.LastCorrection = moved;
        Logger::Debug() << "Networked physics: corrected local player by " << moved << " m at server tick "
                        << newest.ServerTick << " (ack " << acked << ", replayed " << pending_.size() << ")";
    }
}

void NetworkedPhysicsSystem::SampleAndSendInput(entt::registry &registry, entt::entity local)
{
    auto &controller = registry.get<CharacterControllerComponent>(local);
    const auto &input = registry.get<PlayerInputComponent>(local);
    const float speed = input.MoveSpeed > 0.0f && std::isfinite(input.MoveSpeed) ? input.MoveSpeed : 5.0f;

    // The server receives a direction (length <= 1) and multiplies it by its move speed (the same
    // playerInput.moveSpeed from the scene JSON). Predict with exactly that float32 result.
    float moveX = controller.DesiredVelocity.x / speed;
    float moveZ = controller.DesiredVelocity.z / speed;
    if (!std::isfinite(moveX) || !std::isfinite(moveZ))
    {
        moveX = moveZ = 0.0f;
    }
    const float length = std::sqrt(moveX * moveX + moveZ * moveZ);
    if (length > 1.0f)
    {
        moveX /= length;
        moveZ /= length;
    }
    controller.DesiredVelocity = glm::vec3(moveX * speed, 0.0f, moveZ * speed);

    Proto::PlayerInput packet;
    packet.InputTick = localTick_;
    packet.MoveX = moveX;
    packet.MoveZ = moveZ;
    packet.Yaw = YawOf(registry.get<TransformComponent>(local).Rotation);
    Send(Proto::EncodePlayerInput(join_.Session, ++inputSeq_, packet));

    pending_.push_back({inputSeq_, controller.DesiredVelocity, {}, {}});
    while (pending_.size() > netSettings_.MaxBufferedInputs)
    {
        pending_.pop_front();
    }
}

void NetworkedPhysicsSystem::UpdateRemotePlayers(entt::registry &registry, float deltaTime)
{
    if (snapshots_.empty())
    {
        return;
    }

    // The render clock advances in server ticks and is nudged toward (newest - delay), so jitter in
    // arrival times doesn't show; it jumps when it falls far behind or ahead.
    const double target = static_cast<double>(snapshots_.back().ServerTick) - netSettings_.InterpolationDelayTicks;
    if (!renderTickValid_ || std::abs(renderTick_ - target) > 30.0)
    {
        renderTick_ = target;
        renderTickValid_ = true;
    }
    else
    {
        renderTick_ += deltaTime * static_cast<double>(tickRate_);
        renderTick_ += (target - renderTick_) * 0.1;
    }
    renderTick_ = std::min(renderTick_, static_cast<double>(snapshots_.back().ServerTick) + netSettings_.MaxExtrapolationTicks);
    stats_.RenderTick = renderTick_;

    // Every remote player in the newest snapshot is alive; others age out.
    for (auto &[playerId, proxy] : proxies_)
    {
        if (auto *tag = registry.try_get<NetworkProxyComponent>(proxy.Root))
        {
            tag->SecondsSinceSeen += deltaTime;
        }
    }
    for (const Proto::SnapshotPlayer &p : snapshots_.back().Players)
    {
        if (p.PlayerId == join_.Player)
        {
            continue;
        }
        entt::entity root = FindProxy(p.PlayerId);
        if (root == entt::null || !registry.valid(root))
        {
            root = SpawnProxy(registry, p.PlayerId);
        }
        registry.get<NetworkProxyComponent>(root).SecondsSinceSeen = 0.0f;
    }
    for (auto it = proxies_.begin(); it != proxies_.end();)
    {
        const auto *tag = registry.valid(it->second.Root) ? registry.try_get<NetworkProxyComponent>(it->second.Root) : nullptr;
        if (!tag || tag->SecondsSinceSeen > netSettings_.ProxyTimeoutSeconds)
        {
            DestroyProxy(registry, it->second);
            it = proxies_.erase(it);
        }
        else
        {
            ++it;
        }
    }

    for (auto &[playerId, proxy] : proxies_)
    {
        // The samples just before and just after the render tick.
        const Proto::SnapshotPlayer *from = nullptr;
        const Proto::SnapshotPlayer *to = nullptr;
        std::uint32_t fromTick = 0, toTick = 0;
        for (const Proto::Snapshot &snapshot : snapshots_)
        {
            const Proto::SnapshotPlayer *sample = FindPlayer(snapshot, playerId);
            if (!sample) continue;
            if (static_cast<double>(snapshot.ServerTick) <= renderTick_)
            {
                from = sample;
                fromTick = snapshot.ServerTick;
            }
            else
            {
                to = sample;
                toTick = snapshot.ServerTick;
                break;
            }
        }
        if (!from && !to)
        {
            continue;
        }

        glm::vec3 position, velocity;
        float yaw;
        std::uint8_t flags;
        if (from && to)
        {
            const float t = static_cast<float>((renderTick_ - fromTick) / static_cast<double>(toTick - fromTick));
            position = glm::mix(PositionOf(*from), PositionOf(*to), t);
            velocity = glm::mix(glm::vec3(from->VelX, 0.0f, from->VelZ), glm::vec3(to->VelX, 0.0f, to->VelZ), t);
            yaw = LerpAngle(from->Yaw, to->Yaw, t);
            flags = t < 0.5f ? from->Flags : to->Flags;
        }
        else if (from)
        {
            // Ran out of snapshots: keep moving with the last velocity for a little while.
            const double ahead = std::min(renderTick_ - fromTick, static_cast<double>(netSettings_.MaxExtrapolationTicks));
            velocity = glm::vec3(from->VelX, 0.0f, from->VelZ);
            position = PositionOf(*from) + velocity * static_cast<float>(ahead / tickRate_);
            yaw = from->Yaw;
            flags = from->Flags;
        }
        else
        {
            position = PositionOf(*to);
            velocity = glm::vec3(to->VelX, 0.0f, to->VelZ);
            yaw = to->Yaw;
            flags = to->Flags;
        }

        auto &transform = registry.get<TransformComponent>(proxy.Root);
        transform.Translation = position;
        transform.Rotation = FromYaw(yaw);
        auto &controller = registry.get<CharacterControllerComponent>(proxy.Root);
        controller.Velocity = velocity; // drives the locomotion blend of the copied visual
        controller.Grounded = (flags & Proto::SnapshotFlagGrounded) != 0;
    }
}

entt::entity NetworkedPhysicsSystem::SpawnProxy(entt::registry &registry, std::uint32_t playerId)
{
    Proxy proxy;
    proxy.Root = registry.create();
    const std::string rootId = "net-proxy-" + std::to_string(playerId);
    registry.emplace<EntityIdComponent>(proxy.Root, rootId);
    registry.emplace<NameComponent>(proxy.Root, "Remote " + std::to_string(playerId));
    registry.emplace<NetworkProxyComponent>(proxy.Root, playerId, 0.0f);

    // Look like the local player: same transform scale, controller shape and visual children.
    const entt::entity local = FindLocalPlayer(registry);
    TransformComponent transform;
    CharacterControllerComponent controller;
    if (local != entt::null)
    {
        transform.Scale = registry.get<TransformComponent>(local).Scale;
        controller = registry.get<CharacterControllerComponent>(local);
    }
    controller.DesiredVelocity = controller.Velocity = glm::vec3(0.0f);
    controller.Grounded = false;
    controller.InnerBodyId = InvalidPhysicsBodyId;
    registry.emplace<TransformComponent>(proxy.Root, transform);
    registry.emplace<CharacterControllerComponent>(proxy.Root, controller);

    const auto *localId = local != entt::null ? registry.try_get<EntityIdComponent>(local) : nullptr;
    if (localId)
    {
        // Breadth-first copy of the local player's attached visuals, remapping parent IDs.
        std::vector<std::pair<std::string, std::string>> parents{{localId->Id, rootId}};
        int copied = 0;
        for (std::size_t next = 0; next < parents.size(); ++next)
        {
            const auto [sourceParent, proxyParent] = parents[next];
            std::vector<entt::entity> sources;
            for (const entt::entity entity : registry.view<ParentTransformComponent, EntityIdComponent>())
            {
                if (registry.get<ParentTransformComponent>(entity).ParentId == sourceParent &&
                    !registry.all_of<NetworkProxyComponent>(entity))
                {
                    sources.push_back(entity);
                }
            }
            for (const entt::entity source : sources)
            {
                const entt::entity child = registry.create();
                const std::string childId = rootId + "-" + std::to_string(++copied);
                registry.emplace<EntityIdComponent>(child, childId);
                CopyIfPresent<NameComponent>(registry, source, child);
                CopyIfPresent<TransformComponent>(registry, source, child);
                CopyIfPresent<ParentTransformComponent>(registry, source, child);
                CopyIfPresent<MeshRendererComponent>(registry, source, child);
                CopyIfPresent<SkinnedMeshRendererComponent>(registry, source, child);
                CopyIfPresent<AnimatorComponent>(registry, source, child);
                CopyIfPresent<LocomotionAnimationComponent>(registry, source, child);
                registry.get<ParentTransformComponent>(child).ParentId = proxyParent;
                if (auto *name = registry.try_get<NameComponent>(child))
                {
                    name->Name += " (remote " + std::to_string(playerId) + ")";
                }
                proxy.Children.push_back(child);
                parents.emplace_back(registry.get<EntityIdComponent>(source).Id, childId);
            }
        }
    }

    Logger::Info() << "Networked physics: remote player " << playerId << " joined";
    proxies_[playerId] = proxy;
    return proxy.Root;
}

void NetworkedPhysicsSystem::DestroyProxy(entt::registry &registry, Proxy &proxy)
{
    for (const entt::entity child : proxy.Children)
    {
        if (registry.valid(child)) registry.destroy(child);
    }
    if (registry.valid(proxy.Root)) registry.destroy(proxy.Root);
    proxy = {};
}

void NetworkedPhysicsSystem::DestroyAllProxies()
{
    entt::registry *registry = GetRegistry();
    if (registry)
    {
        for (auto &[playerId, proxy] : proxies_)
        {
            DestroyProxy(*registry, proxy);
        }
    }
    proxies_.clear();
}

} // namespace Haki
