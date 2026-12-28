# tools/plugin

| File | What it is |
|---|---|
| `test_plugin_abi.py` | Builds everything below and runs it: no game files or GPU needed. It wants Clang, GCC or Zig, and SDL3's development files on Linux. Output goes to `build/plugin-test/` |
| `test_plugin_abi_host.cpp` | The test: the real loader, dispatch table and UI extension over two made-up game modules |
| `probe_plugin.c` | A plugin that uses every part of the API and checks the results. Built with `PROBE_REFUSE=1` it declines instead, after registering things that must then be gone |
| `example_plugin.c` | A small plugin to start from |

To build a plugin of your own, include `runtime/plugin/spr_plugin.h` and link nothing of SPR Recomp:

```sh
clang -shared -O2 -Iruntime/plugin -o mods/example/plugin/example.dll tools/plugin/example_plugin.c
```
