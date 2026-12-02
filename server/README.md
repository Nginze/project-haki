# Haki game server

This is the authoritative multiplayer server. It runs each match's physics with Jolt, using the same collision rules and character controller as the engine client. Clients send movement input, and the server sends back where every player actually is.

## Build and run
```sh
./build.sh        # builds the Jolt bridge into libs/ (first run ~1 min), then haki-server
./haki-server     # reads .env: SERVER_IP, TCP_PORT, UDP_PORT (and the optional keys below)
go test ./...     # physics tests against the real arena-02 map
```

`build.sh` needs cmake, ninja, g++ and Go. It reuses the engine's downloaded Jolt sources (`../build/_deps/joltphysics-src`, v5.3.0) when they exist, and otherwise fetches the same version.

The optional `.env` keys:

| Key | Default | Meaning |
|---|---|---|
| `ARENA_SCENE` | `../Assets/Game/Scenes/arena-02/arena-02.scene.json` | The scene the client loads; the server reads its colliders and player settings |
| `ARENA_SPAWNS` | `maps/arena-02.spawns.json` | Spawn points, one per player slot (repeating) |
| `DEBUG` | off | `1` logs rejected packets |

## How a match runs
1. Matchmaking calls `POST /internal/create-session` with the players and their join tokens. The server builds a physics world for the match:
   - 109 solid colliders: ground, walls, water, props and boundaries;
   - 96 grass zones.
2. Each client sends `PktConnectRequest`. Once accepted, its character spawns at `spawns[slot % count]`.
3. Clients send `PktPlayerInput` with a world-space move direction. Its length is clamped to 1 and multiplied by 5 m/s, or by the walk speed (1.26 m/s) while the Walk button is held.
4. Every 1/60 s, the session:
   1. moves the characters;
   2. steps Jolt (always exactly 1/60 s);
   3. sends `PktWorldSnapshot` to everyone.
5. A player who sends nothing for 10 s is dropped. The session ends when everyone is gone, or when nobody joins within 60 s.

The protocol is described in `packet.go`; `tools/test_client.py` implements it in Python.

The snapshot carries, per player:
- position (feet);
- actual horizontal velocity;
- facing yaw (the engine's `quat.from_yaw` convention);
- grounded and in-grass flags;
- the last input sequence the server applied (for client prediction).

## Staying in sync with the engine
The files in `bridge/` copy the engine's physics code rather than linking it, so the server builds on its own. Each copied file names its source:
- `layers.cpp`: the collision layer matrix, from `src/Haki/Physics/PhysicsLayers.cpp`;
- `shapes.cpp`: how colliders are scaled and built, from `src/Haki/Systems/PhysicsSystem.cpp`;
- `character.cpp`: character setup and per-tick movement, from `src/Haki/Systems/PhysicsSystem.cpp`.

If you change one of those engine files, make the same change here.

Arena physics is read straight from the exported scene JSON, so re-exporting an arena needs no server change. Only static colliders are supported: the server refuses a map with dynamic or kinematic bodies.

## Try it
```sh
curl -X POST localhost:8080/internal/create-session \
  -d '{"session_id":1001,"players":[{"player_id":1,"join_token":9876543210123456},{"player_id":2,"join_token":42}]}'
python3 tools/test_client.py --session 1001 --player 1 --token 9876543210123456 --script "east:2,walk-east:1,north:2"
python3 tools/test_client.py --session 1001 --player 2 --token 42 --script "south:1,west:3"
```
