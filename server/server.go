package main

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"log"
	"net"
	"net/http"
	"strings"
	"sync"
	"time"
)

type Server struct {
	udpConn *net.UDPConn

	mu       sync.RWMutex
	cfg      *Config
	gameMap  *GameMap
	sessions map[uint64]*GameSession // Key: SessionID (for routing & management)
	addrMap  map[string]*PlayerRoute // Key: "IP:Port" (O(1) fast-path lookup for gameplay packets)
}

func NewServer(udpPort string, cfg *Config, gameMap *GameMap) (*Server, error) {
	addr, err := net.ResolveUDPAddr("udp", udpPort)
	if err != nil {
		return nil, err
	}
	conn, err := net.ListenUDP("udp", addr)
	if err != nil {
		return nil, err
	}

	return &Server{
		udpConn:  conn,
		cfg:      cfg,
		gameMap:  gameMap,
		sessions: make(map[uint64]*GameSession),
		addrMap:  make(map[string]*PlayerRoute),
	}, nil
}

func (s *Server) debugf(format string, args ...any) {
	if s.cfg.Debug {
		log.Printf(format, args...)
	}
}

func (s *Server) handleCreateSession(w http.ResponseWriter, r *http.Request) {
	var req CreateSessionRequest
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
		http.Error(w, "bad request", http.StatusBadRequest)
		return
	}
	if len(req.Players) == 0 || len(req.Players) > 255 {
		http.Error(w, "a session needs 1 to 255 players", http.StatusBadRequest)
		return
	}

	s.mu.RLock()
	_, exists := s.sessions[req.SessionID]
	s.mu.RUnlock()
	if exists {
		http.Error(w, "session already exists", http.StatusConflict)
		return
	}

	players := make([]SessionPlayer, len(req.Players))
	for i, p := range req.Players {
		players[i] = SessionPlayer{PlayerID: p.PlayerID, JoinToken: p.JoinToken}
	}
	session, err := NewGameSession(req.SessionID, s.gameMap, players)
	if err != nil {
		log.Printf("[Matchmaking] Session %d: %v", req.SessionID, err)
		http.Error(w, "could not create session", http.StatusInternalServerError)
		return
	}

	s.mu.Lock()
	s.sessions[req.SessionID] = session
	s.mu.Unlock()

	// Dedicated fixed-rate tick loop for this room.
	go s.runSessionLoop(session)

	log.Printf("[Matchmaking] Created Session %d for %d players", req.SessionID, len(req.Players))

	// Acknowledge back to Matchmaking BEFORE clients get credentials
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(CreateSessionResponse{
		Success:   true,
		UDPAddr:   s.cfg.SERVER_IP,
		SessionID: req.SessionID,
	})
}

// runSessionLoop steps the session's physics at a fixed 60 Hz and broadcasts snapshots. The
// simulation always advances by FixedDelta per tick, so timer jitter never changes the result.
func (s *Server) runSessionLoop(session *GameSession) {
	ticker := time.NewTicker(time.Second / TickRate)
	defer ticker.Stop()
	defer s.endSession(session)
	var lastSnapshotLog time.Time

	for now := range ticker.C {
		session.mu.Lock()
		if session.Expired(now) {
			session.mu.Unlock()
			return
		}
		if err := session.SimulateTick(now); err != nil {
			log.Printf("[Session %d] %v", session.SessionID, err)
		}
		players := session.Snapshot()
		payload := encodeSnapshot(session.SessionID, session.Tick, players)
		targets := make([]*net.UDPAddr, 0, len(session.Players))
		for _, p := range session.Players {
			if p.Connected && p.Addr != nil {
				targets = append(targets, p.Addr)
			}
		}
		var snapshotLog string
		if now.Sub(lastSnapshotLog) >= SnapshotLogInterval {
			lastSnapshotLog = now
			snapshotLog = describeSnapshot(session, players, len(targets), len(payload))
		}
		session.mu.Unlock()

		if snapshotLog != "" {
			log.Print(snapshotLog)
		}

		for _, addr := range targets {
			s.udpConn.WriteToUDP(payload, addr)
		}
	}
}

// SnapshotLogInterval is how often the tick loop logs the snapshot it just sent (not every tick).
const SnapshotLogInterval = 2 * time.Second

// describeSnapshot formats one sent snapshot for the log: one line per player with its state and
// input queue. Caller holds session.mu.
func describeSnapshot(session *GameSession, players []PlayerSnapshot, recipients, bytes int) string {
	var b strings.Builder
	fmt.Fprintf(&b, "[Session %d] snapshot tick %d: %d players, %d bytes to %d clients",
		session.SessionID, session.Tick, len(players), bytes, recipients)
	for _, ps := range players {
		connected, queued := false, 0
		if p, ok := session.Players[ps.PlayerID]; ok {
			connected, queued = p.Connected, len(p.Inputs)
		}
		fmt.Fprintf(&b, "\n    player %d: pos (%.2f, %.2f, %.2f) vel (%.2f, %.2f) yaw %.2f grounded=%t grass=%t ack=%d queued=%d connected=%t",
			ps.PlayerID, ps.PosX, ps.PosY, ps.PosZ, ps.VelX, ps.VelZ, ps.Yaw,
			ps.Flags&SnapshotFlagGrounded != 0, ps.Flags&SnapshotFlagInGrass != 0,
			ps.LastInputSeq, queued, connected)
	}
	return b.String()
}

