package main

import (
	"fmt"
	"math"
	"sort"
	"time"
)

// Authoritative simulation for one session. Networking (server.go) only stores inputs and sends
// snapshots; everything that moves a player happens here, once per fixed tick.

const (
	TickRate     = 60
	FixedDelta   = float32(1.0 / TickRate)
	SilentLimit  = 10 * time.Second // a player counts as gone after this long without packets
	JoinDeadline = 60 * time.Second // a session nobody joined is dropped after this
)

// NewGameSession creates a session with its own physics world for the given map.
func NewGameSession(id uint64, gameMap *GameMap, players []SessionPlayer) (*GameSession, error) {
	world, err := gameMap.NewWorld()
	if err != nil {
		return nil, err
	}
	s := &GameSession{
		SessionID:  id,
		State:      StateWaiting,
		MaxPlayers: uint8(len(players)),
		CreatedAt:  time.Now(),
		Players:    make(map[uint32]*Player, len(players)),
		Map:        gameMap,
		World:      world,
	}
	for slot, p := range players {
		s.Players[p.PlayerID] = &Player{PlayerID: p.PlayerID, JoinToken: p.JoinToken, Slot: slot, Character: -1}
	}
	return s, nil
}

// SessionPlayer is one entry of the matchmaking request.
type SessionPlayer struct {
	PlayerID  uint32
	JoinToken uint64
}

// Close destroys the physics world. Call once, after the tick loop has stopped.
func (s *GameSession) Close() {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.World != nil {
		s.World.Destroy()
		s.World = nil
	}
	s.State = StateFinished
}

// spawnPoint returns the spawn for a player slot (spawns repeat when there are more slots).
func (s *GameSession) spawnPoint(slot int) Vec3 {
	return s.Map.Spawns[slot%len(s.Map.Spawns)]
}

// playersInOrder gives a stable order (by slot) so a tick doesn't depend on map iteration.
func (s *GameSession) playersInOrder() []*Player {
	players := make([]*Player, 0, len(s.Players))
	for _, p := range s.Players {
		players = append(players, p)
	}
	sort.Slice(players, func(i, j int) bool { return players[i].Slot < players[j].Slot })
	return players
}

// SetInput queues a player's input for the tick loop. Inputs at or below the newest queued or
// applied sequence are duplicates or arrived out of order and are ignored. Caller holds s.mu.
func (s *GameSession) SetInput(p *Player, seq, inputTick uint32, buttons uint16, moveX, moveZ float32) {
	newest := p.LastInputSeq
	if n := len(p.Inputs); n > 0 {
		newest = p.Inputs[n-1].Seq
	}
	if seq <= newest && newest != 0 {
		return
	}
	if !finite(moveX) || !finite(moveZ) {
		moveX, moveZ = 0, 0
	}
	if l := float32(math.Hypot(float64(moveX), float64(moveZ))); l > 1 {
		moveX, moveZ = moveX/l, moveZ/l
	}
	p.Inputs = append(p.Inputs, QueuedInput{Seq: seq, InputTick: inputTick, Buttons: buttons, MoveX: moveX, MoveZ: moveZ})
	if over := len(p.Inputs) - MaxQueuedInputs; over > 0 {
		p.Inputs = append(p.Inputs[:0], p.Inputs[over:]...)
	}
}

// consumeInput applies the next queued input, or keeps the previous one when none arrived in time.
// A lasting backlog is trimmed by one input (see TargetQueuedInputs).
func (p *Player) consumeInput() {
	if len(p.Inputs) == 0 {
		p.BacklogTicks = 0
		return
	}
	if len(p.Inputs)-1 > TargetQueuedInputs { // what stays queued after this tick
		p.BacklogTicks++
	} else {
		p.BacklogTicks = 0
	}
	if p.BacklogTicks >= BacklogTicksLimit {
		p.Inputs = append(p.Inputs[:0], p.Inputs[1:]...) // skip the oldest
		p.BacklogTicks = 0
	}
	in := p.Inputs[0]
	p.Inputs = append(p.Inputs[:0], p.Inputs[1:]...)
	p.LastInputSeq, p.InputTick, p.Buttons, p.MoveX, p.MoveZ = in.Seq, in.InputTick, in.Buttons, in.MoveX, in.MoveZ
}

