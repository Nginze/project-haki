---@meta
-- Editor definitions for ScriptBindings.cpp. Never require/dofile this file in gameplay.
---@class HakiVec3
---@field x number
---@field y number
---@field z number
---@operator add(HakiVec3): HakiVec3
---@operator sub(HakiVec3): HakiVec3
---@operator mul(number): HakiVec3
---@operator mul(HakiVec3): HakiVec3
---@operator div(number): HakiVec3
---@operator div(HakiVec3): HakiVec3
---@operator unm: HakiVec3
local Vec3 = {}
---@return number
function Vec3:length() end

---@return number
function Vec3:length_squared() end

---@return HakiVec3
function Vec3:normalized() end

---@return HakiVec3
function Vec3:flat() end

---@return HakiVec3
function Vec3:copy() end

---@param other HakiVec3
---@return number
function Vec3:dot(other) end

---@param other HakiVec3
---@return HakiVec3
function Vec3:cross(other) end

---@param other HakiVec3
---@return number
function Vec3:distance(other) end

---@param other HakiVec3
---@param t number
---@return HakiVec3
function Vec3:lerp(other, t) end

---@class HakiVec3Factory
---@overload fun(): HakiVec3
---@overload fun(s: number): HakiVec3
---@overload fun(x: number, y: number, z: number): HakiVec3
vec3 = {}
---@return HakiVec3
function vec3.zero() end

---@return HakiVec3
function vec3.up() end

---@param a HakiVec3
---@param b HakiVec3
---@param t number
---@return HakiVec3
function vec3.lerp(a, b, t) end

---@class HakiQuat
---@operator mul(HakiVec3): HakiVec3
---@operator mul(HakiQuat): HakiQuat
local Quat = {}
---@return number
function Quat:yaw() end

---@return HakiQuat
function Quat:inverse() end

---@return HakiVec3
function Quat:forward() end

---@return HakiVec3
function Quat:right() end

---@class HakiQuatFactory
quat = {}
---Angles are in radians.
---@return HakiQuat
function quat.identity() end

---Angles are in radians.
---@param radians number
---@return HakiQuat
function quat.from_yaw(radians) end

---Angles are in radians.
---@param x number
---@param y number
---@param z number
---@return HakiQuat
function quat.from_euler(x, y, z) end

---Angles are in radians.
---@param axis HakiVec3
---@param radians number
---@return HakiQuat
function quat.from_axis_angle(axis, radians) end

---Angles are in radians.
---@param direction HakiVec3
---@return HakiQuat
function quat.look_rotation(direction) end

---Angles are in radians.
---@param a HakiQuat
---@param b HakiQuat
---@param t number
---@return HakiQuat
function quat.slerp(a, b, t) end

---@class HakiEntity
Entity = {}
---@return boolean
function Entity:valid() end

---@return integer
function Entity:index() end

---@return string
function Entity:id() end

---@return string
function Entity:name() end

---@return HakiVec3
function Entity:position() end

---@return HakiQuat
function Entity:rotation() end

---@return number
function Entity:yaw() end

---@return HakiVec3
function Entity:scale() end

---@return HakiVec3
function Entity:forward() end

---@return HakiVec3
function Entity:right() end

---@return HakiEntityScript?
function Entity:script() end

---@return boolean
function Entity:is_character() end

---@return HakiVec3
function Entity:move_velocity() end

---@return boolean
function Entity:is_grounded() end

---@return HakiVec3
function Entity:ground_normal() end

---@return HakiVec3
function Entity:velocity() end

---@return boolean
function Entity:is_camera() end

---@return boolean
function Entity:is_orthographic() end

---@return number
function Entity:ortho_size() end

---@return number
function Entity:fov() end

---True if this entity, or one of its children, has an animator.
---@return boolean
function Entity:has_animator() end

---@param name string
---@return boolean
function Entity:has_animation(name) end

---@class HakiPlayAnimationOptions
---@field fade number? seconds to blend from the current pose (default: the animator's defaultFade)
---@field loop boolean? default false: play once, then return to locomotion
---@field speed number? playback speed multiplier (default 1)
---@field hold boolean? one-shot only: stay on the last pose when it ends (e.g. death) until the next play/stop

---Plays a clip on this entity's animator (or its child's), crossfading from the current pose.
---A one-shot pauses locomotion and blends back into it when it ends.
---@param name string
---@param options HakiPlayAnimationOptions?
function Entity:play_animation(name, options) end

