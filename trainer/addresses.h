#pragma once

#include <vector>
#include <cstdint>

struct Address
{
    const char* name;
    uintptr_t baseOffset;
    std::vector<unsigned int> offsets;
    const char* type;
};

namespace GameAddresses
{
    /*
    // LEGACY ACTORMANAGER LOCATOR - BROKEN AFTER RAVENFIELD UPDATE.
    //
    // This used to resolve ActorManager through UnityPlayer.dll.
    // The ActorManager object itself and its fields are still valid,
    // but this pointer chain no longer reaches it.
    //
    // const Address ACTOR_MANAGER = {
    //     "Actor Manager",
    //     0x01A6D6A0,
    //     { 0x120, 0x48, 0x60, 0x178, 0xA80 },
    //     "pointer"
    // };
    */

    // Player Object + 0x128.
    const Address HEALTH = {
        "Health",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0x128 },
        "float"
    };

    // Player Object + 0x130 stores the Actor's current balance.
    const Address BALANCE = {
        "Balance",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0x130 },
        "float"
    };

    // Player Object + 0x134 stores the Actor's maximum balance.
    const Address MAX_BALANCE = {
        "Max Balance",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0x134 },
        "float"
    };

    // Player Object + 0xA0 -> Weapon Object + 0x14C.
    const Address AMMO = {
        "Ammo",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0xA0, 0x14C },
        "int"
    };

    // Player Object + 0xA0 -> Weapon Object + 0x1F8.
    const Address AMMO_RESERVE = {
        "Ammo Reserve",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0xA0, 0x1F8 },
        "int"
    };

    // This resolves the address of Actor.activeWeapon at Player Object + 0xA0.
    //
    // ResolveAddress returns the address of this pointer field, so main.cpp
    // performs one final pointer read to obtain the current Weapon object.
    const Address ACTIVE_WEAPON_FIELD = {
        "Active Weapon Field",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0xA0 },
        "pointer"
    };

    // Separate chain that remains independent of the Player Object chain.
    const Address Y_AXIS = {
        "Y-Axis",
        0x019EA110,
        { 0x10, 0x60, 0x0, 0x60, 0x0, 0x1FC },
        "float"
    };

    // Legacy direct runtime-spread address.
    //
    // No Recoil now accesses this same Weapon + 0x1A0 field through
    // the current Weapon object so each weapon can be restored separately.
    const Address GUN_SPREAD = {
        "Gun Spread",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0xA0, 0x1A0 },
        "float"
    };

    // Player Object + 0xA0 -> Weapon Object + 0x1B4.
    const Address NO_OVERHEAT = {
        "No OverHeat",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0xA0, 0x1B4 },
        "float"
    };

    // Player Object + 0x2A3.
    const Address IGNORE_PLAYER = {
        "Ignore Player",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0x2A3 },
        "bool"
    };

    // Player Object + 0xA0 -> Weapon Object + 0x138.
    const Address WALK_BOB_MULTI = {
        "Walk Bob Multi",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0xA0, 0x138 },
        "float"
    };

    // Player Object + 0xA0 -> Weapon Object + 0x13C.
    const Address SPRINT_BOB_MULTI = {
        "Sprint Bob Multi",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0xA0, 0x13C },
        "float"
    };

    // Player Object + 0xA0 -> Weapon Object + 0x140.
    const Address PRONE_BOB_MULTI = {
        "Prone Bob Multi",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0xA0, 0x140 },
        "float"
    };

    // Player Object + 0x360.
    const Address SPEED_MULTI = {
        "Speed Multi",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0x360 },
        "float"
    };

    // Player cached X coordinate.
    const Address POSITION_X = {
        "Position X",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0x2EC },
        "float"
    };

    // Player cached Y coordinate.
    const Address POSITION_Y = {
        "Position Y",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0x2F0 },
        "float"
    };

    // Player cached Z coordinate.
    const Address POSITION_Z = {
        "Position Z",
        0x01A6D6A0,
        { 0x128, 0x48, 0x60, 0x178, 0x20, 0x2F4 },
        "float"
    };
}


