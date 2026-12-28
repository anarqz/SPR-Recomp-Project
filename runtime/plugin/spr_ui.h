// spr-recomp plugin extension "ui", version 1: a mod's pages, tabs, toasts, questions, documents, and i18n catalogs,
// drawn by the runtime's in-game Dear ImGui overlay in its own look. A plugin includes this header (which brings in
// spr_plugin.h) and links against nothing of spr-recomp.
//
// Shape-compatible with mkw-recomp's mkw_ui.h and SpaceAnimalsRecomp's sar_ui.h (same structs, fields, order, and
// semantics with Spr/SPR_/spr_ prefixes) so mods and shared UI components port with minimal renaming.
//
// How a plugin gets the table (SprUiApi):
//   - spr_ui_get(api) from spr_plugin_init or later, calling api->extension("ui", 1);
//   - optional export spr_ui_init(ui, ui_version, &message), invoked automatically after spr_plugin_init returns 0.
//
// Declarative: the plugin registers pages, nav items, tabs, toasts, questions, and documents by id. Each page's build
// callback emits descriptors top-to-bottom through SprUiBuilder; user input comes back on the next build via return
// values and was_activated(id). Every SprUiApi entry is thread-safe and copies all strings before returning.
//
// Accepted but not drawn by this runtime yet: image, canvas, a column's background, TEXTURE and NAMED icons (an image or
// canvas takes its room in the layout), home items and welcome steps (there is no start screen). on_fault is never called.
#ifndef SPR_UI_H
#define SPR_UI_H

#include "spr_plugin.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SPR_UI_EXT_NAME "ui"
#define SPR_UI_VERSION 1

// Optional draw-list types for SprUiCanvas (compatible with Dear ImGui's ImDrawVert/ImDrawIdx/ImDrawCmd layout).
#ifndef SPR_DRAW_LIST_DEFINED
#define SPR_DRAW_LIST_DEFINED
typedef struct SprDrawVert {
    float x, y;
    float u, v;
    uint32_t col;           // 0xAABBGGRR, straight alpha
} SprDrawVert;
typedef struct SprDrawCmd {
    float clip[4];          // x0, y0, x1, y1 in box pixels
    uint32_t texture;       // texture_create handle
    uint32_t vtx_offset;
    uint32_t idx_offset;
    uint32_t idx_count;     // multiple of 3
} SprDrawCmd;
typedef struct SprDrawList {
    const SprDrawVert *vtx;
    const uint16_t *idx;
    const SprDrawCmd *cmd;
    uint32_t n_vtx, n_idx, n_cmd;
} SprDrawList;
#endif

// Text input flags for row_text / row_text2 (controls on-screen keyboard layout and allowed characters).
enum {
    SPR_INPUT_PASSWORD = 1,   // masked as dots
    SPR_INPUT_DIGITS = 2,     // 0-9 only
    SPR_INPUT_NAME = 4,       // A-Z a-z 0-9 _ -
    SPR_INPUT_CODE = 8,       // A-Z 0-9 (lowercase auto-uppercased)
};

// 1 when the runtime's table (const SprUiApi * or const SprUiBuilder *) reaches entry.
#define SPR_UI_HAS(table, type, entry) ((table)->size >= offsetof(type, entry) + sizeof((table)->entry))

enum { SPR_UI_HOST_LAUNCHER = 1, SPR_UI_HOST_GAME = 2 };

enum {   // registration kinds for SprUiApi.remove
    SPR_UI_ANY,
    SPR_UI_PAGE,
    SPR_UI_NAV_ITEM,    // id "page/entry"
    SPR_UI_TAB,
    SPR_UI_HOME_ITEM,
    SPR_UI_TOAST,
    SPR_UI_WELCOME,
    SPR_UI_ASK,
    SPR_UI_DOCUMENT,
};

enum { SPR_UI_TONE_NORMAL, SPR_UI_TONE_DIM, SPR_UI_TONE_INFO, SPR_UI_TONE_OK, SPR_UI_TONE_WARN, SPR_UI_TONE_ERROR };

enum {
    SPR_UI_DISABLED = 1,
    SPR_UI_BUSY = 2,
    SPR_UI_HIDDEN = 4,
};