---Fades back to locomotion (or freezes the clip if there is no locomotion).
---@param fade number?
function Entity:stop_animation(fade) end

---The clip playing, or "locomotion" while the speed blend is in control.
---@return string
function Entity:animation() end

---@return number
function Entity:animation_time() end

---Length in seconds of `name`, or of the current clip.
---@param name string?
---@return number
function Entity:animation_length(name) end

---True once a one-shot has reached its end (until the animator returns to locomotion).
---@return boolean
function Entity:animation_finished() end

---Horizontal speed (m/s) the locomotion blend is using. Handy for tuning blend speeds.
---@return number
function Entity:locomotion_speed() end

---@return boolean
function Entity:has_body() end

---Switches a dynamic body to kinematic (true) or back (false). A kinematic body ignores gravity and
---follows set_position/set_rotation, still pushing dynamic bodies: use it to carry things.
---Velocity is cleared when becoming kinematic; set it after switching back to throw.
---@param kinematic boolean
---@return boolean ok false for static bodies or entities without a body
function Entity:set_kinematic(kinematic) end

---@return boolean
function Entity:is_kinematic() end

---@param position HakiVec3
function Entity:set_position(position) end

---@param rotation HakiQuat
function Entity:set_rotation(rotation) end

---@param radians number
function Entity:set_yaw(radians) end

---@param scale HakiVec3
function Entity:set_scale(scale) end

---@param target HakiVec3
function Entity:look_at(target) end

function Entity:destroy() end

---@param velocity HakiVec3
function Entity:set_move_velocity(velocity) end

---@param size number?
function Entity:set_orthographic(size) end

---@param fovDegrees number?
function Entity:set_perspective(fovDegrees) end

---@param impulse HakiVec3
---@return boolean
function Entity:add_impulse(impulse) end

---@param velocity HakiVec3
---@return boolean
function Entity:set_velocity(velocity) end

---@class HakiSceneAPI
scene = {}
---@param id string
---@return HakiEntity?
function scene.find(id) end

---@param name string
---@return HakiEntity?
function scene.find_by_name(name) end

---@return HakiEntity?
function scene.primary_camera() end

---@param path string
---@return HakiEntity[]
function scene.entities_with_script(path) end

---@return HakiEntity[]
function scene.characters() end

---@param entity HakiEntity
function scene.destroy(entity) end

---@class HakiRaycastHit
---@field entity HakiEntity
---@field point HakiVec3
---@field normal HakiVec3
---@field distance number
---@class HakiPhysicsAPI
physics = {}
---@param origin HakiVec3
---@param direction HakiVec3
---@param maxDistance number
---@param includeTriggers boolean?
---@return HakiRaycastHit?
function physics.raycast(origin, direction, maxDistance, includeTriggers) end

---@param center HakiVec3
---@param radius number
---@param includeTriggers boolean?
---@return HakiEntity[]
function physics.overlap_sphere(center, radius, includeTriggers) end

-- Online play: scenes with "physics": {"networked": true} predict the local player, reconcile it with
-- server snapshots and interpolate remote players.

---@class HakiNetJoinOptions
---@field host string? Server address; defaults to "127.0.0.1".
---@field port integer UDP port of the game server.
---@field session integer Session ID from matchmaking.
---@field player integer This client's player ID.
---@field token integer Join token from matchmaking (64-bit integer).

---@class HakiNetStats
---@field server_tick integer Newest snapshot received.
---@field acked_input integer Newest input the server has applied.
---@field last_input integer Newest input sent.
---@field pending_inputs integer Inputs sent but not yet applied by the server (replayed on a correction).
---@field corrections integer Times the local player was snapped back to the server state.
---@field last_correction number Metres moved by the latest correction.
---@field snapshots integer Snapshots buffered for interpolation.
---@field remote_players integer
---@field render_tick number Server tick remote players are currently shown at.

---@return boolean
function physics.is_networked() end

---Joins a server session. Errors when the scene's physics is not networked.
---@param options HakiNetJoinOptions
function physics.connect(options) end

function physics.disconnect() end

---@alias HakiNetStatus "offline"|"connecting"|"connected"|"error"
---@return HakiNetStatus status
---@return string? reason
function physics.net_status() end

---@return HakiNetStats?
function physics.net_stats() end

---The entity standing in for a remote player, if that player is in the session.
---@param playerId integer
---@return HakiEntity?
function physics.remote_player(playerId) end

