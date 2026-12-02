#pragma once

#include "Haki/Network/IConnection.h"

#include <asio.hpp>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

namespace Haki
{

// A UDP "connection" to one remote endpoint. All socket work runs on the connection's strand, and
// every handler holds a shared_ptr to the connection, so Disconnect/destruction never races a handler.
class UdpConnection : public IConnection, public std::enable_shared_from_this<UdpConnection>
{
public:
    using PacketCallback = std::function<void(std::vector<uint8_t>)>;

    UdpConnection(asio::io_context &ioContext, PacketCallback onMessage);
    ~UdpConnection() override;

    // Resolves the host on the calling thread (instant for IP literals), then starts receiving.
    void Connect(const std::string &host, uint16_t port) override;
    void Send(const std::vector<uint8_t> &data) override;
    void Disconnect() override;
    bool IsConnected() const override;
    ConnectionStatus Status() const override;

private:
    void StartReceive();
    void SetStatus(ConnectionState state, std::string reason = {});

    asio::io_context &m_ioContext;
    asio::strand<asio::io_context::executor_type> m_strand;
    asio::ip::udp::socket m_socket;
    asio::ip::udp::endpoint m_remoteEndpoint;
    asio::ip::udp::endpoint m_senderEndpoint;
    std::array<uint8_t, 4096> m_recvBuffer{};

    PacketCallback m_onMessage;
    std::atomic<bool> m_connected{false};
    mutable std::mutex m_statusMutex;
    ConnectionStatus m_status;
};

} // namespace Haki
