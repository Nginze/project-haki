package main

const ProtocolMagic uint32 = 0x47414D45

type PacketType uint8

const (
	PktConnectRequest PacketType = 1 // Client -> Server (Handshake with JoinToken)
	PktConnectAccept  PacketType = 2 // Server -> Client (Confirms slot & assigns PlayerID)
	PktPlayerInput    PacketType = 3 // Client -> Server (Movement/actions)
	PktWorldSnapshot  PacketType = 4 // Server -> Client (Broadcasted positions/states)
	PktHeartbeat      PacketType = 5 // Bidirectional (Keeps NAT open & tracks ping)
)

// PacketHeader is 17 bytes on the wire (little endian, no padding).
type PacketHeader struct {
	Magic      uint32
	PacketType PacketType
	SessionID  uint64
	Sequence   uint32
}

// PktPlayerInput payload after the header:
//
//	inputTick u32, buttons u16, moveX f32, moveZ f32, yaw f32
//
// (moveX, moveZ) is the desired movement direction in world space (engine X/Z, the client's
// camera-relative input already turned into world axes); its length is clamped to 1 and scaled by
// the map's move speed. yaw is ignored for movement: the server faces players along their motion.
const (
	ButtonJump uint16 = 1 << 0 // reserved; arena maps have no jump
	ButtonWalk uint16 = 1 << 1 // move at the walk speed instead of the run speed
)

// PktWorldSnapshot payload after the header (version 2):
//
//	serverTick u32, playerCount u8, then per player (33 bytes):
//	  playerId u32, posX f32, posY f32, posZ f32, velX f32, velZ f32, yaw f32,
//	  flags u8, lastInputSeq u32
const (
	SnapshotFlagGrounded uint8 = 1 << 0
	SnapshotFlagInGrass  uint8 = 1 << 1
)

type PlayerSnapshot struct {
	PlayerID     uint32
	PosX         float32
	PosY         float32
	PosZ         float32
	VelX         float32
	VelZ         float32
	Yaw          float32
	Flags        uint8
	LastInputSeq uint32
}
