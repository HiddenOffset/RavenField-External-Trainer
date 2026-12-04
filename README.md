# Ravenfield Trainer EA40 (updated 12/02/26)

## what’s ravenfield?
ravenfield is a single-player/team-based shooter focused on battles against bots.

## what this project is
a small external trainer for the **ea40 build of ravenfield**.

the trainer reads and writes ravenfield process memory to provide gameplay features such as infinite health/ammo, no recoil, no overheat, faster movement, infinite balance/no ragdoll, enemy esp, and basic aim assist.

<<<<<<< HEAD
the trainer is currently on **version 1.6**.

=======
>>>>>>> 7e9b0b8920c532f05f2a41713dcaaf7e6def737a
the project also includes a **bot dot esp** that reads the game's actor list, resolves each living enemy's actual animated head position, projects it into screen space, and draws a red dot over the enemy's head.

the same head-position data is also used by the **hold-to-aim assist** system.

## features & hotkeys
- numpad 1: toggle health lock
- numpad 2: toggle ammo
- numpad 3: toggle ammo reserve
- numpad 4: bump y-axis position by +0.125
- numpad 5: toggle no recoil
- numpad 6: toggle no overheat
- numpad 7: toggle ignore player
- numpad 8: toggle disable weapon bobbing
- numpad 9: cycle speed multiplier (1x → 2x → 3x → 1x)
- f1: toggle bot dot esp
- f2: toggle infinite balance / no ragdoll
- left alt: hold aim assist
- insert: exit trainer

## bot dot esp
the esp reads the game's managed actor list and displays a red dot over the animated head of each living enemy bot.

it currently:
- filters out the local player
- filters out teammates
- filters out dead actors
- reads each actor's `animatedBones` transform array
- uses `animatedBones[3]` (`Bone.004`) as the validated animated head
- calculates the head's true world position through unity's native transform hierarchy
- follows head movement during normal animation
- follows the head when the actor crouches
- uses the active camera world-to-local matrix for world-to-screen conversion
- dynamically adjusts projection to the current weapon zoom while ads
- dynamically follows the ravenfield window size and position
- provides the same screen-space head positions to the aim assist system

the current esp is intentionally simple and only draws dots.

## animated head tracking
ea40 exposes an `animatedBones` transform array on each actor.

the trainer uses:

`Actor +0xF8 → animatedBones → animatedBones[3] → Bone.004`

`Bone.004` was validated as the animated head across the actor list.

the managed unity transform is converted into its native transform using `m_CachedPtr`, after which the trainer reads unity's native transform hierarchy and reconstructs the world position from the bone's local position, quaternion rotation, scale, and parent chain.

this is more accurate than the previous system, which estimated the head by adding a fixed vertical offset to the actor's cached world position.

the animated head also correctly moves downward while crouching, while the separate ragdoll head transform does not.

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
- managed `List<Actor>` and managed array layouts
- unity managed/native object relationships
- unity `Transform` hierarchy traversal
- quaternion-based transform composition
- animated humanoid bone tracking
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
7. use the hotkeys in-game.
8. press **f1** to enable or disable the bot dot esp.
9. hold **left alt** while an enemy is near the crosshair to use aim assist.
10. press **insert** to safely exit the trainer.

## current limitations
- the trainer is designed specifically around the ravenfield **ea40** build and native unity offsets may require updates after future game/unity updates.
- the animated head system is intended for living actors; dead/ragdolled actors use a separate physical skeleton.
- prone, vehicles, ladders, and some unusual animation states have not been fully validated with the animated head system.
- the aim assist is intentionally basic and selects targets using screen-space distance from the crosshair.
- the current esp only renders simple dots rather than full boxes or skeletons.

## planned improvements
- additional esp visual options
- skeleton esp using the discovered animated bone hierarchy
- improved aim-assist configuration
- configurable hotkeys
- improved menu ui/ux
- additional trainer features
- improved stability and address validation
- additional validation for prone, vehicles, ladders, death, and respawn states
