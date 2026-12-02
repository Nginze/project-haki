#include "Haki/Scripting/ScriptNetwork.h"

#include "Haki/Network/NetworkManager.h"
#include "Haki/Scripting/ScriptRuntime.h"

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <deque>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>

namespace Haki
{

// One Lua-opened connection. Its inbox lives in C++ (filled by NetworkManager::Update on the main
// thread), so a message arriving after its scene unloaded is harmless.
struct NetConnection
{
    std::string Name;         // NetworkManager connection name
    std::string PersistName;  // empty for scene-scoped connections
    Protocol Kind = Protocol::UDP;
    NetworkManager *Manager = nullptr;
    std::deque<std::string> Inbox;
    bool Closed = false;

    bool ManagerAlive() const { return Manager && NetworkManager::Active() == Manager; }
};

namespace
{

// Messages kept for a connection whose script is not reading them; older ones are dropped.
constexpr std::size_t MaxInboxMessages = 4096;
constexpr int MaxJsonDepth = 64;

struct LuaConnection
{
    std::shared_ptr<NetConnection> Ptr;
};

struct HttpResult
{
    bool Done = false;
    int Status = 0;
    std::string Body;
};

struct LuaHttpRequest
{
    std::shared_ptr<HttpResult> Ptr;
};

std::unordered_map<std::string, std::shared_ptr<NetConnection>> &PersistentConnections()
{
    static std::unordered_map<std::string, std::shared_ptr<NetConnection>> connections;
    return connections;
}

std::uint64_t NextSceneConnectionId()
{
    static std::uint64_t next = 0;
    return ++next;
}

NetworkManager &RequireNetwork(const ScriptRuntime &rt)
{
    if (!rt.Network || NetworkManager::Active() != rt.Network)
    {
        throw std::runtime_error("networking is not available (no active NetworkManager)");
    }
    return *rt.Network;
}

void Close(NetConnection &connection)
{
    if (connection.Closed)
    {
        return;
    }
    connection.Closed = true;
    connection.Inbox.clear();
    if (connection.ManagerAlive())
    {
        connection.Manager->Disconnect(connection.Name);
    }
    if (!connection.PersistName.empty())
    {
        auto &persistent = PersistentConnections();
        const auto found = persistent.find(connection.PersistName);
        if (found != persistent.end() && found->second.get() == &connection)
        {
            persistent.erase(found);
        }
    }
}

LuaConnection Open(ScriptRuntime &rt, Protocol kind, const std::string &host, std::uint16_t port,
                   const sol::optional<sol::table> &options)
{
    NetworkManager &network = RequireNetwork(rt);

    std::string persistName;
    if (options)
    {
        const sol::object persist = (*options)["persist"];
        if (persist.get_type() == sol::type::string)
        {
            persistName = persist.as<std::string>();
        }
        else if (persist.valid() && persist.get_type() != sol::type::lua_nil)
        {
            throw std::runtime_error("options.persist must be a string");
        }
    }

    auto &persistent = PersistentConnections();
    if (!persistName.empty())
    {
        const auto found = persistent.find(persistName);
        if (found != persistent.end() && !found->second->Closed && found->second->ManagerAlive())
        {
            if (found->second->Kind != kind)
            {
                throw std::runtime_error("persistent connection '" + persistName + "' uses another protocol");
            }
            return LuaConnection{found->second}; // already open: reuse it, don't reconnect
        }
    }

    auto connection = std::make_shared<NetConnection>();
    connection->Kind = kind;
    connection->Manager = &network;
    connection->PersistName = persistName;
    connection->Name = persistName.empty() ? "lua:scene:" + std::to_string(NextSceneConnectionId())
                                           : "lua:persist:" + persistName;

    std::weak_ptr<NetConnection> weak = connection;
    network.Connect(connection->Name, kind, host, port, [weak](const std::vector<uint8_t> &data) {
        const auto target = weak.lock();
        if (!target || target->Closed)
        {
            return;
        }
        if (target->Inbox.size() >= MaxInboxMessages)
        {
            target->Inbox.pop_front();
        }
        target->Inbox.emplace_back(data.begin(), data.end());
    });

    if (persistName.empty())
    {
        rt.SceneConnections.push_back(connection);
    }
    else
    {
        persistent[persistName] = connection;
    }
    return LuaConnection{connection};
}

std::uint16_t CheckPort(double port)
{
    if (!std::isfinite(port) || port < 0 || port > 65535 || std::floor(port) != port)
    {
        throw std::runtime_error("port must be an integer between 0 and 65535");
    }
    return static_cast<std::uint16_t>(port);
}

// --- json -----------------------------------------------------------------------------------------

nlohmann::json ToJson(const sol::object &value, int depth)
{
    if (depth > MaxJsonDepth)
    {
        throw std::runtime_error("json.encode: value is nested too deeply (or contains a cycle)");
    }
    switch (value.get_type())
    {
    case sol::type::lua_nil:
    case sol::type::none: return nullptr;
    case sol::type::boolean: return value.as<bool>();
    case sol::type::string: return value.as<std::string>();
    case sol::type::number:
    {
        const double number = value.as<double>();
        if (!std::isfinite(number))
        {
            throw std::runtime_error("json.encode: numbers must be finite");
        }
        if (std::floor(number) == number && std::abs(number) < 9007199254740992.0)
        {
            return static_cast<std::int64_t>(number);
        }
        return number;
    }
    case sol::type::table:
    {
        const sol::table table = value.as<sol::table>();
        // A table whose keys are exactly 1..n is an array; an empty table encodes as {}.
        std::size_t count = 0;
        bool array = true;
        for (const auto &[key, unused] : table)
        {
            ++count;
            if (key.get_type() != sol::type::number)
            {
                array = false;
            }
        }
        if (array && count > 0)
        {
            nlohmann::json out = nlohmann::json::array();
            for (std::size_t i = 1; i <= count; ++i)
            {
                const sol::object element = table[i];
                if (!element.valid() || element.get_type() == sol::type::lua_nil)
                {
                    array = false;
                    break;
                }
                out.push_back(ToJson(element, depth + 1));
            }
            if (array)
            {
                return out;
            }
        }
        nlohmann::json out = nlohmann::json::object();
        for (const auto &[key, element] : table)
        {
            std::string name;
            if (key.get_type() == sol::type::string)
            {
                name = key.as<std::string>();
            }
            else if (key.get_type() == sol::type::number)
            {
                const double number = key.as<double>();
                name = std::floor(number) == number ? std::to_string(static_cast<std::int64_t>(number))
                                                    : std::to_string(number);
            }
            else
            {
                throw std::runtime_error("json.encode: table keys must be strings or numbers");
            }
            out[name] = ToJson(element, depth + 1);
        }
        return out;
    }
    case sol::type::userdata:
        if (value.is<glm::vec3>())
        {
            const glm::vec3 v = value.as<glm::vec3>();
            return nlohmann::json::array({v.x, v.y, v.z});
        }
        [[fallthrough]];
    default: throw std::runtime_error("json.encode: unsupported value type");
    }
}

sol::object FromJson(sol::state_view lua, const nlohmann::json &value)
{
    switch (value.type())
    {
    case nlohmann::json::value_t::null:
    case nlohmann::json::value_t::discarded: return sol::make_object(lua, sol::lua_nil);
    case nlohmann::json::value_t::boolean: return sol::make_object(lua, value.get<bool>());
    case nlohmann::json::value_t::number_integer: return sol::make_object(lua, value.get<std::int64_t>());
    case nlohmann::json::value_t::number_unsigned:
    {
        const std::uint64_t number = value.get<std::uint64_t>();
        if (number <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        {
            return sol::make_object(lua, static_cast<std::int64_t>(number));
        }
        return sol::make_object(lua, static_cast<double>(number));
    }
    case nlohmann::json::value_t::number_float: return sol::make_object(lua, value.get<double>());
    case nlohmann::json::value_t::string: return sol::make_object(lua, value.get<std::string>());
    case nlohmann::json::value_t::binary: return sol::make_object(lua, sol::lua_nil);
    case nlohmann::json::value_t::array:
    {
        sol::table table = lua.create_table(static_cast<int>(value.size()), 0);
        int index = 1;
        for (const auto &element : value)
        {
            table[index++] = FromJson(lua, element);
        }
        return table;
    }
    case nlohmann::json::value_t::object:
    {
        sol::table table = lua.create_table(0, static_cast<int>(value.size()));
        for (const auto &[key, element] : value.items())
        {
            table[key] = FromJson(lua, element);
        }
        return table;
    }
    }
    return sol::make_object(lua, sol::lua_nil);
}

void RegisterJson(sol::state &lua)
{
    sol::table json = lua.create_named_table("json");
    json["encode"] = [](const sol::object &value) { return ToJson(value, 0).dump(); };
    json["decode"] = [](const std::string &text, sol::this_state state) {
        nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
        if (parsed.is_discarded())
        {
            throw std::runtime_error("json.decode: invalid JSON");
        }
        return FromJson(state, parsed);
    };
}

} // namespace

void RegisterNetwork(sol::state &lua, ScriptRuntime &rt)
{
    auto connection = lua.new_usertype<LuaConnection>("HakiConnection", sol::no_constructor);
    connection["send"] = [](const LuaConnection &c, const std::string &bytes) {
        if (c.Ptr->Closed || !c.Ptr->ManagerAlive())
        {
            return false;
        }
        c.Ptr->Manager->Send(c.Ptr->Name, std::vector<uint8_t>(bytes.begin(), bytes.end()));
        return true;
    };
    // Iterator over every message received since the last call: for msg in conn:messages() do ... end
    connection["messages"] = [](const LuaConnection &c) {
        auto batch = std::make_shared<std::deque<std::string>>();
        batch->swap(c.Ptr->Inbox);
        return std::function<sol::optional<std::string>()>([batch]() -> sol::optional<std::string> {
            if (batch->empty())
            {
                return sol::nullopt;
            }
            std::string message = std::move(batch->front());
            batch->pop_front();
            return message;
        });
    };
    connection["status"] = [](const LuaConnection &c) {
        if (c.Ptr->Closed || !c.Ptr->ManagerAlive())
        {
            return std::make_tuple(std::string("closed"), std::string());
        }
        const ConnectionStatus status = c.Ptr->Manager->Status(c.Ptr->Name);
        return std::make_tuple(std::string(ToString(status.State)), status.Reason);
    };
    connection["is_open"] = [](const LuaConnection &c) {
        return !c.Ptr->Closed && c.Ptr->ManagerAlive() && c.Ptr->Manager->IsConnected(c.Ptr->Name);
    };
    connection["close"] = [](const LuaConnection &c) { Close(*c.Ptr); };
    connection["name"] = [](const LuaConnection &c) -> sol::optional<std::string> {
        if (c.Ptr->PersistName.empty())
        {
            return sol::nullopt;
        }
        return c.Ptr->PersistName;
    };
    connection["protocol"] = [](const LuaConnection &c) {
        return std::string(c.Ptr->Kind == Protocol::UDP ? "udp" : "websocket");
    };

    auto request = lua.new_usertype<LuaHttpRequest>("HakiHttpRequest", sol::no_constructor);
    request["done"] = [](const LuaHttpRequest &r) { return r.Ptr->Done; };
    request["status"] = [](const LuaHttpRequest &r) { return r.Ptr->Status; };
    request["body"] = [](const LuaHttpRequest &r) { return r.Ptr->Body; };

    sol::table net = lua.create_named_table("net");
    net["udp"] = [&rt](const std::string &host, double port, sol::optional<sol::table> options) {
        return Open(rt, Protocol::UDP, host, CheckPort(port), options);
    };
    // net.websocket("wss://host/path" [, options]) or net.websocket(host, port [, options])
    net["websocket"] = [&rt](const std::string &hostOrUrl, sol::object portOrOptions, sol::optional<sol::table> options) {
        if (portOrOptions.get_type() == sol::type::number)
        {
            return Open(rt, Protocol::WebSocket, hostOrUrl, CheckPort(portOrOptions.as<double>()), options);
        }
        if (portOrOptions.get_type() == sol::type::table)
        {
            return Open(rt, Protocol::WebSocket, hostOrUrl, 0, portOrOptions.as<sol::table>());
        }
        return Open(rt, Protocol::WebSocket, hostOrUrl, 0, options);
    };
    net["get"] = [](const std::string &persistName) -> sol::optional<LuaConnection> {
        auto &persistent = PersistentConnections();
        const auto found = persistent.find(persistName);
        if (found == persistent.end() || found->second->Closed || !found->second->ManagerAlive())
        {
            return sol::nullopt;
        }
        return LuaConnection{found->second};
    };
    const auto http = [&rt](bool post, const std::string &url, const std::string &body) {
        NetworkManager &network = RequireNetwork(rt);
        auto result = std::make_shared<HttpResult>();
        auto onComplete = [result](int status, std::string responseBody) {
            result->Status = status;
            result->Body = std::move(responseBody);
            result->Done = true;
        };
        if (post)
        {
            network.HttpPost(url, body, onComplete);
        }
        else
        {
            network.HttpGet(url, onComplete);
        }
        return LuaHttpRequest{result};
    };
    net["http_get"] = [http](const std::string &url) { return http(false, url, {}); };
    net["http_post"] = [http](const std::string &url, const std::string &body) { return http(true, url, body); };

    RegisterJson(lua);
}

void CloseSceneConnections(ScriptRuntime &rt)
{
    for (const std::shared_ptr<NetConnection> &connection : rt.SceneConnections)
    {
        Close(*connection);
    }
    rt.SceneConnections.clear();
}

void CloseAllPersistentConnections()
{
    auto &persistent = PersistentConnections();
    auto connections = std::move(persistent);
    persistent.clear();
    for (auto &[name, connection] : connections)
    {
        Close(*connection);
    }
}

} // namespace Haki
