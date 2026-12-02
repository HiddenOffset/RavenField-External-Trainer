#include "esp.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

#include "addresses.h"
#include "mem.h"

namespace
{
    // This can be enabled temporarily if we need to inspect ESP values in the console.
    constexpr bool kEspDebug = false;

    // Positive camera-space Z is treated as forward.
    constexpr float kCameraForwardSign = 1.0f;

    // This prevents projection extremely close to the camera plane.
    constexpr float kMinimumDepth = 0.01f;

    // This value is used to convert degrees into radians.
    constexpr float kPi = 3.14159265358979323846f;

    // Only enemies inside this many pixels from the crosshair are eligible for aim assist.
    constexpr float kAimbotFovRadius = 150.0f;

    // This prevents corrupt Transform data from creating an extremely deep loop.
    constexpr int kMaximumTransformDepth = 64;

    // A normal animatedBones array contains only 13 elements.
    // This larger limit simply rejects obviously corrupt managed-array lengths.
    constexpr std::uint64_t kMaximumManagedBoneCount = 4096;

    // This prevents corrupt hierarchy indices from causing huge allocations.
    constexpr int kMaximumTransformIndex = 8192;

    // World coordinates beyond this are treated as corrupt data.
    constexpr float kMaximumWorldCoordinate = 100000.0f;

    // Claude verified unit quaternions in the live hierarchy.
    // These bounds allow a little floating-point variation.
    constexpr float kMinimumQuaternionNormSquared = 0.81f;
    constexpr float kMaximumQuaternionNormSquared = 1.21f;

    static_assert(
        sizeof(uintptr_t) == 8,
        "The Ravenfield EA40 trainer expects a 64-bit build.");

    // This represents the portion of the Mono array beginning at +0x18.
    //
    // +0x18 = uint64 array length
    // +0x20 = element 0
    // +0x28 = element 1
    // +0x30 = element 2
    // +0x38 = element 3, which is the Head Transform
    struct HeadArraySlice
    {
        std::uint64_t length = 0;
        uintptr_t elements[4]{};
    };

    static_assert(
        sizeof(HeadArraySlice) == 0x28,
        "HeadArraySlice must match the verified Mono array layout.");

#pragma pack(push, 1)

    // This represents native Transform memory beginning at +0x28.
    struct NativeTransformSlice
    {
        // Native Transform +0x28 points back to the managed Transform.
        uintptr_t managedBackPointer = 0;

        // +0x30 is not needed for the head calculation.
        std::uint8_t unknown30[8]{};

        // Native Transform +0x38 points to the hierarchy.
        uintptr_t hierarchy = 0;

        // Native Transform +0x40 stores the signed hierarchy index.
        std::int32_t index = -1;
    };

    // This represents Transform hierarchy memory beginning at +0x10.
    struct TransformHierarchySlice
    {
        // +0x10 is an upper bound for valid indices.
        std::uint32_t upperBound = 0;

        // +0x14 is currently unknown and is intentionally unused.
        std::uint32_t unknown14 = 0;

        // +0x18 points to the local TRS array.
        uintptr_t trsArray = 0;

        // +0x20 points to signed int32 parent indices.
        uintptr_t parentArray = 0;

        // +0x28 is not required for world-position calculation.
        uintptr_t unknown28 = 0;

        // +0x30 points to native Transform pointers indexed by hierarchy index.
        uintptr_t nativeTransformArray = 0;
    };

#pragma pack(pop)

    static_assert(
        sizeof(NativeTransformSlice) == 0x1C,
        "NativeTransformSlice must match the verified native Transform layout.");

    static_assert(
        sizeof(TransformHierarchySlice) == 0x28,
        "TransformHierarchySlice must match the verified hierarchy layout.");

    // Each local Transform entry occupies exactly 0x30 bytes.
    struct TransformTrsEntry
    {
        // +0x00
        float positionX = 0.0f;
        float positionY = 0.0f;
        float positionZ = 0.0f;

        // +0x0C
        float positionPadding = 0.0f;

        // +0x10, quaternion order is x, y, z, w.
        float rotationX = 0.0f;
        float rotationY = 0.0f;
        float rotationZ = 0.0f;
        float rotationW = 1.0f;

        // +0x20
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float scaleZ = 1.0f;

