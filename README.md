# Ravenfield Trainer EA40 (updated 12/04/26)

## what’s ravenfield?
ravenfield is a single-player/team-based shooter focused on battles against bots.

## what this project is
a small external trainer for the **ea40 build of ravenfield**.

the trainer reads and writes ravenfield process memory to provide gameplay features such as infinite health/ammo, no recoil, no overheat, faster movement, infinite balance/no ragdoll, no damage flinch, centered aim, enemy esp, and basic aim assist.

the project also includes a **bot dot esp** that reads the game's actor list, resolves each living enemy's actual head position, projects it into screen space, and draws a dot over the enemy's head.

the same head-position data is also used by the **hold-to-aim assist** system.

## menu & hotkeys
the trainer uses a category-based console menu. open a section with **f1/f2/f3**, then use the **numpad** keys to control the features on that page.

numpad keys are contextual: the same key does something different depending on which section is open. the number-row keys are never used, so in-game weapon switching is unaffected.

### navigation
- f1: player
- f2: weapon
- f3: aim / visual
- insert: back to main (inside a section) / exit trainer (on main)
- left alt: hold aim assist (works on every page)

### player (f1)
- numpad 1: toggle health lock (holds health at 9,999,999)
- numpad 2: toggle infinite balance / no ragdoll
- numpad 3: toggle no damage flinch
- numpad 4: cycle speed multiplier (1x → 2x → 3x → 1x)
- numpad 5: bump y-axis position by +0.125
- numpad 6: toggle ignore player

### weapon (f2)
- numpad 1: toggle ammo
- numpad 2: toggle ammo reserve
- numpad 3: toggle no recoil
- numpad 4: toggle no overheat
- numpad 5: toggle disable weapon bobbing
- numpad 6: toggle centered aim

### aim / visual (f3)
- numpad 1: toggle visible targets only
- numpad 2: toggle bot dot esp

every enabled feature keeps running no matter which menu page is open. the main page shows how many features are enabled in each section.

## bot dot esp
the esp reads the game's managed actor list and displays a dot over the head of each living enemy bot.

it currently:
- filters out the local player
- filters out teammates
- filters out dead actors
- reads each actor's `animatedBones` transform array
- uses `animatedBones[3]` (`Bone.004`) as the validated animated head
- switches to `ragdollBones[3]` while an enemy is knocked down or getting back up, so the dot stays on the body that is actually drawn
- calculates the head's true world position through unity's native transform hierarchy
- follows head movement during normal animation
- follows the head when the actor crouches
- uses the active camera world-to-local matrix for world-to-screen conversion
- dynamically adjusts projection to the current weapon zoom while ads
- dynamically follows the ravenfield window size and position
- provides the same screen-space head positions to the aim assist system

with **visible targets only** enabled, dots are **green** for enemies the game reports as visible and **red** for enemies behind cover. otherwise all dots are red.

## head tracking
ea40 exposes two transform arrays on each actor:

`Actor +0xF8 → animatedBones → animatedBones[3] → Bone.004`

`Actor +0x100 → ragdollBones → ragdollBones[3]`

