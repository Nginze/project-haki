/* C interface between the Go server and Jolt. Plain C types only; no exceptions cross it.
 *
 * Coordinates are the engine's: metres, Y up (the scene JSON frame). One world per game session.
 * A world must only be used by one thread at a time (the session's tick loop).
 */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct HakiWorld HakiWorld;

    typedef struct
    {
        float x, y, z;
    } HakiVec3;

    typedef struct
    {
        float x, y, z, w;
    } HakiQuat;

    /* PhysicsLayer values, as in the engine. */
    enum
    {
        HAKI_LAYER_STATIC = 0,
        HAKI_LAYER_DYNAMIC = 1,
        HAKI_LAYER_CHARACTER = 2,
        HAKI_LAYER_TRIGGER = 3
    };

    /* Collider shapes, as in the engine. */
    enum
    {
        HAKI_SHAPE_BOX = 0,
        HAKI_SHAPE_SPHERE = 1,
        HAKI_SHAPE_CAPSULE = 2
    };

    /* Body tags the server cares about. */
    enum
    {
        HAKI_TAG_NONE = 0,
        HAKI_TAG_GRASS = 1
    };

    /* A static body from the scene JSON: transform + collider + rigidBody fields. */
    typedef struct
    {
        HakiVec3 position;
        HakiQuat rotation;
        HakiVec3 scale;
        int32_t shape;
        HakiVec3 half_extents;
        float radius;
        float half_height;
        HakiVec3 offset;
        float friction;
        float restitution;
        int32_t layer;
        int32_t is_sensor;
        int32_t tag;
    } HakiStaticBody;

    /* characterController fields. */
    typedef struct
    {
        float radius;
        float half_height;
        float max_slope_degrees;
        float step_height;
        float mass;
        float max_strength;
        float gravity_factor;
    } HakiCharacterParams;

    typedef struct
    {
        int32_t character;
        float velocity_x; /* desired horizontal velocity, m/s */
        float velocity_z;
    } HakiCharacterInput;

    typedef struct
    {
        HakiVec3 position; /* feet */
        HakiVec3 velocity;
        HakiVec3 ground_normal;
        int32_t grounded;
        int32_t grass_overlaps; /* grass sensors the character's capsule overlaps */
    } HakiCharacterState;

    /* Process-wide setup. Returns 0 on success. */
    int32_t haki_physics_init(void);
    void haki_physics_shutdown(void);
    /* JPH_VERSION_ID of the Jolt library this was built with. */
    uint32_t haki_physics_jolt_version(void);

    HakiWorld *haki_world_create(HakiVec3 gravity, uint32_t max_bodies);
    void haki_world_destroy(HakiWorld *world);

    /* Returns the Jolt body ID, or 0xffffffff if the body limit was reached. */
    uint32_t haki_world_add_static(HakiWorld *world, const HakiStaticBody *body);
    /* Call once after adding the map's static bodies. */
    void haki_world_finalize(HakiWorld *world);
    uint32_t haki_world_body_count(HakiWorld *world);

    /* Returns a character handle (>= 0), or -1. */
    int32_t haki_character_create(HakiWorld *world, HakiVec3 position, const HakiCharacterParams *params);
    void haki_character_remove(HakiWorld *world, int32_t character);
    /* Teleport (spawn, respawn); clears velocity. */
    void haki_character_set_position(HakiWorld *world, int32_t character, HakiVec3 position);
    /* Returns 0 if the character doesn't exist. */
    int32_t haki_character_state(HakiWorld *world, int32_t character, HakiCharacterState *out);

    /* One fixed tick: moves every character (missing inputs mean "stand still"), then steps the
     * world. Returns Jolt's EPhysicsUpdateError flags (0 = fine). */
    int32_t haki_world_step(HakiWorld *world, float delta_time, const HakiCharacterInput *inputs, uint32_t count);

#ifdef __cplusplus
}
#endif
