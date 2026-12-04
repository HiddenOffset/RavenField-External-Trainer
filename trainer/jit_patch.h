#pragma once

#include <Windows.h>
#include <cstdint>
#include <vector>

// Helpers for finding and patching 4-byte float literals inside Mono's
// JIT-compiled code.
//
// Mono places compiled methods in committed, private, PAGE_EXECUTE_READWRITE
// memory, and each method keeps its float constants in a small pool after its
// code. A method only exists there after it has been called at least once.
namespace JitPatch
{
    // A parsed AOB pattern. -1 marks a "??" wildcard byte.
    using Pattern = std::vector<int>;

    // This converts "F3 0F ?? 40" into { 0xF3, 0x0F, -1, 0x40 }.
    Pattern ParsePattern(const char* text);

    // This returns every address in Mono's JIT regions where the pattern matches.
    std::vector<uintptr_t> FindPatternInJitRegions(
        HANDLE hProcess,
        const Pattern& pattern);

    // This reports whether the bytes currently at address match the pattern.
    bool PatternMatchesAt(
        HANDLE hProcess,
        uintptr_t address,
        const Pattern& pattern);

    // This resolves a RIP-relative "movss xmm,[rip+disp32]" to the address of
    // its float literal:
    //
    //     literal = instruction + instructionLength + disp32
    //
    // Returns 0 if the result is not within maxDistance bytes after match.
    uintptr_t ResolveRipLiteral(
        HANDLE hProcess,
        uintptr_t match,
        uintptr_t instructionOffset,
        uintptr_t disp32Offset,
        uintptr_t instructionLength,
        uintptr_t maxDistance);

    // This reads exactly 4 bytes.
    bool ReadLiteral(
        HANDLE hProcess,
        uintptr_t literal,
        unsigned char (&outBytes)[4]);

    // This writes exactly 4 bytes. The JIT page is normally already writable;
    // VirtualProtectEx is only used as a fallback.
    bool WriteLiteral(
        HANDLE hProcess,
        uintptr_t literal,
        const unsigned char (&bytes)[4]);

    bool BytesEqual(
        const unsigned char (&a)[4],
        const unsigned char (&b)[4]);
}
