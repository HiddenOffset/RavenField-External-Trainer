// main.cpp defines the entry point to access RavenField.exe.

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>
#include <unordered_map>
#include <Windows.h>

#include "process.h"
#include "addresses.h"
#include "esp.h"
#include "overlay.h"
#include "damage_flinch.h"
#include "centered_aim.h"

namespace
{
    // Higher values make the mouse move toward the target more slowly.
    //
    // 1.0f would attempt to move the entire screen-space difference immediately.
    constexpr float kAimSmoothing = 1.0f;

    // Very tiny movements are ignored to reduce shaking once the crosshair reaches the target.
    constexpr float kAimDeadzone = 1.0f;

    // This checks whether Ravenfield currently owns the foreground window.
    bool IsRavenfieldForeground(HWND gameWindow)
    {
        // An invalid Ravenfield HWND cannot own the foreground.
        if (gameWindow == nullptr ||
            !IsWindow(gameWindow))
        {
            return false;
        }

        // This reads the currently focused window.
        HWND foreground =
            GetForegroundWindow();

        // No foreground window means we should not send mouse input.
        if (foreground == nullptr)
        {
            return false;
        }

        // This converts child windows into their top-level root window.
        HWND foregroundRoot =
            GetAncestor(
                foreground,
                GA_ROOT);

        // If GetAncestor fails, use the original foreground HWND.
        if (foregroundRoot == nullptr)
        {
            foregroundRoot =
                foreground;
        }

        // This returns true only while Ravenfield's top-level HWND owns focus.
        return foregroundRoot ==
            gameWindow;
    }

    // This moves the mouse toward one screen-space enemy target.
    void MoveMouseTowardTarget(
        const Vec2& target,
        int clientWidth,
        int clientHeight)
    {
        // Invalid client dimensions cannot produce a meaningful screen center.
        if (clientWidth <= 0 ||
            clientHeight <= 0)
        {
            return;
        }

        // This calculates the center of Ravenfield's client area.
        const float centerX =
            static_cast<float>(clientWidth) *
            0.5f;

        const float centerY =
            static_cast<float>(clientHeight) *
            0.5f;

        // This calculates how far the enemy is from the crosshair.
        const float differenceX =
            target.x -
            centerX;

        const float differenceY =
            target.y -
            centerY;

        // Tiny movements are ignored to prevent unnecessary jitter at the target.
        if (std::fabs(differenceX) <= kAimDeadzone &&
            std::fabs(differenceY) <= kAimDeadzone)
        {
            return;
        }

        // This divides the movement to produce a smoother pull toward the target.
        const float smoothedX =
            differenceX /
            kAimSmoothing;

        const float smoothedY =
            differenceY /
            kAimSmoothing;

        // SendInput expects relative mouse movement as integer values.
        const LONG mouseX =
            static_cast<LONG>(
                std::lround(
                    smoothedX));

        const LONG mouseY =
            static_cast<LONG>(
                std::lround(
                    smoothedY));

        // If rounding produced no movement, there is nothing useful to send.
        if (mouseX == 0 &&
            mouseY == 0)
        {
            return;
        }

        // This prepares one relative mouse movement event.
        INPUT input{};

        input.type =
            INPUT_MOUSE;

        input.mi.dx =
            mouseX;

        input.mi.dy =
            mouseY;

        input.mi.dwFlags =
            MOUSEEVENTF_MOVE;

        // This submits the synthetic mouse movement to Windows.
        SendInput(
            1,
            &input,
            sizeof(INPUT));
    }
}

void PrintWelcome()
{
    HANDLE hConsole =
        GetStdHandle(
            STD_OUTPUT_HANDLE);

    // Red text for "Raven".
    SetConsoleTextAttribute(
        hConsole,
        FOREGROUND_RED |
        FOREGROUND_INTENSITY);

    std::cout
        << "Raven";

    // White text for "field Trainer EA40".
    SetConsoleTextAttribute(
        hConsole,
        FOREGROUND_RED |
        FOREGROUND_GREEN |
        FOREGROUND_BLUE);

    std::cout
        << "field Trainer EA40, by hiddenOffset"
        << std::endl;

    std::cout
        << std::endl;

    // This briefly displays the welcome screen.
    Sleep(
        1000);

    // This clears the console before displaying the main trainer menu.
    system(
        "cls");
}

namespace
{
    // The trainer menu is split into pages. F1/F2/F3 open a section from
    // anywhere; INSERT goes back to Main (or exits when already on Main).
    enum class MenuPage
    {
        Main,
        Player,
        Weapon,
        AimVisual
    };

    // This is everything the menu displays.
    //
    // A fresh MenuView is built every loop and compared with the last one that
    // was drawn. The console is only cleared and redrawn when something visible
    // actually changed, so navigation never causes a constant "cls" flicker.
    struct MenuView
    {
        MenuPage page = MenuPage::Main;

        // Player page.
        bool healthEnabled = false;
        bool balanceEnabled = false;
        bool noDamageFlinchEnabled = false;
        const char* noDamageFlinchText = "OFF";
        float speedMultiValue = 1.0f;
        bool ignorePlayerEnabled = false;

        // Weapon page.
        bool ammoEnabled = false;
        bool ammoReserveEnabled = false;
        bool noRecoilEnabled = false;
        bool overHeatEnabled = false;
        // True while the trainer removes weapon bob, look sway and pitch tilt.
        bool weaponBobbingRemoved = false;
        const char* weaponBobbingText = "ON";

        // Aim / Visual page.
        bool visibleTargetsEnabled = false;
        bool espEnabled = false;

        // Short-lived notice shown under the menu.
        std::string notice;

        bool operator==(const MenuView&) const = default;
    };

    // Every menu line is laid out on this width so values line up.
    constexpr int kMenuWidth = 56;

    // Feature names are padded to this width so ON/OFF values form a column.
    constexpr int kFeatureNameWidth = 30;

    const char* OnOff(bool enabled)
    {
        return enabled ? "ON" : "OFF";
    }

    void PrintRule(char character)
    {
        std::cout
            << std::string(kMenuWidth, character)
            << std::endl;
    }

    // This prints text centered on the menu width.
    void PrintCentered(const std::string& text)
    {
        const int padding =
            (std::max)(
                0,
                (kMenuWidth - static_cast<int>(text.size())) / 2);

        std::cout
            << std::string(padding, ' ')
            << text
            << std::endl;
    }

    // This prints a page title between two "=" rules.
    void PrintPageHeader(const std::string& title)
    {
        PrintRule('=');
        PrintCentered(title);
        PrintRule('=');

        std::cout
            << std::endl;
    }

    // This prints one feature row, for example:
    //   [NUMPAD 1] Health                         OFF
    void PrintFeatureLine(
        const char* keyLabel,
        const char* featureName,
        const std::string& value)
    {
        std::cout
            << "  "
            << std::left
            << std::setw(11)
            << keyLabel
            << std::setw(kFeatureNameWidth)
            << featureName
            << value
            << std::right
            << std::endl;
    }

