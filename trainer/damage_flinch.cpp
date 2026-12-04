#include "damage_flinch.h"
#include "addresses.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
    // -1 marks a "??" wildcard byte.
    using Pattern = std::vector<int>;

    // This converts "F3 0F ?? 40" into { 0xF3, 0x0F, -1, 0x40 }.
    Pattern ParsePattern(const char* text)
    {
        Pattern pattern;

        while (*text != '\0')
        {
            if (*text == ' ')
            {
                ++text;
                continue;
            }

            if (text[0] == '?')
            {
                pattern.push_back(-1);

                text += (text[1] == '?') ? 2 : 1;
                continue;
            }

            char hex[3] = { text[0], text[1], '\0' };

            pattern.push_back(
                static_cast<int>(
                    std::strtoul(hex, nullptr, 16)));

            text += 2;
        }

        return pattern;
    }

    bool MatchesAt(
        const unsigned char* data,
        const Pattern& pattern)
    {
        for (size_t i = 0; i < pattern.size(); ++i)
        {
            if (pattern[i] != -1 &&
                data[i] != static_cast<unsigned char>(pattern[i]))
            {
                return false;
            }
        }

        return true;
    }

    bool ReadBytes(
        HANDLE hProcess,
        uintptr_t address,
        void* output,
        SIZE_T size)
    {
        SIZE_T bytesRead = 0;

        return ReadProcessMemory(
            hProcess,
            reinterpret_cast<LPCVOID>(address),
            output,
            size,
            &bytesRead) != FALSE &&
            bytesRead == size;
    }

    // Mono places JIT-compiled code in committed, private,
    // PAGE_EXECUTE_READWRITE memory. Only about 6 MB of Ravenfield's
    // address space matches, so the scan is cheap.
    bool IsJitRegion(const MEMORY_BASIC_INFORMATION& info)
    {
        return info.State == MEM_COMMIT &&
            info.Type == MEM_PRIVATE &&
            (info.Protect & PAGE_GUARD) == 0 &&
            (info.Protect & 0xFF) == PAGE_EXECUTE_READWRITE;
    }

    // This scans every JIT region once and records every match of both patterns.
    void ScanJitRegions(
        HANDLE hProcess,
        const Pattern& balancePattern,
        const Pattern& damagePattern,
        std::vector<uintptr_t>& balanceMatches,
        std::vector<uintptr_t>& damageMatches)
    {
        balanceMatches.clear();
        damageMatches.clear();

        SYSTEM_INFO systemInfo{};
        GetSystemInfo(&systemInfo);

        uintptr_t address =
            reinterpret_cast<uintptr_t>(
                systemInfo.lpMinimumApplicationAddress);

        const uintptr_t maxAddress =
            reinterpret_cast<uintptr_t>(
                systemInfo.lpMaximumApplicationAddress);

        const size_t patternLength =
            (std::max)(balancePattern.size(), damagePattern.size());

        // Regions are read in chunks. Each chunk overlaps the previous one by
        // (patternLength - 1) bytes so matches crossing a chunk edge are not missed.
        constexpr SIZE_T chunkSize = 0x100000;

        std::vector<unsigned char> buffer(chunkSize);

        MEMORY_BASIC_INFORMATION info{};

        while (address < maxAddress &&
            VirtualQueryEx(
                hProcess,
                reinterpret_cast<LPCVOID>(address),
                &info,
                sizeof(info)) == sizeof(info))
        {
            const uintptr_t regionStart =
                reinterpret_cast<uintptr_t>(info.BaseAddress);

            const uintptr_t regionEnd =
                regionStart + info.RegionSize;

            if (IsJitRegion(info))
            {
                uintptr_t chunkStart = regionStart;

                while (chunkStart < regionEnd)
                {
                    const SIZE_T bytesToRead =
                        static_cast<SIZE_T>(
                            (std::min)(
                                static_cast<uintptr_t>(chunkSize),
                                regionEnd - chunkStart));

                    if (bytesToRead >= patternLength &&
                        ReadBytes(hProcess, chunkStart, buffer.data(), bytesToRead))
                    {
                        for (SIZE_T i = 0; i + patternLength <= bytesToRead; ++i)
                        {
                            // Both patterns begin with F3 0F 10 85.
                            if (buffer[i] != 0xF3)
                            {
                                continue;
                            }

                            if (MatchesAt(&buffer[i], balancePattern))
                            {
                                balanceMatches.push_back(chunkStart + i);
                            }
                            else if (MatchesAt(&buffer[i], damagePattern))
                            {
                                damageMatches.push_back(chunkStart + i);
                            }
                        }
                    }

                    if (bytesToRead < chunkSize)
                    {
                        break;
                    }

                    chunkStart += bytesToRead - (patternLength - 1);
                }
            }

            // Guard against a zero-sized region causing an endless loop.
            if (regionEnd <= address)
            {
                break;
            }

            address = regionEnd;
        }
    }

    // This resolves "movss xmm1,[rip+disp32]" to the address of its 5.0f literal.
    uintptr_t ResolveLiteral(
        HANDLE hProcess,
        uintptr_t match)
    {
        const uintptr_t instruction =
            match + DamageFlinchSignatures::MOVSS_OFFSET;

        std::int32_t disp32 = 0;

        if (!ReadBytes(
            hProcess,
            instruction + DamageFlinchSignatures::DISP32_OFFSET,
            &disp32,
            sizeof(disp32)))
        {
            return 0;
        }

        // RIP-relative addressing is relative to the next instruction.
        const uintptr_t literal =
            instruction +
            DamageFlinchSignatures::MOVSS_LENGTH +
            static_cast<std::intptr_t>(disp32);

        // The constant pool follows the method's code. Anything else means
        // this is not the method we expect.
        if (literal <= match ||
            literal - match > DamageFlinchSignatures::MAX_LITERAL_DISTANCE)
        {
            return 0;
        }

        return literal;
    }

    // This writes 4 bytes to a literal. The JIT page is normally already
    // PAGE_EXECUTE_READWRITE, so the VirtualProtectEx path is only a fallback.
    bool WriteLiteral(
        HANDLE hProcess,
        uintptr_t literal,
        const unsigned char (&bytes)[4])
    {
        SIZE_T bytesWritten = 0;

        bool success =
            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(literal),
                bytes,
                sizeof(bytes),
                &bytesWritten) != FALSE &&
            bytesWritten == sizeof(bytes);

        if (!success)
        {
            DWORD oldProtect = 0;

            if (VirtualProtectEx(
                hProcess,
                reinterpret_cast<LPVOID>(literal),
                sizeof(bytes),
                PAGE_EXECUTE_READWRITE,
                &oldProtect))
            {
                success =
                    WriteProcessMemory(
                        hProcess,
                        reinterpret_cast<LPVOID>(literal),
                        bytes,
                        sizeof(bytes),
                        &bytesWritten) != FALSE &&
                    bytesWritten == sizeof(bytes);

                VirtualProtectEx(
                    hProcess,
                    reinterpret_cast<LPVOID>(literal),
                    sizeof(bytes),
                    oldProtect,
                    &oldProtect);
            }
        }

        // The literal is read as data, so this is not strictly required on x86.
        // It is harmless and keeps the patch correct if the JIT page is ever
        // treated as code.
        FlushInstructionCache(
            hProcess,
            reinterpret_cast<LPCVOID>(literal),
            sizeof(bytes));

        return success;
    }

    bool BytesEqual(
        const unsigned char (&a)[4],
        const unsigned char (&b)[4])
    {
        return std::memcmp(a, b, 4) == 0;
    }
}