// These offsets are relative to already-resolved Ravenfield game objects.
namespace GameOffsets
{
    // ActorManager + 0x100 points to the managed List<Actor>.
    inline constexpr uintptr_t ACTOR_MANAGER_ACTORS = 0x100;

    // ActorManager + 0x110 points to the local player's Actor.
    inline constexpr uintptr_t ACTOR_MANAGER_PLAYER = 0x110;

    // List<T> + 0x10 points to its managed backing array.
    inline constexpr uintptr_t LIST_ITEMS = 0x10;

    // List<T> + 0x18 stores the number of valid entries.
    inline constexpr uintptr_t LIST_SIZE = 0x18;

    // Managed arrays store their 64-bit length at +0x18.
    inline constexpr uintptr_t MANAGED_ARRAY_LENGTH = 0x18;

    // Managed reference arrays begin their first element at +0x20.
    inline constexpr uintptr_t MANAGED_ARRAY_FIRST_ELEMENT = 0x20;

    // Actor + 0x18 stores the Actor's team.
    inline constexpr uintptr_t ACTOR_TEAM = 0x18;

    // Actor + 0x20 points to the Actor's controller.
    inline constexpr uintptr_t ACTOR_CONTROLLER = 0x20;

    // Actor + 0xF8 points to Transform[] animatedBones.
    inline constexpr uintptr_t ACTOR_ANIMATED_BONES = 0xF8;

    // Actor + 0x128 stores the Actor's health.
    inline constexpr uintptr_t ACTOR_HEALTH = 0x128;

    // Actor + 0x2EC stores cachedPosition as a Vector3.
    inline constexpr uintptr_t ACTOR_CACHED_POSITION = 0x2EC;

    // Actor + 0x28 points to the Actor's ActiveRaggy ragdoll controller.
    inline constexpr uintptr_t ACTOR_RAGDOLL = 0x28;

    // Actor + 0x100 points to Transform[] ragdollBones.
    //
    // While an Actor is knocked down (or getting back up), the visible body
    // follows these ragdoll physics bones instead of animatedBones. When the
    // Actor is not ragdolled these bones are stale and must not be used.
    inline constexpr uintptr_t ACTOR_RAGDOLL_BONES = 0x100;

    // ActiveRaggy + 0xB0 stores its State enum.
    //
    // 0 = animated. Any other value means Ravenfield is rendering the ragdoll
    // transforms (ActiveRaggy.IsRenderingRagdollTransforms() is "state != 0").
    inline constexpr uintptr_t ACTIVE_RAGGY_STATE = 0xB0;
    inline constexpr int ACTIVE_RAGGY_STATE_ANIMATED = 0;

    // Actor + 0x120 stores teamActorIndex, the Actor's index within its own team.
    // It is the row/column index used by ActorManager's visibility matrix.
    inline constexpr uintptr_t ACTOR_TEAM_ACTOR_INDEX = 0x120;

    // Actor + 0x138 stores the Actor's "dead" flag.
    inline constexpr uintptr_t ACTOR_DEAD = 0x138;

    // ActorManager + 0x150 points to bool[,] actorsCanSeeEachOther.
    //
    // Ravenfield's own AI line-of-sight table. Rows are team 0 Actors and
    // columns are team 1 Actors, both indexed by teamActorIndex. The game
    // refreshes it continuously with Physics.Linecast between the two Actors'
    // eye positions, and stores false for any pair containing a dead Actor.
    inline constexpr uintptr_t ACTOR_MANAGER_VISIBILITY_MATRIX = 0x150;

    // ActorManager + 0x170 points to float[,] actorsDistance, using the same
    // row/column order as the visibility matrix. Not currently used.
    inline constexpr uintptr_t ACTOR_MANAGER_DISTANCE_MATRIX = 0x170;

    // The visibility matrix stores team 0 on its rows and team 1 on its columns.
    // Any other team value is not part of the matrix.
    inline constexpr int VISIBILITY_MATRIX_ROW_TEAM = 0;
    inline constexpr int VISIBILITY_MATRIX_COLUMN_TEAM = 1;

