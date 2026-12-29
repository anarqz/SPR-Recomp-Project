## SPR Recomp with native plugins

This is anarqz's fork of [SPR Recomp](https://github.com/Elie-0066/SPR-Recomp-Project) 0.5.1, a static recompilation of
*Splatoon Raiders* (Switch 2) to a native Windows and Linux executable with a Vulkan renderer. It adds a plugin API, so
that native mods such as [RaidersMP](https://github.com/anarqz/RaidersMP), the online mod, can run. Everything else is
SPR Recomp 0.5.1 as its authors released it: see [their releases](https://github.com/Elie-0066/SPR-Recomp-Project/releases)
for what that version brings, and thank them for it.

Its version is 0.5.1.4: SPR Recomp 0.5.1 with this fork's additions. The setup and the F1 menu look for updates in this
fork's releases, so an install keeps the plugin API.

New in 0.5.1.4: the setup tells a launcher how far it is during the long steps (the compile and the shaders included),
also as plain `progress` lines for launchers that read no JSON, and its errors carry their English text.

New in 0.5.1.3: a first setup takes an install folder that already holds the `mods` folder a launcher put there.
Infinity Launcher installs RaidersMP before it runs the setup, and 0.5.1.2's setup refused that folder at once.

New in 0.5.1.2: `recomplauncher.json` asks a launcher for the `.nup` file itself, where 0.5.1.1 asked for a folder and
the setup stopped at once.

## New in this fork

- **Native plugins** (`docs/PLUGIN-ABI.md`). A mod with a `plugin/` folder holding a `.dll` (Windows) or `.so` (Linux)
  is loaded when it is enabled with `--mod <name>`, `SPR_PLUGINS` or `PLUGINS` in `dkb.ini`. A plugin can replace game
  and system functions, call the original, run code every frame and add pages to the F1 menu. The interface is
  version 1 of MTF Recomp's, with other names, so a plugin moves between the two with a rename.
- **A Mods page** in the F1 menu, listing the installed mods and turning them on and off.
- **Numbered copies of the game**: `--instance 2` starts a second copy with its own profile (`profile-2`) and settings
  (`dkb-2.ini`), for testing online play on one computer.
- **What online play needs from the console's services**: network start-up, the system clocks, secure random bytes and
  more than one RomFS mount. Online play itself comes from a mod; this release contacts no online service.

## Downloads

| File | System | How to start |
|---|---|---|
| `SPR-Setup-<version>-windows.zip` | **Windows** 10 or 11, x86-64 | Unpack into an empty folder and run `SPR-Setup.exe`. |
| `SPR-Setup-<version>-x86_64.AppImage` | **Linux** and **SteamOS**, x86-64, glibc 2.34 or later | `chmod +x SPR-Setup-*.AppImage`, then `./SPR-Setup-*.AppImage`. When the setup is done, start the game from the install folder with `./spr-recomp --boot`. |

Both hold the same setup, which builds the game on your machine from your own dump, given as a `.nup` file or as an
ExeFS folder and a complete RomFS folder. **Neither holds game data.**

**Game versions: update 65536 is the only tested version.** Other versions are accepted, but nothing says they build,
start or play correctly, and the setup warns when it sees one.

## Requirements

- A GPU with Vulkan 1.3 and a recent driver.
- An x86-64 CPU with AVX2; one with SSE4.2 only works too, more slowly.
- 16 GB of RAM plus a large page file (the process commits about 11 GB); 32 GB is comfortable.
- About 6 GB free for the build, besides the dump, plus 13 GB for the RomFS when the install folder is on another disk
  than the dump.

On Linux the build needs the same RAM and disk space, and a Vulkan 1.3 driver (Mesa RADV or NVIDIA's).

## Reporting a bug

Plugins, the Mods page, numbered copies and online play: open an issue on
https://github.com/anarqz/SPR-Recomp-Project/issues. A problem that SPR Recomp 0.5.1 has too belongs to
https://github.com/Elie-0066/SPR-Recomp-Project/issues. Say the version, your GPU and driver, your system (Windows
version, or Linux distribution and kernel) and what you did before it failed, and attach the log. **Never share
generated files, keys, builds or game files.**

The log is `logs/spr.log` in the install folder, next to `spr-recomp.exe` (Windows) or `spr-recomp` (Linux); the four
runs before it are `spr.1.log` to `spr.4.log`. A plugin's own log is in its folder under `mods/`.

For a slowdown, stutter or low frame rate, start the game with the performance trace on. It adds a line every 60 frames
with the frame time, what held the frame back and the GPU time:

- Windows (PowerShell, in the install folder): `$env:TOTK_TRACE="perf"; .\spr-recomp.exe --boot`
- Linux (terminal, in the install folder): `TOTK_TRACE=perf ./spr-recomp --boot`
