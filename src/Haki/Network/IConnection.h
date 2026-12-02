#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Haki
{

enum class Protocol
{
    WebSocket,
    UDP
};

enum class ConnectionState
{
    Connecting,
    Open,
    Closed,
    Error
};

struct ConnectionStatus
{
    ConnectionState State = ConnectionState::Closed;
    std::string Reason; // why it closed or failed; empty otherwise
};

const char *ToString(ConnectionState state);

// Connections are owned through std::shared_ptr: their I/O handlers keep them alive until they finish.
class IConnection
{
public:
    virtual ~IConnection() = default;

    virtual void Connect(const std::string &host, uint16_t port) = 0;
    virtual void Send(const std::vector<uint8_t> &data) = 0;
    virtual void Disconnect() = 0;
    virtual bool IsConnected() const = 0;
    virtual ConnectionStatus Status() const = 0;
};

} // namespace Haki