    // This prints the shared bottom of every section page.
    void PrintSectionFooter()
    {
        std::cout
            << std::endl
            << "  [F1] Player   [F2] Weapon   [F3] Aim / Visual"
            << std::endl
            << "  [INSERT] Back to Main"
            << std::endl;

        PrintRule('=');
    }

    // This formats the speed multiplier as "1x", "2x" or "3x".
    std::string FormatSpeed(float speedMultiValue)
    {
        return std::to_string(
            static_cast<int>(
                std::lround(speedMultiValue))) +
            "x";
    }

    // These count how many features in each section are currently active,
    // for the summary on the Main page.
    int CountPlayerEnabled(const MenuView& view)
    {
        return
            static_cast<int>(view.healthEnabled) +
            static_cast<int>(view.balanceEnabled) +
            static_cast<int>(view.noDamageFlinchEnabled) +
            static_cast<int>(view.speedMultiValue > 1.0f) +
            static_cast<int>(view.ignorePlayerEnabled);
    }

    int CountWeaponEnabled(const MenuView& view)
    {
        return
            static_cast<int>(view.ammoEnabled) +
            static_cast<int>(view.ammoReserveEnabled) +
            static_cast<int>(view.noRecoilEnabled) +
            static_cast<int>(view.overHeatEnabled) +
            static_cast<int>(view.weaponBobbingRemoved);
    }

    int CountAimVisualEnabled(const MenuView& view)
    {
        return
            static_cast<int>(view.visibleTargetsEnabled) +
            static_cast<int>(view.espEnabled);
    }

    // This prints one Main-page category row with its enabled count.
    void PrintCategoryLine(
        const char* keyLabel,
        const char* categoryName,
        int enabledCount)
    {
        std::cout
            << "  "
            << std::left
            << std::setw(6)
            << keyLabel
            << std::setw(28)
            << categoryName;

        if (enabledCount > 0)
        {
            std::cout
                << enabledCount
                << " enabled";
        }

        std::cout
            << std::right
            << std::endl;
    }

    void PrintMainPage(const MenuView& view)
    {
        PrintRule('=');
        PrintCentered("Ravenfield Trainer EA40");
        PrintCentered("version 1.7");
        PrintRule('=');

        std::cout
            << std::endl;

        PrintCategoryLine("[F1]", "Player", CountPlayerEnabled(view));
        PrintCategoryLine("[F2]", "Weapon", CountWeaponEnabled(view));
        PrintCategoryLine("[F3]", "Aim / Visual", CountAimVisualEnabled(view));

        std::cout
            << std::endl
            << "  [INSERT] Exit"
            << std::endl
            << std::endl;

        PrintRule('-');

        std::cout
            << "  Hold [LEFT ALT] to activate Aim Assist"
            << std::endl;

        PrintRule('=');
    }

    void PrintPlayerPage(const MenuView& view)
    {
        PrintPageHeader("PLAYER");

        PrintFeatureLine("[NUMPAD 1]", "Health", OnOff(view.healthEnabled));
        PrintFeatureLine("[NUMPAD 2]", "Infinite Balance", OnOff(view.balanceEnabled));
        PrintFeatureLine("[NUMPAD 3]", "No Damage Flinch", view.noDamageFlinchText);
        PrintFeatureLine("[NUMPAD 4]", "Speed Multiplier", FormatSpeed(view.speedMultiValue));
        PrintFeatureLine("[NUMPAD 5]", "Raise Y-Axis", "+0.125");
        PrintFeatureLine("[NUMPAD 6]", "Ignore Player", OnOff(view.ignorePlayerEnabled));

        PrintSectionFooter();
    }

    void PrintWeaponPage(const MenuView& view)
    {
        PrintPageHeader("WEAPON");

        PrintFeatureLine("[NUMPAD 1]", "Ammo", OnOff(view.ammoEnabled));
        PrintFeatureLine("[NUMPAD 2]", "Ammo Reserve", OnOff(view.ammoReserveEnabled));
        PrintFeatureLine("[NUMPAD 3]", "No Recoil", OnOff(view.noRecoilEnabled));
        PrintFeatureLine("[NUMPAD 4]", "No OverHeat", OnOff(view.overHeatEnabled));
        PrintFeatureLine("[NUMPAD 5]", "Weapon Bobbing", view.weaponBobbingText);

        PrintSectionFooter();
    }

    void PrintAimVisualPage(const MenuView& view)
    {
        PrintPageHeader("AIM / VISUAL");

        PrintFeatureLine("[NUMPAD 1]", "Visible Targets Only", OnOff(view.visibleTargetsEnabled));
        PrintFeatureLine("[NUMPAD 2]", "Bot Dot ESP", OnOff(view.espEnabled));

        // Aim Assist has no toggle, so it is shown as a hint under the list.
        std::cout
            << std::endl
            << "  Hold [LEFT ALT] to activate Aim Assist"
            << std::endl;

        PrintSectionFooter();
    }

    // This clears the console and draws the current page.
    void PrintMenu(const MenuView& view)
    {
        system(
            "cls");

        switch (view.page)
        {
        case MenuPage::Main:
            PrintMainPage(view);
            break;
        case MenuPage::Player:
            PrintPlayerPage(view);
            break;
        case MenuPage::Weapon:
            PrintWeaponPage(view);
            break;
        case MenuPage::AimVisual:
            PrintAimVisualPage(view);
            break;
        }

        // Short-lived notices (for example "Resolved ActorManager") appear here
        // and disappear when the menu is redrawn after they expire.
        if (!view.notice.empty())
        {
            std::cout
                << std::endl
                << "  "
                << view.notice
                << std::endl;
        }
    }

    // This detects the moment a key goes down, so one physical press performs
    // exactly one action no matter how long the key is held.
    //
    // Only the keys passed to the constructor are tracked. Update() must be
    // called once per loop before any WasPressed() checks.
    class KeyPressDetector
    {
    public:
        explicit KeyPressDetector(std::initializer_list<int> virtualKeys)
        {
            for (const int virtualKey : virtualKeys)
            {
                TrackedKey key{};

                key.virtualKey =
                    virtualKey;

                // Starting with the current state means a key that is already
                // held when the trainer starts does not fire immediately.
                key.isDown =
                    IsKeyDown(virtualKey);

                key.wasDown =
                    key.isDown;

                keys_.push_back(
                    key);
            }
        }

        // This reads the current state of every tracked key.
        void Update()
        {
            for (TrackedKey& key : keys_)
            {
                key.wasDown =
                    key.isDown;

                key.isDown =
                    IsKeyDown(key.virtualKey);
            }
        }

        // This is true only on the loop where the key went from up to down.
        bool WasPressed(int virtualKey) const
        {
            for (const TrackedKey& key : keys_)
            {
                if (key.virtualKey == virtualKey)
                {
                    return key.isDown && !key.wasDown;
                }
            }

            return false;
        }

    private:
        struct TrackedKey
        {
            int virtualKey = 0;
            bool isDown = false;
            bool wasDown = false;
        };

        static bool IsKeyDown(int virtualKey)
        {
            return (GetAsyncKeyState(virtualKey) & 0x8000) != 0;
        }

