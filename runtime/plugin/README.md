# runtime/plugin

Native plugins: shared libraries a mod ships in `mods/<mod>/plugin/`, loaded at start when the player enables the mod.
The interface is generic (overrides, guest memory, threads, input, notices, pages in the F1 menu); no online service and
no particular mod lives in this repository. The specification is [docs/PLUGIN-ABI.md](../../docs/PLUGIN-ABI.md).

| File | What it is |
|---|---|
| `spr_plugin.h` | The API, version 1: the one header a plugin includes. The structures only grow at their end and carry their size |
| `spr_ui.h` | The `ui` extension, version 1: pages, tabs, toasts, questions, documents and a mod's texts |
| `plugin.c`, `plugin.h` | The loader: which mods are enabled, their libraries, the API table, the callbacks, and the rollback when a plugin declines |
| `ui_mods.cpp`, `ui_ext.h` | The `ui` extension's runtime side: the registrations, the Mods tab, the plugins' pages and the on-screen keyboard, drawn with Dear ImGui |
| `mod_settings.c`, `mod_settings.h` | A mod's settings, `<profile>/mod-settings/<mod>.ini`, written atomically |
| `mod_text.c`, `mod_text.h` | A mod's texts, `mods/<mod>/i18n/<lang>.json`, and the `{name}` formatter |
| `probe.c` | `spr-recomp --probe-plugin`: checks the hooks against the installed game |

Test: `python tools/plugin/test_plugin_abi.py`.