    // Managed multidimensional arrays (such as bool[,]) use this layout:
    //
    // array + 0x10 = pointer to the per-dimension bounds
    // array + 0x18 = total element count
    // array + 0x20 = first element, stored row-major
    inline constexpr uintptr_t MANAGED_2D_ARRAY_BOUNDS = 0x10;
    inline constexpr uintptr_t MANAGED_2D_ARRAY_TOTAL_LENGTH = 0x18;
    inline constexpr uintptr_t MANAGED_2D_ARRAY_DATA = 0x20;

    // Each dimension's bounds entry is a uint32 length followed by an
    // int32 lower bound, so dimension 1 begins 8 bytes after dimension 0.
    inline constexpr uintptr_t MANAGED_2D_ARRAY_BOUND_DIM0_LENGTH = 0x00;
    inline constexpr uintptr_t MANAGED_2D_ARRAY_BOUND_DIM0_LOWER_BOUND = 0x04;
    inline constexpr uintptr_t MANAGED_2D_ARRAY_BOUND_DIM1_LENGTH = 0x08;
    inline constexpr uintptr_t MANAGED_2D_ARRAY_BOUND_DIM1_LOWER_BOUND = 0x0C;

    // Controller + 0x40 points to fpParent.
    inline constexpr uintptr_t CONTROLLER_FP_PARENT = 0x40;

    // Controller + 0x120 stores the active camera WorldToLocal Matrix4x4 inline.
    inline constexpr uintptr_t CONTROLLER_WORLD_TO_LOCAL = 0x120;

    // Controller + 0x160 stores the active camera LocalToWorld Matrix4x4 inline.
    inline constexpr uintptr_t CONTROLLER_LOCAL_TO_WORLD = 0x160;

    // fpParent + 0xF4 stores the current ADS interpolation ratio.
    inline constexpr uintptr_t FP_PARENT_FOV_RATIO = 0xF4;

    // fpParent + 0x104 stores the normal hip-fire FOV.
    inline constexpr uintptr_t FP_PARENT_NORMAL_FOV = 0x104;

    // fpParent + 0x108 stores the weapon's fully zoomed ADS FOV.
    inline constexpr uintptr_t FP_PARENT_ZOOM_FOV = 0x108;

    // Weapon + 0x40 points to the Weapon.Configuration object.
    inline constexpr uintptr_t WEAPON_CONFIGURATION = 0x40;

    // Weapon + 0x1A0 is the runtime spread field used by the old No Gun Spread feature.
    inline constexpr uintptr_t WEAPON_RUNTIME_SPREAD = 0x1A0;

    // The following fields are relative to Weapon.Configuration.
    inline constexpr uintptr_t RECOIL_KICKBACK = 0xC0;
    inline constexpr uintptr_t RECOIL_RANDOM_KICK = 0xC4;
    inline constexpr uintptr_t RECOIL_SPREAD = 0xC8;
    inline constexpr uintptr_t RECOIL_FOLLOWUP_SPREAD_GAIN = 0xCC;
    inline constexpr uintptr_t RECOIL_FOLLOWUP_MAX_SPREAD_HIP = 0xD0;
    inline constexpr uintptr_t RECOIL_FOLLOWUP_MAX_SPREAD_AIM = 0xD4;
    inline constexpr uintptr_t RECOIL_FOLLOWUP_SPREAD_STAY_TIME = 0xD8;
    inline constexpr uintptr_t RECOIL_FOLLOWUP_SPREAD_DISSIPATE_TIME = 0xDC;
    inline constexpr uintptr_t RECOIL_SNAP_MAGNITUDE = 0xE0;
    inline constexpr uintptr_t RECOIL_SNAP_DURATION = 0xE4;
    inline constexpr uintptr_t RECOIL_SNAP_FREQUENCY = 0xE8;
    inline constexpr uintptr_t RECOIL_RATTLE_MAGNITUDE = 0xEC;
    inline constexpr uintptr_t RECOIL_RATTLE_DURATION = 0xF0;
    inline constexpr uintptr_t RECOIL_RATTLE_FREQUENCY = 0xF4;
    inline constexpr uintptr_t RECOIL_KICKBACK_PRONE_MULTIPLIER = 0xF8;
    inline constexpr uintptr_t RECOIL_SPREAD_PRONE_MULTIPLIER = 0xFC;
    inline constexpr uintptr_t RECOIL_FOLLOWUP_SPREAD_PRONE_MULTIPLIER = 0x100;
    inline constexpr uintptr_t RECOIL_SNAP_PRONE_MULTIPLIER = 0x104;
}


