#include "centered_aim.h"

#include "addresses.h"
#include "jit_patch.h"
#include "mem.h"

#include <cmath>

namespace
{
    // The six contiguous rotationSpring limit floats: min.xyz, max.xyz.
    struct SpringLimits
    {
        float values[6]{};
    };

    static_assert(
        sizeof(SpringLimits) == 6 * sizeof(float),
        "SpringLimits must be exactly min.xyz followed by max.xyz.");

    bool AllFinite(const SpringLimits& limits)
    {
        for (const float value : limits.values)
        {
            if (!std::isfinite(value))
            {
                return false;
            }
        }

        return true;
    }

    bool AllZero(const SpringLimits& limits)
    {
        for (const float value : limits.values)
        {
            if (value != 0.0f)
            {
                return false;
            }
        }

        return true;
    }

    bool WriteSpringLimits(
        HANDLE hProcess,
        uintptr_t spring,
        const SpringLimits& limits)
    {
        SIZE_T bytesWritten = 0;

        return WriteProcessMemory(
            hProcess,
            reinterpret_cast<LPVOID>(spring + CenteredAimOffsets::SPRING_LIMITS),
            &limits,
            sizeof(limits),
            &bytesWritten) != FALSE &&
            bytesWritten == sizeof(limits);
    }

    // The game's own rotationSpring limits, used if a spring is found already
    // zeroed (for example after the trainer was closed without restoring).
    SpringLimits DefaultRotationSpringLimits()
    {
        constexpr float limit =
            CenteredAimOffsets::DEFAULT_ROTATION_SPRING_LIMIT;

        return SpringLimits{ { -limit, -limit, -limit, limit, limit, limit } };
    }
}


const char* CenteredAim::GetStatusText() const
{
    switch (status_)
    {
    case Status::Off:
        return "OFF";
    case Status::Waiting:
        return "ON (waiting for match)";
    case Status::Active:
        return "ON";
    case Status::Failed:
        return "ON (pitch patch failed - sway only)";
    }

    return "OFF";
}


// -----------------------------------------------------------------------------
// Pitch literal (PlayerFpParent.LateUpdate hip-fire extraPitch target)
// -----------------------------------------------------------------------------

bool CenteredAim::ValidatePitchLiteral(HANDLE hProcess) const
{
    if (pitch_.match == 0 ||
        pitch_.literal == 0)
    {
        return false;
    }

    // The code must still be the instruction sequence we matched.
    if (!JitPatch::PatternMatchesAt(
        hProcess,
        pitch_.match,
        JitPatch::ParsePattern(CenteredAimSignatures::EXTRA_PITCH_TARGET)))
    {
        return false;
    }

    // The movss must still point at the same literal.
    if (JitPatch::ResolveRipLiteral(
        hProcess,
        pitch_.match,
        CenteredAimSignatures::MOVSS_OFFSET,
        CenteredAimSignatures::DISP32_OFFSET,
        CenteredAimSignatures::MOVSS_LENGTH,
        CenteredAimSignatures::MAX_LITERAL_DISTANCE) != pitch_.literal)
    {
        return false;
    }

    // The literal must hold either the game's 0.1f or our 0.0f.
    unsigned char current[4]{};

    if (!JitPatch::ReadLiteral(hProcess, pitch_.literal, current))
    {
        return false;
    }

    return JitPatch::BytesEqual(current, CenteredAimSignatures::NORMAL_BYTES) ||
        JitPatch::BytesEqual(current, CenteredAimSignatures::CENTERED_BYTES);
}


bool CenteredAim::FindPitchLiteral(HANDLE hProcess)
{
    // Reuse the cached location while it still validates.
    if (ValidatePitchLiteral(hProcess))
    {
        return true;
    }

    pitch_.match = 0;
    pitch_.literal = 0;

    const std::vector<uintptr_t> matches =
        JitPatch::FindPatternInJitRegions(
            hProcess,
            JitPatch::ParsePattern(CenteredAimSignatures::EXTRA_PITCH_TARGET));

    // Zero matches means LateUpdate is not JIT-compiled yet.
    // More than one would be ambiguous, so nothing is touched.
    if (matches.size() != 1)
    {
        return false;
    }

    pitch_.match = matches[0];

    pitch_.literal =
        JitPatch::ResolveRipLiteral(
            hProcess,
            pitch_.match,
            CenteredAimSignatures::MOVSS_OFFSET,
            CenteredAimSignatures::DISP32_OFFSET,
            CenteredAimSignatures::MOVSS_LENGTH,
            CenteredAimSignatures::MAX_LITERAL_DISTANCE);

    if (!ValidatePitchLiteral(hProcess))
    {
        pitch_.match = 0;
        pitch_.literal = 0;

        return false;
    }

    return true;
}