index 3 is the head in both arrays (`ragdollBones[3]` is the transform the game's `headRigidbody` is attached to).

normally the visible body follows `animatedBones`. while an actor is knocked down or getting back up, the game renders the ragdoll instead and the animated skeleton keeps floating where the animation left it. the trainer reads the actor's ragdoll state (`Actor +0x28 → ActiveRaggy +0xB0`) every frame and uses whichever skeleton is actually being drawn.

the managed unity transform is converted into its native transform using `m_CachedPtr`, after which the trainer reads unity's native transform hierarchy and reconstructs the world position from the bone's local position, quaternion rotation, scale, and parent chain.

## visible targets only
aim assist normally targets whichever enemy is closest to the crosshair. with **visible targets only** enabled, it only targets enemies that ravenfield's own line-of-sight system reports as visible.

the trainer reads the game's ai visibility table (`ActorManager +0x150 → actorsCanSeeEachOther`), the same data the bots use to decide whether they can see each other. enemies behind walls or terrain are skipped and the next closest visible enemy is chosen. if no enemy is visible, aim assist does nothing.

a short 150 ms grace period smooths the rapid visible/blocked flicker that happens at the edge of cover.

## no damage flinch
removes the camera kick and weapon shake caused by taking damage, while keeping your own weapon recoil, look sway, and bob.

the trainer finds the two damage thresholds inside the game's compiled `FpsActorController.ReceivedDamage` method (by signature scan) and raises them so the shake is never triggered. damage, balance, and the hit indicator still work normally.

the method only exists after you take damage for the first time in a session, so the feature activates after the first hit.

## centered aim
the player's bullets fire along the weapon muzzle's direction, and two effects normally point the weapon away from the screen center:
- **pitch tilt:** at hip fire the weapon tilts an extra 10% of your camera pitch (about 8.7° when looking fully up or down)
- **look sway:** fast mouse movement swings the arms and weapon (up to about 15°)

centered aim patches the hip-fire pitch-tilt target inside the compiled `PlayerFpParent.LateUpdate` (by signature scan) and pins the weapon's rotation spring at zero. the muzzle, and therefore your shots, stay on the screen center.

side effect: the rotational part of weapon recoil is also reduced.

## ea40 actormanager resolution
the previous trainer resolved `ActorManager` through a multi-level `UnityPlayer.dll` pointer chain.

that chain stopped working after the ea40 update.

the ea40 trainer now locates `ActorManager.instance` through the mono runtime instead.

the resolver:
- locates `mono-2.0-bdwgc.dll`
- resolves the exported `mono_get_root_domain` function
- obtains the current mono root domain
- scans the domain's mono vtables
- finds the class named `ActorManager`
- reads its static-data area
- resolves the static `instance` field

this avoids relying on the old broken `UnityPlayer.dll` pointer chain and continues to work across full ravenfield process restarts where heap addresses change.

## technical overview
the trainer currently uses:
- external process memory reading and writing
- multi-level pointer chains
- mono runtime inspection
- dynamic `ActorManager.instance` resolution
- managed `List<Actor>`, managed array, and managed 2d array layouts
- unity managed/native object relationships
- unity `Transform` hierarchy traversal
- quaternion-based transform composition
- animated and ragdoll humanoid bone tracking
- the game's own ai line-of-sight table
- signature scanning of mono jit-compiled code
- rip-relative constant patching (with original values saved and restored)
- weapon configuration objects
- camera world-to-local matrices
- dynamic field-of-view interpolation
- 3d world-to-screen projection
- win32 transparent overlay rendering
- windows `SendInput` for screen-space aim movement

## requirements
- visual studio 2026 (or compatible msvc toolset)
- windows
- ravenfield **ea40** running
- 64-bit build
- suggested configuration: **release | x64**

important ravenfield modules used by the trainer include:
- `UnityPlayer.dll`
- `mono-2.0-bdwgc.dll`

## build & run
1. open the solution in visual studio.
2. set the configuration to **release | x64**.
3. build the project.
4. launch ravenfield ea40.
5. enter a match.
6. run the trainer **as administrator**.
7. press **f1**, **f2**, or **f3** to open a section, then use the **numpad** keys to toggle features.
8. hold **left alt** while an enemy is near the crosshair to use aim assist.
9. press **insert** to go back to the main menu, and **insert** again on the main menu to safely exit the trainer.

patched game values (no damage flinch, centered aim, no recoil, balance) are restored when a feature is turned off or the trainer exits.

## current limitations
- the trainer is designed specifically around the ravenfield **ea40** build and native unity offsets and code signatures may require updates after future game/unity updates.
- prone, vehicles, and ladders have not been fully validated with the head tracking system.
- visible targets only uses the game's ai sight check, which runs at eye height: enemies showing only their head over cover may count as blocked, and enemies behind foliage count as blocked even though bullets pass through.
- in very large battles the visibility table can lag a fraction of a second behind an enemy moving into cover.
- the aim assist is intentionally basic and selects targets using screen-space distance from the crosshair.
- the current esp only renders simple dots rather than full boxes or skeletons.

## planned improvements
- additional esp visual options
- skeleton esp using the discovered bone hierarchy
- improved aim-assist configuration
- configurable hotkeys
- additional trainer features
- improved stability and address validation
- additional validation for prone, vehicles, and ladders
