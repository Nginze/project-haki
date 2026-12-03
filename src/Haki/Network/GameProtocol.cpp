#include "Haki/Network/GameProtocol.h"

#include <cstring>
#include <utility>

namespace Haki::GameProtocol
{
namespace
{

class Writer
{
public:
    template <typename T> Writer &Put(T value)
    {
        // Little endian on the wire, independent of the host byte order.
        std::uint8_t bytes[sizeof(T)];
        std::memcpy(bytes, &value, sizeof(T));
        if constexpr (sizeof(T) > 1)
        {
            if (!IsLittleEndian())
            {
                for (std::size_t i = 0; i < sizeof(T) / 2; ++i) std::swap(bytes[i], bytes[sizeof(T) - 1 - i]);
            }
        }
        Data.insert(Data.end(), bytes, bytes + sizeof(T));
        return *this;
    }
    Writer &PutHeader(PacketType type, std::uint64_t sessionId, std::uint32_t sequence)
    {
        return Put(Magic).Put(static_cast<std::uint8_t>(type)).Put(sessionId).Put(sequence);
    }

    std::vector<std::uint8_t> Data;

private:
    static bool IsLittleEndian()
    {
        const std::uint16_t one = 1;
        std::uint8_t first = 0;
        std::memcpy(&first, &one, 1);
        return first == 1;
    }
};

class Reader
{
public:
    Reader(const std::uint8_t *data, std::size_t size) : data_(data), size_(size) {}

    template <typename T> bool Get(T &value)
    {
        if (!data_ || offset_ + sizeof(T) > size_)
        {
            return false;
        }
        std::uint8_t bytes[sizeof(T)];
        std::memcpy(bytes, data_ + offset_, sizeof(T));
        if constexpr (sizeof(T) > 1)
        {
            const std::uint16_t one = 1;
            std::uint8_t first = 0;
            std::memcpy(&first, &one, 1);
            if (first != 1)
            {
                for (std::size_t i = 0; i < sizeof(T) / 2; ++i) std::swap(bytes[i], bytes[sizeof(T) - 1 - i]);
            }
        }
        std::memcpy(&value, bytes, sizeof(T));
        offset_ += sizeof(T);
        return true;
    }

    bool GetHeader(Header &header)
    {
        std::uint8_t type = 0;
        if (!Get(header.Magic) || !Get(type) || !Get(header.SessionId) || !Get(header.Sequence))
        {
            return false;
        }
        header.Type = static_cast<PacketType>(type);
        return header.Magic == Magic;
    }

private:
    const std::uint8_t *data_;
    std::size_t size_;
    std::size_t offset_ = 0;
};

// Reads the header and checks the packet type; the reader is left at the payload.
bool ReadHeaderOfType(Reader &reader, PacketType type)
{
    Header header;
    return reader.GetHeader(header) && header.Type == type;
}

} // namespace

std::vector<std::uint8_t> EncodeConnectRequest(std::uint64_t sessionId, std::uint32_t sequence, std::uint32_t playerId,
                                               std::uint64_t joinToken)
{
    Writer writer;
    writer.PutHeader(PacketType::ConnectRequest, sessionId, sequence).Put(playerId).Put(joinToken);
    return std::move(writer.Data);
}

std::vector<std::uint8_t> EncodePlayerInput(std::uint64_t sessionId, std::uint32_t sequence, const PlayerInput &input)
{
    Writer writer;
    writer.PutHeader(PacketType::PlayerInput, sessionId, sequence)
        .Put(input.InputTick)
        .Put(input.Buttons)
        .Put(input.MoveX)
        .Put(input.MoveZ)
        .Put(input.Yaw);
    return std::move(writer.Data);
}

std::vector<std::uint8_t> EncodeHeartbeat(std::uint64_t sessionId, std::uint32_t sequence)
{
    Writer writer;
    writer.PutHeader(PacketType::Heartbeat, sessionId, sequence);
    return std::move(writer.Data);
}

std::vector<std::uint8_t> EncodeConnectAccept(std::uint64_t sessionId, const ConnectAccept &accept)
{
    Writer writer;
    writer.PutHeader(PacketType::ConnectAccept, sessionId, 1)
        .Put(static_cast<std::uint8_t>(accept.Accepted ? 1 : 0))
        .Put(accept.TickRate);
    return std::move(writer.Data);
}

std::vector<std::uint8_t> EncodeSnapshot(std::uint64_t sessionId, std::uint32_t sequence, const Snapshot &snapshot)
{
    Writer writer;
    writer.PutHeader(PacketType::WorldSnapshot, sessionId, sequence)
        .Put(snapshot.ServerTick)
        .Put(static_cast<std::uint8_t>(snapshot.Players.size()));
    for (const SnapshotPlayer &p : snapshot.Players)
    {
        writer.Put(p.PlayerId).Put(p.PosX).Put(p.PosY).Put(p.PosZ).Put(p.VelX).Put(p.VelZ).Put(p.Yaw).Put(p.Flags).Put(
            p.LastInputSeq);
    }
    return std::move(writer.Data);
}

std::optional<Header> DecodeHeader(const std::uint8_t *data, std::size_t size)
{
    Reader reader(data, size);
    Header header;
    if (!reader.GetHeader(header))
    {
        return std::nullopt;
    }
    return header;
}

std::optional<ConnectAccept> DecodeConnectAccept(const std::uint8_t *data, std::size_t size)
{
    Reader reader(data, size);
    std::uint8_t accepted = 0;
    ConnectAccept accept;
    if (!ReadHeaderOfType(reader, PacketType::ConnectAccept) || !reader.Get(accepted) || !reader.Get(accept.TickRate))
    {
        return std::nullopt;
    }
    accept.Accepted = accepted != 0;
    return accept;
}

std::optional<Snapshot> DecodeSnapshot(const std::uint8_t *data, std::size_t size)
{
    Reader reader(data, size);
    Snapshot snapshot;
    std::uint8_t count = 0;
    if (!ReadHeaderOfType(reader, PacketType::WorldSnapshot) || !reader.Get(snapshot.ServerTick) || !reader.Get(count))
    {
        return std::nullopt;
    }
    snapshot.Players.resize(count);
    for (SnapshotPlayer &p : snapshot.Players)
    {
        if (!reader.Get(p.PlayerId) || !reader.Get(p.PosX) || !reader.Get(p.PosY) || !reader.Get(p.PosZ) ||
            !reader.Get(p.VelX) || !reader.Get(p.VelZ) || !reader.Get(p.Yaw) || !reader.Get(p.Flags) ||
            !reader.Get(p.LastInputSeq))
        {
            return std::nullopt;
        }
    }
    return snapshot;
}

std::optional<ConnectRequest> DecodeConnectRequest(const std::uint8_t *data, std::size_t size)
{
    Reader reader(data, size);
    ConnectRequest request;
    if (!ReadHeaderOfType(reader, PacketType::ConnectRequest) || !reader.Get(request.PlayerId) ||
        !reader.Get(request.JoinToken))
    {
        return std::nullopt;
    }
    return request;
}

std::optional<PlayerInput> DecodePlayerInput(const std::uint8_t *data, std::size_t size)
{
    Reader reader(data, size);
    PlayerInput input;
    if (!ReadHeaderOfType(reader, PacketType::PlayerInput) || !reader.Get(input.InputTick) ||
        !reader.Get(input.Buttons) || !reader.Get(input.MoveX) || !reader.Get(input.MoveZ) || !reader.Get(input.Yaw))
    {
        return std::nullopt;
    }
    return input;
}

} // namespace Haki::GameProtocol
