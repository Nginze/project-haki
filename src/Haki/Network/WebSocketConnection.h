#pragma once

#include "Haki/Network/IConnection.h"

#include <ixwebsocket/IXWebSocket.h>

#include <atomic>
#include <functional>
#include <mutex>

namespace Haki
{

// IXWebSocket runs its own thread; callbacks arrive there. Stop() in Disconnect/the destructor joins
// that thread, so no callback can outlive this object.
class WebSocketConnection : public IConnection
{
public:
    using PacketCallback = std::function<void(std::vector<uint8_t>)>;
    using StatusCallback = std::function<void(bool connected, const std::string &reason)>;

    WebSocketConnection(PacketCallback onMessage, StatusCallback onStatus = nullptr);
    ~WebSocketConnection() override;

    // host may be a full ws:// or wss:// URL (port ignored), or a host name (wss when port is 443).
    void Connect(const std::string &host, uint16_t port) override;
    void Send(const std::vector<uint8_t> &data) override;
    void Disconnect() override;
    bool IsConnected() const override;
    ConnectionStatus Status() const override;

private:
    void SetStatus(ConnectionState state, std::string reason = {});

    ix::WebSocket m_ws;
    PacketCallback m_onMessage;
    StatusCallback m_onStatus;
    std::atomic<bool> m_connected{false};
    mutable std::mutex m_statusMutex;
    ConnectionStatus m_status;
};

} // namespace Haki