enum { SPR_UI_ICON_NONE, SPR_UI_ICON_NAMED, SPR_UI_ICON_TEXTURE, SPR_UI_ICON_AVATAR };
typedef struct SprUiIcon {
    uint32_t kind;        // SPR_UI_ICON_*
    uint32_t texture;     // TEXTURE or AVATAR handle
    const char *name;     // NAMED: icon name; AVATAR: person name (coloured disc + first letter)
} SprUiIcon;

enum { SPR_UI_BADGE_NONE = 0, SPR_UI_BADGE_DOT = -1 };

struct SprUiBuilder;
typedef void (*SprUiBuildFn)(const struct SprUiBuilder *b, void *user);

enum {
    SPR_UI_LAYOUT_CONTENT = 1,
    SPR_UI_LAYOUT_SIDEBAR_CONTENT = 2,
};

enum { SPR_UI_PRESENT_PAGE = 0, SPR_UI_PRESENT_DRAWER = 1, SPR_UI_PRESENT_POPUP = 2 };

typedef struct SprUiPage {
    uint32_t size, layout;      // SPR_UI_LAYOUT_*
    const char *id, *title;
    SprUiBuildFn build;
    void *user;
    uint32_t flags, pad;        // SPR_UI_*
    const char *title_key;      // i18n key in <mod>/i18n/<lang>.json (falls back to title)
    uint32_t present;           // SPR_UI_PRESENT_*
    uint32_t pad2;
    SprUiIcon icon;
    const char *subtitle, *subtitle_key;
    const char *start_entry;    // SIDEBAR_CONTENT: initial nav item id
} SprUiPage;

typedef struct SprUiNavItem {
    uint32_t size, flags;       // SPR_UI_*
    const char *page;           // parent page id
    const char *id, *label;
    SprUiIcon icon;
    int32_t badge, order;
    SprUiBuildFn build;
    void *user;
    const char *label_key;
} SprUiNavItem;

enum { SPR_UI_TAB_OVERLAY = 1 };
typedef struct SprUiTab {
    uint32_t size, where;       // SPR_UI_TAB_OVERLAY (0 means the same)
    const char *id, *title;
    SprUiIcon icon;
    int32_t badge, order;
    uint32_t flags, pad;
    const char *page;           // page id, or NULL to use build directly
    SprUiBuildFn build;
    void *user;
    const char *title_key;
} SprUiTab;

enum { SPR_UI_HOME_DOCK = 1, SPR_UI_HOME_CARD = 2, SPR_UI_HOME_SIDEBAR = 3, SPR_UI_HOME_SHORTCUT = 4 };
enum { SPR_UI_BUTTON_NONE = 0, SPR_UI_BUTTON_Y = 1, SPR_UI_BUTTON_X = 2, SPR_UI_BUTTON_A = 3, SPR_UI_BUTTON_B = 4 };

typedef struct SprUiHomeItem {
    uint32_t size, kind;        // SPR_UI_HOME_*
    const char *id, *title, *subtitle;
    SprUiIcon icon;
    int32_t badge, order;
    uint32_t flags, tone;       // SPR_UI_*; SPR_UI_TONE_*
    const char *page;
    void (*activate)(void *user);
    void *user;
    const char *title_key, *subtitle_key;
    uint32_t button;            // SHORTCUT: SPR_UI_BUTTON_*
} SprUiHomeItem;

typedef struct SprUiToast {
    uint32_t size, tone;        // SPR_UI_TONE_*
    const char *id, *title, *text;
    SprUiIcon icon;
    float seconds;              // 0: runtime default (5 s)
    uint32_t pad;
    const char *page;
    void (*activate)(void *user);
    void *user;
    uint32_t hold_button;       // SPR_UI_BUTTON_*
    float hold_seconds;
    uint32_t dismiss_button;    // SPR_UI_BUTTON_*
    uint32_t reserved;
    void (*dismissed)(void *user);
} SprUiToast;

enum { SPR_UI_WELCOME_REQUIRED = 1, SPR_UI_WELCOME_DONE = 2 };
typedef struct SprUiWelcome {
    uint32_t size, flags;
    const char *id;
    const char *page;
    int32_t order;
    uint32_t pad;
} SprUiWelcome;

