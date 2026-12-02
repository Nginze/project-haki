package main

import (
	"net"
	"sync"
	"time"
)

type SessionState uint8

const (
	StateWaiting  SessionState = 0 // Room created, waiting for players
	StateActive   SessionState = 1 // Match in progress
	StateFinished SessionState = 2 // Match ended, pending cleanup
)

type Player struct {
	PlayerID  uint32
	Slot      int          // order in the matchmaking request; picks the spawn point
	JoinToken uint64       // Issued by matchmaking to prove identity
	Addr      *net.UDPAddr // Nil until client sends first UDP Connect packet
	Connected bool
	LastSeen  time.Time

	// Latest input, written by the UDP goroutines and consumed by the tick loop.
	LastInputSeq uint32
	InputTick    uint32
	Buttons      uint16
	MoveX        float32 // world-space X, length of (MoveX, MoveZ) clamped to 1
	MoveZ        float32

	// Simulation state, owned by the tick loop (read under the session lock for snapshots).
	Character int32 // physics character handle, -1 until spawned
	Position  Vec3  // feet
	Velocity  Vec3
	Yaw       float32 // radians about +Y; 0 faces -Z (engine quat.from_yaw / quat.yaw)
	Grounded  bool
	InGrass   bool
}

type GameSession struct {
	SessionID  uint64
	State      SessionState
	MaxPlayers uint8
	CreatedAt  time.Time

	mu      sync.RWMutex
	Players map[uint32]*Player // Key: PlayerID

	// Physics world for this match. Only the session's tick loop uses it.
	Map   *GameMap
	World *PhysicsWorld
	Tick  uint32
}

type PlayerRoute struct {
	Session *GameSession
	Player  *Player
}
