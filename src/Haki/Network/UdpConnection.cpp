#include "Haki/Network/UdpConnection.h"

#include "Haki/Logging/Logger.h"

namespace Haki
{

UdpConnection::UdpConnection(asio::io_context &ioContext, PacketCallback onMessage)
    : m_ioContext(ioContext), m_strand(asio::make_strand(ioContext)), m_socket(m_strand),
      m_onMessage(std::move(onMessage))
{
}

UdpConnection::~UdpConnection()
{
    // Handlers hold a shared_ptr to this object, so none can be pending here.
    m_connected = false;
    std::error_code ec;
    m_socket.close(ec);
}

void UdpConnection::Connect(const std::string &host, uint16_t port)
{
    SetStatus(ConnectionState::Connecting);
    try
    {
        asio::ip::udp::resolver resolver(m_ioContext);
        const auto endpoints = resolver.resolve(asio::ip::udp::v4(), host, std::to_string(port));
        m_remoteEndpoint = *endpoints.begin();
    }
    catch (const std::exception &e)
    {
        Logger::Error() << "[UDP] could not resolve " << host << ":" << port << ": " << e.what();
        SetStatus(ConnectionState::Error, e.what());
        return;
    }

    asio::post(m_strand, [self = shared_from_this()] {
        std::error_code ec;
        self->m_socket.open(asio::ip::udp::v4(), ec);
        if (ec)
        {
            Logger::Error() << "[UDP] could not open socket: " << ec.message();
            self->SetStatus(ConnectionState::Error, ec.message());
            return;
        }
        self->m_connected = true;
        self->SetStatus(ConnectionState::Open);
        self->StartReceive();
    });
}

void UdpConnection::Send(const std::vector<uint8_t> &data)
{
    // Keep the payload alive until async_send_to completes.
    auto buffer = std::make_shared<std::vector<uint8_t>>(data);
    asio::post(m_strand, [self = shared_from_this(), buffer] {
        if (!self->m_connected || !self->m_socket.is_open())
        {
            return;
        }
        self->m_socket.async_send_to(asio::buffer(*buffer), self->m_remoteEndpoint,
                                     [self, buffer](std::error_code, std::size_t) {});
    });
}

void UdpConnection::Disconnect()
{
    m_connected = false;
    SetStatus(ConnectionState::Closed);
    asio::post(m_strand, [self = shared_from_this()] {
        std::error_code ec;
        self->m_socket.close(ec); // the pending receive completes with operation_aborted
    });
}

bool UdpConnection::IsConnected() const
{
    return m_connected.load();
}

ConnectionStatus UdpConnection::Status() const
{
    std::lock_guard<std::mutex> lock(m_statusMutex);
    return m_status;
}

void UdpConnection::SetStatus(ConnectionState state, std::string reason)
{
    std::lock_guard<std::mutex> lock(m_statusMutex);
    m_status = {state, std::move(reason)};
}

void UdpConnection::StartReceive()
{
    // Runs on the strand.
    m_socket.async_receive_from(
        asio::buffer(m_recvBuffer), m_senderEndpoint,
        asio::bind_executor(m_strand, [self = shared_from_this()](std::error_code ec, std::size_t bytesReceived) {
            if (!ec && bytesReceived > 0 && self->m_onMessage)
            {
                self->m_onMessage(std::vector<uint8_t>(self->m_recvBuffer.begin(),
                                                       self->m_recvBuffer.begin() + bytesReceived));
            }
            if (ec == asio::error::operation_aborted || !self->m_connected || !self->m_socket.is_open())
            {
                return;
            }
            // Other errors (e.g. ICMP port unreachable reported as connection_refused) are transient for UDP.
            self->StartReceive();
        }));
}

} // namespace Haki
