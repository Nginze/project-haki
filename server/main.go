package main

import (
	"log"
	"net/http"
)

func main() {
	cfg, err := LoadCfg()

	if err != nil {
		log.Fatal("Error loading .env file")
	}

	if err := InitPhysicsEngine(); err != nil {
		log.Fatal(err)
	}
	defer ShutdownPhysicsEngine()
	major, minor, patch := JoltVersion()

	gameMap, err := LoadGameMap(cfg.ArenaScene, cfg.ArenaSpawns)
	if err != nil {
		log.Fatalf("Loading arena: %v", err)
	}
	log.Printf("Physics: Jolt %d.%d.%d, map %s (%d solid colliders, %d grass zones, %d spawns, move %.2f m/s, walk %.2f m/s)",
		major, minor, patch, cfg.ArenaScene, gameMap.SolidCount, gameMap.GrassCount, len(gameMap.Spawns),
		gameMap.MoveSpeed, gameMap.WalkSpeed)

	srv, err := NewServer(cfg.UDP_PORT, cfg, gameMap)
	if err != nil {
		log.Fatal(err)
	}
	defer srv.udpConn.Close()

	http.HandleFunc("/internal/create-session", srv.handleCreateSession)

	go func() {
		log.Printf("Matchmaking Control API listening on %s", cfg.TCP_PORT)
		log.Fatal(http.ListenAndServe(cfg.TCP_PORT, nil))
	}()

	log.Printf("UDP Game Server listening on %s", cfg.UDP_PORT)

	//listen on UDP server
	srv.listenUDP()
}