// SimulateTick advances the match by one fixed step. Caller holds s.mu (write).
func (s *GameSession) SimulateTick(now time.Time) error {
	if s.World == nil {
		return fmt.Errorf("session %d has no world", s.SessionID)
	}
	s.Tick++
	players := s.playersInOrder()

	// Spawn newly connected players; disconnected players stand still.
	inputs := make([]CharacterInput, 0, len(players))
	for _, p := range players {
		if p.Connected && now.Sub(p.LastSeen) > SilentLimit {
			p.Connected = false
		}
		if p.Character < 0 {
			if !p.Connected {
				continue
			}
			spawn := s.spawnPoint(p.Slot)
			id, err := s.World.CreateCharacter(spawn, s.Map.Character)
			if err != nil {
				return err
			}
			p.Character, p.Position, p.Yaw = id, spawn, spawnYaw(spawn)
		}
		if !p.Connected {
			continue
		}
		p.consumeInput()
		speed := s.Map.MoveSpeed
		if p.Buttons&ButtonWalk != 0 && s.Map.WalkSpeed > 0 {
			speed = s.Map.WalkSpeed
		}
		inputs = append(inputs, CharacterInput{Character: p.Character, VelocityX: p.MoveX * speed, VelocityZ: p.MoveZ * speed})
		if p.MoveX*p.MoveX+p.MoveZ*p.MoveZ > 1e-6 {
			// Same convention as player.lua: quat.look_rotation(direction), engine forward -Z.
			p.Yaw = float32(math.Atan2(float64(-p.MoveX), float64(-p.MoveZ)))
		}
	}

	if errFlags := s.World.Step(FixedDelta, inputs); errFlags != 0 {
		return fmt.Errorf("session %d: physics update overflowed its limits (flags %d)", s.SessionID, errFlags)
	}

	for _, p := range players {
		if p.Character < 0 {
			continue
		}
		state, ok := s.World.CharacterState(p.Character)
		if !ok {
			continue
		}
		// Report the velocity the character actually achieved this tick. Jolt's linear velocity is
		// what was requested, so a player pushing into a wall would otherwise read as running.
		// (The client's animation speed blend also uses actual speed.)
		velocity := Vec3{
			(state.Position.X - p.Position.X) / FixedDelta,
			state.Velocity.Y,
			(state.Position.Z - p.Position.Z) / FixedDelta,
		}
		if state.Position.Y < s.Map.RespawnBelowY {
			spawn := s.spawnPoint(p.Slot)
			s.World.SetCharacterPosition(p.Character, spawn)
			state.Position, velocity = spawn, Vec3{}
		}
		p.Position, p.Velocity = state.Position, velocity
		p.Grounded, p.InGrass = state.Grounded, state.GrassOverlaps > 0
	}
	return nil
}

// Snapshot returns every spawned player's state. Caller holds s.mu (read).
func (s *GameSession) Snapshot() []PlayerSnapshot {
	players := s.playersInOrder()
	out := make([]PlayerSnapshot, 0, len(players))
	for _, p := range players {
		if p.Character < 0 {
			continue
		}
		var flags uint8
		if p.Grounded {
			flags |= SnapshotFlagGrounded
		}
		if p.InGrass {
			flags |= SnapshotFlagInGrass
		}
		out = append(out, PlayerSnapshot{
			PlayerID: p.PlayerID, PosX: p.Position.X, PosY: p.Position.Y, PosZ: p.Position.Z,
			VelX: p.Velocity.X, VelZ: p.Velocity.Z, Yaw: p.Yaw, Flags: flags, LastInputSeq: p.LastInputSeq,
		})
	}
	return out
}

// Expired reports whether the session should end: nobody joined in time, or everyone left.
// Caller holds s.mu.
func (s *GameSession) Expired(now time.Time) bool {
	if s.State == StateWaiting {
		return now.Sub(s.CreatedAt) > JoinDeadline
	}
	for _, p := range s.Players {
		if p.Connected && now.Sub(p.LastSeen) <= SilentLimit {
			return false
		}
	}
	return true
}

// spawnYaw faces a spawned player toward the arena centre.
func spawnYaw(p Vec3) float32 {
	if p.X*p.X+p.Z*p.Z < 1e-6 {
		return 0
	}
	return float32(math.Atan2(float64(p.X), float64(p.Z)))
}

func finite(v float32) bool {
	f := float64(v)
	return !math.IsNaN(f) && !math.IsInf(f, 0)
}
