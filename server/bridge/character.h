// Character controller setup and per-tick movement, matching the engine client.
#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>

namespace JPH
{
class PhysicsSystem;
class TempAllocator;
} // namespace JPH

namespace HakiServer
{
class ObjectVsBroadPhaseLayerFilterImpl;
class ObjectLayerPairFilterImpl;

// Mirrors the engine's CharacterControllerComponent fields used by physics.
struct CharacterParams
{
    float Radius = 0.35f;
    float HalfHeight = 0.55f;
    float MaxSlopeDegrees = 45.0f;
    float StepHeight = 0.3f;
    float Mass = 70.0f;
    float MaxStrength = 200.0f;
    float GravityFactor = 1.0f;
};

// Engine: PhysicsSystem::CreatePendingCharacters. The inner body sits on the Character layer and is
// kept awake so sensors see it.
JPH::Ref<JPH::CharacterVirtual> CreateCharacter(JPH::PhysicsSystem &world, JPH::RVec3Arg position,
                                                const CharacterParams &params, JPH::uint64 userData);

// Engine: PhysicsSystem::UpdateCharacters, for one character. desiredX/Z is the horizontal velocity
// the player asks for (m/s); gravity, ground following and stair step-up are handled here.
void StepCharacter(JPH::CharacterVirtual &character, const CharacterParams &params, float desiredX, float desiredZ,
                   JPH::Vec3Arg gravity, float deltaTime, const ObjectVsBroadPhaseLayerFilterImpl &objectVsBroadPhase,
                   const ObjectLayerPairFilterImpl &objectPairs, JPH::TempAllocator &tempAllocator);
} // namespace HakiServer
