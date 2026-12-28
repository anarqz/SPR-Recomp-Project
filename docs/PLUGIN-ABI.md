# Native Plugin ABI (`spr_plugin.h` / `spr_ui.h`)

Status: **API version 1** (`runtime/plugin/spr_plugin.h`, `runtime/plugin/spr_ui.h`).

The interface is MTF Recomp's, version 1, with other names: a plugin moves between the two with a rename, and picks its
addresses and SDK functions by game.

This document specifies the generic native plugin interface of `spr-recomp`. A plugin is a self-contained shared library (`.dll` on Windows, `.so` on Linux) that includes only `spr_plugin.h` (and optionally `spr_ui.h`) and links against nothing of `spr-recomp`.

The runtime stays generic and offline: `runtime/ov_offline.c` answers the network calls as a console without a network does, and a plugin replaces the ones it serves. The runtime embeds no online service, names no mod, and adds no host network client. Any plugin that wants to hook SDK or game functions does so purely through the generic override, memory, thread, input, and UI entries below.

---

## Mods on disk

```text
<game folder>/mods/<mod>/
    plugin/*.dll | *.so     every library exporting spr_plugin_init is loaded, in name order; on Windows, the DLLs
                            it needs are also looked for here
    i18n/<lang>.json        optional flat JSON translation catalogs for extension("ui", 1)
    ...                     mod-private assets and data (api->mod_dir)
```

Persistent per-profile files live outside `mods/` so updating or replacing a mod keeps user data:

- `<profile>/mod-settings/<mod>.ini` — key/value settings via `setting_get` / `setting_set` (written atomically).
- `<profile>/mod-data/<mod>/` — arbitrary mod data directory returned by `SprUiApi.data_dir`.

### Enabling mods

Mod names are enabled additively from three sources (duplicates load once, up to 32 plugin libraries total):

1. `dkb.ini`: `PLUGINS = mod_a, mod_b`
2. Environment: `SPR_PLUGINS=mod_a,mod_b`
3. Command line: `--mod mod_a --mod mod_b` (repeatable)