        // +0x2C
        float scalePadding = 0.0f;
    };

    static_assert(
        sizeof(TransformTrsEntry) == 0x30,
        "TransformTrsEntry must remain exactly 0x30 bytes.");

    // This copies a contiguous block from Ravenfield and verifies that every
    // requested byte was read.
    bool ReadRemoteBuffer(
        HANDLE hProcess,
        uintptr_t address,
        void* destination,
        SIZE_T size)
    {
        if (hProcess == nullptr ||
            address == 0 ||
            destination == nullptr ||
            size == 0)
        {
            return false;
        }

        SIZE_T bytesRead = 0;

        const BOOL succeeded =
            ReadProcessMemory(
                hProcess,
                reinterpret_cast<LPCVOID>(address),
                destination,
                size,
                &bytesRead);

        return succeeded != FALSE &&
            bytesRead == size;
    }

    // This checks that every component of a Vec3 contains a real finite number.
    bool IsFiniteVec3(
        const Vec3& value)
    {
        return std::isfinite(value.x) &&
            std::isfinite(value.y) &&
            std::isfinite(value.z);
    }

    // This calculates a standard three-dimensional cross product.
    Vec3 CrossProduct(
        const Vec3& a,
        const Vec3& b)
    {
        Vec3 result{};

        result.x =
            a.y * b.z -
            a.z * b.y;

        result.y =
            a.z * b.x -
            a.x * b.z;

        result.z =
            a.x * b.y -
            a.y * b.x;

        return result;
    }

    // This validates the Transform data before it is used in the hierarchy math.
    bool IsValidTrsEntry(
        const TransformTrsEntry& entry)
    {
        if (!std::isfinite(entry.positionX) ||
            !std::isfinite(entry.positionY) ||
            !std::isfinite(entry.positionZ) ||
            !std::isfinite(entry.rotationX) ||
            !std::isfinite(entry.rotationY) ||
            !std::isfinite(entry.rotationZ) ||
            !std::isfinite(entry.rotationW) ||
            !std::isfinite(entry.scaleX) ||
            !std::isfinite(entry.scaleY) ||
            !std::isfinite(entry.scaleZ))
        {
            return false;
        }

        const float quaternionNormSquared =
            entry.rotationX * entry.rotationX +
            entry.rotationY * entry.rotationY +
            entry.rotationZ * entry.rotationZ +
            entry.rotationW * entry.rotationW;

        if (!std::isfinite(quaternionNormSquared) ||
            quaternionNormSquared < kMinimumQuaternionNormSquared ||
            quaternionNormSquared > kMaximumQuaternionNormSquared)
        {
            return false;
        }

        return true;
    }

    // This rotates a vector using the verified Unity quaternion order x, y, z, w.
    //
    // Formula:
    // t = 2 * cross(q.xyz, v)
    // result = v + q.w * t + cross(q.xyz, t)
    Vec3 RotateVectorByQuaternion(
        const TransformTrsEntry& rotationSource,
        const Vec3& vector)
    {
        Vec3 quaternionVector{};

        quaternionVector.x =
            rotationSource.rotationX;

        quaternionVector.y =
            rotationSource.rotationY;

        quaternionVector.z =
            rotationSource.rotationZ;

        Vec3 t =
            CrossProduct(
                quaternionVector,
                vector);

        t.x *= 2.0f;
        t.y *= 2.0f;
        t.z *= 2.0f;

        const Vec3 secondCross =
            CrossProduct(
                quaternionVector,
                t);

        Vec3 result{};

        result.x =
            vector.x +
            rotationSource.rotationW * t.x +
            secondCross.x;

        result.y =
            vector.y +
            rotationSource.rotationW * t.y +
            secondCross.y;

        result.z =
            vector.z +
            rotationSource.rotationW * t.z +
            secondCross.z;

        return result;
    }
}

EspSystem::EspSystem(HANDLE hProcess)
    : hProcess_(hProcess)
{
    // The Ravenfield process handle is supplied by main.cpp.
}

bool EspSystem::GetClosestAimTarget(Vec2& outTarget) const
{
    // No target is returned when the most recent Actor scan found nothing inside the aim FOV.
    if (!hasClosestAimTarget_)
    {
        return false;
    }

    // This copies the stored screen-space position to the caller.
    outTarget =
        closestAimTarget_;

    return true;
}

