package main

import (
	"encoding/json"
	"fmt"
	"math"
	"os"
	"sort"
	"strings"
)

// GameMap is the physics view of one arena: everything the server needs to simulate it.
// It is parsed once at startup from the scene JSON the engine client loads (engine frame:
// metres, Y up) and shared read-only by every session.
type GameMap struct {
	Name          string
	Bodies        []StaticBody
	Character     CharacterParams
	MoveSpeed     float32 // playerInput.moveSpeed (m/s)
	WalkSpeed     float32 // player script property walk_speed (m/s), 0 if absent
	Spawns        []Vec3
	SolidCount    int
	GrassCount    int
	RespawnBelowY float32
}

// Scene JSON, only the fields physics uses.
type sceneFile struct {
	Type     string        `json:"type"`
	Entities []sceneEntity `json:"entities"`
}

type sceneEntity struct {
	ID         string          `json:"id"`
	Name       string          `json:"name"`
	Components sceneComponents `json:"components"`
}

type sceneComponents struct {
	Transform *struct {
		Translation [3]float32  `json:"translation"`
		Rotation    [4]float32  `json:"rotation"` // x, y, z, w
		Scale       *[3]float32 `json:"scale"`
	} `json:"transform"`
	Collider *struct {
		Shape       string      `json:"shape"`
		HalfExtents *[3]float32 `json:"halfExtents"`
		Radius      *float32    `json:"radius"`
		HalfHeight  *float32    `json:"halfHeight"`
		Offset      *[3]float32 `json:"offset"`
	} `json:"collider"`
	RigidBody *struct {
		Motion      string   `json:"motion"`
		Layer       string   `json:"layer"`
		Sensor      bool     `json:"sensor"`
		Friction    *float32 `json:"friction"`
		Restitution *float32 `json:"restitution"`
	} `json:"rigidBody"`
	CharacterController *struct {
		Radius          float32  `json:"radius"`
		HalfHeight      float32  `json:"halfHeight"`
		MaxSlopeDegrees float32  `json:"maxSlopeDegrees"`
		StepHeight      float32  `json:"stepHeight"`
		Mass            float32  `json:"mass"`
		MaxStrength     float32  `json:"maxStrength"`
		GravityFactor   *float32 `json:"gravityFactor"`
	} `json:"characterController"`
	PlayerInput *struct {
		MoveSpeed float32 `json:"moveSpeed"`
	} `json:"playerInput"`
	Script *struct {
		Properties map[string]json.RawMessage `json:"properties"`
	} `json:"script"`
}

type spawnFile struct {
	Spawns []struct {
		Index    int        `json:"index"`
		Position [3]float32 `json:"position"`
	} `json:"spawns"`
}

var layerNames = map[string]int32{
	"static": LayerStatic, "dynamic": LayerDynamic, "character": LayerCharacter, "trigger": LayerTrigger,
}

var shapeNames = map[string]int32{"box": ShapeBox, "sphere": ShapeSphere, "capsule": ShapeCapsule}