func encodeSnapshot(sessionID uint64, tick uint32, players []PlayerSnapshot) []byte {
	var snap bytes.Buffer
	_ = binary.Write(&snap, binary.LittleEndian, PacketHeader{
		Magic:      ProtocolMagic,
		PacketType: PktWorldSnapshot,
		SessionID:  sessionID,
		Sequence:   tick,
	})
	_ = binary.Write(&snap, binary.LittleEndian, tick)
	_ = binary.Write(&snap, binary.LittleEndian, uint8(len(players)))
	for i := range players {
		_ = binary.Write(&snap, binary.LittleEndian, &players[i])
	}
	return snap.Bytes()
}

// endSession removes the session and its routes, then frees its physics world.
func (s *Server) endSession(session *GameSession) {
	s.mu.Lock()
	delete(s.sessions, session.SessionID)
	for key, route := range s.addrMap {
		if route.Session == session {
			delete(s.addrMap, key)
		}
	}
	s.mu.Unlock()
	session.Close()
	log.Printf("[Session %d] Ended after %d ticks", session.SessionID, session.Tick)
}

func (s *Server) handleConnect(addr *net.UDPAddr, sessionID uint64, playerID uint32, token uint64) {
	s.mu.RLock()
	session, exists := s.sessions[sessionID]
	s.mu.RUnlock()
	if !exists {
		s.debugf("connect: session %d doesn't exist", sessionID)
		return
	}

	session.mu.Lock()
	player, ok := session.Players[playerID]
	if !ok || player.JoinToken != token {
		session.mu.Unlock()
		log.Printf("[Session %d] Rejected connect from %s: unknown player %d or wrong join token", sessionID, addr, playerID)
		return
	}
	previous := player.Addr
	player.Addr = addr
	player.Connected = true
	player.LastSeen = time.Now()
	if session.State == StateWaiting {
		session.State = StateActive
	}
	session.mu.Unlock()

	// Register fast-path route for subsequent input packets
	s.mu.Lock()
	if previous != nil && previous.String() != addr.String() {
		delete(s.addrMap, previous.String())
	}
	s.addrMap[addr.String()] = &PlayerRoute{Session: session, Player: player}
	s.mu.Unlock()

	log.Printf("[Session %d] Player %d connected from %s", sessionID, playerID, addr.String())

	// Send PktConnectAccept back to C++ client
	var out bytes.Buffer
	_ = binary.Write(&out, binary.LittleEndian, PacketHeader{
		Magic:      ProtocolMagic,
		PacketType: PktConnectAccept,
		SessionID:  sessionID,
		Sequence:   1,
	})
	_ = binary.Write(&out, binary.LittleEndian, uint8(1))        // accepted = true
	_ = binary.Write(&out, binary.LittleEndian, uint8(TickRate)) // tickRate = 60Hz

	s.udpConn.WriteToUDP(out.Bytes(), addr)
}

func (s *Server) routePacket(addr *net.UDPAddr, data []byte) {
	reader := bytes.NewReader(data)

	var header PacketHeader
	if err := binary.Read(reader, binary.LittleEndian, &header); err != nil {
		return
	}
	// Reject non-game packets immediately
	if header.Magic != ProtocolMagic {
		s.debugf("packet from %s: invalid magic", addr)
		return
	}

	switch header.PacketType {
	case PktConnectRequest:
		var playerID uint32
		var joinToken uint64
		if err := binary.Read(reader, binary.LittleEndian, &playerID); err != nil {
			return
		}
		if err := binary.Read(reader, binary.LittleEndian, &joinToken); err != nil {
			return
		}
		s.handleConnect(addr, header.SessionID, playerID, joinToken)

	case PktPlayerInput, PktHeartbeat:
		s.mu.RLock()
		route, exists := s.addrMap[addr.String()]
		s.mu.RUnlock()

		// Ignore packets from unauthenticated addresses or wrong session IDs
		if !exists || route.Session.SessionID != header.SessionID {
			return
		}

		if header.PacketType == PktHeartbeat {
			route.Session.mu.Lock()
			route.Player.LastSeen = time.Now()
			route.Player.Connected = true
			route.Session.mu.Unlock()
			return
		}

		var input struct {
			InputTick uint32
			Buttons   uint16
			MoveX     float32
			MoveZ     float32
			Yaw       float32
		}
		if err := binary.Read(reader, binary.LittleEndian, &input); err != nil {
			return
		}

		route.Session.mu.Lock()
		route.Player.LastSeen = time.Now()
		route.Player.Connected = true
		route.Session.SetInput(route.Player, header.Sequence, input.InputTick, input.Buttons, input.MoveX, input.MoveZ)
		route.Session.mu.Unlock()
	}
}

func (s *Server) listenUDP() {
	buf := make([]byte, 1400)
	for {
		n, remoteAddr, err := s.udpConn.ReadFromUDP(buf)
		if err != nil {
			log.Printf("UDP read error: %v", err)
			continue
		}

		// Minimum packet size is the 17-byte header
		if n < 17 {
			continue
		}

		packet := make([]byte, n)
		copy(packet, buf[:n])

		go s.routePacket(remoteAddr, packet)
	}
}
