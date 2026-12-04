#include "jit_patch.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace
{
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

    bool MatchesAt(
        const unsigned char* data,
        const JitPatch::Pattern& pattern)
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

    // Mono's JIT code lives in committed, private, PAGE_EXECUTE_READWRITE memory.
    // Only a few MB of Ravenfield's address space match this.
    bool IsJitRegion(const MEMORY_BASIC_INFORMATION& info)
    {
        return info.State == MEM_COMMIT &&
            info.Type == MEM_PRIVATE &&
            (info.Protect & PAGE_GUARD) == 0 &&
            (info.Protect & 0xFF) == PAGE_EXECUTE_READWRITE;
    }
}


JitPatch::Pattern JitPatch::ParsePattern(const char* text)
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


std::vector<uintptr_t> JitPatch::FindPatternInJitRegions(
    HANDLE hProcess,
    const Pattern& pattern)
{
    std::vector<uintptr_t> matches;

    if (hProcess == nullptr ||
        pattern.empty())
    {
        return matches;
    }

    SYSTEM_INFO systemInfo{};
    GetSystemInfo(&systemInfo);

    uintptr_t address =
        reinterpret_cast<uintptr_t>(
            systemInfo.lpMinimumApplicationAddress);

    const uintptr_t maxAddress =
        reinterpret_cast<uintptr_t>(
            systemInfo.lpMaximumApplicationAddress);

    const size_t patternLength =
        pattern.size();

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
                        if (MatchesAt(&buffer[i], pattern))
                        {
                            matches.push_back(chunkStart + i);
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

    return matches;
}


bool JitPatch::PatternMatchesAt(
    HANDLE hProcess,
    uintptr_t address,
    const Pattern& pattern)
{
    if (address == 0 ||
        pattern.empty())
    {
        return false;
    }

    std::vector<unsigned char> code(pattern.size());

    return ReadBytes(hProcess, address, code.data(), code.size()) &&
        MatchesAt(code.data(), pattern);
}


uintptr_t JitPatch::ResolveRipLiteral(
    HANDLE hProcess,
    uintptr_t match,
    uintptr_t instructionOffset,
    uintptr_t disp32Offset,
    uintptr_t instructionLength,
    uintptr_t maxDistance)
{
    const uintptr_t instruction =
        match + instructionOffset;

    std::int32_t disp32 = 0;

    if (!ReadBytes(
        hProcess,
        instruction + disp32Offset,
        &disp32,
        sizeof(disp32)))
    {
        return 0;
    }

    // RIP-relative addressing is relative to the next instruction.
    const uintptr_t literal =
        instruction +
        instructionLength +
        static_cast<std::intptr_t>(disp32);

    // The constant pool follows the method's code. Anything else means
    // this is not the method we expect.
    if (literal <= match ||
        literal - match > maxDistance)
    {
        return 0;
    }

    return literal;
}


bool JitPatch::ReadLiteral(
    HANDLE hProcess,
    uintptr_t literal,
    unsigned char (&outBytes)[4])
{
    return literal != 0 &&
        ReadBytes(hProcess, literal, outBytes, sizeof(outBytes));
}


bool JitPatch::WriteLiteral(
    HANDLE hProcess,
    uintptr_t literal,
    const unsigned char (&bytes)[4])
{
    if (literal == 0)
    {
        return false;
    }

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
    FlushInstructionCache(
        hProcess,
        reinterpret_cast<LPCVOID>(literal),
        sizeof(bytes));

    return success;
}


bool JitPatch::BytesEqual(
    const unsigned char (&a)[4],
    const unsigned char (&b)[4])
{
    return std::memcmp(a, b, 4) == 0;
}