const char* DamageFlinchPatch::GetStatusText() const
{
    switch (status_)
    {
    case Status::Off:
        return "OFF";
    case Status::WaitingForJit:
        return "ON (waiting for first hit)";
    case Status::Active:
        return "ON";
    case Status::Failed:
        return "ON (failed - unexpected bytes)";
    }

    return "OFF";
}


bool DamageFlinchPatch::ValidateGate(
    HANDLE hProcess,
    const Gate& gate,
    const char* pattern) const
{
    if (gate.match == 0 ||
        gate.literal == 0)
    {
        return false;
    }

    const Pattern parsed =
        ParsePattern(pattern);

    std::vector<unsigned char> code(parsed.size());

    if (!ReadBytes(hProcess, gate.match, code.data(), code.size()) ||
        !MatchesAt(code.data(), parsed))
    {
        return false;
    }

    if (ResolveLiteral(hProcess, gate.match) != gate.literal)
    {
        return false;
    }

    unsigned char current[4]{};

    if (!ReadBytes(hProcess, gate.literal, current, sizeof(current)))
    {
        return false;
    }

    return BytesEqual(current, DamageFlinchSignatures::NORMAL_BYTES) ||
        BytesEqual(current, DamageFlinchSignatures::DISABLED_BYTES);
}


bool DamageFlinchPatch::FindGates(HANDLE hProcess)
{
    // Reuse cached addresses while they still validate.
    if (ValidateGate(hProcess, balanceGate_, DamageFlinchSignatures::BALANCE_GATE) &&
        ValidateGate(hProcess, damageGate_, DamageFlinchSignatures::DAMAGE_GATE))
    {
        return true;
    }

    balanceGate_ = {};
    damageGate_ = {};

    std::vector<uintptr_t> balanceMatches;
    std::vector<uintptr_t> damageMatches;

    ScanJitRegions(
        hProcess,
        ParsePattern(DamageFlinchSignatures::BALANCE_GATE),
        ParsePattern(DamageFlinchSignatures::DAMAGE_GATE),
        balanceMatches,
        damageMatches);

    // Zero matches means ReceivedDamage is not JIT-compiled yet.
    // More than one would be ambiguous, so nothing is touched.
    if (balanceMatches.size() != 1 ||
        damageMatches.size() != 1)
    {
        return false;
    }

    // Both gates belong to the same method at a fixed distance apart.
    if (damageMatches[0] !=
        balanceMatches[0] + DamageFlinchSignatures::DAMAGE_GATE_AFTER_BALANCE_GATE)
    {
        return false;
    }

    balanceGate_.match = balanceMatches[0];
    balanceGate_.literal = ResolveLiteral(hProcess, balanceGate_.match);

    damageGate_.match = damageMatches[0];
    damageGate_.literal = ResolveLiteral(hProcess, damageGate_.match);

    if (!ValidateGate(hProcess, balanceGate_, DamageFlinchSignatures::BALANCE_GATE) ||
        !ValidateGate(hProcess, damageGate_, DamageFlinchSignatures::DAMAGE_GATE))
    {
        balanceGate_ = {};
        damageGate_ = {};

        return false;
    }

    return true;
}