---@class HakiMoveInput
---@field x number Right, normalized with y to length <= 1.
---@field y number Forward.
---@class HakiInputAPI
input = {}
---@param name string
---@return boolean
function input.key_down(name) end

---@param name string
---@return boolean
function input.key_pressed(name) end

---@param name string
---@return boolean
function input.key_released(name) end

---@param name string
---@return boolean
function input.mouse_down(name) end

---@param name string
---@return boolean
function input.mouse_pressed(name) end

---@param pad integer
---@return boolean
function input.gamepad_connected(pad) end

---Gamepad index starts at 0.
---@param pad integer
---@param name string
---@return boolean
function input.gamepad_down(pad, name) end

---Gamepad index starts at 0.
---@param pad integer
---@param name string
---@return boolean
function input.gamepad_pressed(pad, name) end

---Gamepad index starts at 0. Sticks are -1..1 with right = +1 and up = +1; triggers are 0..1.
---@param pad integer
---@param name string
---@return number
function input.gamepad_axis(pad, name) end

---@return HakiMoveInput
function input.move() end

---Colours are {r, g, b, a} (or {r=, g=, b=, a=}) with 0..1 components.
---@alias HakiColor number[]|{r: number, g: number, b: number, a: number?}

---@class HakiDrawOptions
---@field color HakiColor? default white
---@field size number? text size in pixels (default 18)
---@field offset_y number? label: pixels between the anchor and the text's bottom edge
---@field outline number? rect: draw an outline of this thickness instead of filling
---@field depth_test boolean? world shapes: hide when scene geometry covers the anchor (default true)
---@field max_distance number? world shapes: hide beyond this camera distance in metres (0 = never)
---@field layer integer? higher layers draw on top (default 10)

---Immediate-mode drawing. Only valid inside on_draw; queued shapes last one frame.
---World shapes (label, rect) are billboards: anchored to a 3D point, sized in pixels, always facing the camera.
---@class HakiDrawAPI
draw = {}
---Text centred horizontally above `position`.
---@param position HakiVec3
---@param text string
---@param options HakiDrawOptions?
function draw.label(position, text, options) end

---Rectangle in pixels relative to the anchor's screen position (y down), e.g. -40, -30, 80, 8.
---@param position HakiVec3
---@param x number
---@param y number
---@param w number
---@param h number
---@param options HakiDrawOptions?
function draw.rect(position, x, y, w, h, options) end

---@param x number
---@param y number
---@param text string
---@param options HakiDrawOptions?
function draw.screen_text(x, y, text, options) end

---@param x number
---@param y number
---@param w number
---@param h number
---@param options HakiDrawOptions?
function draw.screen_rect(x, y, w, h, options) end

---@return number width, number height
function draw.screen_size() end

---@param text string
---@param size number?
---@return number width, number height
function draw.measure(text, size) end

---@class HakiAppAPI
app = {}
---The value of a launch option: `Engine --player 2` gives `app.arg("player") == "2"`.
---`--flag` alone gives "", an option that was not passed gives nil.
---@param name string
---@return string?
function app.arg(name) end

---@class HakiTime
---@field dt number Fixed tick duration in seconds.
---@field elapsed number Simulation elapsed time in seconds.
---@field frame integer Simulation tick counter.
time = {}
---@class HakiLogAPI
log = {}
---@param ... any
function log.info(...) end
---@param ... any
function log.warn(...) end
---@param ... any
function log.error(...) end

---A UDP or WebSocket connection opened by `net.udp` / `net.websocket`. Payloads are byte strings:
---build them with `string.pack` and read them with `string.unpack`.
---@class HakiConnection
local Connection = {}
---Queues bytes for sending. Returns false if the connection is closed.
---@param bytes string
---@return boolean
function Connection:send(bytes) end

---Iterator over every message received since the last call: `for msg in conn:messages() do ... end`.
---@return fun(): string?
function Connection:messages() end

---@return "connecting"|"open"|"closed"|"error" state, string reason
function Connection:status() end

---@return boolean
function Connection:is_open() end

---Closes the connection (persistent connections are also forgotten by `net.get`).
function Connection:close() end

---The persist name, or nil for a scene-scoped connection.
---@return string?
function Connection:name() end

---@return "udp"|"websocket"
function Connection:protocol() end

---An HTTP request started by `net.http_get` / `net.http_post`. Poll `done()` in on_update.
---@class HakiHttpRequest
local HttpRequest = {}
---@return boolean
function HttpRequest:done() end

---HTTP status code; 0 if the request failed before a response arrived.
---@return integer
function HttpRequest:status() end

