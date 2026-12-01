# GTA 6 Cheat Menu

An in-game cheat menu for GTA 6 running in Darner (formerly VIctory).
It is a mod for [gta6-mod-sdk](https://github.com/KillianG/gta6-mod-sdk), which loads native DLL
mods into the game. The menu itself is only rows and messages: the SDK draws the panel, and every
cheat is a call into the SDK's game API.

> Supported title build: `6AF783D4` (Xbox Series `v1.0.2.1`). The SDK checks the build and the
> menu shows what it doesn't recognize as `LOCKED`.

## Features

| Feature | Status |
|---|---|
| God mode (player) | ✅ Blocks the ped damage event for the local player: bullets, falls, explosions, vehicles. The row shows `blocked/seen` hit counters |
| One punch | ✅ Any hit you land on a person is lethal: fists, bullets, breaking out of an officer's hold. It works through body armour and on SWAT, though the hit marker then stays white. The hit has to land on the person: if it lands on a bicycle they are riding, they are not killed. Hits on you are not changed, and vehicles are not affected. The row shows `lethal/seen` counters |
| Unlimited ammo (player) | ✅ Your own weapons stop counting down, clip and reserve. Other peds are not affected, so police still run through their ammunition and reload. The row shows `held/seen` counters |
| Jam their guns | ✅ Everyone else's gun runs dry after its next shot, and reloading puts nothing in. Your own weapons are not affected. It applies to every gun in the game, with no range, and only while it is on. The row shows `emptied/seen` counters |
| Wanted | 🚧 One row with three settings, see [below](#the-wanted-row). It works with known gaps |
| Teleport to waypoint | ✅ Works across the whole map; the title streams the destination in |
| Add money | ✅ Cash goes up at once; the HUD shows it on the next purchase |
| Set time of day | ✅ |
| Give weapon | ✅ Every weapon the game defines with a real model (115 on this build: pistols, rifles, shotguns, SMGs, melee, throwables), listed by its in-game name in the game's language and given at once with 500 rounds. See below for the carry limit |
| Spawn vehicle | ⛔ Hidden for now: the vehicle is created but never inserted into the world, and the game crashes a little later. The SDK keeps the feature switched off |
| God mode (vehicle) | 🚧 Research in progress |

In game, press **F5** to open the menu. Arrow keys move and change values (**Shift** for x100,
x10 on the weapon list), **Enter** runs the selected row. A line under the rows describes the
selected one.

### The Wanted row

Left/Right step through three settings; Enter steps forward and wraps. Only one is active at a
time.

| Setting | What it does |
|---|---|
| Normal | The game as it is |
| Hide Clothes and Face | Police who see you still give you stars, and the count can climb. They can report your gun over the radio. They never learn your face or clothes |
| Never wanted | Your crimes are not filed, so nothing is reported and nobody comes. A chase that is already running is ended |

Hide Clothes and Face cannot make the police forget what they already know. While they are after
you, or you stand in a heat zone that recognizes you, it is skipped and the step goes on to Never
wanted. The Normal setting shows `police on you` when this applies.

Known gaps:

- **Never wanted:** an officer who is watching you commit a crime still gives one blinking star,
  until that officer is out of action.
- **Never wanted:** a heat zone you already have is not removed. Ending a chase leaves the game's
  usual heat zone behind.
- **Hide Clothes and Face:** the gun is not hidden. Two attempts to clear it failed; they are
  recorded in the SDK, in a comment in `src/game/wanted.cpp`.
- **Both:** an officer who sees a drawn weapon still reacts to it. That is the officer's own
  perception, not the wanted system.

**Weapons and the carry limit.** You carry two weapons plus the one in hand. When those are
taken, a given weapon goes to your inventory without being equipped, and the menu says so. Drop
one and give the weapon again. The list is read from the game itself once you are in game (its
item database and presets), so it shows every weapon the game defines, named in the game's
language.

## Install (prebuilt)

You need Darner, or VIctory **`v2026.11.29.01` or later**, the first version with a mods folder. Nothing
else: the DLLs link the C++ runtime statically.

1. Download the zip from the [latest release](https://github.com/KillianG/gta6-cheat-menu/releases/latest).
   It contains the SDK host and the menu.
2. Copy its contents into `%LOCALAPPDATA%\darner\mods`:

   ```
   %LOCALAPPDATA%\darner\mods\
     gta6-mod-sdk.dll          the SDK host; Darner loads it at every start
     gta6-mod-sdk\
       CheatMenuMod.dll        the menu; the host loads it
   ```

3. Turn frame generation off in Darner, or switch the SDK to its external window (see
   [limitations](#known-limitations)): with frame generation on, the normal overlay may not show
   or the game may not start.

The log is `%LOCALAPPDATA%\darner\mods\gta6-mod-sdk\gta6-mod-sdk.log`. Attach it when you
report a problem.

With VIctory (Darner's name before `v2026.12.01`), the folder is `%LOCALAPPDATA%\victory\mods`
instead.

To uninstall, delete `gta6-mod-sdk.dll` and the `gta6-mod-sdk` folder from
`%LOCALAPPDATA%\darner\mods`.

## Build from source

Requirements: Windows x64, Visual Studio 2022 (C++ workload), CMake 3.24+, Git.

1. Install the SDK host by building
   [gta6-mod-sdk](https://github.com/KillianG/gta6-mod-sdk#quick-start). The menu needs a host
   with the game and menu APIs, so one from a release zip older than this version will not do:
   the menu then says it needs a newer host.
2. Clone this repo and build it. The build installs `CheatMenuMod.dll` into the mods folder:

   ```powershell
   git clone https://github.com/KillianG/gta6-cheat-menu.git
   powershell -ExecutionPolicy Bypass -File .\gta6-cheat-menu\build.ps1
   ```

   CMake fetches the SDK header at a pinned commit. To build against a local SDK checkout, add
   `-DFETCHCONTENT_SOURCE_DIR_GTA6_MOD_SDK=<path>` when you configure. To build without
   installing, add `-DGTA6_MOD_SDK_DEPLOY=OFF`.

To hot reload the menu, rebuild it while it is loaded and press **F9** in game. The SDK then
shows "Cheat Menu <version> loaded" for a few seconds, or "nothing new to load" when the DLL on
disk has not changed. Switches that are on (god mode, unlimited ammo, the wanted setting) stay on
across a reload: the SDK holds them.

## How it works

`src/mod.cpp` adds its rows to the SDK's menu when it loads, and each row calls the SDK's game
API when you run or change it: `set_god_mode`, `set_unlimited_ammo`, `set_wanted_mode`,
`add_cash`, `give_weapon`, `teleport_player`, `set_world_time`. The menu holds no address of the
game and installs no hook.

The bindings themselves are in the SDK, signature-checked and failing closed. How each one works
(the ped damage event, the ammo setters, the crime state and chases, the loadout give, the wallet
item) is written up in the SDK's
[`docs/build-6AF783D4.md`](https://github.com/KillianG/gta6-mod-sdk/blob/main/docs/build-6AF783D4.md).
A new cheat starts there: add it to the SDK's game API, then add a row here.

## Known limitations

- **Frame generation:** its proxy swap chain hides the back buffer the overlay draws into. Either
  turn it off, or keep it and use the SDK's external window: create an empty file named
  `external-window.txt` in `%LOCALAPPDATA%\darner\mods\gta6-mod-sdk` and restart the game. The
  menu is then drawn in a window of its own over the game, which needs a windowed or borderless
  game. See the SDK's
  [external window mode](https://github.com/KillianG/gta6-mod-sdk#external-window-mode). DLSS
  upscaling works either way.
- Only one title build is recognized (see above).

## License

[MIT](LICENSE).
