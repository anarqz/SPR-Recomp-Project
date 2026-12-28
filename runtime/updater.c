// Updating from the F1 menu. The setup is what installs a release (it builds the game from the player's own dump, so there
// is no ready executable to swap in), and it updates an install in place, keeping saves and settings. This file spares the
// player the trip to GitHub: it finds the newest release, downloads its setup, checks it against the SHA-256 GitHub gives
// for the file, unpacks it next to the install folder and starts it with that folder filled in.
//
// Looking and downloading go through the system's curl and unpacking through its tar (both are part of Windows 10 and 11;
// SteamOS and the common Linux systems have curl), so the runtime carries no TLS code. Everything runs on a thread of
// its own; the menu reads the state.
//
// Only this repository's releases are accepted: the address, the file's name and its hash all come from GitHub's API over
// HTTPS, and the address must be a download of this repository. What is sent is a plain request, with no data of the
// player's.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "platform/platform.h"
#include "sha256.h"
#include "updater.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
extern const char rt_port_version[];
extern const char rt_game_target[];

// This fork's releases: an SPR Recomp release has no plugin API, so updating to one would stop every mod.
#define API_URL "https://api.github.com/repos/anarqz/SPR-Recomp-Project/releases/latest"
#define DOWNLOADS "https://github.com/anarqz/SPR-Recomp-Project/releases/download/"
#define INSTALL_RECORD "spr-install.json"      // installer/raiders.py STATE: the setup wrote this folder
#define WORK_DIR "SPR-Recomp-update"           // beside the install folder: the setup refuses to run from inside it
#define WORK_MARK "made-by-spr-recomp.txt"     // only a folder with this file in it is ever emptied
#define SETUP_DEST "SPR_SETUP_DEST"            // read by installer/gui.py main
#define MAX_SETUP (4ll << 30)
#ifdef _WIN32
#define ASSET_END "-windows.zip"
#else
#define ASSET_END "-x86_64.AppImage"
#endif

typedef struct {
    char version[32], name[96], url[256];
    uint8_t sha[32];
    int64_t size;
} Release;

// ---- JSON: enough to read GitHub's answer. A position is a pointer into the NUL-terminated text; NULL is "malformed".

static const char *js_space(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

static const char *js_string_end(const char *p) {   // p at the opening quote; past the closing one
    for (p++; *p && *p != '"'; p++)
        if (*p == '\\' && !*++p) return NULL;
    return *p ? p + 1 : NULL;
}

static const char *js_skip(const char *p, int depth) {   // past the value at p
    p = js_space(p);
    if (*p == '"') return js_string_end(p);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        int object = *p == '{';
        if (depth > 32) return NULL;
        p = js_space(p + 1);
        if (*p == close) return p + 1;
        for (;;) {
            if (object) {
                p = js_space(p);
                if (*p != '"' || !(p = js_string_end(p))) return NULL;
                p = js_space(p);
                if (*p++ != ':') return NULL;
            }
            if (!(p = js_skip(p, depth + 1))) return NULL;
            p = js_space(p);
            if (*p == close) return p + 1;
            if (*p++ != ',') return NULL;
        }
    }
    const char *s = p;
    while (*p && !strchr(",]} \t\r\n", *p)) p++;
    return p > s ? p : NULL;
}

static const char *js_get(const char *p, const char *key) {   // the value of key in the object at p, NULL when absent
    size_t n = strlen(key);
    p = js_space(p);
    if (*p != '{') return NULL;
    p = js_space(p + 1);
    while (*p == '"') {
        const char *k = p + 1, *e = js_string_end(p);
        if (!e) return NULL;
        p = js_space(e);
        if (*p++ != ':') return NULL;
        p = js_space(p);
        if ((size_t)(e - 1 - k) == n && !memcmp(k, key, n)) return p;
        if (!(p = js_skip(p, 0))) return NULL;
        p = js_space(p);
        if (*p != ',') return NULL;
        p = js_space(p + 1);
    }
    return NULL;
}

// A string of plain characters into out; 0 for another type, one that does not fit, or one with an escape (none of the
// strings read here needs any).
static int js_text(const char *p, char *out, size_t cap) {
    if (!p || *p != '"') return 0;
    size_t n = strcspn(p + 1, "\"\\");
    if (p[1 + n] != '"' || n >= cap) return 0;
    memcpy(out, p + 1, n);
    out[n] = 0;
    return 1;
}

static int js_false(const char *p) { return p && !strncmp(p, "false", 5); }

// ---- the release