        std::vector<TrackedKey> keys_;
    };
}

uintptr_t ResolveAddress(
    HANDLE hProcess,
    uintptr_t moduleBase,
    const Address& addr)
{
    // This calculates the runtime address of the pointer-chain base.
    uintptr_t dynamicPtrBaseAddr =
        moduleBase +
        addr.baseOffset;

    // This resolves the multi-level pointer chain.
    return findDMAAddy(
        hProcess,
        dynamicPtrBaseAddr,
        addr.offsets);
}

namespace
{
    // These are the Weapon.Configuration float fields that together control
    // recoil, spread, snap, and rattle.
    constexpr std::array<uintptr_t, 18> kNoRecoilConfigurationOffsets = {
        GameOffsets::RECOIL_KICKBACK,
        GameOffsets::RECOIL_RANDOM_KICK,
        GameOffsets::RECOIL_SPREAD,
        GameOffsets::RECOIL_FOLLOWUP_SPREAD_GAIN,
        GameOffsets::RECOIL_FOLLOWUP_MAX_SPREAD_HIP,
        GameOffsets::RECOIL_FOLLOWUP_MAX_SPREAD_AIM,
        GameOffsets::RECOIL_FOLLOWUP_SPREAD_STAY_TIME,
        GameOffsets::RECOIL_FOLLOWUP_SPREAD_DISSIPATE_TIME,
        GameOffsets::RECOIL_SNAP_MAGNITUDE,
        GameOffsets::RECOIL_SNAP_DURATION,
        GameOffsets::RECOIL_SNAP_FREQUENCY,
        GameOffsets::RECOIL_RATTLE_MAGNITUDE,
        GameOffsets::RECOIL_RATTLE_DURATION,
        GameOffsets::RECOIL_RATTLE_FREQUENCY,
        GameOffsets::RECOIL_KICKBACK_PRONE_MULTIPLIER,
        GameOffsets::RECOIL_SPREAD_PRONE_MULTIPLIER,
        GameOffsets::RECOIL_FOLLOWUP_SPREAD_PRONE_MULTIPLIER,
        GameOffsets::RECOIL_SNAP_PRONE_MULTIPLIER
    };

    // This stores an untouched copy of every recoil-related float
    // from one configuration object.
    struct RecoilConfigurationBackup
    {
        std::array<float, kNoRecoilConfigurationOffsets.size()> values{};
    };

    // This safely reads one pointer-sized value from Ravenfield.
    bool ReadPointerValue(
        HANDLE hProcess,
        uintptr_t address,
        uintptr_t& outValue)
    {
        outValue = 0;

        SIZE_T bytesRead = 0;

        const BOOL success =
            ReadProcessMemory(
                hProcess,
                reinterpret_cast<LPCVOID>(
                    address),
                &outValue,
                sizeof(outValue),
                &bytesRead);

        return success &&
            bytesRead == sizeof(outValue);
    }

    // This safely reads one float from Ravenfield.
    bool ReadFloatValue(
        HANDLE hProcess,
        uintptr_t address,
        float& outValue)
    {
        outValue = 0.0f;

        SIZE_T bytesRead = 0;

        const BOOL success =
            ReadProcessMemory(
                hProcess,
                reinterpret_cast<LPCVOID>(
                    address),
                &outValue,
                sizeof(outValue),
                &bytesRead);

        return success &&
            bytesRead == sizeof(outValue);
    }

    // This safely writes one float to Ravenfield.
    bool WriteFloatValue(
        HANDLE hProcess,
        uintptr_t address,
        float value)
    {
        SIZE_T bytesWritten = 0;

        const BOOL success =
            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    address),
                &value,
                sizeof(value),
                &bytesWritten);

        return success &&
            bytesWritten == sizeof(value);
    }

    // This captures the complete original recoil block before
    // that configuration is modified.
    bool ReadRecoilConfiguration(
        HANDLE hProcess,
        uintptr_t configuration,
        RecoilConfigurationBackup& outBackup)
    {
        if (configuration == 0)
        {
            return false;
        }

        for (size_t i = 0;
            i < kNoRecoilConfigurationOffsets.size();
            ++i)
        {
            if (!ReadFloatValue(
                hProcess,
                configuration +
                kNoRecoilConfigurationOffsets[i],
                outBackup.values[i]))
            {
                return false;
            }
        }

        return true;
    }

    // This writes zero to every recoil/spread field in one configuration object.
    void ZeroRecoilConfiguration(
        HANDLE hProcess,
        uintptr_t configuration)
    {
        constexpr float zero =
            0.0f;

        for (const uintptr_t offset :
        kNoRecoilConfigurationOffsets)
        {
            WriteFloatValue(
                hProcess,
                configuration + offset,
                zero);
        }
    }

    // This restores one configuration object to the exact values captured
    // before No Recoil touched it.
    void RestoreRecoilConfiguration(
        HANDLE hProcess,
        uintptr_t configuration,
        const RecoilConfigurationBackup& backup)
    {
        for (size_t i = 0;
            i < kNoRecoilConfigurationOffsets.size();
            ++i)
        {
            WriteFloatValue(
                hProcess,
                configuration +
                kNoRecoilConfigurationOffsets[i],
                backup.values[i]);
        }
    }

    // This resolves the Weapon object currently equipped by the local player.
    bool GetCurrentWeapon(
        HANDLE hProcess,
        uintptr_t moduleBase,
        uintptr_t& outWeapon)
    {
        outWeapon = 0;

        // ResolveAddress returns the address of Actor.activeWeapon,
        // so one final pointer read obtains the actual Weapon object.
        const uintptr_t activeWeaponField =
            ResolveAddress(
                hProcess,
                moduleBase,
                GameAddresses::ACTIVE_WEAPON_FIELD);

        if (activeWeaponField == 0)
        {
            return false;
        }

        return ReadPointerValue(
            hProcess,
            activeWeaponField,
            outWeapon) &&
            outWeapon != 0;
    }

    // This applies No Recoil to the currently equipped weapon while
    // preserving original values per Weapon and per Configuration object.
    void ApplyNoRecoilToCurrentWeapon(
        HANDLE hProcess,
        uintptr_t moduleBase,
        std::unordered_map<uintptr_t, float>& runtimeSpreadBackups,
        std::unordered_map<uintptr_t, RecoilConfigurationBackup>&
        configurationBackups)
    {
        // This resolves the currently held Weapon object.
        uintptr_t weapon = 0;

        if (!GetCurrentWeapon(
            hProcess,
            moduleBase,
            weapon))
        {
            return;
        }

        // Weapon + 0x40 points to the Configuration object containing
        // the recoil values discovered in Cheat Engine.
        uintptr_t configuration = 0;

        if (!ReadPointerValue(
            hProcess,
            weapon +
            GameOffsets::WEAPON_CONFIGURATION,
            configuration) ||
            configuration == 0)
        {
            return;
        }

        // The old No Gun Spread feature used Weapon + 0x1A0.
        //
        // Save this once for each distinct Weapon object encountered.
        if (runtimeSpreadBackups.find(
            weapon) ==
            runtimeSpreadBackups.end())
        {
            float originalRuntimeSpread =
                0.0f;

            if (!ReadFloatValue(
                hProcess,
                weapon +
                GameOffsets::WEAPON_RUNTIME_SPREAD,
                originalRuntimeSpread))
            {
                return;
            }

            runtimeSpreadBackups.emplace(
                weapon,
                originalRuntimeSpread);
        }

        // Configuration objects are also backed up only once.
        //
        // This matters if two Weapon objects happen to reference the
        // same Configuration object: we must never back up an already-zeroed copy.
        if (configurationBackups.find(
            configuration) ==
            configurationBackups.end())
        {
            RecoilConfigurationBackup backup{};

            if (!ReadRecoilConfiguration(
                hProcess,
                configuration,
                backup))
            {
                return;
            }

            configurationBackups.emplace(
                configuration,
                backup);
        }

        // This keeps the old known-working No Gun Spread behavior.
        constexpr float noRuntimeSpread =
            -1.0f;

        WriteFloatValue(
            hProcess,
            weapon +
            GameOffsets::WEAPON_RUNTIME_SPREAD,
            noRuntimeSpread);

        // This removes configuration-level kickback, random kick,
        // spread, snap, rattle, and prone recoil multipliers.
        ZeroRecoilConfiguration(
            hProcess,
            configuration);
    }

    // This restores every Weapon and Configuration touched while
    // No Recoil was enabled.
    void RestoreNoRecoilBackups(
        HANDLE hProcess,
        std::unordered_map<uintptr_t, float>& runtimeSpreadBackups,
        std::unordered_map<uintptr_t, RecoilConfigurationBackup>&
        configurationBackups)
    {
        // Restore each Configuration object exactly once.
        for (const auto& entry :
            configurationBackups)
        {
            RestoreRecoilConfiguration(
                hProcess,
                entry.first,
                entry.second);
        }

        // Restore the original runtime spread for every Weapon encountered.
        for (const auto& entry :
            runtimeSpreadBackups)
        {
            WriteFloatValue(
                hProcess,
                entry.first +
                GameOffsets::WEAPON_RUNTIME_SPREAD,
                entry.second);
        }

        // A future enable cycle should capture fresh game values.
        configurationBackups.clear();
        runtimeSpreadBackups.clear();
    }
}

