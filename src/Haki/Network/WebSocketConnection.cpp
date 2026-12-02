#include "Haki/Network/WebSocketConnection.h"

namespace Haki
{

WebSocketConnection::WebSocketConnection(PacketCallback onMessage, StatusCallback onStatus)
    : m_onMessage(std::move(onMessage)), m_onStatus(std::move(onStatus))
{
    m_ws.setOnMessageCallback([this](const ix::WebSocketMessagePtr &msg) {
        switch (msg->type)
        {
        case ix::WebSocketMessageType::Message:
            if (m_onMessage)
            {
                m_onMessage(std::vector<uint8_t>(msg->str.begin(), msg->str.end()));
            }
            break;
        case ix::WebSocketMessageType::Open:
            m_connected = true;
            SetStatus(ConnectionState::Open);
            if (m_onStatus) m_onStatus(true, "Connected");
            break;
        case ix::WebSocketMessageType::Close:
            m_connected = false;
            SetStatus(ConnectionState::Closed, msg->closeInfo.reason);
            if (m_onStatus) m_onStatus(false, msg->closeInfo.reason);
            break;
        case ix::WebSocketMessageType::Error:
            // IXWebSocket keeps retrying in the background (automatic reconnection).
            m_connected = false;
            SetStatus(ConnectionState::Error, msg->errorInfo.reason);
            if (m_onStatus) m_onStatus(false, msg->errorInfo.reason);
            break;
        default:
            break;
        }
    });
}

WebSocketConnection::~WebSocketConnection()
{
    Disconnect();
}

void WebSocketConnection::Connect(const std::string &host, uint16_t port)
{
    std::string url;
    if (host.rfind("ws://", 0) == 0 || host.rfind("wss://", 0) == 0)
    {
        url = host;
    }
    else
    {
        const std::string scheme = (port == 443) ? "wss://" : "ws://";
        url = scheme + host + ":" + std::to_string(port);
    }

    SetStatus(ConnectionState::Connecting);
    m_ws.setUrl(url);
    m_ws.start();
}

void WebSocketConnection::Send(const std::vector<uint8_t> &data)
{
    if (!m_connected)
    {
        return;
    }
    m_ws.sendBinary(std::string(data.begin(), data.end()));
}

void WebSocketConnection::Disconnect()
{
    m_ws.stop(); // joins IXWebSocket's thread
    m_connected = false;
    SetStatus(ConnectionState::Closed);
}

bool WebSocketConnection::IsConnected() const
{
    return m_connected.load();
}

ConnectionStatus WebSocketConnection::Status() const
{
    std::lock_guard<std::mutex> lock(m_statusMutex);
    return m_status;
}

void WebSocketConnection::SetStatus(ConnectionState state, std::string reason)
{
    std::lock_guard<std::mutex> lock(m_statusMutex);
    m_status = {state, std::move(reason)};
}

} // namespace Haki
