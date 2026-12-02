#include "Haki/Network/NetworkManager.h"

#include "Haki/Network/UdpConnection.h"
#include "Haki/Network/WebSocketConnection.h"

#include <ixwebsocket/IXHttpClient.h>
#include <ixwebsocket/IXNetSystem.h>

#include <atomic>

namespace Haki
{

namespace
{
std::atomic<NetworkManager *> activeManager{nullptr};
}

const char *ToString(ConnectionState state)
{
    switch (state)
    {
    case ConnectionState::Connecting: return "connecting";
    case ConnectionState::Open: return "open";
    case ConnectionState::Closed: return "closed";
    case ConnectionState::Error: return "error";
    }
    return "closed";
}

void NetworkManager::SetActive(NetworkManager *manager)
{
    activeManager = manager;
}

NetworkManager *NetworkManager::Active()
{
    return activeManager.load();
}

NetworkManager::NetworkManager(size_t workerThreadCount)
    : m_workGuard(asio::make_work_guard(m_ioContext))
{
    // Required on Windows for Winsock initialization; a no-op on Linux/macOS.
    ix::initNetSystem();

    workerThreadCount = std::max<size_t>(workerThreadCount, 1);
    m_workers.reserve(workerThreadCount);
    for (size_t i = 0; i < workerThreadCount; ++i)
    {
        m_workers.emplace_back([this] { m_ioContext.run(); });
    }
}

NetworkManager::~NetworkManager()
{
    if (Active() == this)
    {
        SetActive(nullptr);
    }

    // 1. Close every connection. UDP closes are posted to their strands; pending receives then
    //    complete with operation_aborted and release their connection.
    std::unordered_map<std::string, std::shared_ptr<IConnection>> connections;
    {
        std::lock_guard<std::mutex> lock(m_connMutex);
        connections.swap(m_connections);
    }
    for (auto &[name, connection] : connections)
    {
        connection->Disconnect();
    }
    connections.clear();

    // 2. Let the socket pool finish its remaining handlers, then join it.
    m_workGuard.reset();
    for (auto &worker : m_workers)
    {
        if (worker.joinable())
        {
            worker.join();
        }
    }

    // 3. Wait for in-flight HTTP requests (bounded by their timeouts).
    m_httpPool.join();

    ix::uninitNetSystem();
}

void NetworkManager::HttpGet(const std::string &url, HttpCallback onComplete)
{
    Request(false, url, {}, std::move(onComplete));
}

void NetworkManager::HttpPost(const std::string &url, const std::string &jsonBody, HttpCallback onComplete)
{
    Request(true, url, jsonBody, std::move(onComplete));
}

void NetworkManager::Request(bool post, const std::string &url, const std::string &body, HttpCallback onComplete)
{
    asio::post(m_httpPool, [this, post, url, body, onComplete = std::move(onComplete)]() {
        ix::HttpClient httpClient;
        auto args = httpClient.createRequest();
        args->connectTimeout = 5;
        args->transferTimeout = 10;
        if (post)
        {
            args->extraHeaders["Content-Type"] = "application/json";
        }

        ix::HttpResponsePtr response = post ? httpClient.post(url, body, args) : httpClient.get(url, args);
        const int status = response ? response->statusCode : 0;
        std::string responseBody = response ? std::move(response->body) : std::string();

        if (onComplete)
        {
            EnqueueMainThreadTask([onComplete, status, responseBody = std::move(responseBody)]() {
                onComplete(status, responseBody);
            });
        }
    });
}

void NetworkManager::Connect(const std::string &name, Protocol protocol, const std::string &host, uint16_t port,
                             MessageCallback onMessage)
{
    auto threadSafeReceiver = [this, onMessage](std::vector<uint8_t> packet) {
        if (onMessage)
        {
            EnqueueMainThreadTask([onMessage, packet = std::move(packet)]() { onMessage(packet); });
        }
    };

    std::shared_ptr<IConnection> conn;
    if (protocol == Protocol::WebSocket)
    {
        conn = std::make_shared<WebSocketConnection>(threadSafeReceiver);
    }
    else
    {
        conn = std::make_shared<UdpConnection>(m_ioContext, threadSafeReceiver);
    }

    std::shared_ptr<IConnection> replaced;
    {
        std::lock_guard<std::mutex> lock(m_connMutex);
        auto &slot = m_connections[name];
        replaced = std::move(slot);
        slot = conn;
    }
    if (replaced)
    {
        replaced->Disconnect();
    }
    conn->Connect(host, port);
}

std::shared_ptr<IConnection> NetworkManager::Find(const std::string &name)
{
    std::lock_guard<std::mutex> lock(m_connMutex);
    const auto it = m_connections.find(name);
    return it != m_connections.end() ? it->second : nullptr;
}

void NetworkManager::Send(const std::string &name, const std::vector<uint8_t> &data)
{
    if (const auto conn = Find(name))
    {
        conn->Send(data);
    }
}

void NetworkManager::SendString(const std::string &name, const std::string &text)
{
    Send(name, std::vector<uint8_t>(text.begin(), text.end()));
}

void NetworkManager::Disconnect(const std::string &name)
{
    std::shared_ptr<IConnection> conn;
    {
        std::lock_guard<std::mutex> lock(m_connMutex);
        const auto it = m_connections.find(name);
        if (it == m_connections.end())
        {
            return;
        }
        conn = std::move(it->second);
        m_connections.erase(it);
    }
    conn->Disconnect(); // outside the lock: a WebSocket stop joins its thread
}

bool NetworkManager::IsConnected(const std::string &name)
{
    const auto conn = Find(name);
    return conn && conn->IsConnected();
}

ConnectionStatus NetworkManager::Status(const std::string &name)
{
    const auto conn = Find(name);
    return conn ? conn->Status() : ConnectionStatus{};
}

void NetworkManager::Update()
{
    std::queue<std::function<void()>> tasksToRun;
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        std::swap(tasksToRun, m_mainThreadTasks);
    }

    while (!tasksToRun.empty())
    {
        tasksToRun.front()();
        tasksToRun.pop();
    }
}

void NetworkManager::EnqueueMainThreadTask(std::function<void()> task)
{
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_mainThreadTasks.push(std::move(task));
}

} // namespace Haki