bool CenteredAim::ApplyPitchPatch(HANDLE hProcess)
{
    if (pitch_.patched)
    {
        return true;
    }

    unsigned char current[4]{};

    if (!JitPatch::ReadLiteral(hProcess, pitch_.literal, current))
    {
        return false;
    }

    if (JitPatch::BytesEqual(current, CenteredAimSignatures::NORMAL_BYTES))
    {
        for (int i = 0; i < 4; ++i)
        {
            pitch_.original[i] = current[i];
        }
    }
    else if (JitPatch::BytesEqual(current, CenteredAimSignatures::CENTERED_BYTES))
    {
        // A previous trainer session left this patched. The game's real value
        // is 0.1f, so that is what gets restored.
        for (int i = 0; i < 4; ++i)
        {
            pitch_.original[i] = CenteredAimSignatures::NORMAL_BYTES[i];
        }
    }
    else
    {
        // An unknown value means this is not the build we analysed.
        pitch_.failed = true;

        return false;
    }

    if (!JitPatch::WriteLiteral(
        hProcess,
        pitch_.literal,
        CenteredAimSignatures::CENTERED_BYTES))
    {
        return false;
    }

    pitch_.patched = true;

    return true;
}


void CenteredAim::RestorePitchPatch(HANDLE hProcess)
{
    // Only write back if the method is still where we patched it and the
    // literal still holds our 0.0f.
    if (pitch_.patched &&
        ValidatePitchLiteral(hProcess))
    {
        unsigned char current[4]{};

        if (JitPatch::ReadLiteral(hProcess, pitch_.literal, current) &&
            JitPatch::BytesEqual(current, CenteredAimSignatures::CENTERED_BYTES))
        {
            JitPatch::WriteLiteral(
                hProcess,
                pitch_.literal,
                pitch_.original);
        }
    }

    // The next enable captures fresh values.
    pitch_ = {};
}


// -----------------------------------------------------------------------------
// rotationSpring limits
// -----------------------------------------------------------------------------

uintptr_t CenteredAim::ResolveRotationSpring(
    HANDLE hProcess,
    uintptr_t actorManager) const
{
    if (actorManager == 0)
    {
        return 0;
    }

    // ActorManager + 0x110 = local player Actor.
    uintptr_t localActor = 0;

    if (!mem::Read(
        hProcess,
        actorManager + GameOffsets::ACTOR_MANAGER_PLAYER,
        localActor) ||
        localActor == 0)
    {
        return 0;
    }

    // Actor + 0x20 = controller, controller + 0x40 = PlayerFpParent.
    uintptr_t controller = 0;

    if (!mem::Read(
        hProcess,
        localActor + GameOffsets::ACTOR_CONTROLLER,
        controller) ||
        controller == 0)
    {
        return 0;
    }

    uintptr_t fpParent = 0;

    if (!mem::Read(
        hProcess,
        controller + GameOffsets::CONTROLLER_FP_PARENT,
        fpParent) ||
        fpParent == 0)
    {
        return 0;
    }

    // PlayerFpParent.actor must point back at the local Actor. This rejects
    // stale or unrelated objects.
    uintptr_t fpActor = 0;

    if (!mem::Read(
        hProcess,
        fpParent + CenteredAimOffsets::FP_PARENT_ACTOR,
        fpActor) ||
        fpActor != localActor)
    {
        return 0;
    }

    uintptr_t spring = 0;

    if (!mem::Read(
        hProcess,
        fpParent + CenteredAimOffsets::FP_PARENT_ROTATION_SPRING,
        spring) ||
        spring == 0)
    {
        return 0;
    }

    return spring;
}


bool CenteredAim::ApplySpringPatch(
    HANDLE hProcess,
    uintptr_t spring)
{
    uintptr_t vtable = 0;

    if (!mem::Read(hProcess, spring, vtable) ||
        vtable == 0)
    {
        return false;
    }

    SpringLimits original{};

    if (!mem::Read(
        hProcess,
        spring + CenteredAimOffsets::SPRING_LIMITS,
        original) ||
        !AllFinite(original))
    {
        return false;
    }

    // Already zero means a previous session left it patched; restore the
    // game's real limits later instead of zeros.
    if (AllZero(original))
    {
        original = DefaultRotationSpringLimits();
    }

    // Zero min and max: Spring.Update clamps position to exactly zero.
    if (!WriteSpringLimits(hProcess, spring, SpringLimits{}))
    {
        return false;
    }

    spring_.spring = spring;
    spring_.vtable = vtable;

    for (int i = 0; i < 6; ++i)
    {
        spring_.originalLimits[i] = original.values[i];
    }

    spring_.applied = true;

    return true;
}


