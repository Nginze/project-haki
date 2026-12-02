#include "haki_physics.h"

#include "character.h"
#include "layers.h"
#include "shapes.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <cstdarg>
#include <cstdio>
#include <memory>
#include <new>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace HakiServer;

namespace
{
constexpr unsigned int TempAllocatorBytes = 4u * 1024u * 1024u;
bool g_initialized = false;

void TraceToStderr(const char *format, ...)
{
    char buffer[1024];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    std::fprintf(stderr, "Jolt: %s\n", buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool AssertToStderr(const char *expression, const char *message, const char *file, JPH::uint line)
{
    std::fprintf(stderr, "Jolt assert: %s:%u: (%s) %s\n", file, line, expression, message ? message : "");
    return false; // don't break into a debugger on a server
}
#endif

JPH::Vec3 ToJolt(const HakiVec3 &v)
{
    return JPH::Vec3(v.x, v.y, v.z);
}

HakiVec3 ToHaki(JPH::Vec3Arg v)
{
    return HakiVec3{v.GetX(), v.GetY(), v.GetZ()};
}

// Accepts only the body tags the server cares about (grass sensors).
class TagBodyFilter final : public JPH::BodyFilter
{
public:
    explicit TagBodyFilter(const std::unordered_set<JPH::uint32> &bodies) : bodies_(bodies) {}
    bool ShouldCollide(const JPH::BodyID &body) const override
    {
        return bodies_.contains(body.GetIndexAndSequenceNumber());
    }

private:
    const std::unordered_set<JPH::uint32> &bodies_;
};

struct CharacterRecord
{
    JPH::Ref<JPH::CharacterVirtual> Character;
    CharacterParams Params;
};
} // namespace

struct HakiWorld
{
    BroadPhaseLayerInterfaceImpl BroadPhaseLayers;
    ObjectVsBroadPhaseLayerFilterImpl ObjectVsBroadPhase;
    ObjectLayerPairFilterImpl ObjectPairs;
    std::unique_ptr<JPH::TempAllocatorImpl> TempAllocator;
    std::unique_ptr<JPH::JobSystemSingleThreaded> JobSystem;
    // Declared after the members above so it is destroyed first.
    std::unique_ptr<JPH::PhysicsSystem> World;
    std::vector<JPH::BodyID> StaticBodies;
    std::unordered_set<JPH::uint32> GrassBodies;
    std::unordered_map<int32_t, CharacterRecord> Characters;
    int32_t NextCharacter = 0;
};

extern "C"
{
    int32_t haki_physics_init(void)
    {
        if (g_initialized)
        {
            return 0;
        }
        JPH::RegisterDefaultAllocator();
        JPH::Trace = TraceToStderr;
        JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = AssertToStderr;)
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        g_initialized = true;
        return 0;
    }

    void haki_physics_shutdown(void)
    {
        if (!g_initialized)
        {
            return;
        }
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
        g_initialized = false;
    }

    uint32_t haki_physics_jolt_version(void)
    {
        using JPH::uint64; // JPH_VERSION_ID expands to unqualified Jolt types
        return static_cast<uint32_t>(JPH_VERSION_ID);
    }

    HakiWorld *haki_world_create(HakiVec3 gravity, uint32_t max_bodies)
    {
        if (!g_initialized)
        {
            return nullptr;
        }
        auto *world = new (std::nothrow) HakiWorld();
        if (!world)
        {
            return nullptr;
        }
        const JPH::uint bodies = max_bodies > 0 ? max_bodies : 1024;
        world->TempAllocator = std::make_unique<JPH::TempAllocatorImpl>(TempAllocatorBytes);
        world->JobSystem = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
        world->World = std::make_unique<JPH::PhysicsSystem>();
        world->World->Init(bodies, 0, bodies, bodies, world->BroadPhaseLayers, world->ObjectVsBroadPhase,
                           world->ObjectPairs);
        world->World->SetGravity(ToJolt(gravity));
        return world;
    }

    void haki_world_destroy(HakiWorld *world)
    {
        if (!world)
        {
            return;
        }
        // Characters own their inner bodies and remove them when released.
        world->Characters.clear();
        JPH::BodyInterface &bodies = world->World->GetBodyInterface();
        if (!world->StaticBodies.empty())
        {
            bodies.RemoveBodies(world->StaticBodies.data(), static_cast<int>(world->StaticBodies.size()));
            bodies.DestroyBodies(world->StaticBodies.data(), static_cast<int>(world->StaticBodies.size()));
        }
        world->World.reset();
        world->JobSystem.reset();
        world->TempAllocator.reset();
        delete world;
    }

    uint32_t haki_world_add_static(HakiWorld *world, const HakiStaticBody *body)
    {
        if (!world || !body || body->layer < 0 || body->layer >= static_cast<int32_t>(PhysicsLayer::Count))
        {
            return JPH::BodyID::cInvalidBodyID;
        }
        ColliderDesc collider;
        collider.Shape = static_cast<ColliderShape>(body->shape);
        collider.HalfExtents = ToJolt(body->half_extents);
        collider.Radius = body->radius;
        collider.HalfHeight = body->half_height;
        collider.Offset = ToJolt(body->offset);

        // Engine: PhysicsSystem::CreatePendingBodies, for static bodies.
        JPH::BodyCreationSettings settings(
            CreateColliderShape(collider, ToJolt(body->scale)), ToJolt(body->position),
            SafeRotation(body->rotation.x, body->rotation.y, body->rotation.z, body->rotation.w),
            JPH::EMotionType::Static, ToObjectLayer(static_cast<PhysicsLayer>(body->layer)));
        settings.mUserData = static_cast<JPH::uint64>(body->tag);
        settings.mIsSensor = body->is_sensor != 0;
        settings.mFriction = body->friction;
        settings.mRestitution = body->restitution;

        const JPH::BodyID id =
            world->World->GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
        if (id.IsInvalid())
        {
            return JPH::BodyID::cInvalidBodyID;
        }
        world->StaticBodies.push_back(id);
        if (body->tag == HAKI_TAG_GRASS)
        {
            world->GrassBodies.insert(id.GetIndexAndSequenceNumber());
        }
        return id.GetIndexAndSequenceNumber();
    }

    void haki_world_finalize(HakiWorld *world)
    {
        if (world)
        {
            world->World->OptimizeBroadPhase();
        }
    }

    uint32_t haki_world_body_count(HakiWorld *world)
    {
        return world ? world->World->GetNumBodies() : 0;
    }

    int32_t haki_character_create(HakiWorld *world, HakiVec3 position, const HakiCharacterParams *params)
    {
        if (!world || !params)
        {
            return -1;
        }
        CharacterParams p;
        p.Radius = params->radius;
        p.HalfHeight = params->half_height;
        p.MaxSlopeDegrees = params->max_slope_degrees;
        p.StepHeight = params->step_height;
        p.Mass = params->mass;
        p.MaxStrength = params->max_strength;
        p.GravityFactor = params->gravity_factor;

        const int32_t handle = world->NextCharacter++;
        JPH::Ref<JPH::CharacterVirtual> character =
            CreateCharacter(*world->World, ToJolt(position), p, static_cast<JPH::uint64>(handle));
        world->Characters.emplace(handle, CharacterRecord{std::move(character), p});
        return handle;
    }

    void haki_character_remove(HakiWorld *world, int32_t character)
    {
        if (world)
        {
            world->Characters.erase(character);
        }
    }

    void haki_character_set_position(HakiWorld *world, int32_t character, HakiVec3 position)
    {
        if (!world)
        {
            return;
        }
        const auto found = world->Characters.find(character);
        if (found == world->Characters.end())
        {
            return;
        }
        JPH::CharacterVirtual &c = *found->second.Character;
        c.SetPosition(ToJolt(position));
        c.SetLinearVelocity(JPH::Vec3::sZero());
    }

    int32_t haki_character_state(HakiWorld *world, int32_t character, HakiCharacterState *out)
    {
        if (!world || !out)
        {
            return 0;
        }
        const auto found = world->Characters.find(character);
        if (found == world->Characters.end())
        {
            return 0;
        }
        const JPH::CharacterVirtual &c = *found->second.Character;
        const bool grounded = c.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
        out->position = ToHaki(c.GetPosition());
        out->velocity = ToHaki(c.GetLinearVelocity());
        out->ground_normal = grounded ? ToHaki(c.GetGroundNormal()) : HakiVec3{0.0f, 1.0f, 0.0f};
        out->grounded = grounded ? 1 : 0;

        // Grass: does the character's capsule overlap any grass sensor right now?
        int32_t overlaps = 0;
        if (!world->GrassBodies.empty())
        {
            JPH::CollideShapeSettings settings;
            JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
            const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter(world->ObjectVsBroadPhase,
                                                                     ToObjectLayer(PhysicsLayer::Character));
            const SingleLayerFilter triggers(PhysicsLayer::Trigger);
            const TagBodyFilter grass(world->GrassBodies);
            world->World->GetNarrowPhaseQuery().CollideShape(
                c.GetShape(), JPH::Vec3::sOne(), c.GetCenterOfMassTransform(), settings, c.GetPosition(), collector,
                broadPhaseFilter, triggers, grass);
            std::unordered_set<JPH::uint32> distinct;
            for (const JPH::CollideShapeResult &hit : collector.mHits)
            {
                distinct.insert(hit.mBodyID2.GetIndexAndSequenceNumber());
            }
            overlaps = static_cast<int32_t>(distinct.size());
        }
        out->grass_overlaps = overlaps;
        return 1;
    }

    int32_t haki_world_step(HakiWorld *world, float delta_time, const HakiCharacterInput *inputs, uint32_t count)
    {
        if (!world || !(delta_time > 0.0f))
        {
            return 0;
        }
        std::unordered_map<int32_t, const HakiCharacterInput *> byCharacter;
        for (uint32_t i = 0; inputs && i < count; ++i)
        {
            byCharacter[inputs[i].character] = &inputs[i];
        }

        // Same order as the client: characters first, then the world.
        const JPH::Vec3 gravity = world->World->GetGravity();
        for (auto &[handle, record] : world->Characters)
        {
            const auto input = byCharacter.find(handle);
            const float vx = input != byCharacter.end() ? input->second->velocity_x : 0.0f;
            const float vz = input != byCharacter.end() ? input->second->velocity_z : 0.0f;
            StepCharacter(*record.Character, record.Params, vx, vz, gravity, delta_time, world->ObjectVsBroadPhase,
                          world->ObjectPairs, *world->TempAllocator);
        }

        const JPH::EPhysicsUpdateError error =
            world->World->Update(delta_time, 1, world->TempAllocator.get(), world->JobSystem.get());
        return static_cast<int32_t>(error);
    }
} // extern "C"