// These offsets describe Unity's managed Transform wrapper and the
// corresponding native Transform hierarchy used by Ravenfield EA40.
namespace UnityTransformOffsets
{
    // UnityEngine.Object +0x10 stores m_CachedPtr.
    inline constexpr uintptr_t OBJECT_CACHED_PTR = 0x10;

    // Native Transform +0x28 points back to its managed Transform wrapper.
    inline constexpr uintptr_t NATIVE_MANAGED_BACK_POINTER = 0x28;

    // Native Transform +0x38 points to the Transform hierarchy.
    inline constexpr uintptr_t NATIVE_HIERARCHY = 0x38;

    // Native Transform +0x40 stores the Transform's signed hierarchy index.
    inline constexpr uintptr_t NATIVE_INDEX = 0x40;

    // Hierarchy +0x10 is a uint32 upper bound for valid Transform indices.
    inline constexpr uintptr_t HIERARCHY_UPPER_BOUND = 0x10;

    // Hierarchy +0x18 points to the 0x30-byte local TRS entries.
    inline constexpr uintptr_t HIERARCHY_TRS_ARRAY = 0x18;

    // Hierarchy +0x20 points to signed int32 parent indices.
    inline constexpr uintptr_t HIERARCHY_PARENT_ARRAY = 0x20;

    // Hierarchy +0x30 points to native Transform pointers indexed by hierarchy index.
    inline constexpr uintptr_t HIERARCHY_NATIVE_TRANSFORM_ARRAY = 0x30;

    // Each local Transform TRS entry occupies 0x30 bytes.
    inline constexpr uintptr_t TRS_STRIDE = 0x30;

    // Translation begins at +0x00 inside each TRS entry.
    inline constexpr uintptr_t TRS_POSITION = 0x00;

    // Quaternion rotation begins at +0x10 in x, y, z, w order.
    inline constexpr uintptr_t TRS_ROTATION = 0x10;

    // Local scale begins at +0x20.
    inline constexpr uintptr_t TRS_SCALE = 0x20;
}


// These are the validated indices inside Actor.animatedBones.
namespace RavenfieldBoneIndices
{
    // Bone.004 is the live animated head.
    //
    // Index 3 is also the head in Actor.ragdollBones: its Transform is the
    // one Actor.headRigidbody is attached to.
    inline constexpr std::uint64_t HEAD = 3;
}


// No Damage Flinch.
//
// FpsActorController.ReceivedDamage(bool, float damage, float balanceDamage, ...)
// only shakes the camera/viewmodel when:
//
//     balanceDamage > 5.0f  ->  PlayerFpParent.ApplyScreenshake(...)
//     damage        > 5.0f  ->  PlayerFpParent.KickCamera(...)
//
// Both 5.0f thresholds live in the JIT-compiled method's constant pool.
// Replacing them with FLT_MAX skips both calls while the rest of
// ReceivedDamage (damage, balance, hit indicator) still runs.
//
// ReceivedDamage is JIT-compiled the first time the local player is hurt,
// so these signatures do not exist in memory until then.
namespace DamageFlinchSignatures
{
    // movss xmm0,[rbp-150] (balanceDamage)
    // cvtss2sd xmm0,xmm0
    // movss xmm1,[rip+disp32]   <- 5.0f threshold
    // cvtss2sd xmm1,xmm1
    // comisd xmm1,xmm0
    // jp  skip
    // jae skip
    // mov rax,[rsi+40]          (controller.fpParent)
    inline constexpr const char* BALANCE_GATE =
        "F3 0F 10 85 B0 FE FF FF F3 0F 5A C0 F3 0F 10 0D ?? ?? ?? ?? "
        "F3 0F 5A C9 66 0F 2F C8 0F 8A ?? ?? ?? ?? 0F 83 ?? ?? ?? ?? 48 8B 46 40";