// LoadGameMap reads the arena scene JSON and its server spawn list.
func LoadGameMap(scenePath, spawnPath string) (*GameMap, error) {
	raw, err := os.ReadFile(scenePath)
	if err != nil {
		return nil, err
	}
	var scene sceneFile
	if err := json.Unmarshal(raw, &scene); err != nil {
		return nil, fmt.Errorf("%s: %w", scenePath, err)
	}

	m := &GameMap{Name: scenePath, RespawnBelowY: -5}
	foundCharacter := false
	for _, e := range scene.Entities {
		c := e.Components
		if c.CharacterController != nil && c.PlayerInput != nil && !foundCharacter {
			cc := c.CharacterController
			gravity := float32(1)
			if cc.GravityFactor != nil {
				gravity = *cc.GravityFactor
			}
			m.Character = CharacterParams{
				Radius: cc.Radius, HalfHeight: cc.HalfHeight, MaxSlopeDegrees: cc.MaxSlopeDegrees,
				StepHeight: cc.StepHeight, Mass: cc.Mass, MaxStrength: cc.MaxStrength, GravityFactor: gravity,
			}
			m.MoveSpeed = c.PlayerInput.MoveSpeed
			if c.Script != nil {
				if v, ok := c.Script.Properties["walk_speed"]; ok {
					var walk float32
					if json.Unmarshal(v, &walk) == nil {
						m.WalkSpeed = walk
					}
				}
			}
			foundCharacter = true
			continue
		}
		if c.Collider == nil || c.RigidBody == nil || c.Transform == nil {
			continue
		}
		body, err := staticBodyFrom(e)
		if err != nil {
			return nil, err
		}
		if body == nil {
			continue
		}
		m.Bodies = append(m.Bodies, *body)
		if body.Tag == TagGrass {
			m.GrassCount++
		} else if !body.Sensor {
			m.SolidCount++
		}
	}
	if !foundCharacter {
		return nil, fmt.Errorf("%s: no entity with characterController and playerInput", scenePath)
	}
	if m.MoveSpeed <= 0 {
		return nil, fmt.Errorf("%s: playerInput.moveSpeed must be positive", scenePath)
	}

	if m.Spawns, err = loadSpawns(spawnPath); err != nil {
		return nil, err
	}
	if err := m.checkSpawns(); err != nil {
		return nil, err
	}
	return m, nil
}

func staticBodyFrom(e sceneEntity) (*StaticBody, error) {
	c := e.Components
	rb, col, t := c.RigidBody, c.Collider, c.Transform
	if rb.Motion != "" && rb.Motion != "static" {
		// arena maps only have static bodies; moving bodies would need server-side syncing.
		return nil, fmt.Errorf("entity %q: %s bodies are not supported on the server yet", e.Name, rb.Motion)
	}
	shape, ok := shapeNames[col.Shape]
	if !ok {
		return nil, fmt.Errorf("entity %q: unknown collider shape %q", e.Name, col.Shape)
	}
	// Engine rule: no explicit layer -> trigger for sensors, otherwise static (motion is static here).
	layer := LayerStatic
	if rb.Sensor {
		layer = LayerTrigger
	}
	if rb.Layer != "" && rb.Layer != "auto" {
		if layer, ok = layerNames[rb.Layer]; !ok {
			return nil, fmt.Errorf("entity %q: unknown layer %q", e.Name, rb.Layer)
		}
	}

	b := &StaticBody{
		Name:        e.Name,
		Position:    Vec3{t.Translation[0], t.Translation[1], t.Translation[2]},
		Rotation:    Quat{t.Rotation[0], t.Rotation[1], t.Rotation[2], t.Rotation[3]},
		Scale:       Vec3{1, 1, 1},
		Shape:       shape,
		HalfExtents: Vec3{0.5, 0.5, 0.5},
		Radius:      0.5,
		HalfHeight:  0.5,
		Friction:    0.5,
		Layer:       layer,
		Sensor:      rb.Sensor,
		Tag:         TagNone,
	}
	if t.Scale != nil {
		b.Scale = Vec3{t.Scale[0], t.Scale[1], t.Scale[2]}
	}
	if col.HalfExtents != nil {
		b.HalfExtents = Vec3{col.HalfExtents[0], col.HalfExtents[1], col.HalfExtents[2]}
	}
	if col.Radius != nil {
		b.Radius = *col.Radius
	}
	if col.HalfHeight != nil {
		b.HalfHeight = *col.HalfHeight
	}
	if col.Offset != nil {
		b.Offset = Vec3{col.Offset[0], col.Offset[1], col.Offset[2]}
	}
	if rb.Friction != nil {
		b.Friction = *rb.Friction
	}
	if rb.Restitution != nil {
		b.Restitution = *rb.Restitution
	}
	if b.Sensor && strings.HasPrefix(e.Name, "GrassZone_") {
		b.Tag = TagGrass
	}
	return b, nil
}