bool EspSystem::GetActorHeadPosition(
    uintptr_t actor,
    Vec3& outHeadPosition) const
{
    // A null Actor cannot contain a usable animated skeleton.
    if (hProcess_ == nullptr ||
        actor == 0)
    {
        return false;
    }

    // Actor +0xF8 points to Transform[] animatedBones.
    uintptr_t animatedBones = 0;

    if (!mem::Read(
        hProcess_,
        actor + GameOffsets::ACTOR_ANIMATED_BONES,
        animatedBones) ||
        animatedBones == 0)
    {
        return false;
    }

    // Read the array length and elements 0 through 3 together.
    //
    // Element 3 is Bone.004, the validated animated Head.
    HeadArraySlice arraySlice{};

    if (!ReadRemoteBuffer(
        hProcess_,
        animatedBones + GameOffsets::MANAGED_ARRAY_LENGTH,
        &arraySlice,
        sizeof(arraySlice)))
    {
        return false;
    }

    // Head index 3 requires at least four elements.
    if (arraySlice.length <= RavenfieldBoneIndices::HEAD ||
        arraySlice.length > kMaximumManagedBoneCount)
    {
        return false;
    }

    const uintptr_t managedHeadTransform =
        arraySlice.elements[RavenfieldBoneIndices::HEAD];

    if (managedHeadTransform == 0)
    {
        return false;
    }

    // UnityEngine.Object.m_CachedPtr points to the native Unity Transform.
    uintptr_t nativeHeadTransform = 0;

    if (!mem::Read(
        hProcess_,
        managedHeadTransform + UnityTransformOffsets::OBJECT_CACHED_PTR,
        nativeHeadTransform) ||
        nativeHeadTransform == 0)
    {
        return false;
    }

    // Read the native Transform fields needed to locate its hierarchy.
    NativeTransformSlice nativeTransform{};

    if (!ReadRemoteBuffer(
        hProcess_,
        nativeHeadTransform + UnityTransformOffsets::NATIVE_MANAGED_BACK_POINTER,
        &nativeTransform,
        sizeof(nativeTransform)))
    {
        return false;
    }

    // This back-pointer check protects us from following a stale or unrelated native object.
    if (nativeTransform.managedBackPointer != managedHeadTransform ||
        nativeTransform.hierarchy == 0 ||
        nativeTransform.index < 0 ||
        nativeTransform.index > kMaximumTransformIndex)
    {
        return false;
    }

    // Read the important hierarchy pointers in one operation.
    TransformHierarchySlice hierarchy{};

    if (!ReadRemoteBuffer(
        hProcess_,
        nativeTransform.hierarchy + UnityTransformOffsets::HIERARCHY_UPPER_BOUND,
        &hierarchy,
        sizeof(hierarchy)))
    {
        return false;
    }

    // The hierarchy index must be inside the verified upper bound.
    if (hierarchy.upperBound == 0 ||
        static_cast<std::uint32_t>(nativeTransform.index) >= hierarchy.upperBound ||
        hierarchy.trsArray == 0 ||
        hierarchy.parentArray == 0 ||
        hierarchy.nativeTransformArray == 0)
    {
        return false;
    }

    // The hierarchy's native-Transform pointer table provides a stronger
    // validation than relying on the upper-bound field by itself.
    uintptr_t transformAtIndex = 0;

    const uintptr_t nativeTransformSlot =
        hierarchy.nativeTransformArray +
        static_cast<uintptr_t>(nativeTransform.index) *
        sizeof(uintptr_t);

    if (!mem::Read(
        hProcess_,
        nativeTransformSlot,
        transformAtIndex) ||
        transformAtIndex != nativeHeadTransform)
    {
        return false;
    }

    // Only entries 0 through the Head Transform's hierarchy index are required.
    const std::size_t entryCount =
        static_cast<std::size_t>(nativeTransform.index) +
        1;

    std::vector<std::int32_t> parentIndices(
        entryCount);

    std::vector<TransformTrsEntry> trsEntries(
        entryCount);

    // Read all required parent indices at once.
    if (!ReadRemoteBuffer(
        hProcess_,
        hierarchy.parentArray,
        parentIndices.data(),
        parentIndices.size() * sizeof(std::int32_t)))
    {
        return false;
    }

    // Read all required local Transform entries at once.
    if (!ReadRemoteBuffer(
        hProcess_,
        hierarchy.trsArray,
        trsEntries.data(),
        trsEntries.size() * sizeof(TransformTrsEntry)))
    {
        return false;
    }

    std::int32_t currentIndex =
        nativeTransform.index;

    if (!IsValidTrsEntry(
        trsEntries[currentIndex]))
    {
        return false;
    }

    // Begin with the Head Transform's local translation.
    Vec3 worldPosition{};

    worldPosition.x =
        trsEntries[currentIndex].positionX;

    worldPosition.y =
        trsEntries[currentIndex].positionY;

    worldPosition.z =
        trsEntries[currentIndex].positionZ;

    int depth = 1;

    // Walk from the Head toward the hierarchy root.
    while (true)
    {
        const std::int32_t parentIndex =
            parentIndices[currentIndex];

        // Unity uses -1 to identify the hierarchy root.
        if (parentIndex == -1)
        {
            break;
        }

        // In the verified Ravenfield hierarchy, parents always have lower
        // indices than their children.
        if (parentIndex < 0 ||
            parentIndex >= currentIndex ||
            static_cast<std::size_t>(parentIndex) >= entryCount)
        {
            return false;
        }

        ++depth;

        if (depth > kMaximumTransformDepth)
        {
            return false;
        }

        const TransformTrsEntry& parent =
            trsEntries[parentIndex];

        if (!IsValidTrsEntry(parent))
        {
            return false;
        }

        // Parent scale is applied before parent rotation.
        Vec3 scaledPosition{};

        scaledPosition.x =
            worldPosition.x *
            parent.scaleX;

        scaledPosition.y =
            worldPosition.y *
            parent.scaleY;

        scaledPosition.z =
            worldPosition.z *
            parent.scaleZ;

        // Rotate the scaled child position using the parent's quaternion.
        const Vec3 rotatedPosition =
            RotateVectorByQuaternion(
                parent,
                scaledPosition);

        // Finally apply the parent's translation.
        worldPosition.x =
            parent.positionX +
            rotatedPosition.x;

        worldPosition.y =
            parent.positionY +
            rotatedPosition.y;

        worldPosition.z =
            parent.positionZ +
            rotatedPosition.z;

        if (!IsFiniteVec3(worldPosition))
        {
            return false;
        }

        currentIndex =
            parentIndex;
    }

    // Reject corrupt or absurd final world coordinates.
    if (!IsFiniteVec3(worldPosition) ||
        std::fabs(worldPosition.x) > kMaximumWorldCoordinate ||
        std::fabs(worldPosition.y) > kMaximumWorldCoordinate ||
        std::fabs(worldPosition.z) > kMaximumWorldCoordinate)
    {
        return false;
    }

    outHeadPosition =
        worldPosition;

    return true;
}

