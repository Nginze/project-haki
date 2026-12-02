package main

import (
	"math"
	"os"
	"strconv"
	"strings"
	"testing"
	"time"
)

// Physics tests against the real arena-02 map, through the same session code the server runs.

var testMap *GameMap

func TestMain(m *testing.M) {
	if err := InitPhysicsEngine(); err != nil {
		panic(err)
	}
	var err error
	testMap, err = LoadGameMap("../Assets/Game/Scenes/arena-02/arena-02.scene.json", "maps/arena-02.spawns.json")
	if err != nil {
		panic(err)
	}
	code := m.Run()
	ShutdownPhysicsEngine()
	os.Exit(code)
}

// newTestSession makes a session with n connected players.
func newTestSession(t *testing.T, n int) (*GameSession, []*Player, time.Time) {
	t.Helper()
	players := make([]SessionPlayer, n)
	for i := range players {
		players[i] = SessionPlayer{PlayerID: uint32(i + 1), JoinToken: 1}
	}
	s, err := NewGameSession(1, testMap, players)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(s.Close)
	now := time.Now()
	out := make([]*Player, n)
	for i := range out {
		p := s.Players[uint32(i+1)]
		p.Connected, p.LastSeen = true, now
		out[i] = p
	}
	s.State = StateActive
	return s, out, now
}

// run simulates ticks, keeping players "seen" so they never time out.
func run(t *testing.T, s *GameSession, players []*Player, now time.Time, ticks int) {
	t.Helper()
	for i := 0; i < ticks; i++ {
		for _, p := range players {
			p.LastSeen = now
		}
		if err := s.SimulateTick(now); err != nil {
			t.Fatal(err)
		}
	}
}

var inputSeq uint32

func move(s *GameSession, p *Player, x, z float32, buttons uint16) {
	inputSeq++
	s.SetInput(p, inputSeq, inputSeq, buttons, x, z)
}

func teleport(s *GameSession, p *Player, at Vec3) {
	s.World.SetCharacterPosition(p.Character, at)
	p.Position = at
}

type box struct {
	name     string
	min, max Vec3
}

// solidBoxes returns world-space bounds of every solid body except the ground slab.
func solidBoxes(m *GameMap) []box {
	var out []box
	for _, b := range m.Bodies {
		if b.Sensor || b.Name == "Arena02_Ground" {
			continue
		}
		out = append(out, bounds(b))
	}
	return out
}

func bounds(b StaticBody) box {
	c := rotate(b.Rotation, Vec3{b.Offset.X * b.Scale.X, b.Offset.Y * b.Scale.Y, b.Offset.Z * b.Scale.Z})
	c = Vec3{c.X + b.Position.X, c.Y + b.Position.Y, c.Z + b.Position.Z}
	e := worldExtents(b.Rotation, Vec3{abs32(b.HalfExtents.X * b.Scale.X), abs32(b.HalfExtents.Y * b.Scale.Y), abs32(b.HalfExtents.Z * b.Scale.Z)})
	return box{b.Name, Vec3{c.X - e.X, c.Y - e.Y, c.Z - e.Z}, Vec3{c.X + e.X, c.Y + e.Y, c.Z + e.Z}}
}

// laneClear reports whether a capsule (radius r) can travel along +X from x0 to x1 at depth z
// without touching any solid box or grass zone (optionally ignoring one box).
func laneClear(boxes []box, x0, x1, z, r float32, ignore string) bool {
	for _, b := range boxes {
		if b.name == ignore || b.max.Y < 0.05 {
			continue
		}
		if b.max.X > x0-r && b.min.X < x1+r && b.max.Z > z-r && b.min.Z < z+r {
			return false
		}
	}
	return true
}

func grassBoxes(m *GameMap) []box {
	var out []box
	for _, b := range m.Bodies {
		if b.Tag == TagGrass {
			out = append(out, bounds(b))
		}
	}
	return out
}

func TestMapLoads(t *testing.T) {
	if testMap.SolidCount != 109 || testMap.GrassCount != 96 {
		t.Fatalf("expected 109 solids and 96 grass zones, got %d and %d", testMap.SolidCount, testMap.GrassCount)
	}
	if len(testMap.Spawns) != 4 || testMap.MoveSpeed != 5 || math.Abs(float64(testMap.WalkSpeed)-1.262) > 0.01 {
		t.Fatalf("spawns %d move %.3f walk %.3f", len(testMap.Spawns), testMap.MoveSpeed, testMap.WalkSpeed)
	}
	c := testMap.Character
	if c.Radius < 0.34 || c.Radius > 0.36 || c.HalfHeight < 0.54 || c.HalfHeight > 0.56 || c.StepHeight < 0.29 {
		t.Fatalf("character params %+v", c)
	}
	w, err := testMap.NewWorld()
	if err != nil {
		t.Fatal(err)
	}
	defer w.Destroy()
	if got := w.BodyCount(); got != uint32(len(testMap.Bodies)) {
		t.Fatalf("world has %d bodies, map has %d", got, len(testMap.Bodies))
	}
}

