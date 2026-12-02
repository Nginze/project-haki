package main

type CreateSessionRequest struct {
	SessionID uint64 `json:"session_id"`
	Players   []struct {
		PlayerID  uint32 `json:"player_id"`
		JoinToken uint64 `json:"join_token"`
	} `json:"players"`
}

type CreateSessionResponse struct {
	Success   bool   `json:"success"`
	UDPAddr   string `json:"udp_addr"`
	SessionID uint64 `json:"session_id"`
}
