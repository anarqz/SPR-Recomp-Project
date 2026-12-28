// spr-recomp native plugin API, version 1. The one header a plugin includes; it links against nothing of spr-recomp.
// Design and rationale: docs/PLUGIN-ABI.md. Shape and rules after mkw-recomp's mkw_plugin.h.
//
// A plugin is a shared library (.dll on Windows, .so on Linux) in <game>/mods/<mod>/plugin/. The runtime loads it at
// start when the player has the mod enabled (dkb.ini `PLUGINS = a, b`, `--mod <name>`, or `SPR_PLUGINS=a,b`), before the
// guest modules are loaded and relocated, and calls its exported `spr_plugin_init`. Everything the plugin may use of
// the runtime is in the table it gets there; the table only grows at its end, so a plugin built against version N keeps
// loading on later runtimes.
//
// Life cycle:
//   1. spr_plugin_init runs before ldr_load: override_symbol, stock, on_game_loaded, on_module_loaded,
//      override_address, on_guest_frame, input_filter, on_exit, setting_get/set, extension("ui", 1) all work.
//      Returning non-zero declines cleanly: its registrations are rolled back and *message is logged and shown to the
//      player. The library stays loaded but nothing of it is called again.
//   2. ldr_load loads and relocates the static ExeFS modules (main, sdk), applying symbol overrides.
//   3. on_game_loaded callbacks run before hostfn_seal: module_base("main"), guest_symbol, and override_address work.
//   4. hostfn_seal seals the dispatch table and the guest boots.
//   5. When a dynamic module (such as the game's runtime-unpacked NRO "nro") is loaded and relocated by nn::ro, every
//      on_module_loaded callback runs before that module's DT_INIT; module_base("nro"), guest memory reads (check
//      words), and override_address for that module's functions all work there.
//
// Threads: guest code runs on guest threads pinned to virtual cores (NCORE = 6). An override runs on the calling guest
// thread with that thread's SprCpu; call(), call_original(), current_cpu(), vreg_get/set(), and fiber_to_thread() are
// for guest threads only. A plugin thread of its own must not call guest code directly: hand work to on_guest_frame or
// to an override the game calls often. Inside an override, wrap any blocking host wait (sockets, HTTP, sleeps) in
// core_away() / core_back() so other guest threads keep the virtual core meanwhile.
//
// The API is generic: it names no online service or product. The runtime stays offline; what a plugin replaces is its
// own business.
#ifndef SPR_PLUGIN_H
#define SPR_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SPR_PLUGIN_API_VERSION 1

// 1 when the runtime's SprPluginApi table reaches entry (size-prefixed forward/backward compatibility).
#define SPR_PLUGIN_HAS(api, entry) ((api)->size >= offsetof(SprPluginApi, entry) + sizeof((api)->entry))

// The ABI-stable prefix of runtime/cpu.h's Cpu (checked by _Static_assert in runtime/plugin/plugin.c).
// Arguments in x[0..7], integer result in x[0], link register in x[30].
typedef struct SprCpu {
    uint64_t x[32];   // x0-x30; x[31] unused (sp below)
    uint64_t sp;      // byte offset 256
    uint64_t pc;      // byte offset 264: guest address being called (an override target or host slot)
} SprCpu;

typedef void (*SprGuestFn)(SprCpu *c);

// Guest addresses are host addresses: the game's memory is mapped 1:1 below 2^39.
static inline void *spr_guest_ptr(uint64_t guest) { return (void *)(uintptr_t)guest; }

// A player's controller state as the game is about to read it (input_filter). Bit positions match Switch NpadButton
// and runtime/input_map.h.
enum {
    SPR_PAD_A, SPR_PAD_B, SPR_PAD_X, SPR_PAD_Y, SPR_PAD_STICK_L, SPR_PAD_STICK_R, SPR_PAD_L, SPR_PAD_R,
    SPR_PAD_ZL, SPR_PAD_ZR, SPR_PAD_PLUS, SPR_PAD_MINUS, SPR_PAD_LEFT, SPR_PAD_UP, SPR_PAD_RIGHT, SPR_PAD_DOWN,
};

typedef struct SprPad {
    uint32_t size;           // sizeof(SprPad) of the runtime
    int player;              // 0: player 1, 1..3: players 2..4
    uint64_t buttons;        // 1ull << SPR_PAD_*
    int32_t lx, ly, rx, ry;  // sticks, -32767..32767, up and right positive
    int guide;               // reserved (0 in API 1)
} SprPad;