func TestSpawnLandsAndStaysGrounded(t *testing.T) {
	s, ps, now := newTestSession(t, 4)
	run(t, s, ps, now, 120)
	for _, p := range ps {
		spawn := testMap.Spawns[p.Slot]
		if !p.Grounded || math.Abs(float64(p.Position.Y)) > 0.02 {
			t.Errorf("player %d: grounded=%v y=%.4f", p.PlayerID, p.Grounded, p.Position.Y)
		}
		if d := math.Hypot(float64(p.Position.X-spawn.X), float64(p.Position.Z-spawn.Z)); d > 0.001 {
			t.Errorf("player %d drifted %.4f m while standing", p.PlayerID, d)
		}
	}
}

// findLane finds a start point with a clear +X lane of the given length on open ground.
func findLane(t *testing.T, length float32) Vec3 {
	t.Helper()
	boxes := append(solidBoxes(testMap), grassBoxes(testMap)...)
	r := testMap.Character.Radius + 0.05
	for z := float32(-11); z <= 11; z += 0.5 {
		for x := float32(-11); x+length <= 11; x += 0.5 {
			if laneClear(boxes, x, x+length, z, r, "") {
				return Vec3{x, 0.03, z}
			}
		}
	}
	t.Fatal("no clear lane in the arena")
	return Vec3{}
}

func TestRunAndWalkSpeedOnOpenGround(t *testing.T) {
	start := findLane(t, 7)
	for _, tc := range []struct {
		name    string
		buttons uint16
		speed   float32
	}{{"run", 0, testMap.MoveSpeed}, {"walk", ButtonWalk, testMap.WalkSpeed}} {
		s, ps, now := newTestSession(t, 1)
		run(t, s, ps, now, 1)
		p := ps[0]
		teleport(s, p, start)
		run(t, s, ps, now, 30) // settle
		x0 := p.Position.X
		move(s, p, 1, 0, tc.buttons)
		run(t, s, ps, now, 60)
		got := p.Position.X - x0
		if math.Abs(float64(got-tc.speed)) > 0.15 {
			t.Errorf("%s: moved %.3f m in 1 s, want about %.3f", tc.name, got, tc.speed)
		}
		if math.Abs(float64(p.Position.Z-start.Z)) > 0.01 || !p.Grounded {
			t.Errorf("%s: drifted to z=%.3f grounded=%v", tc.name, p.Position.Z, p.Grounded)
		}
		wantYaw := float32(-math.Pi / 2) // facing +X
		if math.Abs(float64(p.Yaw-wantYaw)) > 1e-3 {
			t.Errorf("%s: yaw %.3f, want %.3f", tc.name, p.Yaw, wantYaw)
		}
	}
}

func TestWallsStopCharacters(t *testing.T) {
	boxes := solidBoxes(testMap)
	r := testMap.Character.Radius
	tested := 0
	for _, wall := range boxes {
		if !strings.HasPrefix(wall.name, "WallBody") || wall.max.Y < 0.5 {
			continue
		}
		z := (wall.min.Z + wall.max.Z) / 2
		startX := wall.min.X - 3
		// The approach must be clear apart from this wall, and the start must be on the ground slab.
		if startX < -12 || !laneClear(boxes, startX, wall.min.X-0.01, z, r+0.05, wall.name) {
			continue
		}
		s, ps, now := newTestSession(t, 1)
		run(t, s, ps, now, 1)
		p := ps[0]
		teleport(s, p, Vec3{startX, 0.03, z})
		move(s, p, 1, 0, 0)
		run(t, s, ps, now, 120) // 2 s at 5 m/s would be 10 m without the wall
		if speed := math.Hypot(float64(p.Velocity.X), float64(p.Velocity.Z)); speed > 0.05 {
			t.Errorf("%s: blocked character reports speed %.2f m/s", wall.name, speed)
		}
		front := p.Position.X + r
		if front > wall.min.X+0.02 || front < wall.min.X-0.15 {
			t.Errorf("%s: capsule front at x=%.3f, wall face at x=%.3f", wall.name, front, wall.min.X)
		}
		tested++
		if tested == 5 {
			break
		}
	}
	if tested == 0 {
		t.Fatal("found no wall with a clear approach to test")
	}
}

