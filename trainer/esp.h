#pragma once

#include <Windows.h>
#include <chrono>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "math_types.h"

// EspSystem reads Ravenfield's Actor list and converts enemy world positions to screen pixels.
class EspSystem
{
public:
    // This stores the already-open Ravenfield process handle used for read-only ESP memory access.
    explicit EspSystem(HANDLE hProcess);

    // This collects one screen-space dot for every living enemy Actor that projects on screen.
    //
    // ESP dots include every such enemy, whether or not it is behind cover.
    // With Visible Targets Only enabled, each dot is also marked visible or
    // blocked so the overlay can color it green or red.
    //
    // While collecting the dots, this also chooses the Left-Alt aim target:
    // the enemy closest to the crosshair, inside the aim FOV, that Ravenfield's
    // own line-of-sight table currently reports as visible.
    bool CollectEnemyDots(
        uintptr_t actorManager,
        int clientWidth,
        int clientHeight,
        std::vector<EspDot>& outDots);

    // This returns the aim target chosen during the most recent CollectEnemyDots() call.
    //
    // The function returns false when no eligible enemy is inside the configured
    // aim FOV (or, with Visible Targets Only enabled, no visible one).
    bool GetClosestAimTarget(Vec2& outTarget) const;

    // Visible Targets Only (F4).
    //
    // When enabled, the aim target is the closest enemy that Ravenfield's
    // line-of-sight table reports as visible. When disabled, it is simply the
    // closest enemy to the crosshair, as before.
    void SetVisibleTargetsOnly(bool enabled);

private:
    using Clock = std::chrono::steady_clock;

    // One enemy inside the aim FOV, waiting to be checked for visibility.
    struct AimCandidate
    {
        uintptr_t actor = 0;
        int team = 0;
        Vec2 screenPosition{};
        float distanceSquared = 0.0f;

        // Result of the visibility check (always false when F4 is off).
        bool visible = false;
    };

    // ActorManager.actorsCanSeeEachOther values that are the same for every
    // enemy in one frame, read once per frame.
    struct VisibilityMatrixSnapshot
    {
        // Address of the first matrix byte (array + 0x20).
        uintptr_t data = 0;

        // Dimension 0 (team 0 Actors) and dimension 1 (team 1 Actors).
        std::uint32_t rowCount = 0;
        std::uint32_t columnCount = 0;

        int localTeam = 0;
        int localTeamActorIndex = 0;
    };

    // Short-lived memory of when an enemy was last reported visible, used to
    // smooth the rapid 0/1 flicker Ravenfield produces at the edge of cover.
    struct VisibilityGraceEntry
    {
        // Last time the matrix read 1 for this Actor.
        Clock::time_point lastVisible{};

        // Last time this Actor was seen alive in the Actor list.
        Clock::time_point lastSeen{};
    };

    // This reads the visibility matrix pointer, its dimensions, and the local
    // player's matrix index. Returns false on any invalid read.
    bool ReadVisibilityMatrixSnapshot(
        uintptr_t actorManager,
        uintptr_t localActor,
        int localTeam,
        VisibilityMatrixSnapshot& outSnapshot) const;

    // This reads the single matrix byte for one enemy into outVisible.
    // Returns false when the read fails or any index is out of range.
    bool ReadMatrixVisibility(
        const VisibilityMatrixSnapshot& snapshot,
        uintptr_t enemyActor,
        int enemyTeam,
        bool& outVisible) const;

    // This combines the matrix byte with the visibility grace period.
    bool IsActorVisible(
        const VisibilityMatrixSnapshot& snapshot,
        uintptr_t actor,
        int team,
        Clock::time_point now);

    // This chooses the aim target from aimCandidates_: the closest candidate,
    // or the closest visible candidate when Visible Targets Only is enabled.
    void SelectAimTarget();

    // This removes grace entries for Actors that are gone, dead, or long unseen.
    void PruneVisibilityGrace(
        Clock::time_point now);

    // This reports whether Ravenfield is currently drawing the Actor's ragdoll
    // (knocked down or getting back up) instead of its animated skeleton.
    bool IsActorRenderingRagdoll(
        uintptr_t actor) const;

    // This resolves the Actor's head bone and calculates its real world
    // position by walking Unity's native Transform hierarchy.
    //
    // It uses animatedBones[3] normally, and ragdollBones[3] while the Actor
    // is ragdolled, so the result always matches the body that is drawn.
    bool GetActorHeadPosition(
        uintptr_t actor,
        Vec3& outHeadPosition) const;

    // This transforms a world position into the local camera coordinate system.
    static Vec3 TransformPoint(
        const UnityMatrix4x4& matrix,
        const Vec3& worldPosition);

    // This projects a world position into Ravenfield client-area pixel coordinates.
    static bool WorldToScreen(
        const Vec3& worldPosition,
        const UnityMatrix4x4& worldToLocal,
        float verticalFov,
        int clientWidth,
        int clientHeight,
        Vec2& screenPosition,
        Vec3* cameraPosition = nullptr);

    // This is the Ravenfield process handle created by main.cpp.
    HANDLE hProcess_ = nullptr;

    // This stores the closest screen-space target found during the most recent ESP scan.
    Vec2 closestAimTarget_{};

    // This records whether closestAimTarget_ currently contains a usable enemy target.
    bool hasClosestAimTarget_ = false;

    // Visible Targets Only state, controlled by main.cpp.
    bool visibleTargetsOnly_ = false;

    // Enemies inside the aim FOV during the current scan. Reused every frame
    // to avoid reallocating.
    std::vector<AimCandidate> aimCandidates_;

    // Per-Actor visibility grace state, keyed by Actor pointer.
    std::unordered_map<uintptr_t, VisibilityGraceEntry> visibilityGrace_;

    // A different ActorManager or local Actor means a new map or match, so
    // any remembered visibility state is discarded.
    uintptr_t lastActorManager_ = 0;
    uintptr_t lastLocalActor_ = 0;

    // This throttles optional ESP diagnostic logging so the console is not spammed.
    ULONGLONG lastDebugPrint_ = 0;
};