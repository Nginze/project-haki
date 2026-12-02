// Network module and Lua `net` API tests. Everything runs on localhost: an Asio UDP echo socket,
// an IXWebSocket echo server and an IXWebSocket HTTP server.

#include "Haki/Network/NetworkManager.h"
#include "Haki/Scene/Components.h"
#include "Haki/Scripting/ScriptNetwork.h"
#include "Haki/Scripting/ScriptSystem.h"

#include <asio.hpp>
#include <entt/entt.hpp>
#include <ixwebsocket/IXHttpServer.h>
#include <ixwebsocket/IXWebSocketServer.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace
{

using namespace Haki;
using Clock = std::chrono::steady_clock;

int failures = 0;

void Check(bool condition, const std::string &name)
{
    std::cout << (condition ? "[PASS] " : "[FAIL] ") << name << '\n';
    failures += condition ? 0 : 1;
}

// Pumps the manager until done() is true or the timeout passes.
bool PumpUntil(NetworkManager &network, const std::function<bool()> &done,
               std::chrono::milliseconds timeout = std::chrono::milliseconds(3000))
{
    const auto deadline = Clock::now() + timeout;
    while (Clock::now() < deadline)
    {
        network.Update();
        if (done())
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    network.Update();
    return done();
}

// UDP echo server on 127.0.0.1 with an OS-chosen port.
class UdpEcho
{
public:
    UdpEcho() : socket_(io_, asio::ip::udp::endpoint(asio::ip::make_address("127.0.0.1"), 0))
    {
        Receive();
        thread_ = std::thread([this] { io_.run(); });
    }
    ~UdpEcho()
    {
        asio::post(io_, [this] { socket_.close(); });
        io_.stop();
        thread_.join();
    }
    uint16_t Port() const { return socket_.local_endpoint().port(); }

private:
    void Receive()
    {
        socket_.async_receive_from(asio::buffer(buffer_), sender_, [this](std::error_code ec, std::size_t size) {
            if (ec)
            {
                return;
            }
            socket_.send_to(asio::buffer(buffer_.data(), size), sender_);
            Receive();
        });
    }

    asio::io_context io_;
    asio::ip::udp::socket socket_;
    asio::ip::udp::endpoint sender_;
    std::array<char, 4096> buffer_{};
    std::thread thread_;
};

template <typename Server> bool Listen(Server &server)
{
    const auto [ok, error] = server.listen();
    if (!ok)
    {
        std::cout << "listen failed: " << error << '\n';
        return false;
    }
    server.start();
    return true;
}

int FreeTcpPort()
{
    asio::io_context io;
    asio::ip::tcp::acceptor acceptor(io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0));
    return acceptor.local_endpoint().port();
}

void TestUdp()
{
    UdpEcho echo;
    NetworkManager network;

    std::vector<std::string> received;
    network.Connect("echo", Protocol::UDP, "127.0.0.1", echo.Port(), [&](const std::vector<uint8_t> &data) {
        received.emplace_back(data.begin(), data.end());
    });
    Check(PumpUntil(network, [&] { return network.IsConnected("echo"); }), "udp connection opens");
    Check(network.Status("echo").State == ConnectionState::Open, "udp status is open");

    const std::string binary("\x01\x00\xff payload", 11);
    network.Send("echo", std::vector<uint8_t>(binary.begin(), binary.end()));
    Check(PumpUntil(network, [&] { return !received.empty(); }), "udp echo arrives through Update()");
    Check(!received.empty() && received.front() == binary, "udp payload keeps embedded zero bytes");

    network.Disconnect("echo");
    Check(!network.IsConnected("echo") && network.Status("echo").State == ConnectionState::Closed,
          "udp disconnect removes the connection");

    // Open and drop connections while echoes are in flight: handlers must never outlive their connection.
    for (int i = 0; i < 200; ++i)
    {
        const std::string name = "churn" + std::to_string(i % 7);
        network.Connect(name, Protocol::UDP, "127.0.0.1", echo.Port(), [](const std::vector<uint8_t> &) {});
        network.SendString(name, "ping");
        if (i % 3 == 0)
        {
            network.Disconnect(name);
        }
        network.Update();
    }
    Check(true, "udp connect/send/disconnect churn finishes without crashing");

    network.Connect("bad", Protocol::UDP, "host.invalid", 9, [](const std::vector<uint8_t> &) {});
    Check(network.Status("bad").State == ConnectionState::Error, "udp resolve failure reports error status");
}

void TestWebSocketAndHttp()
{
    const int wsPort = FreeTcpPort();
    ix::WebSocketServer wsServer(wsPort, "127.0.0.1");
    wsServer.setOnClientMessageCallback([](std::shared_ptr<ix::ConnectionState>, ix::WebSocket &socket,
                                           const ix::WebSocketMessagePtr &msg) {
        if (msg->type == ix::WebSocketMessageType::Message)
        {
            socket.send(msg->str, msg->binary);
        }
    });
    Check(Listen(wsServer), "websocket test server starts");

    NetworkManager network;
    std::vector<std::string> received;
    network.Connect("ws", Protocol::WebSocket, "ws://127.0.0.1:" + std::to_string(wsPort) + "/", 0,
                    [&](const std::vector<uint8_t> &data) { received.emplace_back(data.begin(), data.end()); });
    Check(PumpUntil(network, [&] { return network.Status("ws").State == ConnectionState::Open; }),
          "websocket status goes to open");
    const std::string binary("\x00\x01ws", 4);
    network.Send("ws", std::vector<uint8_t>(binary.begin(), binary.end()));
    Check(PumpUntil(network, [&] { return !received.empty(); }) && received.front() == binary,
          "websocket binary round trip");
    network.Disconnect("ws");
    wsServer.stop();

    const int httpPort = FreeTcpPort();
    ix::HttpServer httpServer(httpPort, "127.0.0.1");
    httpServer.setOnConnectionCallback([](ix::HttpRequestPtr request, std::shared_ptr<ix::ConnectionState>) {
        const std::string body = request->method + " " + request->uri + " " + request->body;
        return std::make_shared<ix::HttpResponse>(200, "OK", ix::HttpErrorCode::Ok, ix::WebSocketHttpHeaders(), body);
    });
    Check(Listen(httpServer), "http test server starts");
    const std::string base = "http://127.0.0.1:" + std::to_string(httpPort);

    int getStatus = -1, postStatus = -1;
    std::string getBody, postBody;
    network.HttpGet(base + "/hello", [&](int status, std::string body) { getStatus = status, getBody = body; });
    network.HttpPost(base + "/match", "{\"a\":1}", [&](int status, std::string body) { postStatus = status, postBody = body; });
    Check(PumpUntil(network, [&] { return getStatus != -1 && postStatus != -1; }), "http callbacks arrive through Update()");
    Check(getStatus == 200 && getBody == "GET /hello ", "http get returns status and body");
    Check(postStatus == 200 && postBody == "POST /match {\"a\":1}", "http post sends its body");

    int failedStatus = -1;
    network.HttpGet("http://127.0.0.1:" + std::to_string(FreeTcpPort()) + "/", [&](int status, std::string) { failedStatus = status; });
    Check(PumpUntil(network, [&] { return failedStatus != -1; }) && failedStatus == 0,
          "http request to a closed port reports status 0");
    httpServer.stop();
}

// Runs a chunk in the script system and reports its error, if any.
bool Run(ScriptSystem &scripts, const std::string &code)
{
    const bool ok = scripts.Execute(code, "test");
    if (!ok && !scripts.GetErrors().empty())
    {
        std::cout << "  lua error: " << scripts.GetErrors().back() << '\n';
    }
    scripts.ClearErrors();
    return ok;
}

bool LuaTrue(ScriptSystem &scripts, const std::string &expression)
{
    return Run(scripts, "assert(" + expression + ")");
}

void TestLua()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path();
    entt::registry registry;

    {
        ScriptSystem scripts;
        scripts.Initialize(registry, nullptr, root);
        Check(!Run(scripts, "net.udp('127.0.0.1', 9000)"), "net.udp without an active NetworkManager raises an error");
        Check(LuaTrue(scripts, "json.decode(json.encode({a = 1, list = {1, 2, 'x'}, ok = true})).list[3] == 'x'"),
              "json round-trips nested tables");
        Check(LuaTrue(scripts, "json.encode({}) == '{}' and json.decode('[1,2]')[2] == 2"), "json arrays and empty tables");
        Check(!Run(scripts, "json.decode('{oops')"), "json.decode rejects invalid JSON");
    }

    UdpEcho echo;
    NetworkManager network;
    NetworkManager::SetActive(&network);
    const std::string port = std::to_string(echo.Port());

    {
        ScriptSystem scripts;
        scripts.Initialize(registry, nullptr, root);
        Check(Run(scripts, "conn = net.udp('127.0.0.1', " + port + ")\n"
                           "game = net.udp('127.0.0.1', " + port + ", { persist = 'game' })"),
              "lua opens scene-scoped and persistent udp connections");
        Check(PumpUntil(network, [&] { return scripts.Execute("assert(conn:is_open() and game:is_open())", "poll"); }),
              "lua connections report open");
        scripts.ClearErrors();
        Check(Run(scripts, "conn:send(string.pack('<IBf', 0x47414D45, 3, 1.5))"), "lua sends string.pack bytes");
        Check(PumpUntil(network, [&] {
                  return scripts.Execute(
                      "for msg in conn:messages() do\n"
                      "  local magic, kind, value = string.unpack('<IBf', msg)\n"
                      "  got = magic == 0x47414D45 and kind == 3 and value == 1.5\n"
                      "end\n"
                      "assert(got)",
                      "poll");
              }),
              "lua reads the echo with messages() and string.unpack");
        scripts.ClearErrors();
        Check(LuaTrue(scripts, "select('#', conn:messages()()) == 0 or conn:messages()() == nil"),
              "messages() is empty once drained");
        Check(LuaTrue(scripts, "conn:status() == 'open' and conn:name() == nil and game:name() == 'game'"),
              "status() and name()");
        Check(LuaTrue(scripts, "net.get('game') ~= nil and net.get('missing') == nil"), "net.get finds persistent connections");
        scripts.Shutdown();
    }
    // The scene's script state is gone: its own connection closed, the persistent one stays.
    Check(network.Status("lua:scene:1").State == ConnectionState::Closed, "scene-scoped connection closes with its scene");
    Check(network.IsConnected("lua:persist:game"), "persistent connection survives the scene");

    {
        ScriptSystem scripts;
        scripts.Initialize(registry, nullptr, root);
        Check(LuaTrue(scripts, "net.get('game') ~= nil and net.get('game'):is_open()"), "a new scene finds the persistent connection");
        Check(Run(scripts, "net.get('game'):send('again')"), "a new scene sends on the persistent connection");
        Check(PumpUntil(network, [&] {
                  return scripts.Execute("for m in net.get('game'):messages() do seen = m end assert(seen == 'again')", "poll");
              }),
              "the persistent connection still receives");
        scripts.ClearErrors();
        Check(Run(scripts, "net.get('game'):close()") && LuaTrue(scripts, "net.get('game') == nil"),
              "close() ends a persistent connection");
        Check(!Run(scripts, "net.udp('127.0.0.1', 70000)"), "invalid ports are rejected");
    }

    CloseAllPersistentConnections();
    NetworkManager::SetActive(nullptr);
}

} // namespace

int main(int argc, char **argv)
{
    const std::string which = argc > 1 ? argv[1] : "all";
    if (which == "udp" || which == "all") TestUdp();
    if (which == "websocket" || which == "all") TestWebSocketAndHttp();
    if (which == "lua" || which == "all") TestLua();
    std::cout << (failures == 0 ? "all network tests passed" : "network tests failed") << '\n';
    return failures == 0 ? 0 : 1;
}
