// Collision layers and filters for server worlds.
//
// Copied from the engine so the server collides exactly like the client:
//   src/Haki/Physics/PhysicsTypes.h   (PhysicsLayer)
//   src/Haki/Physics/PhysicsLayers.h/.cpp (matrix, broad-phase interface, filters)
// Keep in sync when the engine's layer rules change.
#pragma once

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <cstdint>

namespace HakiServer
{
enum class PhysicsLayer : std::uint8_t
{
    Static,
    Dynamic,
    Character,
    Trigger,
    Count
};

namespace BroadPhaseLayers
{
inline constexpr JPH::BroadPhaseLayer NonMoving{0};
inline constexpr JPH::BroadPhaseLayer Moving{1};
inline constexpr JPH::uint Count = 2;
} // namespace BroadPhaseLayers

inline JPH::ObjectLayer ToObjectLayer(PhysicsLayer layer)
{
    return static_cast<JPH::ObjectLayer>(layer);
}
inline PhysicsLayer ToPhysicsLayer(JPH::ObjectLayer layer)
{
    return static_cast<PhysicsLayer>(layer);
}

bool ShouldLayersCollide(PhysicsLayer first, PhysicsLayer second);

class BroadPhaseLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface
{
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::Count; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override;
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char *GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override;
#endif
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhaseLayer) const override;
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer first, JPH::ObjectLayer second) const override;
};

// Restricts a query to one layer (used for the grass overlap test).
class SingleLayerFilter final : public JPH::ObjectLayerFilter
{
public:
    explicit SingleLayerFilter(PhysicsLayer layer) : layer_(layer) {}
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return ToPhysicsLayer(layer) == layer_; }

private:
    PhysicsLayer layer_;
};
} // namespace HakiServer