func loadSpawns(path string) ([]Vec3, error) {
	raw, err := os.ReadFile(path)
	if err != nil {
		return nil, fmt.Errorf("spawn list: %w", err)
	}
	var f spawnFile
	if err := json.Unmarshal(raw, &f); err != nil {
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	if len(f.Spawns) == 0 {
		return nil, fmt.Errorf("%s: no spawns", path)
	}
	sort.Slice(f.Spawns, func(i, j int) bool { return f.Spawns[i].Index < f.Spawns[j].Index })
	spawns := make([]Vec3, len(f.Spawns))
	for i, s := range f.Spawns {
		spawns[i] = Vec3{s.Position[0], s.Position[1], s.Position[2]}
	}
	return spawns, nil
}

// checkSpawns rejects a spawn whose character capsule would start inside a solid box. It uses each
// box's (possibly rotated) bounds expanded by the capsule radius, which is conservative.
func (m *GameMap) checkSpawns() error {
	height := 2 * (m.Character.HalfHeight + m.Character.Radius)
	for i, s := range m.Spawns {
		for _, b := range m.Bodies {
			if b.Sensor || b.Shape != ShapeBox {
				continue
			}
			centre := rotate(b.Rotation, Vec3{b.Offset.X * b.Scale.X, b.Offset.Y * b.Scale.Y, b.Offset.Z * b.Scale.Z})
			centre = Vec3{centre.X + b.Position.X, centre.Y + b.Position.Y, centre.Z + b.Position.Z}
			half := Vec3{abs32(b.HalfExtents.X * b.Scale.X), abs32(b.HalfExtents.Y * b.Scale.Y), abs32(b.HalfExtents.Z * b.Scale.Z)}
			ext := worldExtents(b.Rotation, half)
			r := m.Character.Radius
			// Start the vertical test 5 cm up so standing on the ground doesn't count as inside it.
			if abs32(s.X-centre.X) < ext.X+r && abs32(s.Z-centre.Z) < ext.Z+r &&
				s.Y+0.05 < centre.Y+ext.Y && s.Y+height > centre.Y-ext.Y {
				return fmt.Errorf("spawn %d at (%.2f, %.2f, %.2f) overlaps %q", i+1, s.X, s.Y, s.Z, b.Name)
			}
		}
	}
	return nil
}

func abs32(v float32) float32 { return float32(math.Abs(float64(v))) }

func rotate(q Quat, v Vec3) Vec3 {
	// v' = v + 2w(u x v) + 2 u x (u x v)
	ux, uy, uz, w := float64(q.X), float64(q.Y), float64(q.Z), float64(q.W)
	n := math.Sqrt(ux*ux + uy*uy + uz*uz + w*w)
	if n == 0 {
		return v
	}
	ux, uy, uz, w = ux/n, uy/n, uz/n, w/n
	vx, vy, vz := float64(v.X), float64(v.Y), float64(v.Z)
	tx, ty, tz := 2*(uy*vz-uz*vy), 2*(uz*vx-ux*vz), 2*(ux*vy-uy*vx)
	return Vec3{
		float32(vx + w*tx + (uy*tz - uz*ty)),
		float32(vy + w*ty + (uz*tx - ux*tz)),
		float32(vz + w*tz + (ux*ty - uy*tx)),
	}
}

// worldExtents is the half-size of the axis-aligned box around a rotated box.
func worldExtents(q Quat, half Vec3) Vec3 {
	ax := rotate(q, Vec3{half.X, 0, 0})
	ay := rotate(q, Vec3{0, half.Y, 0})
	az := rotate(q, Vec3{0, 0, half.Z})
	return Vec3{
		abs32(ax.X) + abs32(ay.X) + abs32(az.X),
		abs32(ax.Y) + abs32(ay.Y) + abs32(az.Y),
		abs32(ax.Z) + abs32(ay.Z) + abs32(az.Z),
	}
}

// NewWorld builds a physics world holding this map's static bodies.
func (m *GameMap) NewWorld() (*PhysicsWorld, error) {
	w, err := NewPhysicsWorld(Vec3{0, -9.81, 0}, uint32(len(m.Bodies)+256))
	if err != nil {
		return nil, err
	}
	for i := range m.Bodies {
		if _, err := w.AddStatic(&m.Bodies[i]); err != nil {
			w.Destroy()
			return nil, err
		}
	}
	w.Finalize()
	return w, nil
}