enum { SPR_UI_ASK_SHOW_NOW = 1 };
typedef struct SprUiAsk {
    uint32_t size, style;       // SPR_UI_BUTTON_* style of the first answer
    const char *id, *title, *text;
    const char *const *answers;
    uint32_t n_answers, pad;
    void (*answer)(void *user, const char *id, int32_t answer);
    void *user;
    uint32_t flags;             // SPR_UI_ASK_*
    uint32_t pad2;
} SprUiAsk;

typedef struct SprUiCanvas {
    uint32_t size;
    float width, height;
    float scale;
    float dt;
    void (*triangles)(const struct SprUiCanvas *c, const SprDrawList *lists, int n);
} SprUiCanvas;
typedef void (*SprUiDrawFn)(const SprUiCanvas *c, void *user);

enum { SPR_UI_BUTTON_NORMAL, SPR_UI_BUTTON_PRIMARY, SPR_UI_BUTTON_DANGER };

typedef struct SprUiTextRule {
    uint32_t size, flags;       // SPR_INPUT_*
    int32_t min_chars;
    int32_t max_chars;          // 0: up to buf cap - 1
    const char *rule;           // shown in the text-entry / OSK modal
} SprUiTextRule;

typedef struct SprUiListItem {
    uint32_t size, flags;       // SPR_UI_DISABLED, SPR_UI_BUSY
    const char *id, *title;
    const char *detail;
    const char *subtitle;
    SprUiIcon icon;
    int32_t badge;
    uint32_t tone;              // SPR_UI_TONE_*
    const char *const *actions;
    int32_t n_actions;
    uint32_t pad;
} SprUiListItem;

enum { SPR_UI_ALIGN_START = 0, SPR_UI_ALIGN_CENTER = 1 };
enum { SPR_UI_COLUMN_DARK = 1 };
typedef struct SprUiColumn {
    uint32_t size;
    float weight;               // 0 means 1
    uint32_t align;             // SPR_UI_ALIGN_*
    float inset;
    SprUiDrawFn background;
    void *user;
    uint32_t flags;             // SPR_UI_COLUMN_*
} SprUiColumn;

typedef struct SprUiBuilder {
    uint32_t size;
    uint32_t host;              // SPR_UI_HOST_*
    float scale;                // 1.0 at 1080 lines
    int32_t opened;             // 1 on first build after page/tab/nav entry opened
    const char *language;
    const char *profile_name;

    // -- text and layout
    void (*section)(const struct SprUiBuilder *b, const char *title);
    void (*text)(const struct SprUiBuilder *b, uint32_t tone, const char *text);
    void (*busy)(const struct SprUiBuilder *b, const char *text);
    void (*spacer)(const struct SprUiBuilder *b, float height);
    void (*image)(const struct SprUiBuilder *b, uint32_t texture, float width, float height);
    void (*disabled)(const struct SprUiBuilder *b, int on);

    // -- rows
    int (*row_toggle)(const struct SprUiBuilder *b, const char *id, const char *label, const char *desc, int *on);
    int (*row_choice)(const struct SprUiBuilder *b, const char *id, const char *label, const char *desc,
                      const char *const *names, int n, int *current);
    int (*row_range)(const struct SprUiBuilder *b, const char *id, const char *label, const char *desc, double lo,
                     double hi, double step, const char *fmt, double *value);
    int (*row_text)(const struct SprUiBuilder *b, const char *id, const char *label, const char *hint, char *buf,
                    int cap, uint32_t flags);
    int (*row_action)(const struct SprUiBuilder *b, const char *id, const char *label, const char *value,
                      const char *desc);

    // -- widgets
    int (*button)(const struct SprUiBuilder *b, const char *id, const char *label, uint32_t style);
    int (*card)(const struct SprUiBuilder *b, const char *id, const char *title, const char *text,
                const SprUiIcon *icon, uint32_t tone);
    void (*list_begin)(const struct SprUiBuilder *b, const char *id, const char *empty_text);
    int (*list_item)(const struct SprUiBuilder *b, const char *id, const char *title, const char *detail,
                     const SprUiIcon *icon, int32_t badge, const char *const *actions, int n_actions);
    void (*list_end)(const struct SprUiBuilder *b);
    void (*canvas)(const struct SprUiBuilder *b, const char *id, float width, float height, SprUiDrawFn draw,
                   void *user);
    int (*was_activated)(const struct SprUiBuilder *b, const char *id);

    // -- extended widgets (always present in version 1)
    int (*list_item2)(const struct SprUiBuilder *b, const SprUiListItem *item);
    int (*row_text2)(const struct SprUiBuilder *b, const char *id, const char *label, const char *hint, char *buf,
                     int cap, const SprUiTextRule *rule);
    void (*progress)(const struct SprUiBuilder *b, const char *label, float fraction, const char *text, uint32_t tone);
    int (*ask)(const struct SprUiBuilder *b, const char *id, const char *title, const char *text,
               const char *const *answers, int n, uint32_t style);
    void (*document)(const struct SprUiBuilder *b, const char *doc_id);
    const char *(*tr)(const struct SprUiBuilder *b, const char *key, const char *fallback);
    const char *(*trf)(const struct SprUiBuilder *b, const char *key, const char *fallback, const char *const *names,
                       const char *const *values, int n);
    void (*column)(const struct SprUiBuilder *b, const SprUiColumn *c);
    void (*columns_end)(const struct SprUiBuilder *b);
    void (*heading)(const struct SprUiBuilder *b, const char *text);
} SprUiBuilder;