Vec3 EspSystem::TransformPoint(
    const UnityMatrix4x4& matrix,
    const Vec3& worldPosition)
{
    // This stores the position after converting it from world space into camera space.
    Vec3 cameraPosition{};

    // This calculates camera-space X.
    cameraPosition.x =
        matrix.m00 * worldPosition.x +
        matrix.m01 * worldPosition.y +
        matrix.m02 * worldPosition.z +
        matrix.m03;

    // This calculates camera-space Y.
    cameraPosition.y =
        matrix.m10 * worldPosition.x +
        matrix.m11 * worldPosition.y +
        matrix.m12 * worldPosition.z +
        matrix.m13;

    // This calculates camera-space Z.
    cameraPosition.z =
        matrix.m20 * worldPosition.x +
        matrix.m21 * worldPosition.y +
        matrix.m22 * worldPosition.z +
        matrix.m23;

    return cameraPosition;
}

bool EspSystem::WorldToScreen(
    const Vec3& worldPosition,
    const UnityMatrix4x4& worldToLocal,
    float verticalFov,
    int clientWidth,
    int clientHeight,
    Vec2& screenPosition,
    Vec3* cameraPosition)
{
    // Invalid client dimensions cannot be used for projection.
    if (clientWidth <= 0 ||
        clientHeight <= 0)
    {
        return false;
    }

    // This rejects invalid FOV values.
    if (!std::isfinite(verticalFov) ||
        verticalFov <= 1.0f ||
        verticalFov >= 179.0f)
    {
        return false;
    }

    // This transforms the enemy position from world space into camera space.
    const Vec3 camera =
        TransformPoint(
            worldToLocal,
            worldPosition);

    // This optionally returns the camera-space position for debugging.
    if (cameraPosition != nullptr)
    {
        *cameraPosition =
            camera;
    }

    // This converts camera-space Z into usable forward depth.
    const float depth =
        camera.z *
        kCameraForwardSign;

    // This rejects enemies behind the camera or extremely close to the camera plane.
    if (!std::isfinite(depth) ||
        depth <= kMinimumDepth)
    {
        return false;
    }

    // This converts the current vertical FOV from degrees into radians.
    const float fovRadians =
        verticalFov *
        (kPi / 180.0f);

    // This calculates the perspective projection scale.
    const float tanHalfFov =
        std::tan(
            fovRadians * 0.5f);

    // This rejects invalid projection values.
    if (!std::isfinite(tanHalfFov) ||
        std::fabs(tanHalfFov) < 0.0001f)
    {
        return false;
    }

    // This calculates Ravenfield's current client aspect ratio.
    const float aspect =
        static_cast<float>(clientWidth) /
        static_cast<float>(clientHeight);

    // This projects camera-space X into normalized screen coordinates.
    const float ndcX =
        camera.x /
        (depth * tanHalfFov * aspect);

    // This projects camera-space Y into normalized screen coordinates.
    const float ndcY =
        camera.y /
        (depth * tanHalfFov);

    // This rejects invalid projection results.
    if (!std::isfinite(ndcX) ||
        !std::isfinite(ndcY))
    {
        return false;
    }

    // This skips enemies whose projected point is outside the visible screen.
    if (ndcX < -1.0f ||
        ndcX > 1.0f ||
        ndcY < -1.0f ||
        ndcY > 1.0f)
    {
        return false;
    }

    // This converts normalized X into a client-area pixel coordinate.
    screenPosition.x =
        (ndcX + 1.0f) *
        0.5f *
        static_cast<float>(clientWidth);

    // This converts normalized Y into a client-area pixel coordinate.
    screenPosition.y =
        (1.0f - ndcY) *
        0.5f *
        static_cast<float>(clientHeight);

    return true;
}