int main()
{
    // Step 1: Display the trainer welcome screen.
    PrintWelcome();

    // Step 2: Find Ravenfield's process ID.
    DWORD procId =
        GetProcessId(
            L"ravenfield.exe");

    if (procId == 0)
    {
        std::cout
            << "Failed to get process ID. Make sure RavenField.exe is running."
            << std::endl;

        Sleep(
            2000);

        return 1;
    }

    // This clears the console before the next startup stage.
    system(
        "cls");

    // This finds UnityPlayer.dll inside Ravenfield.
    uintptr_t moduleBase =
        GetModuleBaseAddress(
            procId,
            L"UnityPlayer.dll");

    if (moduleBase == 0)
    {
        std::cout
            << "Failed to get module base address."
            << std::endl;

        Sleep(
            2000);

        return 1;
    }

    // This opens Ravenfield so trainer features can read and write its memory.
    HANDLE hProcess =
        OpenProcess(
            PROCESS_ALL_ACCESS,
            FALSE,
            procId);

    if (hProcess == nullptr)
    {
        std::cout
            << "Failed to open process."
            << std::endl;

        Sleep(
            2000);

        return 1;
    }

    // This locates Ravenfield's largest visible top-level window.
    HWND gameWindow =
        FindMainWindow(
            procId);

    // This object owns the transparent ESP overlay.
    Overlay overlay;

    // This object owns enemy enumeration, WorldToScreen, and aim-target selection.
    EspSystem esp(
        hProcess);

    // This vector is reused for projected enemy ESP positions.
    std::vector<EspDot> espDots;

    // Resolve all existing trainer addresses.
    uintptr_t healthAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::HEALTH);

    uintptr_t balanceAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::BALANCE);

    uintptr_t maxBalanceAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::MAX_BALANCE);

    uintptr_t ammoAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::AMMO);

    uintptr_t ammoReserveAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::AMMO_RESERVE);

    uintptr_t yAxisAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::Y_AXIS);

    uintptr_t overHeatAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::NO_OVERHEAT);

    uintptr_t ignorePlayerAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::IGNORE_PLAYER);

    uintptr_t walkBobMultiAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::WALK_BOB_MULTI);

    uintptr_t sprintBobMultiAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::SPRINT_BOB_MULTI);

    uintptr_t proneBobMultiAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::PRONE_BOB_MULTI);

    uintptr_t speedMultiAddr =
        ResolveAddress(
            hProcess,
            moduleBase,
            GameAddresses::SPEED_MULTI);

    // This makes sure every original trainer feature resolved successfully.
    if (healthAddr == 0 ||
        balanceAddr == 0 ||
        maxBalanceAddr == 0 ||
        ammoAddr == 0 ||
        ammoReserveAddr == 0 ||
        yAxisAddr == 0 ||
        overHeatAddr == 0 ||
        ignorePlayerAddr == 0 ||
        walkBobMultiAddr == 0 ||
        sprintBobMultiAddr == 0 ||
        proneBobMultiAddr == 0 ||
        speedMultiAddr == 0)
    {
        std::cout
            << "Failed to resolve one or more addresses."
            << std::endl;

        CloseHandle(
            hProcess);

        return 1;
    }

    // This clears the console before displaying the main menu.
    system(
        "cls");

    // These values remember original game values for toggle restoration.
    float storedHealth = 0.0f;
    float storedBalance = 0.0f;
    float storedMaxBalance = 0.0f;
    int storedAmmo = 0;
    int storedAmmoReserve = 0;
    float storedOverHeat = 0.0f;
    bool storedIgnorePlayer = false;

    // These are the existing trainer feature states.
    bool healthEnabled = false;
    bool balanceEnabled = false;
    bool ammoEnabled = false;
    bool ammoReserveEnabled = false;
    bool noRecoilEnabled = false;
    bool overHeatEnabled = false;
    bool ignorePlayerEnabled = false;

    // Weapon -> Weapon Bobbing.
    //
    // The menu shows "Weapon Bobbing: ON" for the game's normal behavior.
    // Turning it OFF sets this to true, which removes all three weapon
    // movement effects together:
    //   - walk / sprint / prone bob (the bob multipliers)
    //   - look sway (rotationSpring limits, via CenteredAim)
    //   - pitch tilt (LateUpdate's hip-fire extraPitch target, via CenteredAim)
    bool weaponBobbingRemoved = false;

    // Aim / Visual -> Bot Dot ESP controls only whether the red/green dots are displayed.
    bool espEnabled = false;

    // Player -> No Damage Flinch.
    bool noDamageFlinchEnabled = false;

    // This owns the ReceivedDamage scan, patch, and restore.
    DamageFlinchPatch noDamageFlinch;

    // Aim / Visual -> Visible Targets Only, for the Left Alt aim assist.
    bool visibleTargetsEnabled = false;

    // This owns the LateUpdate pitch patch and the rotationSpring limits,
    // which are part of Weapon Bobbing.
    CenteredAim centeredAim;

    // These maps preserve the original recoil values for every object
    // touched while No Recoil is enabled.
    std::unordered_map<uintptr_t, float>
        noRecoilRuntimeSpreadBackups;

    std::unordered_map<uintptr_t, RecoilConfigurationBackup>
        noRecoilConfigurationBackups;

    // This stores the active movement-speed multiplier.
    float speedMultiValue = 1.0f;

    // A one-line notice shown under the menu for kMenuNoticeDurationMs.
    constexpr ULONGLONG kMenuNoticeDurationMs = 5000;

    std::string menuNotice;
    ULONGLONG menuNoticeExpiry = 0;

    // This resolves ActorManager.instance for any feature that needs it, and
    // shows a short notice under the menu when the Mono metadata is resolved.
    auto resolveActorManager =
        [&]() -> uintptr_t
        {
            bool actorManagerJustResolved = false;

            const uintptr_t actorManager =
                FindActorManagerViaMono(
                    hProcess,
                    procId,
                    &actorManagerJustResolved);

            // Show the notice under the menu instead of printing below it.
            if (actorManagerJustResolved)
            {
                menuNotice =
                    "Resolved ActorManager Mono metadata.";

                menuNoticeExpiry =
                    GetTickCount64() +
                    kMenuNoticeDurationMs;
            }

            return actorManager;
        };

    // ---------------------------------------------------------------------
    // Feature actions
    //
    // Each action below is what one menu entry does when its NUMPAD key is
    // pressed. The memory logic is unchanged from the old fixed hotkeys; it
    // has only been moved here so the menu pages can share it.
    // ---------------------------------------------------------------------

    // Player -> Health.
    auto toggleHealth =
        [&]()
        {
            healthEnabled =
                !healthEnabled;

            if (healthEnabled)
            {
                ReadProcessMemory(
                    hProcess,
                    reinterpret_cast<LPCVOID>(
                        healthAddr),
                    &storedHealth,
                    sizeof(storedHealth),
                    nullptr);

                float healthValue =
                    9999999.0f;

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        healthAddr),
                    &healthValue,
                    sizeof(healthValue),
                    nullptr);
            }
            else
            {
                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        healthAddr),
                    &storedHealth,
                    sizeof(storedHealth),
                    nullptr);
            }
        };

    // Player -> Infinite Balance.
    auto toggleBalance =
        [&]()
        {
            balanceEnabled =
                !balanceEnabled;

            if (balanceEnabled)
            {
                // Re-resolve both fields before saving their current values.
                uintptr_t newBalanceAddr =
                    ResolveAddress(
                        hProcess,
                        moduleBase,
                        GameAddresses::BALANCE);

                uintptr_t newMaxBalanceAddr =
                    ResolveAddress(
                        hProcess,
                        moduleBase,
                        GameAddresses::MAX_BALANCE);

                if (newBalanceAddr != 0)
                {
                    balanceAddr =
                        newBalanceAddr;
                }

                if (newMaxBalanceAddr != 0)
                {
                    maxBalanceAddr =
                        newMaxBalanceAddr;
                }

                // Save the normal game values so they can be restored later.
                ReadProcessMemory(
                    hProcess,
                    reinterpret_cast<LPCVOID>(
                        balanceAddr),
                    &storedBalance,
                    sizeof(storedBalance),
                    nullptr);

                ReadProcessMemory(
                    hProcess,
                    reinterpret_cast<LPCVOID>(
                        maxBalanceAddr),
                    &storedMaxBalance,
                    sizeof(storedMaxBalance),
                    nullptr);

                // Both values are immediately raised to the same very large value.
                float balanceValue =
                    9999.0f;

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        balanceAddr),
                    &balanceValue,
                    sizeof(balanceValue),
                    nullptr);

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        maxBalanceAddr),
                    &balanceValue,
                    sizeof(balanceValue),
                    nullptr);
            }
            else
            {
                // Turning the feature off restores the values captured when enabled.
                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        balanceAddr),
                    &storedBalance,
                    sizeof(storedBalance),
                    nullptr);

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        maxBalanceAddr),
                    &storedMaxBalance,
                    sizeof(storedMaxBalance),
                    nullptr);
            }
        };

    // Player -> No Damage Flinch.
    //
    // The patch itself is applied/restored by noDamageFlinch.Update() every loop.
    auto toggleNoDamageFlinch =
        [&]()
        {
            noDamageFlinchEnabled =
                !noDamageFlinchEnabled;
        };

    // Player -> Speed Multiplier: cycles 1x -> 2x -> 3x -> 1x.
    auto cycleSpeedMultiplier =
        [&]()
        {
            uintptr_t newSpeedAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::SPEED_MULTI);

            if (newSpeedAddr != 0 &&
                newSpeedAddr != speedMultiAddr)
            {
                speedMultiAddr =
                    newSpeedAddr;
            }

            speedMultiValue +=
                1.0f;

            if (speedMultiValue > 3.0f)
            {
                speedMultiValue =
                    1.0f;
            }

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    speedMultiAddr),
                &speedMultiValue,
                sizeof(speedMultiValue),
                nullptr);
        };

    // Player -> Raise Y-Axis: a one-shot +0.125 per press.
    auto raiseYAxis =
        [&]()
        {
            uintptr_t newYAxisAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::Y_AXIS);

            if (newYAxisAddr != 0 &&
                newYAxisAddr != yAxisAddr)
            {
                yAxisAddr =
                    newYAxisAddr;
            }

            float currentY =
                0.0f;

            if (ReadProcessMemory(
                hProcess,
                reinterpret_cast<LPCVOID>(
                    yAxisAddr),
                &currentY,
                sizeof(currentY),
                nullptr))
            {
                currentY +=
                    0.125f;

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        yAxisAddr),
                    &currentY,
                    sizeof(currentY),
                    nullptr);
            }
        };

    // Player -> Ignore Player.
    auto toggleIgnorePlayer =
        [&]()
        {
            ignorePlayerEnabled =
                !ignorePlayerEnabled;

            ReadProcessMemory(
                hProcess,
                reinterpret_cast<LPCVOID>(
                    ignorePlayerAddr),
                &storedIgnorePlayer,
                sizeof(storedIgnorePlayer),
                nullptr);

            const bool value =
                ignorePlayerEnabled
                ? true
                : storedIgnorePlayer;

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    ignorePlayerAddr),
                &value,
                sizeof(value),
                nullptr);
        };

    // Weapon -> Ammo.
    auto toggleAmmo =
        [&]()
        {
            ammoEnabled =
                !ammoEnabled;

            if (ammoEnabled)
            {
                ReadProcessMemory(
                    hProcess,
                    reinterpret_cast<LPCVOID>(
                        ammoAddr),
                    &storedAmmo,
                    sizeof(storedAmmo),
                    nullptr);

                int ammoValue =
                    9999;

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        ammoAddr),
                    &ammoValue,
                    sizeof(ammoValue),
                    nullptr);
            }
            else
            {
                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        ammoAddr),
                    &storedAmmo,
                    sizeof(storedAmmo),
                    nullptr);
            }
        };

    // Weapon -> Ammo Reserve.
    auto toggleAmmoReserve =
        [&]()
        {
            ammoReserveEnabled =
                !ammoReserveEnabled;

            if (ammoReserveEnabled)
            {
                ReadProcessMemory(
                    hProcess,
                    reinterpret_cast<LPCVOID>(
                        ammoReserveAddr),
                    &storedAmmoReserve,
                    sizeof(storedAmmoReserve),
                    nullptr);

                int ammoReserveValue =
                    9999;

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        ammoReserveAddr),
                    &ammoReserveValue,
                    sizeof(ammoReserveValue),
                    nullptr);
            }
            else
            {
                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        ammoReserveAddr),
                    &storedAmmoReserve,
                    sizeof(storedAmmoReserve),
                    nullptr);
            }
        };

    // Weapon -> No Recoil.
    auto toggleNoRecoil =
        [&]()
        {
            noRecoilEnabled =
                !noRecoilEnabled;

            // Turning No Recoil off restores every weapon/configuration
            // touched during this enable cycle.
            if (!noRecoilEnabled)
            {
                RestoreNoRecoilBackups(
                    hProcess,
                    noRecoilRuntimeSpreadBackups,
                    noRecoilConfigurationBackups);
            }
        };

    // Weapon -> No OverHeat.
    auto toggleOverHeat =
        [&]()
        {
            overHeatEnabled =
                !overHeatEnabled;

            if (overHeatEnabled)
            {
                ReadProcessMemory(
                    hProcess,
                    reinterpret_cast<LPCVOID>(
                        overHeatAddr),
                    &storedOverHeat,
                    sizeof(storedOverHeat),
                    nullptr);

                float overHeatValue =
                    0.0f;

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        overHeatAddr),
                    &overHeatValue,
                    sizeof(overHeatValue),
                    nullptr);
            }
            else
            {
                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        overHeatAddr),
                    &storedOverHeat,
                    sizeof(storedOverHeat),
                    nullptr);
            }
        };

    // Weapon -> Weapon Bobbing.
    //
    // This writes the bob multipliers immediately. The sway and pitch-tilt
    // parts are applied/restored by centeredAim.Update() every loop.
    auto toggleWeaponBobbing =
        [&]()
        {
            weaponBobbingRemoved =
                !weaponBobbingRemoved;

            if (weaponBobbingRemoved)
            {
                float bobValue =
                    0.0f;

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        sprintBobMultiAddr),
                    &bobValue,
                    sizeof(bobValue),
                    nullptr);

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        proneBobMultiAddr),
                    &bobValue,
                    sizeof(bobValue),
                    nullptr);

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        walkBobMultiAddr),
                    &bobValue,
                    sizeof(bobValue),
                    nullptr);
            }
            else
            {
                float bobValue =
                    1.0f;

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        walkBobMultiAddr),
                    &bobValue,
                    sizeof(bobValue),
                    nullptr);

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        sprintBobMultiAddr),
                    &bobValue,
                    sizeof(bobValue),
                    nullptr);

                WriteProcessMemory(
                    hProcess,
                    reinterpret_cast<LPVOID>(
                        proneBobMultiAddr),
                    &bobValue,
                    sizeof(bobValue),
                    nullptr);
            }
        };

    // Aim / Visual -> Visible Targets Only.
    auto toggleVisibleTargets =
        [&]()
        {
            visibleTargetsEnabled =
                !visibleTargetsEnabled;
        };

    // Aim / Visual -> Bot Dot ESP.
    auto toggleEsp =
        [&]()
        {
            espEnabled =
                !espEnabled;

            // Turning ESP off immediately removes and hides previous markers.
            if (!espEnabled)
            {
                overlay.Clear();
                overlay.Hide();
            }
        };

    // ---------------------------------------------------------------------
    // Menu pages
    //
    // Each page maps NUMPAD 1..6 to its own features, so the same NUMPAD key
    // does something different depending on the open page. Empty slots do
    // nothing.
    // ---------------------------------------------------------------------

    using PageActions =
        std::array<std::function<void()>, 6>;

    const PageActions playerActions = {
        toggleHealth,          // NUMPAD 1
        toggleBalance,         // NUMPAD 2
        toggleNoDamageFlinch,  // NUMPAD 3
        cycleSpeedMultiplier,  // NUMPAD 4
        raiseYAxis,            // NUMPAD 5
        toggleIgnorePlayer     // NUMPAD 6
    };

    const PageActions weaponActions = {
        toggleAmmo,            // NUMPAD 1
        toggleAmmoReserve,     // NUMPAD 2
        toggleNoRecoil,        // NUMPAD 3
        toggleOverHeat,        // NUMPAD 4
        toggleWeaponBobbing,   // NUMPAD 5
        nullptr
    };

    const PageActions aimVisualActions = {
        toggleVisibleTargets,  // NUMPAD 1
        toggleEsp,             // NUMPAD 2
        nullptr,
        nullptr,
        nullptr,
        nullptr
    };

    // The page currently shown in the console.
    MenuPage currentPage =
        MenuPage::Main;

    // Only these keys are edge-detected. LEFT ALT is deliberately not here:
    // aim assist checks whether it is held every loop instead.
    KeyPressDetector keys{
        VK_F1,
        VK_F2,
        VK_F3,
        VK_INSERT,
        VK_NUMPAD1,
        VK_NUMPAD2,
        VK_NUMPAD3,
        VK_NUMPAD4,
        VK_NUMPAD5,
        VK_NUMPAD6
    };

    // This collects everything the menu shows into one snapshot.
    auto buildMenuView =
        [&]() -> MenuView
        {
            MenuView view{};

            view.page = currentPage;

            view.healthEnabled = healthEnabled;
            view.balanceEnabled = balanceEnabled;
            view.noDamageFlinchEnabled = noDamageFlinchEnabled;
            view.noDamageFlinchText = noDamageFlinch.GetStatusText();
            view.speedMultiValue = speedMultiValue;
            view.ignorePlayerEnabled = ignorePlayerEnabled;

            view.ammoEnabled = ammoEnabled;
            view.ammoReserveEnabled = ammoReserveEnabled;
            view.noRecoilEnabled = noRecoilEnabled;
            view.overHeatEnabled = overHeatEnabled;
            view.weaponBobbingRemoved = weaponBobbingRemoved;

            // "ON" is the game's normal bobbing. While removed, the text also
            // reports whether the sway/pitch part has been applied yet.
            if (!weaponBobbingRemoved)
            {
                view.weaponBobbingText = "ON";
            }
            else if (centeredAim.GetStatus() == CenteredAim::Status::Waiting)
            {
                view.weaponBobbingText = "OFF (sway fix waiting for match)";
            }
            else if (centeredAim.GetStatus() == CenteredAim::Status::Failed)
            {
                view.weaponBobbingText = "OFF (pitch fix failed)";
            }
            else
            {
                view.weaponBobbingText = "OFF";
            }

            view.visibleTargetsEnabled = visibleTargetsEnabled;
            view.espEnabled = espEnabled;

            view.notice = menuNotice;

            return view;
        };

    // This draws the initial trainer menu and remembers what was drawn.
    MenuView lastDrawnView =
        buildMenuView();

    PrintMenu(
        lastDrawnView);

    // This is the trainer's main update loop.
    //
    // Menu navigation happens inside this loop, so every enabled feature keeps
    // running no matter which page is open.
    while (true)
    {
        // This dispatches pending overlay messages without blocking the trainer.
        overlay.PumpMessages();

        // This samples every menu key once for this loop.
        keys.Update();

        // INSERT goes back to Main from a section, and exits from Main.
        if (keys.WasPressed(VK_INSERT))
        {
            if (currentPage == MenuPage::Main)
            {
                break;
            }

            currentPage =
                MenuPage::Main;
        }

        // F1 / F2 / F3 open a section from anywhere, including another section.
        if (keys.WasPressed(VK_F1))
        {
            currentPage =
                MenuPage::Player;
        }
        else if (keys.WasPressed(VK_F2))
        {
            currentPage =
                MenuPage::Weapon;
        }
        else if (keys.WasPressed(VK_F3))
        {
            currentPage =
                MenuPage::AimVisual;
        }

        // NUMPAD 1..6 run the open page's features. The Main page has none.
        const PageActions* pageActions =
            currentPage == MenuPage::Player ? &playerActions :
            currentPage == MenuPage::Weapon ? &weaponActions :
            currentPage == MenuPage::AimVisual ? &aimVisualActions :
            nullptr;

        if (pageActions != nullptr)
        {
            for (int slot = 0;
                slot < static_cast<int>(pageActions->size());
                ++slot)
            {
                const auto& action =
                    (*pageActions)[slot];

                if (action &&
                    keys.WasPressed(VK_NUMPAD1 + slot))
                {
                    action();
                }
            }
        }

        // Left Alt is intentionally hold-to-activate rather than a toggle,
        // and works on every page.
        const bool aimbotHeld =
            (GetAsyncKeyState(VK_LMENU) &
                0x8000) != 0;

        // This scans for, patches, or restores the ReceivedDamage gates.
        //
        // Scanning only happens every 1.5 s until the method is JIT-compiled
        // (on the first hit), and the patch itself is written once.
        noDamageFlinch.Update(
            hProcess,
            noDamageFlinchEnabled);

        // The ESP system applies the filter when it chooses the aim target.
        esp.SetVisibleTargetsOnly(
            visibleTargetsEnabled);

        // While Weapon Bobbing is OFF, this patches the LateUpdate pitch
        // literal and keeps the current rotationSpring's limits at zero.
        //
        // ActorManager is only resolved while bobbing is removed. Turning
        // Weapon Bobbing back ON restores everything this changed.
        centeredAim.Update(
            hProcess,
            weaponBobbingRemoved
            ? resolveActorManager()
            : 0,
            weaponBobbingRemoved);

        // This continuously re-resolves and enforces infinite health while enabled.
        if (healthEnabled)
        {
            uintptr_t newHealthAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::HEALTH);

            if (newHealthAddr != 0 &&
                newHealthAddr != healthAddr)
            {
                healthAddr =
                    newHealthAddr;
            }

            float healthValue =
                9999999.0f;

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    healthAddr),
                &healthValue,
                sizeof(healthValue),
                nullptr);
        }

        // This continuously re-resolves and enforces both balance values.
        if (balanceEnabled)
        {
            uintptr_t newBalanceAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::BALANCE);

            if (newBalanceAddr != 0 &&
                newBalanceAddr != balanceAddr)
            {
                balanceAddr =
                    newBalanceAddr;
            }

            uintptr_t newMaxBalanceAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::MAX_BALANCE);

            if (newMaxBalanceAddr != 0 &&
                newMaxBalanceAddr != maxBalanceAddr)
            {
                maxBalanceAddr =
                    newMaxBalanceAddr;
            }

            float balanceValue =
                9999.0f;

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    balanceAddr),
                &balanceValue,
                sizeof(balanceValue),
                nullptr);

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    maxBalanceAddr),
                &balanceValue,
                sizeof(balanceValue),
                nullptr);
        }

        // This continuously re-resolves and enforces ammunition while enabled.
        if (ammoEnabled)
        {
            uintptr_t newAmmoAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::AMMO);

            if (newAmmoAddr != 0 &&
                newAmmoAddr != ammoAddr)
            {
                ammoAddr =
                    newAmmoAddr;
            }

            int ammoValue =
                9999;

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    ammoAddr),
                &ammoValue,
                sizeof(ammoValue),
                nullptr);
        }

        // This continuously re-resolves and enforces reserve ammunition while enabled.
        if (ammoReserveEnabled)
        {
            uintptr_t newAmmoReserveAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::AMMO_RESERVE);

            if (newAmmoReserveAddr != 0 &&
                newAmmoReserveAddr != ammoReserveAddr)
            {
                ammoReserveAddr =
                    newAmmoReserveAddr;
            }

            int ammoReserveValue =
                9999;

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    ammoReserveAddr),
                &ammoReserveValue,
                sizeof(ammoReserveValue),
                nullptr);
        }

        // This continuously applies No Recoil to whichever weapon
        // is currently equipped.
        if (noRecoilEnabled)
        {
            ApplyNoRecoilToCurrentWeapon(
                hProcess,
                moduleBase,
                noRecoilRuntimeSpreadBackups,
                noRecoilConfigurationBackups);
        }

        // This continuously enforces zero overheat while enabled.
        if (overHeatEnabled)
        {
            uintptr_t newOverHeatAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::NO_OVERHEAT);

            if (newOverHeatAddr != 0 &&
                newOverHeatAddr != overHeatAddr)
            {
                overHeatAddr =
                    newOverHeatAddr;
            }

            float overHeatValue =
                0.0f;

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    overHeatAddr),
                &overHeatValue,
                sizeof(overHeatValue),
                nullptr);
        }

        // This continuously keeps the player ignored while enabled.
        if (ignorePlayerEnabled)
        {
            uintptr_t newIgnoreAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::IGNORE_PLAYER);

            if (newIgnoreAddr != 0 &&
                newIgnoreAddr != ignorePlayerAddr)
            {
                ignorePlayerAddr =
                    newIgnoreAddr;
            }

            bool value =
                true;

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    ignorePlayerAddr),
                &value,
                sizeof(value),
                nullptr);
        }

        // While Weapon Bobbing is OFF, this keeps all three bob multipliers at zero.
        if (weaponBobbingRemoved)
        {
            uintptr_t newWalkAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::WALK_BOB_MULTI);

            if (newWalkAddr != 0 &&
                newWalkAddr != walkBobMultiAddr)
            {
                walkBobMultiAddr =
                    newWalkAddr;
            }

            uintptr_t newSprintAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::SPRINT_BOB_MULTI);

            if (newSprintAddr != 0 &&
                newSprintAddr != sprintBobMultiAddr)
            {
                sprintBobMultiAddr =
                    newSprintAddr;
            }

            uintptr_t newProneAddr =
                ResolveAddress(
                    hProcess,
                    moduleBase,
                    GameAddresses::PRONE_BOB_MULTI);

            if (newProneAddr != 0 &&
                newProneAddr != proneBobMultiAddr)
            {
                proneBobMultiAddr =
                    newProneAddr;
            }

            float bobValue =
                0.0f;

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    walkBobMultiAddr),
                &bobValue,
                sizeof(bobValue),
                nullptr);

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    sprintBobMultiAddr),
                &bobValue,
                sizeof(bobValue),
                nullptr);

            WriteProcessMemory(
                hProcess,
                reinterpret_cast<LPVOID>(
                    proneBobMultiAddr),
                &bobValue,
                sizeof(bobValue),
                nullptr);
        }

        // The selected speed multiplier is continuously enforced.
        uintptr_t newSpeedAddr =
            ResolveAddress(
                hProcess,
                moduleBase,
                GameAddresses::SPEED_MULTI);

        if (newSpeedAddr != 0 &&
            newSpeedAddr != speedMultiAddr)
        {
            speedMultiAddr =
                newSpeedAddr;
        }

        WriteProcessMemory(
            hProcess,
            reinterpret_cast<LPVOID>(
                speedMultiAddr),
            &speedMultiValue,
            sizeof(speedMultiValue),
            nullptr);

        // Enemy projection data is needed whenever either ESP or aim assist is active.
        if (espEnabled ||
            aimbotHeld)
        {
            // Ravenfield can recreate its top-level window, so a dead handle is rediscovered.
            if (gameWindow == nullptr ||
                !IsWindow(gameWindow))
            {
                overlay.Destroy();

                gameWindow =
                    FindMainWindow(
                        procId);
            }

            // These dimensions are needed by WorldToScreen and target selection.
            int clientWidth = 0;
            int clientHeight = 0;

            // This tracks whether we successfully obtained Ravenfield's current client size.
            bool haveClientDimensions =
                false;

            // When visual ESP is enabled, the overlay already provides accurate live dimensions.
            if (espEnabled)
            {
                // This lazily creates the visual overlay.
                if (gameWindow != nullptr &&
                    !overlay.IsCreated())
                {
                    overlay.Create(
                        gameWindow);
                }

                // UpdateBounds obtains Ravenfield's current client dimensions.
                if (overlay.IsCreated())
                {
                    haveClientDimensions =
                        overlay.UpdateBounds(
                            clientWidth,
                            clientHeight);
                }
            }
            else
            {
                // Aim assist can operate without displaying the visual ESP.
                //
                // In that case we obtain the client dimensions directly from Ravenfield.
                if (gameWindow != nullptr &&
                    IsWindow(gameWindow) &&
                    IsRavenfieldForeground(
                        gameWindow))
                {
                    RECT clientRect{};

                    if (GetClientRect(
                        gameWindow,
                        &clientRect))
                    {
                        clientWidth =
                            clientRect.right -
                            clientRect.left;

                        clientHeight =
                            clientRect.bottom -
                            clientRect.top;

                        haveClientDimensions =
                            clientWidth > 0 &&
                            clientHeight > 0;
                    }
                }
            }

            // Projection only runs when the game has usable client dimensions.
            if (haveClientDimensions)
            {
                uintptr_t actorManager =
                    resolveActorManager();

                // This runs the existing enemy filtering and WorldToScreen calculations.
                const bool collectionSucceeded =
                    actorManager != 0 &&
                    esp.CollectEnemyDots(
                        actorManager,
                        clientWidth,
                        clientHeight,
                        espDots);

                if (collectionSucceeded)
                {
                    // F1 controls whether those projected points are actually drawn.
                    if (espEnabled)
                    {
                        overlay.SetDots(
                            espDots);
                    }

                    // Left Alt activates mouse movement only while Ravenfield is foreground.
                    if (aimbotHeld &&
                        IsRavenfieldForeground(
                            gameWindow))
                    {
                        // This receives the enemy closest to the crosshair inside the aim FOV.
                        Vec2 aimTarget{};

                        // No mouse input is sent when no eligible enemy exists.
                        if (esp.GetClosestAimTarget(
                            aimTarget))
                        {
                            MoveMouseTowardTarget(
                                aimTarget,
                                clientWidth,
                                clientHeight);
                        }
                    }
                }
                else
                {
                    // A failed Actor/camera frame removes stale ESP dots.
                    if (espEnabled)
                    {
                        overlay.Clear();
                    }
                }
            }
            else
            {
                // Invalid window dimensions should not leave stale visual dots.
                if (espEnabled)
                {
                    overlay.Clear();
                }
            }
        }
        else
        {
            // When neither feature needs projection data, the visual overlay can remain hidden.
            overlay.Hide();
        }

        // An expired notice is removed; the redraw below then drops it from the menu.
        if (!menuNotice.empty() &&
            GetTickCount64() >= menuNoticeExpiry)
        {
            menuNotice.clear();
        }

        // The menu is redrawn only when something it shows has changed:
        // the page, any feature state or status text, or the notice.
        const MenuView currentView =
            buildMenuView();

        if (!(currentView == lastDrawnView))
        {
            PrintMenu(
                currentView);

            lastDrawnView =
                currentView;
        }

        // A short sleep prevents the trainer loop from consuming an entire CPU core.
        Sleep(
            5);
    }

    // Restore balance values if the trainer exits while Infinite Balance is active.
    if (balanceEnabled)
    {
        WriteProcessMemory(
            hProcess,
            reinterpret_cast<LPVOID>(
                balanceAddr),
            &storedBalance,
            sizeof(storedBalance),
            nullptr);

        WriteProcessMemory(
            hProcess,
            reinterpret_cast<LPVOID>(
                maxBalanceAddr),
            &storedMaxBalance,
            sizeof(storedMaxBalance),
            nullptr);
    }

    // Restore any weapon values that are still modified if the trainer exits
    // while No Recoil is enabled.
    RestoreNoRecoilBackups(
        hProcess,
        noRecoilRuntimeSpreadBackups,
        noRecoilConfigurationBackups);

    // Put back LateUpdate's 0.1f pitch target and the rotationSpring limits
    // if Weapon Bobbing was turned OFF.
    centeredAim.Restore(
        hProcess);

    // Put the game's original 5.0f damage thresholds back if No Damage Flinch is active.
    noDamageFlinch.Restore(
        hProcess);

    // This removes the transparent Win32 overlay before releasing Ravenfield.
    overlay.Destroy();

    // This closes the process handle opened during startup.
    CloseHandle(
        hProcess);

    // This clears the trainer UI before the final message.
    system(
        "cls");

    std::cout
        << "Exiting Ravenfield Trainer..."
        << std::endl;

    return 0;
}

// New features in next update:
/*
 * - improved speed hack precision
 * - better UI/UX for menu
 * - additional toggles as needed
 * - configurable hotkeys
 * - enhanced stability and performance
 * - thorough testing and validation
 */