---@return string
function HttpRequest:body() end

---@class HakiConnectOptions
---@field persist? string Keep the connection open across scene changes; fetch it later with `net.get(name)`.

---Networking. Connections close with their scene unless opened with `{ persist = "name" }`.
---Messages and HTTP results are delivered at the start of each tick, before on_update.
---@class HakiNetAPI
net = {}
---@param host string
---@param port integer
---@param options HakiConnectOptions?
---@return HakiConnection
function net.udp(host, port, options) end

---`net.websocket("wss://host/path" [, options])` or `net.websocket(host, port [, options])`.
---@param host_or_url string
---@param port_or_options integer|HakiConnectOptions?
---@param options HakiConnectOptions?
---@return HakiConnection
function net.websocket(host_or_url, port_or_options, options) end

---The open persistent connection with this name, or nil.
---@param name string
---@return HakiConnection?
function net.get(name) end

---@param url string
---@return HakiHttpRequest
function net.http_get(url) end

---Sends `body` with Content-Type application/json.
---@param url string
---@param body string
---@return HakiHttpRequest
function net.http_post(url, body) end

---@class HakiJsonAPI
json = {}
---Tables with keys 1..n become arrays; other tables become objects. vec3 encodes as [x, y, z].
---@param value any
---@return string
function json.encode(value) end

---JSON null decodes to nil. Raises an error on invalid JSON.
---@param text string
---@return any
function json.decode(text) end

---@alias HakiScriptProperty boolean|number|string|HakiVec3

---Extend this class on entity behaviour tables. Property defaults/overrides become fields on self.
---@class HakiEntityScript
---@field entity HakiEntity Injected by the runtime; not present on scene scripts.
---@field properties? table<string, HakiScriptProperty>
---@field on_start? fun(self: HakiEntityScript)
---@field on_update? fun(self: HakiEntityScript, dt: number)
---@field on_destroy? fun(self: HakiEntityScript)
---@field on_trigger_enter? fun(self: HakiEntityScript, other: HakiEntity)
---@field on_trigger_exit? fun(self: HakiEntityScript, other: HakiEntity)
---@field on_contact_begin? fun(self: HakiEntityScript, other: HakiEntity)
---@field on_contact_end? fun(self: HakiEntityScript, other: HakiEntity)
---Called once per rendered frame (dt = frame time, 0 while paused). The only place `draw.*` works.
---@field on_draw? fun(self: HakiEntityScript, dt: number)

---Scene callbacks receive both contact participants and have no self.entity.
---@class HakiSceneScript
---@field properties? table<string, HakiScriptProperty>
---@field on_start? fun(self: HakiSceneScript)
---@field on_update? fun(self: HakiSceneScript, dt: number)
---@field on_destroy? fun(self: HakiSceneScript)
---@field on_trigger_enter? fun(self: HakiSceneScript, first: HakiEntity, second: HakiEntity)
---@field on_trigger_exit? fun(self: HakiSceneScript, first: HakiEntity, second: HakiEntity)
---@field on_contact_begin? fun(self: HakiSceneScript, first: HakiEntity, second: HakiEntity)
---@field on_contact_end? fun(self: HakiSceneScript, first: HakiEntity, second: HakiEntity)
---@field on_draw? fun(self: HakiSceneScript, dt: number)

---@param value HakiVec3
---@return number
function vec3.length(value) end

---@param value HakiVec3
---@return number
function vec3.length_squared(value) end

---@param value HakiVec3
---@return HakiVec3
function vec3.normalized(value) end

---@param value HakiVec3
---@return HakiVec3
function vec3.flat(value) end

---@param value HakiVec3
---@return HakiVec3
function vec3.copy(value) end

---@param a HakiVec3
---@param b HakiVec3
---@return number
function vec3.dot(a, b) end

---@param a HakiVec3
---@param b HakiVec3
---@return HakiVec3
function vec3.cross(a, b) end

---@param a HakiVec3
---@param b HakiVec3
---@return number
function vec3.distance(a, b) end

---@param value HakiQuat
---@return number
function quat.yaw(value) end

---@param value HakiQuat
---@return HakiQuat
function quat.inverse(value) end

---@param value HakiQuat
---@return HakiVec3
function quat.forward(value) end

---@param value HakiQuat
---@return HakiVec3
function quat.right(value) end


---Current viewport width divided by height (16:9 default in headless scenes).
---@return number
function scene.viewport_aspect() end