bool EspSystem::CollectEnemyDots(
    uintptr_t actorManager,
    int clientWidth,
    int clientHeight,
    std::vector<Vec2>& outDots)
{
    // This clears last frame's dots.
    outDots.clear();

    // Every new scan begins without an aim target.
    hasClosestAimTarget_ =
        false;

    // This calculates the screen-space center where Ravenfield's crosshair normally sits.
    const float centerX =
        static_cast<float>(clientWidth) *
        0.5f;

    const float centerY =
        static_cast<float>(clientHeight) *
        0.5f;

    // Squared distance avoids performing an unnecessary square root for every enemy.
    const float aimFovRadiusSquared =
        kAimbotFovRadius *
        kAimbotFovRadius;

    // The best target begins at the maximum allowed distance from the crosshair.
    float closestDistanceSquared =
        aimFovRadiusSquared;

    // This prevents processing if ActorManager is unavailable.
    if (actorManager == 0)
    {
        return false;
    }

    // This reads the local player's Actor pointer.
    uintptr_t localActor = 0;

    if (!mem::Read(
        hProcess_,
        actorManager + GameOffsets::ACTOR_MANAGER_PLAYER,
        localActor) ||
        localActor == 0)
    {
        return false;
    }

    // This reads the local player's current team.
    int localTeam = 0;

    if (!mem::Read(
        hProcess_,
        localActor + GameOffsets::ACTOR_TEAM,
        localTeam))
    {
        return false;
    }

    // This reads the local player's controller pointer.
    uintptr_t controller = 0;

    if (!mem::Read(
        hProcess_,
        localActor + GameOffsets::ACTOR_CONTROLLER,
        controller) ||
        controller == 0)
    {
        return false;
    }

    // This reads the camera WorldToLocal matrix once for the entire frame.
    UnityMatrix4x4 worldToLocal{};

    if (!mem::Read(
        hProcess_,
        controller + GameOffsets::CONTROLLER_WORLD_TO_LOCAL,
        worldToLocal))
    {
        return false;
    }

    // This reads fpParent, which contains the FOV information.
    uintptr_t fpParent = 0;

    if (!mem::Read(
        hProcess_,
        controller + GameOffsets::CONTROLLER_FP_PARENT,
        fpParent) ||
        fpParent == 0)
    {
        return false;
    }

    // This reads the current ADS interpolation ratio.
    float fovRatio = 0.0f;

    if (!mem::Read(
        hProcess_,
        fpParent + GameOffsets::FP_PARENT_FOV_RATIO,
        fovRatio))
    {
        return false;
    }

    // This reads the normal hip-fire FOV.
    float normalFov = 0.0f;

    if (!mem::Read(
        hProcess_,
        fpParent + GameOffsets::FP_PARENT_NORMAL_FOV,
        normalFov))
    {
        return false;
    }

    // This reads the current weapon's fully zoomed ADS FOV.
    float zoomFov = 0.0f;

    if (!mem::Read(
        hProcess_,
        fpParent + GameOffsets::FP_PARENT_ZOOM_FOV,
        zoomFov))
    {
        return false;
    }

    // This validates the basic FOV values.
    if (!std::isfinite(fovRatio) ||
        !std::isfinite(normalFov) ||
        normalFov <= 1.0f ||
        normalFov >= 179.0f)
    {
        return false;
    }

    // This clamps the ADS ratio to its expected range.
    if (fovRatio < 0.0f)
    {
        fovRatio = 0.0f;
    }
    else if (fovRatio > 1.0f)
    {
        fovRatio = 1.0f;
    }

    // Hip-fire uses the normal FOV.
    float activeFov =
        normalFov;

    // ADS smoothly transitions from normalFov toward zoomFov.
    if (fovRatio > 0.0001f)
    {
        // This validates the weapon's zoom FOV.
        if (!std::isfinite(zoomFov) ||
            zoomFov <= 1.0f ||
            zoomFov >= 179.0f)
        {
            return false;
        }

        // This calculates the actual FOV currently displayed during ADS.
        activeFov =
            normalFov +
            (zoomFov - normalFov) *
            fovRatio;
    }

    // This validates the final FOV used for projection.
    if (!std::isfinite(activeFov) ||
        activeFov <= 1.0f ||
        activeFov >= 179.0f)
    {
        return false;
    }

    // This reads ActorManager.actors.
    uintptr_t actorList = 0;

    if (!mem::Read(
        hProcess_,
        actorManager + GameOffsets::ACTOR_MANAGER_ACTORS,
        actorList) ||
        actorList == 0)
    {
        return false;
    }

    // This reads the List<Actor> backing array.
    uintptr_t items = 0;

    if (!mem::Read(
        hProcess_,
        actorList + GameOffsets::LIST_ITEMS,
        items) ||
        items == 0)
    {
        return false;
    }

    // This reads the actual number of Actors currently stored in the list.
    int actorCount = 0;

    if (!mem::Read(
        hProcess_,
        actorList + GameOffsets::LIST_SIZE,
        actorCount))
    {
        return false;
    }

    // This prevents obviously corrupt Actor counts from being used.
    if (actorCount <= 0 ||
        actorCount > 512)
    {
        return false;
    }

    // This gets the current time for optional rate-limited debugging.
    const ULONGLONG now =
        GetTickCount64();

    // Debug information prints roughly once per second.
    const bool shouldPrintDebug =
        kEspDebug &&
        (now - lastDebugPrint_ >= 1000);

    // This keeps debug mode from printing every enemy at once.
    bool printedEnemyDebug =
        false;

    // This prints shared frame information when debug mode is enabled.
    if (shouldPrintDebug)
    {
        std::cout
            << "[ESP DEBUG] ActorManager=0x"
            << std::hex
            << actorManager
            << " LocalActor=0x"
            << localActor
            << std::dec
            << " Count="
            << actorCount
            << " LocalTeam="
            << localTeam
            << " FovRatio="
            << fovRatio
            << " NormalFov="
            << normalFov
            << " ZoomFov="
            << zoomFov
            << " ActiveFov="
            << activeFov
            << std::endl;
    }

    // This loops over every Actor in the managed list.
    for (int i = 0;
        i < actorCount;
        ++i)
    {
        // This calculates the address containing the current Actor pointer.
        const uintptr_t actorPointerAddress =
            items +
            GameOffsets::MANAGED_ARRAY_FIRST_ELEMENT +
            static_cast<uintptr_t>(i) *
            sizeof(uintptr_t);

        // This reads the Actor pointer.
        uintptr_t actor = 0;

        if (!mem::Read(
            hProcess_,
            actorPointerAddress,
            actor) ||
            actor == 0)
        {
            continue;
        }

        // This prevents the ESP from drawing or targeting the local player.
        if (actor == localActor)
        {
            continue;
        }

        // This reads the Actor's team.
        int actorTeam = 0;

        if (!mem::Read(
            hProcess_,
            actor + GameOffsets::ACTOR_TEAM,
            actorTeam))
        {
            continue;
        }

        // This removes teammates from ESP and aim targeting.
        if (actorTeam == localTeam)
        {
            continue;
        }

        // This reads the Actor's health.
        float health = 0.0f;

        if (!mem::Read(
            hProcess_,
            actor + GameOffsets::ACTOR_HEALTH,
            health))
        {
            continue;
        }

        // This removes dead Actors.
        if (!std::isfinite(health) ||
            health <= 0.0f)
        {
            continue;
        }

        // This calculates the real animated Head position from animatedBones[3].
        Vec3 headPosition{};

        if (!GetActorHeadPosition(
            actor,
            headPosition))
        {
            // Invalid Transform data is skipped instead of falling back to
            // the old standing-height approximation.
            continue;
        }

        // This stores the final projected screen position.
        Vec2 screenPosition{};

        // This is only populated when debugging is enabled.
        Vec3 cameraPosition{};

        // This performs the world-to-screen conversion using the real Head bone.
        const bool onScreen =
            WorldToScreen(
                headPosition,
                worldToLocal,
                activeFov,
                clientWidth,
                clientHeight,
                screenPosition,
                shouldPrintDebug
                ? &cameraPosition
                : nullptr);

        // This optionally prints one enemy's projection information.
        if (shouldPrintDebug &&
            !printedEnemyDebug)
        {
            Vec3 cachedPosition{};

            mem::Read(
                hProcess_,
                actor + GameOffsets::ACTOR_CACHED_POSITION,
                cachedPosition);

            std::cout
                << "[ESP DEBUG] Enemy=0x"
                << std::hex
                << actor
                << std::dec
                << " Root=("
                << cachedPosition.x
                << ", "
                << cachedPosition.y
                << ", "
                << cachedPosition.z
                << ")"
                << " Head=("
                << headPosition.x
                << ", "
                << headPosition.y
                << ", "
                << headPosition.z
                << ")"
                << " Camera=("
                << cameraPosition.x
                << ", "
                << cameraPosition.y
                << ", "
                << cameraPosition.z
                << ")"
                << " Screen=("
                << screenPosition.x
                << ", "
                << screenPosition.y
                << ")"
                << " OnScreen="
                << (onScreen
                    ? "true"
                    : "false")
                << std::endl;

            printedEnemyDebug =
                true;
        }

        // This skips enemies that could not be projected onto the visible screen.
        if (!onScreen)
        {
            continue;
        }

        // This sends the real Head position to the overlay.
        outDots.push_back(
            screenPosition);

        // This calculates the horizontal distance from the crosshair to this enemy.
        const float deltaX =
            screenPosition.x -
            centerX;

        // This calculates the vertical distance from the crosshair to this enemy.
        const float deltaY =
            screenPosition.y -
            centerY;

        // This calculates the squared screen-space distance to the crosshair.
        const float distanceSquared =
            deltaX * deltaX +
            deltaY * deltaY;

        // This enemy becomes the aim target only if its real Head is inside the
        // aim FOV and closer to the crosshair than every previously examined enemy.
        if (distanceSquared <= closestDistanceSquared)
        {
            closestDistanceSquared =
                distanceSquared;

            closestAimTarget_ =
                screenPosition;

            hasClosestAimTarget_ =
                true;
        }
    }

    // This updates the debug timer.
    if (shouldPrintDebug)
    {
        lastDebugPrint_ =
            now;
    }

    // The Actor list was processed successfully.
    return true;
}