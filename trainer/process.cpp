#include "process.h"
#include "addresses.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace
{
    // This stores the process ID being searched and the best matching
    // top-level window found so far.
    struct WindowSearchData
    {
        DWORD processId = 0;
        HWND window = nullptr;
        long long largestClientArea = 0;
    };

    // This caches the stable Mono information needed to read
    // ActorManager.instance quickly after the first lookup.
    struct ActorManagerMonoCache
    {
        DWORD processId = 0;

        uintptr_t monoBase = 0;

        uintptr_t rootDomain = 0;

        uintptr_t actorManagerClass = 0;

        uintptr_t actorManagerVtable = 0;

        uintptr_t staticData = 0;
    };

    // This safely reads one typed value from Ravenfield.
    template <typename T>
    bool ReadRemoteValue(
        HANDLE hProcess,
        uintptr_t address,
        T& outValue)
    {
        outValue = {};

        if (hProcess == nullptr ||
            address == 0)
        {
            return false;
        }

        SIZE_T bytesRead = 0;

        const BOOL success =
            ReadProcessMemory(
                hProcess,
                reinterpret_cast<LPCVOID>(address),
                &outValue,
                sizeof(T),
                &bytesRead);

        return success &&
            bytesRead == sizeof(T);
    }

    // This safely reads one continuous block from Ravenfield.
    bool ReadRemoteBuffer(
        HANDLE hProcess,
        uintptr_t address,
        void* output,
        SIZE_T size)
    {
        if (hProcess == nullptr ||
            address == 0 ||
            output == nullptr ||
            size == 0)
        {
            return false;
        }

        SIZE_T bytesRead = 0;

        const BOOL success =
            ReadProcessMemory(
                hProcess,
                reinterpret_cast<LPCVOID>(address),
                output,
                size,
                &bytesRead);

        return success &&
            bytesRead == size;
    }

    // This reads a small null-terminated string from the remote process.
    bool ReadRemoteString(
        HANDLE hProcess,
        uintptr_t address,
        std::string& outString,
        SIZE_T maxLength = 128)
    {
        outString.clear();

        if (address == 0 ||
            maxLength < 2)
        {
            return false;
        }

        std::vector<char> buffer(
            maxLength,
            '\0');

        SIZE_T bytesRead = 0;

        const BOOL success =
            ReadProcessMemory(
                hProcess,
                reinterpret_cast<LPCVOID>(address),
                buffer.data(),
                buffer.size(),
                &bytesRead);

        if (!success ||
            bytesRead == 0)
        {
            return false;
        }

        // Parenthesizing std::min prevents Windows.h's min macro from interfering.
        const SIZE_T usableBytes =
            (std::min)(
                bytesRead,
                buffer.size());

        const auto stringEnd =
            std::find(
                buffer.begin(),
                buffer.begin() + usableBytes,
                '\0');

        if (stringEnd ==
            buffer.begin() + usableBytes)
        {
            return false;
        }

        outString.assign(
            buffer.begin(),
            stringEnd);

        return true;
    }

    // This finds one module and returns both its base address and image size.
    bool GetRemoteModuleInfo(
        DWORD procId,
        const wchar_t* modName,
        uintptr_t& outBase,
        DWORD& outSize)
    {
        outBase = 0;
        outSize = 0;

        HANDLE snapshot =
            CreateToolhelp32Snapshot(
                TH32CS_SNAPMODULE |
                TH32CS_SNAPMODULE32,
                procId);

        if (snapshot ==
            INVALID_HANDLE_VALUE)
        {
            return false;
        }

        MODULEENTRY32 moduleEntry{};
        moduleEntry.dwSize =
            sizeof(moduleEntry);

        if (Module32First(
            snapshot,
            &moduleEntry))
        {
            do
            {
                if (!_wcsicmp(
                    moduleEntry.szModule,
                    modName))
                {
                    outBase =
                        reinterpret_cast<uintptr_t>(
                            moduleEntry.modBaseAddr);

                    outSize =
                        moduleEntry.modBaseSize;

                    CloseHandle(
                        snapshot);

                    return true;
                }

            } while (
                Module32Next(
                    snapshot,
                    &moduleEntry));
        }

        CloseHandle(
            snapshot);

        return false;
    }

    // This resolves one exported function by parsing the target module's
    // PE export table directly from Ravenfield's memory.
    uintptr_t FindRemoteExport(
        HANDLE hProcess,
        uintptr_t moduleBase,
        const char* exportName)
    {
        if (moduleBase == 0 ||
            exportName == nullptr)
        {
            return 0;
        }

        IMAGE_DOS_HEADER dosHeader{};

        if (!ReadRemoteValue(
            hProcess,
            moduleBase,
            dosHeader) ||
            dosHeader.e_magic !=
            IMAGE_DOS_SIGNATURE)
        {
            return 0;
        }

        if (dosHeader.e_lfanew <= 0 ||
            dosHeader.e_lfanew >
            0x100000)
        {
            return 0;
        }

        IMAGE_NT_HEADERS64 ntHeaders{};

        if (!ReadRemoteValue(
            hProcess,
            moduleBase +
            static_cast<uintptr_t>(
                dosHeader.e_lfanew),
            ntHeaders))
        {
            return 0;
        }

        if (ntHeaders.Signature !=
            IMAGE_NT_SIGNATURE ||
            ntHeaders.OptionalHeader.Magic !=
            IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        {
            return 0;
        }

        const IMAGE_DATA_DIRECTORY&
            exportDirectoryInfo =
            ntHeaders.OptionalHeader
            .DataDirectory[
                IMAGE_DIRECTORY_ENTRY_EXPORT];

        if (exportDirectoryInfo.VirtualAddress == 0 ||
            exportDirectoryInfo.Size == 0)
        {
            return 0;
        }

        IMAGE_EXPORT_DIRECTORY
            exportDirectory{};

        if (!ReadRemoteValue(
            hProcess,
            moduleBase +
            exportDirectoryInfo.VirtualAddress,
            exportDirectory))
        {
            return 0;
        }

        // Reject obviously corrupt export tables.
        if (exportDirectory.NumberOfNames == 0 ||
            exportDirectory.NumberOfFunctions == 0 ||
            exportDirectory.NumberOfNames >
            100000 ||
            exportDirectory.NumberOfFunctions >
            100000)
        {
            return 0;
        }

        std::vector<DWORD> nameRvas(
            exportDirectory.NumberOfNames);

        std::vector<WORD> ordinals(
            exportDirectory.NumberOfNames);

        std::vector<DWORD> functionRvas(
            exportDirectory.NumberOfFunctions);

        if (!ReadRemoteBuffer(
            hProcess,
            moduleBase +
            exportDirectory.AddressOfNames,
            nameRvas.data(),
            nameRvas.size() *
            sizeof(DWORD)))
        {
            return 0;
        }

        if (!ReadRemoteBuffer(
            hProcess,
            moduleBase +
            exportDirectory.AddressOfNameOrdinals,
            ordinals.data(),
            ordinals.size() *
            sizeof(WORD)))
        {
            return 0;
        }

        if (!ReadRemoteBuffer(
            hProcess,
            moduleBase +
            exportDirectory.AddressOfFunctions,
            functionRvas.data(),
            functionRvas.size() *
            sizeof(DWORD)))
        {
            return 0;
        }

        for (SIZE_T i = 0;
            i < nameRvas.size();
            ++i)
        {
            std::string currentName;

            if (!ReadRemoteString(
                hProcess,
                moduleBase +
                nameRvas[i],
                currentName))
            {
                continue;
            }

            if (currentName !=
                exportName)
            {
                continue;
            }

            const WORD ordinal =
                ordinals[i];

            if (ordinal >=
                functionRvas.size())
            {
                return 0;
            }

            const DWORD functionRva =
                functionRvas[ordinal];

            // An RVA inside the export directory itself represents
            // a forwarded export instead of executable code.
            const DWORD exportStart =
                exportDirectoryInfo.VirtualAddress;

            const DWORD exportEnd =
                exportStart +
                exportDirectoryInfo.Size;

            if (functionRva >= exportStart &&
                functionRva < exportEnd)
            {
                return 0;
            }

            return moduleBase +
                functionRva;
        }

        return 0;
    }

    // mono_get_root_domain currently begins with:
    //
    // 48 8B 05 xx xx xx xx
    //
    // mov rax, [rip + displacement]
    //
    // This decodes the RIP-relative address instead of hard-coding
    // mono-2.0-bdwgc.dll + 0x49DD18.
    uintptr_t DecodeMonoRootDomainGlobal(
        HANDLE hProcess,
        uintptr_t monoGetRootDomain)
    {
        std::array<unsigned char, 8> code{};

        if (!ReadRemoteBuffer(
            hProcess,
            monoGetRootDomain,
            code.data(),
            code.size()))
        {
            return 0;
        }

        if (code[0] != 0x48 ||
            code[1] != 0x8B ||
            code[2] != 0x05)
        {
            return 0;
        }

        std::int32_t displacement = 0;

        std::memcpy(
            &displacement,
            code.data() + 3,
            sizeof(displacement));

        // RIP-relative addressing uses the address immediately after
        // the seven-byte MOV instruction.
        const std::intptr_t nextInstruction =
            static_cast<std::intptr_t>(
                monoGetRootDomain + 7);

        return static_cast<uintptr_t>(
            nextInstruction +
            static_cast<std::intptr_t>(
                displacement));
    }

    // This confirms that a candidate ActorManager object belongs to
    // the ActorManager MonoVTable discovered from metadata.
    bool ValidateActorManagerObject(
        HANDLE hProcess,
        uintptr_t actorManager,
        uintptr_t expectedVtable)
    {
        if (actorManager == 0 ||
            expectedVtable == 0)
        {
            return false;
        }

        uintptr_t objectVtable = 0;

        if (!ReadRemoteValue(
            hProcess,
            actorManager,
            objectVtable))
        {
            return false;
        }

        return objectVtable ==
            expectedVtable;
    }

    // This performs the expensive part of the lookup once:
    //
    // Mono root domain
    // -> vtable collection
    // -> class name "ActorManager"
    // -> ActorManager MonoVTable
    // -> static-data block
    bool BuildActorManagerMonoCache(
        HANDLE hProcess,
        DWORD procId,
        ActorManagerMonoCache& cache)
    {
        cache = {};

        cache.processId =
            procId;

        DWORD monoSize = 0;

        if (!GetRemoteModuleInfo(
            procId,
            L"mono-2.0-bdwgc.dll",
            cache.monoBase,
            monoSize))
        {
            return false;
        }

        // Find mono_get_root_domain from the Mono DLL's actual export table.
        const uintptr_t monoGetRootDomain =
            FindRemoteExport(
                hProcess,
                cache.monoBase,
                "mono_get_root_domain");

        if (monoGetRootDomain == 0)
        {
            return false;
        }

        // Decode the RIP-relative global used by mono_get_root_domain.
        const uintptr_t rootDomainGlobal =
            DecodeMonoRootDomainGlobal(
                hProcess,
                monoGetRootDomain);

        if (rootDomainGlobal == 0)
        {
            return false;
        }

        // Read the current root MonoDomain.
        if (!ReadRemoteValue(
            hProcess,
            rootDomainGlobal,
            cache.rootDomain) ||
            cache.rootDomain == 0)
        {
            return false;
        }

        // MonoDomain + 0xE0 points to the GPtrArray containing
        // the domain's MonoVTable pointers.
        uintptr_t vtableArray = 0;

        if (!ReadRemoteValue(
            hProcess,
            cache.rootDomain +
            MonoOffsets::DOMAIN_VTABLE_ARRAY,
            vtableArray) ||
            vtableArray == 0)
        {
            return false;
        }

        uintptr_t vtableData = 0;
        std::uint32_t vtableCount = 0;

        if (!ReadRemoteValue(
            hProcess,
            vtableArray +
            MonoOffsets::GPTR_ARRAY_DATA,
            vtableData) ||
            vtableData == 0)
        {
            return false;
        }

        if (!ReadRemoteValue(
            hProcess,
            vtableArray +
            MonoOffsets::GPTR_ARRAY_LENGTH,
            vtableCount))
        {
            return false;
        }

        // A few thousand entries are normal.
        // This upper bound prevents a corrupt pointer from allocating
        // an unreasonable amount of memory.
        if (vtableCount == 0 ||
            vtableCount > 100000)
        {
            return false;
        }

        std::vector<uintptr_t> vtables(
            vtableCount);

        if (!ReadRemoteBuffer(
            hProcess,
            vtableData,
            vtables.data(),
            vtables.size() *
            sizeof(uintptr_t)))
        {
            return false;
        }

        uintptr_t matchedClass = 0;
        uintptr_t matchedVtable = 0;

        std::size_t matchCount = 0;

        // The array index is intentionally ignored because it changed
        // between the two Ravenfield runs.
        for (const uintptr_t vtable :
        vtables)
        {
            if (vtable == 0)
            {
                continue;
            }

            uintptr_t klass = 0;

            if (!ReadRemoteValue(
                hProcess,
                vtable +
                MonoOffsets::VTABLE_CLASS,
                klass) ||
                klass == 0)
            {
                continue;
            }

            uintptr_t namePointer = 0;

            if (!ReadRemoteValue(
                hProcess,
                klass +
                MonoOffsets::CLASS_NAME,
                namePointer) ||
                namePointer == 0)
            {
                continue;
            }

            std::string className;

            if (!ReadRemoteString(
                hProcess,
                namePointer,
                className,
                64))
            {
                continue;
            }

            if (className !=
                "ActorManager")
            {
                continue;
            }

            // Claude verified that the desired ActorManager class has
            // an empty namespace, so use that as an additional discriminator.
            uintptr_t namespacePointer = 0;

            if (!ReadRemoteValue(
                hProcess,
                klass +
                MonoOffsets::CLASS_NAMESPACE,
                namespacePointer) ||
                namespacePointer == 0)
            {
                continue;
            }

            char namespaceFirstCharacter =
                '\0';

            if (!ReadRemoteValue(
                hProcess,
                namespacePointer,
                namespaceFirstCharacter))
            {
                continue;
            }

            if (namespaceFirstCharacter !=
                '\0')
            {
                continue;
            }

            // The vtable should belong to the root domain we are scanning.
            uintptr_t vtableDomain = 0;

            if (!ReadRemoteValue(
                hProcess,
                vtable +
                MonoOffsets::VTABLE_DOMAIN,
                vtableDomain) ||
                vtableDomain !=
                cache.rootDomain)
            {
                continue;
            }

            ++matchCount;

            matchedClass =
                klass;

            matchedVtable =
                vtable;
        }

        // There should be exactly one ActorManager class.
        if (matchCount != 1 ||
            matchedClass == 0 ||
            matchedVtable == 0)
        {
            return false;
        }

        cache.actorManagerClass =
            matchedClass;

        cache.actorManagerVtable =
            matchedVtable;

        // ActorManager's static-field data is currently at vtable + 0x60.
        if (!ReadRemoteValue(
            hProcess,
            cache.actorManagerVtable +
            MonoOffsets::VTABLE_STATIC_DATA,
            cache.staticData) ||
            cache.staticData == 0)
        {
            return false;
        }

        return true;
    }

    // EnumWindows calls this once for each top-level desktop window.
    BOOL CALLBACK FindMainWindowCallback(
        HWND hwnd,
        LPARAM lParam)
    {
        // This recovers the search state passed by FindMainWindow().
        WindowSearchData* search =
            reinterpret_cast<WindowSearchData*>(
                lParam);

        // Invalid search state should stop enumeration because
        // continuing cannot produce a result.
        if (search == nullptr)
        {
            return FALSE;
        }

        // This obtains the process ID that owns the current top-level window.
        DWORD windowProcessId = 0;

        GetWindowThreadProcessId(
            hwnd,
            &windowProcessId);

        // Windows owned by other processes cannot be Ravenfield's game window.
        if (windowProcessId !=
            search->processId)
        {
            return TRUE;
        }

        // Invisible or owned popup windows are skipped in favor of
        // the main visible game surface.
        if (!IsWindowVisible(hwnd) ||
            GetWindow(
                hwnd,
                GW_OWNER) != nullptr)
        {
            return TRUE;
        }

        // This reads the candidate's client rectangle so tiny helper
        // windows can be ignored.
        RECT clientRect{};

        if (!GetClientRect(
            hwnd,
            &clientRect))
        {
            return TRUE;
        }

        // This calculates the visible client area for the current candidate.
        const long long width =
            static_cast<long long>(
                clientRect.right -
                clientRect.left);

        const long long height =
            static_cast<long long>(
                clientRect.bottom -
                clientRect.top);

        const long long area =
            width *
            height;

        // The largest visible client area is the most reliable
        // Ravenfield main-window candidate.
        if (width > 0 &&
            height > 0 &&
            area >
            search->largestClientArea)
        {
            search->largestClientArea =
                area;

            search->window =
                hwnd;
        }

        // Returning TRUE tells EnumWindows to keep looking.
        return TRUE;
    }
}


DWORD GetProcessId(
    const wchar_t* proc)
{
    DWORD procID = 0;

    HANDLE hSnap =
        CreateToolhelp32Snapshot(
            TH32CS_SNAPPROCESS,
            0);

    if (hSnap ==
        INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    PROCESSENTRY32 procEntry{};
    procEntry.dwSize =
        sizeof(procEntry);

    if (Process32First(
        hSnap,
        &procEntry))
    {
        do
        {
            if (!_wcsicmp(
                procEntry.szExeFile,
                proc))
            {
                procID =
                    procEntry.th32ProcessID;

                break;
            }

        } while (
            Process32Next(
                hSnap,
                &procEntry));
    }

    CloseHandle(
        hSnap);

    return procID;
}


uintptr_t GetModuleBaseAddress(
    DWORD procId,
    const wchar_t* modName)
{
    uintptr_t modBaseAddr = 0;

    HANDLE hSnap =
        CreateToolhelp32Snapshot(
            TH32CS_SNAPMODULE |
            TH32CS_SNAPMODULE32,
            procId);

    if (hSnap ==
        INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    MODULEENTRY32 modEntry{};
    modEntry.dwSize =
        sizeof(modEntry);

    if (Module32First(
        hSnap,
        &modEntry))
    {
        do
        {
            std::wcout
                << L"Found module: "
                << modEntry.szModule
                << L" at 0x"
                << std::hex
                << reinterpret_cast<uintptr_t>(
                    modEntry.modBaseAddr)
                << std::dec
                << std::endl;

            if (!_wcsicmp(
                modEntry.szModule,
                modName))
            {
                modBaseAddr =
                    reinterpret_cast<uintptr_t>(
                        modEntry.modBaseAddr);

                std::wcout
                    << L"MATCHED: "
                    << modEntry.szModule
                    << L" at 0x"
                    << std::hex
                    << modBaseAddr
                    << std::dec
                    << std::endl;

                break;
            }

        } while (
            Module32Next(
                hSnap,
                &modEntry));
    }

    CloseHandle(
        hSnap);

    return modBaseAddr;
}


uintptr_t findDMAAddy(
    HANDLE hProc,
    uintptr_t ptr,
    std::vector<unsigned int> offsets)
{
    uintptr_t addr =
        ptr;

    for (unsigned int i = 0;
        i < offsets.size();
        ++i)
    {
        ReadProcessMemory(
            hProc,
            reinterpret_cast<BYTE*>(
                addr),
            &addr,
            sizeof(addr),
            nullptr);

        addr +=
            offsets[i];
    }

    return addr;
}


HWND FindMainWindow(
    DWORD procId)
{
    // This initializes a search that considers only windows
    // owned by Ravenfield's process ID.
    WindowSearchData search{};

    search.processId =
        procId;

    // EnumWindows walks every top-level desktop window and lets
    // the callback select the best match.
    EnumWindows(
        FindMainWindowCallback,
        reinterpret_cast<LPARAM>(
            &search));

    // This returns the largest visible Ravenfield-owned client window.
    return search.window;
}


uintptr_t FindActorManagerViaMono(
    HANDLE hProcess,
    DWORD procId,
    bool* outJustResolved)
{
    if (outJustResolved != nullptr)
    {
        *outJustResolved = false;
    }

    // A failed rebuild walks thousands of Mono vtables, so failed attempts
    // are retried at most once every two seconds instead of every frame.
    static ULONGLONG nextRebuildTick = 0;

    // The expensive class-name/vtable search is cached after the first
    // successful lookup. ActorManager.instance itself is still reread
    // every call, so a new instance can be picked up after a scene change.
    static ActorManagerMonoCache cache{};

    // A different Ravenfield process means every cached Mono address
    // belongs to the old process and must be discarded.
    if (cache.processId !=
        procId)
    {
        cache = {};
    }

    // Build the stable Mono metadata path if it has not been located yet.
    if (cache.staticData == 0)
    {
        const ULONGLONG now =
            GetTickCount64();

        if (now < nextRebuildTick)
        {
            return 0;
        }

        if (!BuildActorManagerMonoCache(
            hProcess,
            procId,
            cache))
        {
            nextRebuildTick =
                now + 2000;

            return 0;
        }

        if (outJustResolved != nullptr)
        {
            *outJustResolved = true;
        }
    }

    uintptr_t actorManager = 0;

    // ActorManager.instance is confirmed by Mono metadata to occupy
    // static-data offset 0x0 in this Ravenfield build.
    if (!ReadRemoteValue(
        hProcess,
        cache.staticData +
        MonoOffsets::ACTOR_MANAGER_INSTANCE,
        actorManager))
    {
        // If the cached static-data location becomes unreadable,
        // invalidate the cache so the next call rebuilds everything.
        cache = {};

        return 0;
    }

    // A null singleton can legitimately occur while the game is loading.
    if (actorManager == 0)
    {
        return 0;
    }

    // Confirm that the singleton object actually belongs to the
    // ActorManager MonoVTable we found by class name.
    //
    // Outside a match (for example on the main menu) the static field can
    // hold a stale object that fails this check. That says nothing about the
    // cached class/vtable/static-data path, which stays valid for the whole
    // process, so the cache is kept and the caller simply gets "no instance".
    if (!ValidateActorManagerObject(
        hProcess,
        actorManager,
        cache.actorManagerVtable))
    {
        return 0;
    }

    return actorManager;
}