typedef struct SprUiApi {
    uint32_t size;
    uint32_t version;           // SPR_UI_VERSION
    uint32_t host;              // SPR_UI_HOST_*
    uint32_t pad;
    void *ctx;
    const char *port_version, *mod_dir, *mod_name;
    const char *language, *profile_name;

    void (*log)(void *ctx, const char *fmt, ...);
    int (*setting_get)(void *ctx, const char *key, char *out, size_t cap);
    int (*setting_set)(void *ctx, const char *key, const char *value);
    const char *(*i18n)(void *ctx, const char *key);

    int (*page)(void *ctx, const SprUiPage *page);
    int (*nav_item)(void *ctx, const SprUiNavItem *item);
    int (*tab)(void *ctx, const SprUiTab *tab);
    int (*home_item)(void *ctx, const SprUiHomeItem *item);
    int (*toast)(void *ctx, const SprUiToast *toast);
    int (*remove)(void *ctx, uint32_t kind, const char *id);
    void (*invalidate)(void *ctx);
    int (*open)(void *ctx, const char *page_id);

    uint32_t (*texture_create)(void *ctx, int width, int height, const uint8_t *rgba, int row_bytes, int flags);
    int (*texture_update)(void *ctx, uint32_t texture, const uint8_t *rgba, int row_bytes);
    void (*texture_destroy)(void *ctx, uint32_t texture);

    void (*on_fault)(void *ctx, void (*cb)(void *user), void *user);
    void (*on_close)(void *ctx, void (*cb)(void *user), void *user);

    int (*data_dir)(void *ctx, char *out, size_t cap);
    int (*open_url)(void *ctx, const char *url);
    int (*clipboard_set)(void *ctx, const char *utf8);
    int (*ask)(void *ctx, const SprUiAsk *ask);
    int (*welcome)(void *ctx, const SprUiWelcome *welcome);
    int (*document_set)(void *ctx, const char *id, const char *utf8, size_t len);
    const char *(*text)(void *ctx, const char *key, const char *fallback);
    size_t (*format)(void *ctx, const char *key, const char *fallback, const char *const *names,
                     const char *const *values, int n, char *out, size_t cap);
    int (*popup)(void *ctx, const char *page_id);
    int (*open_entry)(void *ctx, const char *page_id, const char *entry_id);
} SprUiApi;

typedef int (*SprUiInit)(const SprUiApi *ui, uint32_t ui_version, const char **message);

static inline const SprUiApi *spr_ui_get(const SprPluginApi *api) {
    if (!api || !SPR_PLUGIN_HAS(api, extension) || !api->extension) return NULL;
    return (const SprUiApi *)api->extension(SPR_UI_EXT_NAME, SPR_UI_VERSION);
}

#ifdef __cplusplus
}
#endif

#endif
