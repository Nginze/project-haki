#pragma once

// The game server's UDP protocol (server/packet.go). Every packet starts with a 17-byte header;
// all fields are little endian with no padding. Keep in sync with the Go server.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Haki::GameProtocol
{

constexpr std::uint32_t Magic = 0x47414D45; // "GAME"
constexpr std::size_t HeaderSize = 17;
constexpr std::size_t SnapshotPlayerSize = 33;

enum class PacketType : std::uint8_t
{
    ConnectRequest = 1, // client -> server: playerId u32, joinToken u64
    ConnectAccept = 2,  // server -> client: accepted u8, tickRate u8
    PlayerInput = 3,    // client -> server: inputTick u32, buttons u16, moveX f32, moveZ f32, yaw f32
    WorldSnapshot = 4,  // server -> client: serverTick u32, count u8, then count * SnapshotPlayer
    Heartbeat = 5
};

// PlayerInput buttons.
constexpr std::uint16_t ButtonJump = 1u << 0;
constexpr std::uint16_t ButtonWalk = 1u << 1;

// SnapshotPlayer flags.
constexpr std::uint8_t SnapshotFlagGrounded = 1u << 0;
constexpr std::uint8_t SnapshotFlagInGrass = 1u << 1;

struct Header
{
    std::uint32_t Magic = GameProtocol::Magic;
    PacketType Type = PacketType::Heartbeat;
    std::uint64_t SessionId = 0;
    std::uint32_t Sequence = 0;
};

struct PlayerInput
{
    std::uint32_t InputTick = 0;
    std::uint16_t Buttons = 0;
    float MoveX = 0.0f; // world-space direction; the server clamps its length to 1 and scales by its move speed
    float MoveZ = 0.0f;
    float Yaw = 0.0f;
};

struct ConnectAccept
{
    bool Accepted = false;
    std::uint8_t TickRate = 0;
};

struct SnapshotPlayer
{
    std::uint32_t PlayerId = 0;
    float PosX = 0.0f, PosY = 0.0f, PosZ = 0.0f; // feet
    float VelX = 0.0f, VelZ = 0.0f;              // achieved horizontal velocity
    float Yaw = 0.0f;                            // radians about +Y; 0 faces -Z
    std::uint8_t Flags = 0;
    std::uint32_t LastInputSeq = 0; // the input applied on ServerTick: this state is the result of it
};

struct Snapshot
{
    std::uint32_t ServerTick = 0;
    std::vector<SnapshotPlayer> Players;
};

std::vector<std::uint8_t> EncodeConnectRequest(std::uint64_t sessionId, std::uint32_t sequence, std::uint32_t playerId,
                                               std::uint64_t joinToken);
std::vector<std::uint8_t> EncodePlayerInput(std::uint64_t sessionId, std::uint32_t sequence, const PlayerInput &input);
std::vector<std::uint8_t> EncodeHeartbeat(std::uint64_t sessionId, std::uint32_t sequence);
// Server-side encoders, used by tests that stand in for the Go server.
std::vector<std::uint8_t> EncodeConnectAccept(std::uint64_t sessionId, const ConnectAccept &accept);
std::vector<std::uint8_t> EncodeSnapshot(std::uint64_t sessionId, std::uint32_t sequence, const Snapshot &snapshot);

// Nothing when the buffer is too short or the magic is wrong.
std::optional<Header> DecodeHeader(const std::uint8_t *data, std::size_t size);
std::optional<ConnectAccept> DecodeConnectAccept(const std::uint8_t *data, std::size_t size);
std::optional<Snapshot> DecodeSnapshot(const std::uint8_t *data, std::size_t size);
// Client -> server decoders, used by tests.
struct ConnectRequest
{
    std::uint32_t PlayerId = 0;
    std::uint64_t JoinToken = 0;
};
std::optional<ConnectRequest> DecodeConnectRequest(const std::uint8_t *data, std::size_t size);
std::optional<PlayerInput> DecodePlayerInput(const std::uint8_t *data, std::size_t size);

} // namespace Haki::GameProtocol
