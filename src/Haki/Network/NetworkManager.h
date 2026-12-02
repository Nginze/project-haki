#pragma once

#include "Haki/Network/IConnection.h"

#include <asio.hpp>

#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Haki
{

// Engine networking: HTTP requests, and persistent UDP/WebSocket connections stored by name.
// I/O runs on background threads; every callback is delivered on the main thread from Update().
class NetworkManager
{
public:
    using HttpCallback = std::function<void(int statusCode, std::string body)>;
    using MessageCallback = std::function<void(const std::vector<uint8_t> &data)>;

    explicit NetworkManager(size_t workerThreadCount = 3);
    ~NetworkManager();

    NetworkManager(const NetworkManager &) = delete;
    NetworkManager &operator=(const NetworkManager &) = delete;

    // The engine's manager, used by Lua scripts (null when no Game is running, e.g. in most tests).
    static void SetActive(NetworkManager *manager);
    static NetworkManager *Active();

    // 1. Stateless HTTP requests (own thread pool, so slow requests never delay UDP traffic).
    //    statusCode is 0 when the request failed before a response arrived.
    void HttpGet(const std::string &url, HttpCallback onComplete);
    void HttpPost(const std::string &url, const std::string &jsonBody, HttpCallback onComplete);

    // 2. Persistent connections by name. Connecting with a name in use replaces that connection.
    void Connect(const std::string &name, Protocol protocol, const std::string &host, uint16_t port,
                 MessageCallback onMessage);
    void Send(const std::string &name, const std::vector<uint8_t> &data);
    void SendString(const std::string &name, const std::string &text);
    void Disconnect(const std::string &name);
    bool IsConnected(const std::string &name);
    // Closed (with an empty reason) when no connection has this name.
    ConnectionStatus Status(const std::string &name);

    // 3. Main-thread pump: runs the callbacks queued by the network threads. Call once per tick.
    void Update();

private:
    void EnqueueMainThreadTask(std::function<void()> task);
    std::shared_ptr<IConnection> Find(const std::string &name);
    void Request(bool post, const std::string &url, const std::string &body, HttpCallback onComplete);

    // Socket I/O pool
    asio::io_context m_ioContext;
    asio::executor_work_guard<asio::io_context::executor_type> m_workGuard;
    std::vector<std::thread> m_workers;
    // Blocking HTTP requests
    asio::thread_pool m_httpPool{2};

    std::unordered_map<std::string, std::shared_ptr<IConnection>> m_connections;
    std::mutex m_connMutex;

    std::queue<std::function<void()>> m_mainThreadTasks;
    std::mutex m_queueMutex;
};

} // namespace Haki
