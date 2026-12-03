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

	// Inputs not yet simulated, sorted by Seq. The UDP goroutines append (SetInput); the tick loop
	// consumes exactly one per tick so the client can replay its predictions input by input.
	Inputs []QueuedInput
	// Consecutive ticks the queue held more than TargetQueuedInputs (see consumeInput).
	BacklogTicks int

	// The input applied on the latest tick (repeated while the queue is empty). LastInputSeq is
	// sent in snapshots: the snapshot's state is the state after applying that input.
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

// QueuedInput is one PktPlayerInput waiting for its tick.
type QueuedInput struct {
	Seq       uint32
	InputTick uint32
	Buttons   uint16
	MoveX     float32
	MoveZ     float32
}

// MaxQueuedInputs bounds how far a player's inputs can run ahead of the simulation. When a burst
// overflows it, the oldest inputs are dropped so latency doesn't build up.
const MaxQueuedInputs = 8

// A client whose frames hitch sends inputs in bursts. Both sides then run at the same rate, so a
// backlog never drains and becomes permanent input latency. When the queue holds more than
// TargetQueuedInputs (a little jitter allowance) for BacklogTicksLimit ticks, one input is skipped;
// the client then corrects by one tick of movement and the latency is gone.
const (
	TargetQueuedInputs = 2
	BacklogTicksLimit  = 30
)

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
