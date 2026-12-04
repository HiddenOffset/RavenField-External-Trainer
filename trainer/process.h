#pragma once

#include <vector>
#include <Windows.h>
#include <TlHelp32.h>

DWORD GetProcessId(const wchar_t* proc);

uintptr_t GetModuleBaseAddress(
    DWORD procId,
    const wchar_t* modName);

uintptr_t findDMAAddy(
    HANDLE hProc,
    uintptr_t ptr,
    std::vector<unsigned int> offsets);

// This finds the largest visible top-level window that belongs to Ravenfield.
HWND FindMainWindow(DWORD procId);

// This locates ActorManager.instance through Ravenfield's Mono runtime.
//
// Unlike the old UnityPlayer pointer chain, this finds the ActorManager class
// by name and reads its confirmed static "instance" field.
//
// outJustResolved is set to true only on the call that (re)built the Mono
// metadata cache, so the caller can show a one-time notice. Nothing is
// printed by this function.
uintptr_t FindActorManagerViaMono(
    HANDLE hProcess,
    DWORD procId,
    bool* outJustResolved = nullptr);