bool DamageFlinchPatch::PatchGate(
    HANDLE hProcess,
    Gate& gate)
{
    if (gate.patched)
    {
        return true;
    }

    unsigned char current[4]{};

    if (!ReadBytes(hProcess, gate.literal, current, sizeof(current)))
    {
        return false;
    }

    if (BytesEqual(current, DamageFlinchSignatures::NORMAL_BYTES))
    {
        std::memcpy(gate.original, current, sizeof(current));
    }
    else if (BytesEqual(current, DamageFlinchSignatures::DISABLED_BYTES))
    {
        // A previous trainer session left this patched (for example after a crash).
        // The game's real value is 5.0f, so restore to that rather than FLT_MAX.
        std::memcpy(
            gate.original,
            DamageFlinchSignatures::NORMAL_BYTES,
            sizeof(gate.original));
    }
    else
    {
        // An unknown value means this is not the build we analysed.
        return false;
    }

    if (!WriteLiteral(hProcess, gate.literal, DamageFlinchSignatures::DISABLED_BYTES))
    {
        return false;
    }

    gate.patched = true;

    return true;
}


void DamageFlinchPatch::RestoreGate(
    HANDLE hProcess,
    Gate& gate,
    const char* pattern)
{
    if (!gate.patched)
    {
        return;
    }

    // Only write back if the method is still where we patched it and the
    // literal still holds our FLT_MAX.
    unsigned char current[4]{};

    if (ValidateGate(hProcess, gate, pattern) &&
        ReadBytes(hProcess, gate.literal, current, sizeof(current)) &&
        BytesEqual(current, DamageFlinchSignatures::DISABLED_BYTES))
    {
        WriteLiteral(hProcess, gate.literal, gate.original);
    }

    gate.patched = false;
}


void DamageFlinchPatch::Update(
    HANDLE hProcess,
    bool enabled)
{
    const ULONGLONG now = GetTickCount64();

    if (!enabled)
    {
        if (balanceGate_.patched ||
            damageGate_.patched)
        {
            Restore(hProcess);
        }

        status_ = Status::Off;
        nextScanTick_ = 0;

        return;
    }

    // A failed patch is not retried until the feature is toggled off and on,
    // so an unexpected game build is never written to repeatedly.
    if (status_ == Status::Failed)
    {
        return;
    }

    if (status_ == Status::Active)
    {
        // An applied patch needs no further writes. It is re-checked
        // occasionally so a changed method is noticed and rescanned.
        if (now < nextVerifyTick_)
        {
            return;
        }

        nextVerifyTick_ = now + VERIFY_INTERVAL_MS;

        if (ValidateGate(hProcess, balanceGate_, DamageFlinchSignatures::BALANCE_GATE) &&
            ValidateGate(hProcess, damageGate_, DamageFlinchSignatures::DAMAGE_GATE))
        {
            return;
        }

        // The method moved or disappeared. Forget it and look again.
        balanceGate_ = {};
        damageGate_ = {};
        status_ = Status::WaitingForJit;
        nextScanTick_ = 0;
    }

    if (now < nextScanTick_)
    {
        return;
    }

    nextScanTick_ = now + SCAN_INTERVAL_MS;

    if (!FindGates(hProcess))
    {
        status_ = Status::WaitingForJit;
        return;
    }

    const bool balancePatched = PatchGate(hProcess, balanceGate_);
    const bool damagePatched = PatchGate(hProcess, damageGate_);

    if (balancePatched &&
        damagePatched)
    {
        status_ = Status::Active;
        nextVerifyTick_ = now + VERIFY_INTERVAL_MS;
    }
    else
    {
        // Never leave one gate patched on its own.
        Restore(hProcess);
        status_ = Status::Failed;
    }
}


void DamageFlinchPatch::Restore(HANDLE hProcess)
{
    RestoreGate(hProcess, balanceGate_, DamageFlinchSignatures::BALANCE_GATE);
    RestoreGate(hProcess, damageGate_, DamageFlinchSignatures::DAMAGE_GATE);
}