    // Same layout, but loads damage from [rbp-148].
    inline constexpr const char* DAMAGE_GATE =
        "F3 0F 10 85 B8 FE FF FF F3 0F 5A C0 F3 0F 10 0D ?? ?? ?? ?? "
        "F3 0F 5A C9 66 0F 2F C8 0F 8A ?? ?? ?? ?? 0F 83 ?? ?? ?? ?? 48 8B 46 40";

    // The RIP-relative "movss xmm1,[rip+disp32]" begins 0x0C bytes into each match.
    inline constexpr uintptr_t MOVSS_OFFSET = 0x0C;

    // disp32 begins 4 bytes into the 8-byte movss instruction.
    inline constexpr uintptr_t DISP32_OFFSET = 0x04;

    inline constexpr uintptr_t MOVSS_LENGTH = 0x08;

    // The damage gate always follows the balance gate by exactly this many bytes.
    inline constexpr uintptr_t DAMAGE_GATE_AFTER_BALANCE_GATE = 0xBB;

    // The constant pool sits shortly after the method's code. A resolved
    // literal outside this window means the match is not the expected method.
    inline constexpr uintptr_t MAX_LITERAL_DISTANCE = 0x4000;

    // 5.0f, the game's normal threshold.
    inline constexpr unsigned char NORMAL_BYTES[4] = { 0x00, 0x00, 0xA0, 0x40 };

    // FLT_MAX, which no real damage value can exceed.
    inline constexpr unsigned char DISABLED_BYTES[4] = { 0xFF, 0xFF, 0x7F, 0x7F };
}


// Centered Aim.
//
// The player's bullets fire along the weapon muzzle's forward direction, and two
// first-person effects rotate the weapon away from the camera's center:
//
// 1. Pitch tilt. PlayerFpParent.LateUpdate does:
//
//        extraPitch = MoveTowards(extraPitch, aiming ? 0 : 0.1f, deltaTime)
//        weaponParent.localEulerAngles.x = DeltaAngle(0, cameraPitch) * extraPitch
//
//    so at hip fire the weapon points an extra 10% of the camera pitch away
//    (about 8.7 degrees when looking fully up or down). Patching the 0.1f
//    hip-fire target literal to 0.0f gives hip fire the same "no extra pitch"
//    behavior that ADS already has.
//
// 2. Look sway. Mouse movement adds velocity to PlayerFpParent.rotationSpring,
//    whose position rotates the arms and weapon (up to ~15 degrees during fast
//    flicks). Spring.Update clamps position between its min and max limits every
//    update, so setting both limits to zero pins the sway at zero.
namespace CenteredAimSignatures
{
    // Inside the compiled PlayerFpParent.LateUpdate:
    //
    // movss    xmm0,[rsi+114]       (this.extraPitch)
    // cvtss2sd xmm0,xmm0
    // movzx    eax,byte ptr [rsi+FC] (this.aiming)
    // mov      [rbp-....],rsi
    // movsd    [rbp-....],xmm0
    // test     eax,eax
    // jne      aimingTarget          (aiming -> target 0)
    // movsd    xmm1,[rbp-....]
    // movss    xmm0,[rip+disp32]     <- 0.1f hip-fire target
    // cvtss2sd xmm0,xmm0
    //
    // Live verification: this literal is read by exactly one instruction in
    // LateUpdate (this one), and the signature is unique in executable memory.
    inline constexpr const char* EXTRA_PITCH_TARGET =
        "F3 0F 10 86 14 01 00 00 F3 0F 5A C0 0F B6 86 FC 00 00 00 "
        "48 89 B5 ?? ?? ?? ?? F2 0F 11 85 ?? ?? ?? ?? 85 C0 "
        "0F 85 ?? ?? ?? ?? F2 0F 10 8D ?? ?? ?? ?? "
        "F3 0F 10 05 ?? ?? ?? ?? F3 0F 5A C0";