void CenteredAim::RestoreSpringPatch(HANDLE hProcess)
{
    if (spring_.applied &&
        spring_.spring != 0)
    {
        // Only write back into an object that is still the same Spring and
        // still holds our zero limits. A spring belonging to an unloaded map may
        // already be gone, and its memory must not be written blindly.
        uintptr_t vtable = 0;
        SpringLimits current{};

        if (mem::Read(hProcess, spring_.spring, vtable) &&
            vtable == spring_.vtable &&
            mem::Read(
                hProcess,
                spring_.spring + CenteredAimOffsets::SPRING_LIMITS,
                current) &&
            AllZero(current))
        {
            SpringLimits original{};

            for (int i = 0; i < 6; ++i)
            {
                original.values[i] = spring_.originalLimits[i];
            }

            WriteSpringLimits(hProcess, spring_.spring, original);
        }
    }

    // Backups never carry over to a different spring.
    spring_ = {};
}


// -----------------------------------------------------------------------------
// Lifecycle
// -----------------------------------------------------------------------------

void CenteredAim::UpdateStatus()
{
    if (!enabled_)
    {
        status_ = Status::Off;
    }
    else if (pitch_.failed)
    {
        status_ = Status::Failed;
    }
    else if (pitch_.patched &&
        spring_.applied)
    {
        status_ = Status::Active;
    }
    else
    {
        status_ = Status::Waiting;
    }
}


void CenteredAim::Update(
    HANDLE hProcess,
    uintptr_t actorManager,
    bool enabled)
{
    if (!enabled)
    {
        if (enabled_)
        {
            Restore(hProcess);
        }

        return;
    }

    enabled_ = true;

    const ULONGLONG now = GetTickCount64();

    // --- Pitch: find and patch LateUpdate's 0.1f literal once. ---
    if (!pitch_.patched &&
        !pitch_.failed)
    {
        // LateUpdate only exists after it has run once (in a match), so look
        // for it periodically rather than every loop.
        if (now >= nextScanTick_)
        {
            nextScanTick_ = now + SCAN_INTERVAL_MS;

            if (FindPitchLiteral(hProcess))
            {
                ApplyPitchPatch(hProcess);

                nextVerifyTick_ = now + VERIFY_INTERVAL_MS;
            }
        }
    }
    else if (pitch_.patched &&
        now >= nextVerifyTick_)
    {
        nextVerifyTick_ = now + VERIFY_INTERVAL_MS;

        unsigned char current[4]{};

        // If the method changed or the literal is no longer ours, forget it
        // (without writing) and look again.
        if (!ValidatePitchLiteral(hProcess) ||
            !JitPatch::ReadLiteral(hProcess, pitch_.literal, current) ||
            !JitPatch::BytesEqual(current, CenteredAimSignatures::CENTERED_BYTES))
        {
            pitch_ = {};
            nextScanTick_ = 0;
        }
    }

    // --- Sway: keep the current rotationSpring's limits at zero. ---
    if (now >= nextSpringCheckTick_)
    {
        nextSpringCheckTick_ = now + SPRING_CHECK_INTERVAL_MS;

        const uintptr_t spring =
            ResolveRotationSpring(hProcess, actorManager);

        // No local player right now (menu, loading, dead): leave everything
        // as it is and try again later.
        if (spring != 0)
        {
            if (spring != spring_.spring)
            {
                // A new PlayerFpParent was created (map change, respawn into a
                // new object). Put the old spring back if it still exists, then
                // capture fresh limits from the new one.
                RestoreSpringPatch(hProcess);

                ApplySpringPatch(hProcess, spring);
            }
            else if (spring_.applied)
            {
                // Re-apply zero limits if anything changed them, keeping the
                // original backup.
                SpringLimits current{};

                if (mem::Read(
                    hProcess,
                    spring + CenteredAimOffsets::SPRING_LIMITS,
                    current) &&
                    AllFinite(current) &&
                    !AllZero(current))
                {
                    WriteSpringLimits(hProcess, spring, SpringLimits{});
                }
            }
        }
    }

    UpdateStatus();
}


void CenteredAim::Restore(HANDLE hProcess)
{
    RestorePitchPatch(hProcess);
    RestoreSpringPatch(hProcess);

    enabled_ = false;
    nextScanTick_ = 0;
    nextVerifyTick_ = 0;
    nextSpringCheckTick_ = 0;

    UpdateStatus();
}
