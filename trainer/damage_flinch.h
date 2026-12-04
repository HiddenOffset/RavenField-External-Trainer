#pragma once

#include <Windows.h>
#include <cstdint>

// No Damage Flinch.
//
// Locates the two 5.0f damage-gate constants inside the JIT-compiled
// FpsActorController.ReceivedDamage and swaps them for FLT_MAX, which stops
// the camera kick and viewmodel screenshake caused by taking damage.
//
// Own-weapon recoil, camera-look sway, and weapon bob are untouched because
// they reach KickCamera / the springs through other callers.
class DamageFlinchPatch
{
public:
    enum class Status
    {
        // The feature is disabled and the game's original constants are in place.
        Off,

        // The feature is enabled, but ReceivedDamage has not been JIT-compiled yet.
        // Ravenfield compiles it the first time the local player takes damage.
        WaitingForJit,

        // Both constants are patched.
        Active,

        // The signatures were found, but the constants held unexpected values,
        // so nothing was written.
        Failed
    };

    // Call once per trainer loop iteration.
    //
    // While enabled, this scans for the method every SCAN_INTERVAL_MS until
    // it exists, patches it once, and then only re-checks it occasionally.
    // While disabled, this restores any constants it previously patched.
    void Update(HANDLE hProcess, bool enabled);

    // Restores the original constants. Call before the trainer exits.
    void Restore(HANDLE hProcess);

    Status GetStatus() const { return status_; }

    // Short menu text for the current status.
    const char* GetStatusText() const;

private:
    struct Gate
    {
        // Address of the AOB match.
        uintptr_t match = 0;

        // Address of the 4-byte 5.0f literal used by this gate.
        uintptr_t literal = 0;

        // Bytes to write back when the feature is disabled.
        unsigned char original[4]{};

        // True while this trainer has FLT_MAX written to the literal.
        bool patched = false;
    };

    bool FindGates(HANDLE hProcess);
    bool PatchGate(HANDLE hProcess, Gate& gate);
    void RestoreGate(HANDLE hProcess, Gate& gate, const char* pattern);
    bool ValidateGate(HANDLE hProcess, const Gate& gate, const char* pattern) const;

    // How often to look for the method before it has been JIT-compiled.
    static constexpr ULONGLONG SCAN_INTERVAL_MS = 1500;

    // How often to confirm an applied patch is still in place.
    static constexpr ULONGLONG VERIFY_INTERVAL_MS = 3000;

    Gate balanceGate_{};
    Gate damageGate_{};

    Status status_ = Status::Off;

    ULONGLONG nextScanTick_ = 0;
    ULONGLONG nextVerifyTick_ = 0;
};
