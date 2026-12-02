// Copied from src/Haki/Systems/PhysicsSystem.cpp (CreatePendingCharacters, UpdateCharacters).
// Keep in sync: the server must move characters exactly like the client does.
#include "character.h"

#include "layers.h"
#include "shapes.h"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <algorithm>
#include <cmath>

namespace HakiServer
{
namespace
{
float SafeRadius(float value)
{
    return std::isfinite(value) ? std::max(std::abs(value), 0.001f) : 0.001f;
}
} // namespace

JPH::Ref<JPH::CharacterVirtual> CreateCharacter(JPH::PhysicsSystem &world, JPH::RVec3Arg position,
                                                const CharacterParams &params, JPH::uint64 userData)
{
    const JPH::RefConst<JPH::Shape> shape = CreateCharacterShape(params.Radius, params.HalfHeight);

    JPH::CharacterVirtualSettings settings;
    settings.mShape = shape;
    settings.mInnerBodyShape = shape;
    settings.mInnerBodyLayer = ToObjectLayer(PhysicsLayer::Character);
    settings.mMaxSlopeAngle = JPH::DegreesToRadians(std::clamp(params.MaxSlopeDegrees, 0.0f, 89.0f));
    settings.mMass = std::max(params.Mass, 0.0f);
    settings.mMaxStrength = std::max(params.MaxStrength, 0.0f);
    // Only the bottom hemisphere counts as standing on something.
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -SafeRadius(params.Radius));

    // The character stays upright; gameplay owns facing.
    JPH::Ref<JPH::CharacterVirtual> character =
        new JPH::CharacterVirtual(&settings, position, JPH::Quat::sIdentity(), userData, &world);

    const JPH::BodyID innerBody = character->GetInnerBodyID();
    {
        // Jolt moves the inner body without activating it, and sensors only see active bodies.
        const JPH::BodyLockWrite lock(world.GetBodyLockInterface(), innerBody);
        if (lock.Succeeded())
        {
            lock.GetBody().SetAllowSleeping(false);
        }
    }
    world.GetBodyInterface().ActivateBody(innerBody);
    return character;
}

void StepCharacter(JPH::CharacterVirtual &character, const CharacterParams &params, float desiredX, float desiredZ,
                   JPH::Vec3Arg gravity, float deltaTime, const ObjectVsBroadPhaseLayerFilterImpl &objectVsBroadPhase,
                   const ObjectLayerPairFilterImpl &objectPairs, JPH::TempAllocator &tempAllocator)
{
    const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter(objectVsBroadPhase,
                                                             ToObjectLayer(PhysicsLayer::Character));
    const JPH::DefaultObjectLayerFilter objectLayerFilter(objectPairs, ToObjectLayer(PhysicsLayer::Character));
    const JPH::BodyFilter bodyFilter;
    const JPH::ShapeFilter shapeFilter;

    const JPH::Vec3 desired = std::isfinite(desiredX) && std::isfinite(desiredZ) ? JPH::Vec3(desiredX, 0.0f, desiredZ)
                                                                                 : JPH::Vec3::sZero();
    const JPH::Vec3 characterGravity = gravity * params.GravityFactor;

    character.UpdateGroundVelocity();
    const JPH::Vec3 groundVelocity = character.GetGroundVelocity();
    const JPH::Vec3 currentVelocity = character.GetLinearVelocity();
    const bool movingAwayFromGround = (currentVelocity.GetY() - groundVelocity.GetY()) >= 0.1f;

    JPH::Vec3 velocity;
    if (character.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround && !movingAwayFromGround)
    {
        velocity = groundVelocity + desired;
    }
    else
    {
        velocity = JPH::Vec3(desired.GetX(), currentVelocity.GetY(), desired.GetZ());
    }
    velocity += characterGravity * deltaTime;
    character.SetLinearVelocity(velocity);

    JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
    updateSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, std::max(params.StepHeight, 0.0f), 0.0f);
    character.ExtendedUpdate(deltaTime, characterGravity, updateSettings, broadPhaseFilter, objectLayerFilter,
                             bodyFilter, shapeFilter, tempAllocator);
}
} // namespace HakiServer
