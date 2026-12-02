package main

import (
	"os"
	"strings"

	"github.com/joho/godotenv"
)

type Config struct {
	SERVER_IP string
	TCP_PORT  string
	UDP_PORT  string

	// Physics map: the arena scene JSON the client loads, and the server's spawn list for it.
	ArenaScene  string
	ArenaSpawns string
	// Debug enables per-packet logging.
	Debug bool
}

func LoadCfg() (*Config, error) {

	err := godotenv.Load()

	if err != nil {
		return nil, err
	}

	return &Config{
		SERVER_IP:   os.Getenv("SERVER_IP"),
		TCP_PORT:    os.Getenv("TCP_PORT"),
		UDP_PORT:    os.Getenv("UDP_PORT"),
		ArenaScene:  envOr("ARENA_SCENE", "../Assets/Game/Scenes/arena-02/arena-02.scene.json"),
		ArenaSpawns: envOr("ARENA_SPAWNS", "maps/arena-02.spawns.json"),
		Debug:       strings.EqualFold(os.Getenv("DEBUG"), "true") || os.Getenv("DEBUG") == "1",
	}, nil

}

func envOr(name, fallback string) string {
	if v := strings.TrimSpace(os.Getenv(name)); v != "" {
		return v
	}
	return fallback
}