    // The RIP-relative "movss xmm0,[rip+disp32]" begins 0x32 bytes into the match.
    inline constexpr uintptr_t MOVSS_OFFSET = 0x32;

    // disp32 begins 4 bytes into the 8-byte movss instruction.
    inline constexpr uintptr_t DISP32_OFFSET = 0x04;

    inline constexpr uintptr_t MOVSS_LENGTH = 0x08;

    // The constant pool follows LateUpdate's code (the live literal sits 0xB55
    // bytes past the match). Anything outside this window is rejected.
    inline constexpr uintptr_t MAX_LITERAL_DISTANCE = 0x4000;

    // 0.1f, the game's hip-fire extraPitch target.
    inline constexpr unsigned char NORMAL_BYTES[4] = { 0xCD, 0xCC, 0xCC, 0x3D };

    // 0.0f, the same target ADS uses.
    inline constexpr unsigned char CENTERED_BYTES[4] = { 0x00, 0x00, 0x00, 0x00 };
}

namespace CenteredAimOffsets
{
    // PlayerFpParent + 0x58 points back to its Actor. Used to validate fpParent.
    inline constexpr uintptr_t FP_PARENT_ACTOR = 0x58;

    // PlayerFpParent + 0x68 points to the rotationSpring (a managed Spring object).
    inline constexpr uintptr_t FP_PARENT_ROTATION_SPRING = 0x68;

    // Spring + 0x30 = Vector3 min, Spring + 0x3C = Vector3 max.
    // These six floats are contiguous.
    inline constexpr uintptr_t SPRING_LIMITS = 0x30;

    // The game's rotationSpring limits are (-15,-15,-15) to (15,15,15).
    inline constexpr float DEFAULT_ROTATION_SPRING_LIMIT = 15.0f;
}


// These offsets describe the Mono runtime structures used to locate
// ActorManager.instance without relying on the old UnityPlayer pointer chain.
namespace MonoOffsets
{
    // MonoDomain + 0xE0 points to the GPtrArray containing MonoVTable pointers.
    inline constexpr uintptr_t DOMAIN_VTABLE_ARRAY = 0xE0;

    // GPtrArray layout.
    inline constexpr uintptr_t GPTR_ARRAY_DATA = 0x00;
    inline constexpr uintptr_t GPTR_ARRAY_LENGTH = 0x08;

    // MonoVTable + 0x00 points to the corresponding MonoClass.
    inline constexpr uintptr_t VTABLE_CLASS = 0x00;

    // MonoVTable + 0x10 points back to the MonoDomain.
    // This can be used as a sanity check when scanning vtables.
    inline constexpr uintptr_t VTABLE_DOMAIN = 0x10;

    // In the current Mono build, ActorManager's static data is at vtable + 0x60.
    inline constexpr uintptr_t VTABLE_STATIC_DATA = 0x60;

    // MonoClass + 0x48 points to the class name string.
    inline constexpr uintptr_t CLASS_NAME = 0x48;

    // MonoClass + 0x50 points to the namespace string.
    inline constexpr uintptr_t CLASS_NAMESPACE = 0x50;

    // MonoClass + 0x98 points to its MonoClassField table.
    inline constexpr uintptr_t CLASS_FIELDS = 0x98;

    // MonoClass + 0xD0 points to runtime information.
    inline constexpr uintptr_t CLASS_RUNTIME_INFO = 0xD0;

    // MonoClassField entries are 0x20 bytes each.
    inline constexpr uintptr_t CLASS_FIELD_SIZE = 0x20;

    // MonoClassField + 0x08 points to the field's name.
    inline constexpr uintptr_t CLASS_FIELD_NAME = 0x08;

    // MonoClassField + 0x10 points back to the parent class.
    inline constexpr uintptr_t CLASS_FIELD_PARENT = 0x10;

    // MonoClassField + 0x18 stores the field/static-data offset.
    inline constexpr uintptr_t CLASS_FIELD_OFFSET = 0x18;

    // ActorManager.instance is confirmed by Mono metadata to occupy
    // static-data offset 0x0 in this Ravenfield build.
    inline constexpr uintptr_t ACTOR_MANAGER_INSTANCE = 0x00;
}