func TestGrassFlag(t *testing.T) {
	grass := grassBoxes(testMap)
	solids := solidBoxes(testMap)
	r := testMap.Character.Radius
	for _, g := range grass {
		z := (g.min.Z + g.max.Z) / 2
		startX := g.min.X - 2
		if !laneClear(append(solids, grass...), startX, g.min.X-0.01, z, r+0.05, g.name) {
			continue
		}
		s, ps, now := newTestSession(t, 1)
		run(t, s, ps, now, 1)
		p := ps[0]
		teleport(s, p, Vec3{startX, 0.03, z})
		run(t, s, ps, now, 5)
		if p.InGrass {
			t.Fatalf("in grass before reaching %s", g.name)
		}
		move(s, p, 1, 0, 0)
		entered := false
		for i := 0; i < 60 && !entered; i++ {
			run(t, s, ps, now, 1)
			entered = p.InGrass
		}
		if !entered {
			t.Fatalf("walking into %s never set in_grass (x=%.2f, zone %.2f..%.2f)", g.name, p.Position.X, g.min.X, g.max.X)
		}
		if p.Position.X+r < g.min.X-0.01 {
			t.Errorf("in_grass set before the capsule reached %s", g.name)
		}
		move(s, p, 0, 0, 0)
		teleport(s, p, Vec3{startX, 0.03, z})
		run(t, s, ps, now, 2)
		if p.InGrass {
			t.Errorf("in_grass still set after leaving %s", g.name)
		}
		return
	}
	t.Fatal("found no grass zone with a clear approach")
}

func TestCharactersPassThroughEachOther(t *testing.T) {
	start := findLane(t, 7)
	s, ps, now := newTestSession(t, 2)
	run(t, s, ps, now, 1)
	a, b := ps[0], ps[1]
	teleport(s, a, start)
	teleport(s, b, Vec3{start.X + 7, start.Y, start.Z})
	run(t, s, ps, now, 10)
	move(s, a, 1, 0, 0)
	move(s, b, -1, 0, 0)
	run(t, s, ps, now, 60)
	// Each covers ~5 m inside the 7 m clear lane, so they must cross around the middle.
	if a.Position.X < start.X+4.8 || b.Position.X > start.X+2.2 {
		t.Fatalf("characters blocked each other: a.x=%.2f b.x=%.2f (start %.2f)", a.Position.X, b.Position.X, start.X)
	}
}

func TestFallingOutRespawns(t *testing.T) {
	s, ps, now := newTestSession(t, 1)
	run(t, s, ps, now, 1)
	p := ps[0]
	teleport(s, p, Vec3{0, -6, 0}) // below the ground slab
	run(t, s, ps, now, 1)
	spawn := testMap.Spawns[0]
	if math.Abs(float64(p.Position.X-spawn.X)) > 0.01 || math.Abs(float64(p.Position.Z-spawn.Z)) > 0.01 || p.Position.Y < -1 {
		t.Fatalf("not respawned: %+v", p.Position)
	}
}

func TestSilentPlayersExpireTheSession(t *testing.T) {
	s, ps, now := newTestSession(t, 2)
	run(t, s, ps, now, 1)
	later := now.Add(SilentLimit + time.Second)
	if err := s.SimulateTick(later); err != nil {
		t.Fatal(err)
	}
	if ps[0].Connected || ps[1].Connected || !s.Expired(later) {
		t.Fatal("silent players should disconnect and expire the session")
	}
}

func rssKB(t *testing.T) int {
	raw, err := os.ReadFile("/proc/self/statm")
	if err != nil {
		t.Skip("no /proc/self/statm")
	}
	pages, _ := strconv.Atoi(strings.Fields(string(raw))[1])
	return pages * os.Getpagesize() / 1024
}

func TestWorldsDoNotLeak(t *testing.T) {
	cycle := func() {
		w, err := testMap.NewWorld()
		if err != nil {
			t.Fatal(err)
		}
		c, err := w.CreateCharacter(testMap.Spawns[0], testMap.Character)
		if err != nil {
			t.Fatal(err)
		}
		for i := 0; i < 10; i++ {
			w.Step(FixedDelta, []CharacterInput{{Character: c, VelocityX: 1}})
		}
		w.Destroy()
	}
	for i := 0; i < 10; i++ {
		cycle()
	}
	before := rssKB(t)
	for i := 0; i < 50; i++ {
		cycle()
	}
	if grown := rssKB(t) - before; grown > 8*1024 {
		t.Fatalf("memory grew %d KB over 50 worlds", grown)
	}
}