typedef void (*SprPadFn)(SprPad *pad, void *user);

// Enumeration callbacks for guest_exports and function_starts.
typedef void (*SprExportFn)(const char *module, const char *name, uint64_t addr, void *user);
typedef void (*SprFunctionFn)(const char *module, uint64_t addr, int hooked, void *user);

// Dynamic module notification (on_module_loaded): fires after the module image is mapped and relocated and before its
// DT_INIT runs.
typedef void (*SprModuleLoadedFn)(const char *name, uint64_t base, uint64_t size, void *user);

typedef struct SprPluginApi {
    uint32_t size;      // sizeof(SprPluginApi) of the runtime: a field exists when its offset + sizeof <= size
    uint32_t version;   // SPR_PLUGIN_API_VERSION of the runtime

    // ---- identity (valid for the lifetime of the process)
    const char *port_version;   // spr-recomp version from VERSION (e.g. "1.0.2")
    const char *game_version;   // installed game version: "update 65536" is 1.1.0; pick your address table by it
    const char *game_id;        // SHA-256 hex of ExeFS "main" ("" if unavailable): detects exact game build
    const char *mod_dir;        // this plugin's folder (<mods>/<mod>), UTF-8 with '/'
    const char *mod_name;       // enabled mod id
    const char *language;       // menu language at load time ("en", "pt-BR", ...)
    const char *profile_name;   // active save profile name (e.g. "default")

    // ---- any time, any thread
    void (*log)(const char *fmt, ...);            // writes a line to the runtime log, tagged with mod_name
    // Reads an SPR_* setting (env, then dkb.ini); NULL if unset. Also supports synthetic "SPR_LOG_PATH" (active log
    // file path) and "SPR_PROFILE_DIR" (active profile directory) for bug reports, and "SPR_INSTANCE" (1, or the number of
    // this copy of the game).
    const char *(*cfg_get)(const char *name);
    int (*guest_modules)(void);                   // loaded guest modules count (0 during spr_plugin_init)
    uint64_t (*guest_symbol)(const char *name);   // exported guest symbol address, 0 if not loaded/found
    uint64_t (*module_base)(const char *name);    // "main", "sdk", "nro": base address once loaded, else 0

    // ---- hooks (return 1 on success, 0 refused and logged)
    // Only from spr_plugin_init (before ldr_load): every module's reference to `name` (main, sdk, and dynamic NROs)
    // resolves to `fn`. If multiple plugins override the same name, the later plugin wins.
    int (*override_symbol)(const char *name, SprGuestFn fn);
    // The runtime's own linked HOST_OVERRIDE or HOST_OBSERVER for `name`, NULL if none. Call it with the same SprCpu
    // to chain to stock runtime behavior.
    SprGuestFn (*stock)(const char *name);
    // Registers cb(user) to run once static ExeFS modules are loaded and before hostfn_seal().
    void (*on_game_loaded)(void (*cb)(void *user), void *user);
    // Registers cb(name, base, size, user) to run when a dynamic module (such as "nro") is mapped and relocated by
    // nn::ro::LoadModule, before its DT_INIT runs.
    int (*on_module_loaded)(SprModuleLoadedFn cb, void *user);
    // Allowed from spr_plugin_init, on_game_loaded, or on_module_loaded. Indirect calls (virtual calls, function
    // pointers, PLT) to guest function start `addr` invoke `fn` instead, with c->pc == addr and caller in c->x[30].
    // Refused if `addr` is not a lifted function start.
    int (*override_address)(uint64_t addr, SprGuestFn fn);

    // ---- on a guest thread (inside an override or on_guest_frame)
    // Calls guest code at `fn` with `n` (0..8) uint64_t arguments; returns x0.
    uint64_t (*call)(SprCpu *c, uint64_t fn, int n, ...);
    // Inside an override: calls what runs with no plugin loaded. For a symbol, the runtime's own replacement when it
    // has one (stock), else the game's definition; for an address, the lifted function at c->pc. Another plugin's
    // override of the same target is not called. Arguments as currently in `c`; returns x0.
    uint64_t (*call_original)(SprCpu *c);
    SprCpu *(*current_cpu)(void);    // calling guest thread's SprCpu, NULL on host threads
    int (*core_away)(void);          // before a blocking host wait: releases the virtual core
    void (*core_back)(int *away);    // after a blocking host wait: re-acquires the virtual core
    // Vector registers v0..v31 (16 bytes each, low lane first). 1 done, 0 if out of range.
    int (*vreg_get)(const SprCpu *c, int n, void *out16);
    int (*vreg_set)(SprCpu *c, int n, const void *in16);
    // Suspends the calling guest thread's current nn::os fiber and returns to the thread's own context
    // (SwitchToFiber(0)). Returns 1 when resumed (or already on thread context), 0 if c != current_cpu().
    int (*fiber_to_thread)(SprCpu *c);

    // ---- guest memory, any thread
    // Zeroed, 16-byte-aligned guest-addressable memory (< 2^39) from the kernel pool; 0 on failure.
    uint64_t (*guest_alloc)(size_t size);
    void (*guest_free)(uint64_t addr);
    // Ensures [addr, addr + size) is thawed (write-watch) and committed (lazy heap) before host writes into guest RAM.
    void (*mem_thaw)(uint64_t addr, size_t size);

    // ---- screen, settings, and extensions (any thread unless noted)
    // A short notice banner at top-center of the window for `seconds` (menu open or closed).
    void (*notice)(const char *utf8, int seconds);
    // Opens (1) or closes (0) the in-game F1 menu.
    void (*menu_open)(int open);
    // Per-profile mod settings stored in <profile>/mod-settings/<mod>.ini, written atomically.
    // setting_get returns 1 if found, 0 if unset. setting_set stores value (NULL removes key) and returns 1 on success.
    int (*setting_get)(const char *key, char *out, size_t cap);
    int (*setting_set)(const char *key, const char *value);
    // Named extensions: "ui" version 1 returns const SprUiApi * (spr_ui.h), NULL if unavailable.
    const void *(*extension)(const char *name, uint32_t version);

    // ---- input, per-frame guest hook, and session lock
    // Registered during spr_plugin_init: runs on input polls before the game reads pad state; filters chain in load order.
    int (*input_filter)(SprPadFn filter, void *user);
    // Registered during spr_plugin_init: runs on the presenting guest thread inside nvnQueuePresentTexture before the
    // present blocks; call() is safe here.
    int (*on_guest_frame)(void (*cb)(SprCpu *c, uint64_t frame, void *user), void *user);
    // Says that a session with other players is on (non-zero). This runtime shuts nothing off by it: scripted input goes on.
    // Returns the previous lock state. Any thread.
    int (*session_lock)(int locked);

    // ---- life cycle & clock
    // Registered during spr_plugin_init: runs once when the game exits normally (window close, Quit, ExitProcess), on
    // the thread that ends it. Keep it short (a second or two): the process waits for it.
    int (*on_exit)(void (*cb)(void *user), void *user);
    void (*quit)(void);   // requests orderly game exit (runs on_exit, flushes saves, writes caches)
    // Reads presented game ticks (60 Hz ticks accumulated at presents) and host monotonic clock in ns. Either may be NULL.
    void (*game_clock)(uint64_t *game_ticks, uint64_t *mono_ns);

    // ---- introspection
    int (*is_hooked)(uint64_t addr);   // 1 if direct calls to addr were lifted through dispatch, else 0
    int (*guest_exports)(const char *module, SprExportFn cb, void *user);
    int (*function_starts)(const char *module, SprFunctionFn cb, void *user);
} SprPluginApi;

#ifdef __cplusplus
#define SPR_PLUGIN_EXTERN_C extern "C"
#else
#define SPR_PLUGIN_EXTERN_C
#endif
#if defined(_WIN32)
#define SPR_PLUGIN_EXPORT SPR_PLUGIN_EXTERN_C __declspec(dllexport)
#else
#define SPR_PLUGIN_EXPORT SPR_PLUGIN_EXTERN_C __attribute__((visibility("default")))
#endif

// Required plugin entry point:
//   SPR_PLUGIN_EXPORT int spr_plugin_init(const SprPluginApi *api, uint32_t api_version, const char **message);
// Return 0 to run. Any non-zero return declines: registrations made during init are undone, no callback runs,
// and *message (static UTF-8 string, optional) is logged and displayed to the player.
typedef int (*SprPluginInit)(const SprPluginApi *api, uint32_t api_version, const char **message);

#ifdef __cplusplus
}
#endif

#endif
