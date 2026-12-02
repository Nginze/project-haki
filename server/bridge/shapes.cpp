// Copied from src/Haki/Systems/PhysicsSystem.cpp (SafeDimension, ScaleCollider, CreateShape,
// CreateCharacterShape, SafeRotation), with glm swapped for Jolt math. Keep in sync.
#include "shapes.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <algorithm>
#include <cmath>

namespace HakiServer
{
namespace
{
constexpr float MinimumDimension = 0.001f;
constexpr float DefaultBoxConvexRadius = 0.05f;

float SafeDimension(float value)
{
    return std::isfinite(value) ? std::max(std::abs(value), MinimumDimension) : MinimumDimension;
}
} // namespace

JPH::RefConst<JPH::Shape> CreateColliderShape(const ColliderDesc &collider, JPH::Vec3 transformScale)
{
    // Spheres and capsules can only scale uniformly (capsules: radius in XZ, height in Y), so they
    // take the largest relevant axis.
    const JPH::Vec3 scale = transformScale.Abs();
    const JPH::Vec3 offset = collider.Offset * transformScale;
    JPH::RefConst<JPH::Shape> shape;
    switch (collider.Shape)
    {
    case ColliderShape::Sphere:
        shape = new JPH::SphereShape(
            SafeDimension(collider.Radius * std::max({scale.GetX(), scale.GetY(), scale.GetZ()})));
        break;
    case ColliderShape::Capsule:
        shape = new JPH::CapsuleShape(SafeDimension(collider.HalfHeight * scale.GetY()),
                                      SafeDimension(collider.Radius * std::max(scale.GetX(), scale.GetZ())));
        break;
    case ColliderShape::Box:
    default:
    {
        const JPH::Vec3 half(SafeDimension(collider.HalfExtents.GetX() * scale.GetX()),
                             SafeDimension(collider.HalfExtents.GetY() * scale.GetY()),
                             SafeDimension(collider.HalfExtents.GetZ() * scale.GetZ()));
        const float smallest = std::min({half.GetX(), half.GetY(), half.GetZ()});
        shape = new JPH::BoxShape(half, std::min(DefaultBoxConvexRadius, smallest * 0.5f));
        break;
    }
    }

    if (offset.LengthSq() > 0.0f)
    {
        shape = new JPH::RotatedTranslatedShape(offset, JPH::Quat::sIdentity(), shape);
    }
    return shape;
}

JPH::RefConst<JPH::Shape> CreateCharacterShape(float radius, float halfHeight)
{
    const float r = SafeDimension(radius);
    const float h = SafeDimension(halfHeight);
    return new JPH::RotatedTranslatedShape(JPH::Vec3(0.0f, h + r, 0.0f), JPH::Quat::sIdentity(),
                                           new JPH::CapsuleShape(h, r));
}

JPH::Quat SafeRotation(float x, float y, float z, float w)
{
    const float length = std::sqrt(x * x + y * y + z * z + w * w);
    if (!std::isfinite(length) || length <= 0.00001f)
    {
        return JPH::Quat::sIdentity();
    }
    return JPH::Quat(x / length, y / length, z / length, w / length);
}
} // namespace HakiServer
