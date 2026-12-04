#pragma once

#include <Windows.h>
#include <cstdint>

// Centered Aim.
//
// Keeps the weapon muzzle (the player's actual shot direction) aligned with
// the camera's center by removing two first-person effects:
//
// 1. Pitch tilt: patches the 0.1f hip-fire extraPitch target in the compiled
//    PlayerFpParent.LateUpdate to 0.0f (what ADS already uses).
// 2. Look sway: sets PlayerFpParent.rotationSpring's min/max limits to zero,
//    which Spring.Update uses to clamp its position every update.
//
// Side effect: rotationSpring also carries the rotational part of own-weapon
// recoil, so that is removed too. positionSpring is never touched.
class CenteredAim
{
public:
    enum class Status
    {
        // The feature is disabled and every touched value has been restored.
        Off,

        // Enabled, but LateUpdate is not JIT-compiled yet and/or no local
        // player rotationSpring exists (for example on the main menu).
        Waiting,

        // Both the pitch literal and the current rotationSpring are patched.
        Active,

        // The LateUpdate signature was found but the literal held an unexpected
        // value, so the pitch patch was not written. Sway removal still works.
        Failed
    };

    // Call once per trainer loop iteration.
    //
    // actorManager may be 0 when it is not currently available; the sway part
    // then simply waits.
    void Update(
        HANDLE hProcess,
        uintptr_t actorManager,
        bool enabled);

    // Restores everything Centered Aim changed. Call before the trainer exits.
    void Restore(HANDLE hProcess);

    Status GetStatus() const { return status_; }

    // Short menu text for the current status.
    const char* GetStatusText() const;

private:
    // The patched 0.1f literal inside PlayerFpParent.LateUpdate.
    struct PitchPatch
    {
        uintptr_t match = 0;
        uintptr_t literal = 0;
        unsigned char original[4]{};
        bool patched = false;
        bool failed = false;
    };

    // The rotationSpring limits changed by this feature.
    struct SpringPatch
    {
        // The Spring object that was modified.
        uintptr_t spring = 0;

        // That object's managed vtable, used to confirm it is still a Spring
        // before writing its limits back.
        uintptr_t vtable = 0;

        // Original min.xyz followed by max.xyz.
        float originalLimits[6]{};

        bool applied = false;
    };

    // Pitch literal helpers.
    bool FindPitchLiteral(HANDLE hProcess);
    bool ValidatePitchLiteral(HANDLE hProcess) const;
    bool ApplyPitchPatch(HANDLE hProcess);
    void RestorePitchPatch(HANDLE hProcess);

    // rotationSpring helpers.
    uintptr_t ResolveRotationSpring(
        HANDLE hProcess,
        uintptr_t actorManager) const;
    bool ApplySpringPatch(HANDLE hProcess, uintptr_t spring);
    void RestoreSpringPatch(HANDLE hProcess);

    void UpdateStatus();

    // How often to look for LateUpdate before it has been JIT-compiled.
    static constexpr ULONGLONG SCAN_INTERVAL_MS = 1500;

    // How often to re-check the applied pitch patch and the spring pointer.
    static constexpr ULONGLONG VERIFY_INTERVAL_MS = 3000;
    static constexpr ULONGLONG SPRING_CHECK_INTERVAL_MS = 100;

    PitchPatch pitch_{};
    SpringPatch spring_{};

    bool enabled_ = false;
    Status status_ = Status::Off;

    ULONGLONG nextScanTick_ = 0;
    ULONGLONG nextVerifyTick_ = 0;
    ULONGLONG nextSpringCheckTick_ = 0;
};
