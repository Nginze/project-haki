package main

/*
#cgo CFLAGS: -I${SRCDIR}/bridge
#cgo LDFLAGS: -L${SRCDIR}/libs -lhaki_physics -lJolt -lstdc++ -lm -lpthread
#include "haki_physics.h"
*/
import "C"

import (
	"errors"
	"math"
)

// Thin wrapper over the Jolt bridge (bridge/haki_physics.h). Build the bridge with ./build.sh.
//
// A PhysicsWorld is not safe for concurrent use: only its session's tick loop touches it.

const (
	LayerStatic    = int32(C.HAKI_LAYER_STATIC)
	LayerDynamic   = int32(C.HAKI_LAYER_DYNAMIC)
	LayerCharacter = int32(C.HAKI_LAYER_CHARACTER)
	LayerTrigger   = int32(C.HAKI_LAYER_TRIGGER)

	ShapeBox     = int32(C.HAKI_SHAPE_BOX)
	ShapeSphere  = int32(C.HAKI_SHAPE_SPHERE)
	ShapeCapsule = int32(C.HAKI_SHAPE_CAPSULE)

	TagNone  = int32(C.HAKI_TAG_NONE)
	TagGrass = int32(C.HAKI_TAG_GRASS)
)

type Vec3 struct{ X, Y, Z float32 }
type Quat struct{ X, Y, Z, W float32 }

// StaticBody is one static collider from the map (scene JSON transform + collider + rigidBody).
type StaticBody struct {
	Name        string
	Position    Vec3
	Rotation    Quat
	Scale       Vec3
	Shape       int32
	HalfExtents Vec3
	Radius      float32
	HalfHeight  float32
	Offset      Vec3
	Friction    float32
	Restitution float32
	Layer       int32
	Sensor      bool
	Tag         int32
}

// CharacterParams mirrors the scene's characterController component.
type CharacterParams struct {
	Radius          float32
	HalfHeight      float32
	MaxSlopeDegrees float32
	StepHeight      float32
	Mass            float32
	MaxStrength     float32
	GravityFactor   float32
}

type CharacterInput struct {
	Character int32
	VelocityX float32
	VelocityZ float32
}

type CharacterState struct {
	Position      Vec3 // feet
	Velocity      Vec3
	GroundNormal  Vec3
	Grounded      bool
	GrassOverlaps int32
}

type PhysicsWorld struct {
	handle *C.HakiWorld
}

// InitPhysicsEngine registers Jolt's types. Call once at startup.
func InitPhysicsEngine() error {
	if C.haki_physics_init() != 0 {
		return errors.New("jolt initialisation failed")
	}
	return nil
}

func ShutdownPhysicsEngine() { C.haki_physics_shutdown() }

// JoltVersion returns "major.minor.patch" of the linked Jolt library.
func JoltVersion() (major, minor, patch uint32) {
	id := uint32(C.haki_physics_jolt_version())
	return (id >> 16) & 0xff, (id >> 8) & 0xff, id & 0xff
}

func cVec3(v Vec3) C.HakiVec3  { return C.HakiVec3{x: C.float(v.X), y: C.float(v.Y), z: C.float(v.Z)} }
func goVec3(v C.HakiVec3) Vec3 { return Vec3{float32(v.x), float32(v.y), float32(v.z)} }

// NewPhysicsWorld creates an empty world; add the map with AddStatic and call Finalize.
func NewPhysicsWorld(gravity Vec3, maxBodies uint32) (*PhysicsWorld, error) {
	h := C.haki_world_create(cVec3(gravity), C.uint32_t(maxBodies))
	if h == nil {
		return nil, errors.New("could not create physics world")
	}
	return &PhysicsWorld{handle: h}, nil
}

func (w *PhysicsWorld) Destroy() {
	if w.handle != nil {
		C.haki_world_destroy(w.handle)
		w.handle = nil
	}
}

func (w *PhysicsWorld) AddStatic(b *StaticBody) (uint32, error) {
	sensor := int32(0)
	if b.Sensor {
		sensor = 1
	}
	body := C.HakiStaticBody{
		position:     cVec3(b.Position),
		rotation:     C.HakiQuat{x: C.float(b.Rotation.X), y: C.float(b.Rotation.Y), z: C.float(b.Rotation.Z), w: C.float(b.Rotation.W)},
		scale:        cVec3(b.Scale),
		shape:        C.int32_t(b.Shape),
		half_extents: cVec3(b.HalfExtents),
		radius:       C.float(b.Radius),
		half_height:  C.float(b.HalfHeight),
		offset:       cVec3(b.Offset),
		friction:     C.float(b.Friction),
		restitution:  C.float(b.Restitution),
		layer:        C.int32_t(b.Layer),
		is_sensor:    C.int32_t(sensor),
		tag:          C.int32_t(b.Tag),
	}
	id := uint32(C.haki_world_add_static(w.handle, &body))
	if id == math.MaxUint32 {
		return id, errors.New("physics body limit reached or invalid body " + b.Name)
	}
	return id, nil
}

// Finalize optimises the broad phase after the map's static bodies are added.
func (w *PhysicsWorld) Finalize() { C.haki_world_finalize(w.handle) }

func (w *PhysicsWorld) BodyCount() uint32 { return uint32(C.haki_world_body_count(w.handle)) }

func (w *PhysicsWorld) CreateCharacter(position Vec3, p CharacterParams) (int32, error) {
	params := C.HakiCharacterParams{
		radius:            C.float(p.Radius),
		half_height:       C.float(p.HalfHeight),
		max_slope_degrees: C.float(p.MaxSlopeDegrees),
		step_height:       C.float(p.StepHeight),
		mass:              C.float(p.Mass),
		max_strength:      C.float(p.MaxStrength),
		gravity_factor:    C.float(p.GravityFactor),
	}
	id := int32(C.haki_character_create(w.handle, cVec3(position), &params))
	if id < 0 {
		return id, errors.New("could not create character")
	}
	return id, nil
}

func (w *PhysicsWorld) RemoveCharacter(id int32) { C.haki_character_remove(w.handle, C.int32_t(id)) }

// SetCharacterPosition teleports a character (spawn, respawn) and clears its velocity.
func (w *PhysicsWorld) SetCharacterPosition(id int32, p Vec3) {
	C.haki_character_set_position(w.handle, C.int32_t(id), cVec3(p))
}

func (w *PhysicsWorld) CharacterState(id int32) (CharacterState, bool) {
	var s C.HakiCharacterState
	if C.haki_character_state(w.handle, C.int32_t(id), &s) == 0 {
		return CharacterState{}, false
	}
	return CharacterState{
		Position:      goVec3(s.position),
		Velocity:      goVec3(s.velocity),
		GroundNormal:  goVec3(s.ground_normal),
		Grounded:      s.grounded != 0,
		GrassOverlaps: int32(s.grass_overlaps),
	}, true
}

// Step runs one fixed tick: characters move with their inputs (missing = stand still), then the
// world steps. Returns Jolt's update error flags (0 = fine).
func (w *PhysicsWorld) Step(dt float32, inputs []CharacterInput) int32 {
	if len(inputs) == 0 {
		return int32(C.haki_world_step(w.handle, C.float(dt), nil, 0))
	}
	buf := make([]C.HakiCharacterInput, len(inputs))
	for i, in := range inputs {
		buf[i] = C.HakiCharacterInput{character: C.int32_t(in.Character), velocity_x: C.float(in.VelocityX), velocity_z: C.float(in.VelocityZ)}
	}
	return int32(C.haki_world_step(w.handle, C.float(dt), &buf[0], C.uint32_t(len(buf))))
}
