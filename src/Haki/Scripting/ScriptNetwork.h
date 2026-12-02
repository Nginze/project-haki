#pragma once

// Internal to the scripting module: the Lua `net` and `json` APIs.

#include <sol/sol.hpp>

namespace Haki
{

struct ScriptRuntime;

// Registers `net` (UDP/WebSocket connections, HTTP requests) and `json` in the given state.
void RegisterNetwork(sol::state &lua, ScriptRuntime &runtime);
// Closes the connections this scene's scripts opened without a persist name. Called on scene shutdown.
void CloseSceneConnections(ScriptRuntime &runtime);
// Closes every persistent Lua connection. Called by the engine before its NetworkManager goes away.
void CloseAllPersistentConnections();

} // namespace Haki