Mods load in that order. A name is a folder in `mods/`, 63 bytes at most; one with `/`, `\`, `:` or `..` is refused and logged.

Additional developer switches:

- `SPR_` and `TOTK_` are the same prefix: `TOTK_MODS` is something else, the folder of RomFS files that replace the game's.
- `SPR_PLUGINS_DIR=<path>` — load mods from `<path>/<mod>/plugin/` instead of `<exe_dir>/mods/<mod>/plugin/`.
- `SPR_NO_PLUGINS=1` — disable all plugin loading for the run regardless of `dkb.ini` or `--mod`.

When no mod is enabled, the plugin loader returns immediately with zero runtime overhead.

---

## Entry point and life cycle

Every plugin library exports one C function:

```c
SPR_PLUGIN_EXPORT int spr_plugin_init(const SprPluginApi *api, uint32_t api_version, const char **message);
```

- Return `0` to run.
- Return non-zero to decline cleanly (e.g., unsupported `game_version` or `game_id`). The runtime rolls back everything registered during `spr_plugin_init` (an earlier plugin's override of the same address comes back; pages, toasts and questions go), logs `*message` (if set), and displays a notice to the player. The library stays loaded, so a thread it started keeps its code, but the runtime does not call it again.
- Optionally export `spr_ui_init(const SprUiApi *ui, uint32_t ui_version, const char **message)`; when present, it runs immediately after a successful `spr_plugin_init`.

Boot sequence:

1. `mem_init()` reserves guest address space and loads `dkb.ini` (or `dkb-<N>.ini` with `--instance N`).
2. `plugins_load()` opens enabled plugin libraries and calls `spr_plugin_init` (and `spr_ui_init` if exported).
3. `ldr_load()` loads and relocates the ExeFS modules (`main`, `sdk`, `subsdk0`), resolving imports against plugin overrides, runtime overrides/observers, and guest definitions.
4. `plugins_game_loaded()` invokes every `on_game_loaded` callback. `module_base("main")`, `guest_symbol`, and `override_address` are valid here.
5. `hostfn_seal()` builds and seals the dispatch table (applying pre-registered address overrides).
6. Guest boot starts (`nn::init::Start` -> `nnMain`).
7. `on_module_loaded` never fires: this game loads no module at run time. The entry stays, so that the interface is the same.
8. On every presented frame (`nvnQueuePresentTexture`), `on_guest_frame` callbacks run on the presenting guest thread before the present wait.
9. On orderly shutdown (window close, menu Quit, or guest `ExitProcess`), `on_exit` callbacks and UI `on_close` callbacks run once before `plat_exit`, the UI's first. The process waits for them, so keep them to a second or two.

---

## Hooks and overrides

- **`override_symbol(name, fn)`** (from `spr_plugin_init` only): overrides every module's reference to `name` (`main`, `sdk`, `subsdk0`). If two plugins override the same symbol, the later plugin wins.
- **`stock(name)`**: returns the runtime's own `HOST_OVERRIDE` or `HOST_OBSERVER` for `name` (or `NULL` if none), allowing a plugin to delegate cleanly to stock HLE behavior.
- **`override_address(addr, fn)`** (from `spr_plugin_init` or `on_game_loaded`): redirects indirect calls (virtual calls, function pointers, PLT) targeting lifted guest function start `addr` to `fn` via the 64-bit host dispatch table (working across arbitrary 64-bit DLL load distances). Non-function-start addresses are refused without terminating the process.
- **`call_original(c)`**: invokes what runs with no plugin loaded: inside a symbol override, the runtime's own replacement (`stock`) if it has one, else the guest definition; inside an address override, the original lifted function at `c->pc`. Another plugin's override of the same target is not called.
- **Direct calls:** in a static recompilation, intra-module `BL`/`B` instructions compile to direct C calls and bypass the dispatch table unless built as hook sites. Cross-module calls (`main` -> `sdk`) go through PLT stubs and are always caught by `override_symbol`.

---

## CPU, memory, threads, and fibers

- **`SprCpu`** is an ABI-stable prefix of `runtime/cpu.h`'s `Cpu` (`x[32]`, `sp` at +256, `pc` at +264), verified by `_Static_assert` at compile time. Vector registers `v0..v31` are accessed via `vreg_get` / `vreg_set`.
- **1:1 guest memory:** guest addresses below `2^39` are host pointers (`spr_guest_ptr`). Use `guest_alloc` / `guest_free` when allocating buffers passed to guest code or Horizon IPC descriptors (which hold 39-bit addresses). Call `mem_thaw(addr, size)` before writing directly into guest heap memory from a host syscall to wake write-watch frozen pages and commit lazy heap pages.
- **Virtual cores:** `spr-recomp` schedules guest threads across 6 virtual cores (`NCORE = 6`). Any plugin override that blocks on host I/O, sockets, or sleeps MUST bracket the wait with `int away = api->core_away(); ... api->core_back(&away);`.
- **Fibers:** `fiber_to_thread(c)` suspends the calling guest thread's current `nn::os` fiber and resumes the thread's own base context (`SwitchToFiber(0)`).
- **Plugin threads:** never call `call()` or `call_original()` from a plugin-created host thread; queue guest work to `on_guest_frame` or a frequently called override.

---

## Input, session lock, notices, and UI (`extension("ui", 1)`)

- **`input_filter(fn, user)`** runs on pad polls before the game reads input, allowing a plugin to inspect, modify, or replace controller state for players 1–4.
- **`session_lock(locked)`** keeps a plugin's word that a session with others is on, and returns the one before. Nothing in this runtime is shut off by it: scripted input (`SPR_INPUT_SCRIPT`) goes on, so that tests can play online.
- **`notice(utf8, seconds)`** displays a non-blocking top-center banner over the game window whether the F1 menu is open or closed.
- **`extension("ui", 1)` (`spr_ui.h`)** exposes a declarative UI builder rendered inside `spr-recomp`'s Dear ImGui F1 overlay:
  - Adds a **Mods** tab listing enabled mods and opening each mod's `"options"` page, plus plugin-registered overlay tabs (`SprUiApi.tab`).
  - Supports `CONTENT` and `SIDEBAR_CONTENT` pages, `PAGE` navigation stack, `DRAWER` side panels, and `POPUP` modals (which can open over the game even when F1 is closed).
  - Supports sections, headings, toned text, spinners, spacers, progress bars, toggles, choices, ranges, action rows, buttons, cards, lists (`list_item` / `list_item2` with avatar discs, badges, subtitles, and actions), inline modal questions (`ask`), Markdown documents, multi-column layout, and text input (`row_text` / `row_text2`) with a built-in ImGui On-Screen Keyboard and PC keyboard entry.
  - Supports interactive toasts (`SprUiApi.toast`), queued modal questions (`SprUiApi.ask`, including `SPR_UI_ASK_SHOW_NOW`), clipboard copy, browser URL launch, per-profile `data_dir`, and lazy `<mod>/i18n/<lang>.json` translation catalogs (`lang -> base -> en -> fallback`) with `{name}` formatting.
  - Not drawn yet, though the entries exist: `image` and `canvas` (they only take their room), a column's background, `TEXTURE` and `NAMED` icons, home items and welcome steps. `on_fault` is never called.

---

## Two copies on one computer

`spr-recomp --boot --instance N` (2 to 16) starts another copy beside the first: its own settings (`dkb-N.ini`, made from `dkb.ini`), save profile (`profile-N`), log (`logs/spr-N.log`) and pipeline cache folder. `cfg_get("SPR_INSTANCE")` says which one a plugin is in. Each copy takes about 11 GB of memory.

---

## Tests

`python tools/plugin/test_plugin_abi.py` builds the probe plugins and checks the interface without the game (see [tools/plugin/README.md](../tools/plugin/README.md)). `spr-recomp --probe-plugin --mod probe` checks the hooks against the installed game.

---

## Forward compatibility

Both `SprPluginApi` and `SprUiApi` (and `SprUiBuilder`, `SprPad`, and all UI registration structs) start with `uint32_t size`. New entries are only ever appended at the end. Plugins must check `SPR_PLUGIN_HAS(api, field)` / `SPR_UI_HAS(ui, Type, field)` before touching fields added after their minimum required version.