// Up to four numbers of "0.5.0", "v0.5.0", "0.5.0+33f8bbc" or "0.5.0-dev+33f8bbc"; 0 for anything else, a pre-release
// ("0.5.0-rc1") included. As installer/update.py numbers.
static int version_numbers(const char *s, uint32_t out[4]) {
    memset(out, 0, 4 * sizeof *out);
    if (*s == 'v') s++;
    for (int i = 0; i < 4; i++) {
        if (*s < '0' || *s > '9') return 0;
        int digits = 0;
        for (; *s >= '0' && *s <= '9'; s++) {
            if (++digits > 8) return 0;
            out[i] = out[i] * 10 + (uint32_t)(*s - '0');
        }
        if (*s != '.') break;
        s++;
    }
    if (!strncmp(s, "-dev", 4)) s += 4;
    return !*s || *s == '+';
}

static int newer(const char *theirs, const char *mine) {
    uint32_t a[4], b[4];
    if (!version_numbers(theirs, a) || !version_numbers(mine, b)) return 0;
    for (int i = 0; i < 4; i++)
        if (a[i] != b[i]) return a[i] > b[i];
    return 0;
}

static int plain_name(const char *s) {   // nothing a path, a command line or an option could read as more than a name
    if (!*s || *s == '-' || *s == '.') return 0;
    return s[strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._+-")] == 0;
}

static int hex_digest(const char *s, uint8_t out[32]) {   // "sha256:<64 hex digits>"
    if (strncmp(s, "sha256:", 7) || strlen(s) != 7 + 64) return 0;
    for (int i = 0; i < 64; i++) {
        char c = s[7 + i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        out[i / 2] = (uint8_t)(i & 1 ? out[i / 2] | d : d << 4);
    }
    return 1;
}

// GitHub's answer: 1 a release newer than mine with a setup for this system (into r), 0 nothing newer, -1 not understood.
static int release_parse(const char *json, const char *mine, Release *r) {
    char tag[32];
    if (!js_skip(json, 0) || !js_text(js_get(json, "tag_name"), tag, sizeof tag)) return -1;
    if (!js_false(js_get(json, "draft")) || !js_false(js_get(json, "prerelease")) || strchr(tag, '-')) return 0;
    if (!newer(tag, mine)) return 0;
    memset(r, 0, sizeof *r);
    snprintf(r->version, sizeof r->version, "%s", *tag == 'v' ? tag + 1 : tag);
    const char *p = js_get(json, "assets");
    if (!p || *p != '[') return -1;
    for (p = js_space(p + 1); *p == '{'; p = js_space(p + 1)) {
        char digest[80], size[24] = "";
        const char *num = js_get(p, "size");
        if (js_text(js_get(p, "name"), r->name, sizeof r->name) && !strncmp(r->name, "SPR-Setup-", 10) &&
            strlen(r->name) > strlen(ASSET_END) && !strcmp(r->name + strlen(r->name) - strlen(ASSET_END), ASSET_END)) {
            if (num) snprintf(size, sizeof size, "%.*s", (int)strspn(num, "0123456789"), num);
            r->size = strtoll(size, NULL, 10);
            size_t base = strlen(DOWNLOADS);
            if (!plain_name(r->name) || r->size <= 0 || r->size > MAX_SETUP ||
                !js_text(js_get(p, "digest"), digest, sizeof digest) || !hex_digest(digest, r->sha) ||
                !js_text(js_get(p, "browser_download_url"), r->url, sizeof r->url) || strncmp(r->url, DOWNLOADS, base) ||
                strstr(r->url, "..") || r->url[base + strspn(r->url + base, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                                                             "0123456789._+-/%")]) return -1;
            return 1;
        }
        if (!(p = js_skip(p, 0))) return -1;
        p = js_space(p);
        if (*p != ',') break;
    }
    return 0;   // published, but its setup for this system is not there (yet)
}

// ---- state, shared with the menu

static PlatMutex lock = PLAT_MUTEX_INIT;
static int state = UPDATER_IDLE, looked, percent;
static uint64_t percent_at;
static Release found;
static char install_dir[PLAT_PATH_MAX], work_dir[PLAT_PATH_MAX];

static void set_state(int s) {
    plat_mutex_lock(&lock);
    state = s;
    plat_mutex_unlock(&lock);
}

static void fail(const char *why) {
    rt_log("update: %s", why);
    set_state(UPDATER_FAILED);
}

static int join(char *out, const char *dir, const char *name) {
    int n = snprintf(out, PLAT_PATH_MAX, "%s/%s", dir, name);
    return n > 0 && n < PLAT_PATH_MAX;
}

// Under lock: finds the install folder and the work folder beside it, once; 0 when there is nothing to update.
static int supported(void) {
    static int known = -1;
    if (known >= 0) return known;
    known = 0;
#ifndef __APPLE__   // no release for macOS
    char mark[PLAT_PATH_MAX];
    if (strcmp(rt_game_target, "raiders") || !plat_exe_path(install_dir, sizeof install_dir)) return 0;
    char *sep = plat_last_sep(install_dir);
    if (!sep) return 0;
    *sep = 0;
    if (!join(mark, install_dir, INSTALL_RECORD) || !plat_file_exists(mark)) return 0;
    char parent[PLAT_PATH_MAX];
    snprintf(parent, sizeof parent, "%s", install_dir);
    if (!(sep = plat_last_sep(parent))) return 0;   // installed at the root of a drive: no folder beside it
    *sep = 0;
    known = join(work_dir, parent, WORK_DIR);
#endif
    return known;
}

// ---- the work

#ifdef _WIN32
static int system_tool(const char *name, char *out) {   // the copy Windows ships, not one PATH may name
    char root[PLAT_PATH_MAX];
    if (!plat_getenv("SystemRoot", root, sizeof root)) return 0;
    int n = snprintf(out, PLAT_PATH_MAX, "%s\\System32\\%s.exe", root, name);
    return n > 0 && n < PLAT_PATH_MAX && plat_file_exists(out);
}
#else
static int system_tool(const char *name, char *out) { return snprintf(out, PLAT_PATH_MAX, "%s", name) > 0; }
#endif

// url into dir/name. The transfer runs in dir and names the file alone, so no folder name reaches curl's command line
// (Windows' curl does not read every character of one). -q: the user's own curl settings do not apply.
static int fetch(const char *url, const char *dir, const char *name, const char *seconds) {
    char curl[PLAT_PATH_MAX];
    if (!system_tool("curl", curl)) {
        rt_log("update: this system has no curl");
        return 0;
    }
    const char *argv[] = {curl, "-q", "--silent", "--fail", "--location", "--proto", "=https", "--proto-redir", "=https",
                          "--connect-timeout", "15", "--max-time", seconds, "--speed-limit", "1", "--speed-time", "60",
                          "--user-agent", "spr-recomp-updater", "--output", name, url, NULL};
    int code = plat_run(argv, dir);
    if (code) rt_log("update: curl failed (%d)", code);
    return code == 0;
}

static void check_main(void *arg) {
    (void)arg;
    char dir[PLAT_PATH_MAX], name[64], path[PLAT_PATH_MAX];
    snprintf(name, sizeof name, "spr-update-%u.json", (unsigned)plat_process_id());
    if (!plat_temp_dir(dir, sizeof dir) || !join(path, dir, name)) return fail("no temporary folder");
    int ok = fetch(API_URL, dir, name, "30");
    uint64_t n = 0;
    char *json = ok ? (char *)plat_file_read(path, &n) : NULL;
    plat_file_delete(path);
    if (!json) return fail("could not ask GitHub for the newest release");
    Release r;
    int got = release_parse(json, rt_port_version, &r);
    free(json);
    if (got < 0) return fail("GitHub's answer about the newest release was not understood");
    if (got) rt_log("update: %s is available (this is %s)", r.version, rt_port_version);
    plat_mutex_lock(&lock);
    if (got) found = r;
    state = got ? UPDATER_AVAILABLE : UPDATER_CURRENT;
    plat_mutex_unlock(&lock);
}

typedef struct { const char *dir; int top, ok; } Emptying;

static int empty_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Emptying *e = ctx;
    char path[PLAT_PATH_MAX];
    if (e->top && !strcmp(name, WORK_MARK)) return 1;   // last, so a folder emptied halfway is still known as ours
    if (!join(path, e->dir, name)) return e->ok = 0;
    if (kind == PLAT_FS_DIR) {
        Emptying sub = {path, 0, 1};
        if (plat_fs_list(path, empty_entry, &sub) || !sub.ok) return e->ok = 0;
        return e->ok = !plat_fs_rmdir(path);
    }
    if (plat_fs_unlink(path) && plat_fs_rmdir(path)) return e->ok = 0;   // a link to a folder: the link itself goes
    return 1;
}

// An empty work folder, made or emptied. A folder of that name this file did not make is left alone.
static int work_ready(void) {
    char mark[PLAT_PATH_MAX];
    static const char text[] = "SPR Recomp unpacks its updates here. The folder can be deleted.\n";
    if (!join(mark, work_dir, WORK_MARK)) return 0;
    int kind = plat_fs_kind(work_dir);
    if (kind == PLAT_FS_DIR) {
        if (!plat_file_exists(mark)) return 0;
        Emptying e = {work_dir, 1, 1};
        return !plat_fs_list(work_dir, empty_entry, &e) && e.ok;
    }
    return kind == PLAT_FS_MISSING && !plat_fs_mkdir(work_dir) && plat_file_write(mark, text, sizeof text - 1);
}

static int file_matches(const char *path, const Release *r) {
    if (plat_file_size(path) != r->size) return 0;
    PlatFile *f = plat_file_open(path);
    uint8_t *buf = malloc(1 << 20), sha[32];
    int64_t off = 0, n = 0;
    Sha256 s;
    sha256_init(&s);
    while (f && buf && (n = plat_file_pread(f, buf, 1 << 20, (uint64_t)off)) > 0) sha256_update(&s, buf, (size_t)n), off += n;
    sha256_final(&s, sha);
    if (f) plat_file_close(f);
    free(buf);
    return off == r->size && !memcmp(sha, r->sha, 32);
}

// The program that starts the unpacked setup: SPR-Setup/SPR-Setup.exe out of the zip, or the AppImage itself.
static int setup_path(const Release *r, char *out) {
#ifdef _WIN32
    (void)r;
    return join(out, work_dir, "SPR-Setup/SPR-Setup.exe");
#else
    return join(out, work_dir, r->name);
#endif
}

static void download_main(void *arg) {
    (void)arg;
    plat_mutex_lock(&lock);
    Release r = found;   // only check_main writes it, and none runs meanwhile
    plat_mutex_unlock(&lock);
    char path[PLAT_PATH_MAX], setup[PLAT_PATH_MAX], tool[PLAT_PATH_MAX];
    if (!join(path, work_dir, r.name) || !setup_path(&r, setup)) return fail("the folder's path is too long");
    if (!work_ready()) {
        rt_log("update: cannot empty or create %s; is an earlier setup still open?", work_dir);
        return set_state(UPDATER_FAILED);
    }
    rt_log("update: downloading %s (%lld MB)", r.name, (long long)(r.size >> 20));
    if (!fetch(r.url, work_dir, r.name, "7200")) return fail("the download did not finish");
    set_state(UPDATER_UNPACKING);
    if (!file_matches(path, &r)) {
        plat_file_delete(path);
        return fail("the downloaded file is not the one GitHub describes; it was deleted");
    }
#ifdef _WIN32
    const char *argv[] = {tool, "-xf", r.name, NULL};
    if (!system_tool("tar", tool) || plat_run(argv, work_dir)) return fail("the setup could not be unpacked");
    plat_file_delete(path);
#else
    snprintf(tool, sizeof tool, "chmod");
    const char *argv[] = {tool, "+x", r.name, NULL};
    if (plat_run(argv, work_dir)) return fail("the setup could not be made executable");
#endif
    if (!plat_file_exists(setup)) return fail("the release holds no setup program");
    rt_log("update: %s is ready to install", r.version);
    set_state(UPDATER_READY);
}

// Under lock: runs fn on a thread of its own, in state s until it ends.
static void begin(PlatThreadFn fn, int s) {
    state = plat_thread_spawn(fn, NULL, "updater", 0) ? s : UPDATER_FAILED;
}

// ---- the menu's side

void updater_menu_opened(void) {
    if (!cfg_bool("TOTK_UPDATE_CHECK")) return;
    plat_mutex_lock(&lock);
    if (!looked && supported() && state == UPDATER_IDLE) looked = 1, begin(check_main, UPDATER_CHECKING);
    plat_mutex_unlock(&lock);
}

void updater_status(UpdaterStatus *out) {
    plat_mutex_lock(&lock);
    out->state = supported() ? state : UPDATER_OFF;
    if (state == UPDATER_DOWNLOADING && plat_now_ns() >= percent_at) {   // the file's size so far, four times a second
        char path[PLAT_PATH_MAX];
        int64_t n = join(path, work_dir, found.name) ? plat_file_size(path) : 0;
        percent = n > 0 ? (int)(n >= found.size ? 100 : n * 100 / found.size) : 0;
        percent_at = plat_now_ns() + 250000000ull;
    }
    out->percent = percent;
    snprintf(out->version, sizeof out->version, "%s", found.version);
    plat_mutex_unlock(&lock);
}

int updater_press(void) {
    int leave = 0;
    plat_mutex_lock(&lock);
    if (supported()) switch (state) {
    case UPDATER_IDLE: case UPDATER_CURRENT: case UPDATER_FAILED:
        looked = 1;
        begin(check_main, UPDATER_CHECKING);
        break;
    case UPDATER_AVAILABLE:
        percent = 0, percent_at = 0;
        begin(download_main, UPDATER_DOWNLOADING);
        break;
    case UPDATER_READY: {
        char setup[PLAT_PATH_MAX];
        const char *argv[] = {setup, NULL};
        leave = setup_path(&found, setup) && plat_launch(argv, work_dir, SETUP_DEST, install_dir);
        if (!leave) state = UPDATER_FAILED;
        rt_log(leave ? "update: the setup of %s was started; the game closes" : "update: the setup of %s did not start",
               found.version);
        break;
    }
    default: break;   // at work
    }
    plat_mutex_unlock(&lock);
    return leave;
}
