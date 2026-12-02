// Collider and character shapes, built exactly like the engine client builds them.
#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

namespace HakiServer
{
enum class ColliderShape : int
{
    Box = 0,
    Sphere = 1,
    Capsule = 2 // Y-axis aligned; HalfHeight is the cylinder half-length (excludes the caps)
};

struct ColliderDesc
{
    ColliderShape Shape = ColliderShape::Box;
    JPH::Vec3 HalfExtents{0.5f, 0.5f, 0.5f};
    float Radius = 0.5f;
    float HalfHeight = 0.5f;
    JPH::Vec3 Offset{0.0f, 0.0f, 0.0f};
};

// Bakes the entity's scale into the collider (engine: ScaleCollider) and creates the Jolt shape
// (engine: CreateShape), including the offset wrapper.
JPH::RefConst<JPH::Shape> CreateColliderShape(const ColliderDesc &collider, JPH::Vec3 transformScale);

// Upright capsule with its bottom at the local origin, so the character origin sits at its feet
// (engine: CreateCharacterShape).
JPH::RefConst<JPH::Shape> CreateCharacterShape(float radius, float halfHeight);

// Normalised rotation, identity for a zero or non-finite quaternion (engine: SafeRotation).
JPH::Quat SafeRotation(float x, float y, float z, float w);
} // namespace HakiServer
