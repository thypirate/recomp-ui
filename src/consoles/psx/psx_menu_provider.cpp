// psx_menu_provider.cpp -- recomp-ui as a psxrecomp in-game menu provider
// (recomp_ui_psx_menu.h): the menu model and its wiring to PsxMenuHost.
// Every value shown comes from the host and every change goes back through
// it, so the runtime's policies (live apply, restart bits, pause refusal in
// netplay, tray, exits) are the same ones any other provider gets.
#if defined(__has_include)
#if __has_include("psx_menu_host.h")
#define RUI_PSX_HAS_MENU_HOST 1
#endif
#endif

#if defined(RUI_PSX_HAS_MENU_HOST)
#include "psx_menu_host.h"
#include "recomp_launcher.h"
#include "recomp_ui_psx_menu.h"
#include "psx_menu_provider_internal.h"
#include "common/recomp_runtime_ui_internal.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace rui_psx {
namespace {

const PsxMenuHost *g_host = nullptr;
RecompRuntimeUi *g_ui = nullptr;
const RecompUiPsxMenuLook *g_look = nullptr;
// The title's own rows (RecompUiPsxMenuLook.rows): the items shown, the
// descriptor each came from, and a mod option's value as last read or set.
// g_base is the standard menu they were taken from; it is never opened.
RecompRuntimeUi *g_base = nullptr;
std::vector<RecompRuntimeUiItem> g_layout;
std::vector<const RecompUiPsxMenuRow *> g_layout_rows;
std::vector<int> g_layout_values;
// Restart-only session and mod edits: value the game runs with, value chosen.
// Back at the running value nothing is left to restart for.
std::map<std::string, std::pair<int, int>> g_waiting;
PsxHostVideoSettings g_video{};    // the menu's working copy, from video_get
unsigned g_restart = 0;            // restart-only edits made while open
constexpr unsigned kSessionRestart = 1u << 16;  // a session row saved for the restart
bool g_restart_armed = false;      // Restart game: the first press asks again
bool g_pause_in_menu = true;
bool g_paused = false;
int g_disc = 1;
char g_status[160];
char g_subtitle[96];

// The game's look comes from the runtime's look rows (psxrecomp's bundled
// mods and [video] settings) when it has them; FMV filtering stays on the
// Mods page.
const char* const kRenderers[] = {"Software", "OpenGL", "Vulkan"};
const int kRendererValues[] = {0, 1, 2};
const char* const kVsync[] = {"Off", "On", "Adaptive", "VRR"};
const int kVsyncValues[] = {0, 1, -1, 2};
int g_renderers = 2;
bool g_vsync_overridden = false;
enum { RENDERER, RENDER_THREAD, PRESENT_THREAD,
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
       VSYNC,
#endif
       DISC, INSERT };
RecompRuntimeUiItem g_extra[] = {
    {"graphics.renderer", "Graphics", "Renderer", "Applies with a restart when the menu closes.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 1, 1, kRenderers, 2, kRendererValues},
    {"graphics.render_thread", "Graphics", "Render thread",
     "Use a second CPU thread for OpenGL; restarts when this menu closes.",
     RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, nullptr, 0, nullptr},
    {"graphics.present_thread", "Graphics", "Present thread",
     "Present OpenGL frames on another thread. Requires Render thread; restarts when this menu closes.",
     RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, nullptr, 0, nullptr},
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
    {"graphics.vsync", "Graphics", "VSync", "Driver synchronization and variable-refresh presentation.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kVsync, 3, kVsyncValues},
#endif
    {"media.disc", "Disc", "Selected disc", "Choose a disc, then Insert disc and resume.",
     RECOMP_RUNTIME_UI_INT, 1, 1, 1, nullptr, 0, nullptr},
    {"media.insert", "Disc", "Insert disc and resume", "Change the disc while the game keeps running.",
     RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr},
};

// Session rows: only when the runtime offers them (PsxMenuHost session_*).
const char *const kPortChoices[] = {"Port 1", "Port 2"};
const char *const kIresChoices[] = {"1x (Native)", "2x", "3x", "4x", "5x", "6x", "8x"};
const char *const kAaChoices[] = {"Off", "FXAA", "FXAA (high quality)", "SMAA"};
const char *const kSmoothChoices[] = {"Game default", "Smooth", "Sharp"};
const char *const kTextureChoices[] = {"Game default", "Nearest", "Bilinear", "xBR"};
const char *const kDitherChoices[] = {"Off (true colour)", "Console", "Fine"};
enum { REINSERT, CONTROLLER_PORT, LOOK_FIRST };
const RecompRuntimeUiItem g_session_rows[] = {
    {"media.reinsert", "Disc", "Reinsert current disc", "Open and close the lid with the same disc.",
     RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr},
    {"input.controller_port", "Input", "Controller 1 port",
     "Move controller 1 to console port 2 or back, as if the plug were moved. Some games ask for it.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 1, 1, kPortChoices, 2, nullptr},
    // Look rows: only when the runtime has them (PSX_MENU_HOST_HAS_LOOK_ROWS).
    {"system.restart_game", "System", "Restart game",
     "Reset the console: the game starts again from its boot screen. Unsaved progress is lost.",
     RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr},
    {"graphics.internal_resolution", "Graphics", "Internal resolution",
     "Render the 3D picture at a higher scale. Higher is sharper and uses more GPU.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 6, 1, kIresChoices, 7, nullptr},
    {"graphics.pgxp", "Graphics", "PGXP precision",
     "Steadier 3D: polygons stop wobbling and textures stop warping. Applies with a quick restart.",
     RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, nullptr, 0, nullptr},
    {"graphics.antialiasing", "Graphics", "Antialiasing",
     "Smooth jagged edges of the finished picture. FXAA blurs along edges; SMAA follows "
     "each edge's shape and also smooths long, shallow steps that FXAA leaves.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 3, 1, kAaChoices, 4, nullptr},
    {"graphics.crt_filter", "Graphics", "CRT filter",
     "A period TV look (colour and scanlines). Applies with a quick restart.",
     RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, nullptr, 0, nullptr},
    {"display.scanlines", "Display", "Scanlines",
     "Dark gaps between display lines, like a CRT. Uses the CRT filter.",
     RECOMP_RUNTIME_UI_BOOL, 0, 1, 1, nullptr, 0, nullptr},
    {"display.smoothing", "Display", "Smoothing",
     "How the picture is scaled to the window: Smooth blends pixels, Sharp keeps hard edges.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kSmoothChoices, 3, nullptr},
    {"display.texture_filtering", "Display", "Texture filtering",
     "Nearest is the console's look; Bilinear softens; xBR rounds pixel-art edges.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 3, 1, kTextureChoices, 4, nullptr},
    {"display.dithering", "Display", "Dithering",
     "The console's dither pattern. Off shows true colour; Fine dithers at the internal resolution.",
     RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kDitherChoices, 3, nullptr},
};
constexpr size_t kSessionRowCount = sizeof g_session_rows / sizeof g_session_rows[0];
RecompRuntimeUiItem g_items[sizeof g_extra / sizeof g_extra[0] + kSessionRowCount];

#if defined(PSX_MENU_HOST_HAS_SESSION)
bool has_session() { return g_host && g_host->session_get && g_host->session_set && g_host->session_enabled; }
int session_of(const RecompRuntimeUiItem *item) {
    if (!item || !item->key) return 0;
    if (!std::strcmp(item->key, RECOMP_RUNTIME_UI_KEY_WINDOW_SCALE)) return PSX_MENU_SESSION_WINDOW_SCALE;
    if (!std::strcmp(item->key, RECOMP_RUNTIME_UI_KEY_VOLUME)) return PSX_MENU_SESSION_VOLUME;
    if (!std::strcmp(item->key, "input.controller_port")) return PSX_MENU_SESSION_CONTROLLER_PORT;
    if (!std::strcmp(item->key, "media.reinsert")) return PSX_MENU_SESSION_REINSERT_DISC;
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    static const struct { const char *key; int setting; } kLook[] = {
        {"system.restart_game", PSX_MENU_SESSION_RESTART_GAME},
        {"graphics.internal_resolution", PSX_MENU_SESSION_INTERNAL_RESOLUTION},
        {"graphics.pgxp", PSX_MENU_SESSION_PGXP},
        {"graphics.antialiasing", PSX_MENU_SESSION_ANTIALIASING},
        {"graphics.crt_filter", PSX_MENU_SESSION_CRT_FILTER},
        {"display.scanlines", PSX_MENU_SESSION_SCANLINES},
        {"display.smoothing", PSX_MENU_SESSION_SMOOTHING},
        {"display.texture_filtering", PSX_MENU_SESSION_TEXTURE_FILTERING},
        {"display.dithering", PSX_MENU_SESSION_DITHERING},
    };
    for (const auto &l : kLook)
        if (!std::strcmp(item->key, l.key)) return l.setting;
#endif
    return 0;
}
#else
bool has_session() { return false; }
#endif

bool at_restart(const std::string &what, int running, int chosen) {
    auto &w = g_waiting.emplace(what, std::make_pair(running, chosen)).first->second;
    w.second = chosen;
    bool any = false;
    for (const auto &e : g_waiting) any = any || e.second.first != e.second.second;
    g_restart = any ? g_restart | kSessionRestart : g_restart & ~kSessionRestart;
    return any;
}

// The layout index of a mod option's row, or -1.
std::string item_name(const RecompUiPsxMenuRow &r) {
    return std::string(r.package) + "/" + r.feature + "/" + (r.option ? r.option : "");
}
int mod_row(const RecompRuntimeUiItem *item) {
    if (g_layout.empty() || item < g_layout.data() || item >= g_layout.data() + g_layout.size()) return -1;
    const int i = (int)(item - g_layout.data());
    return g_layout_rows[(size_t)i]->key ? -1 : i;
}

bool is(const RecompRuntimeUiItem *item, const char *key) { return item && item->key && !std::strcmp(item->key, key); }
int disc_count() { return g_host && g_host->disc_count ? g_host->disc_count() : 0; }
bool netplay() { return g_host && g_host->netplay_active && g_host->netplay_active(); }

void status(const char *text) {
    std::snprintf(g_status, sizeof g_status, "%s", text);
    recomp_runtime_ui_set_status(g_ui, g_status);
}

void apply_video() {
    if (!g_host || !g_host->video_apply) return;
    const unsigned bits = g_host->video_apply(&g_video);
    if (bits & PSX_MENU_RESTART_AFTER_MATCH) {
        status("Applies after the match");
        return;  // never relaunch during netplay
    }
    g_restart = (g_restart & kSessionRestart) |
                (bits & (PSX_VIDEO_RESTART_RENDERER | PSX_VIDEO_RESTART_RESOLUTION | PSX_VIDEO_RESTART_THREADS));
    if (g_restart) status("Applies with a quick restart when you close the menu");
}

int cb_get(void *, const RecompRuntimeUiItem *item, int *out) {
    if (const int m = mod_row(item); m >= 0) { *out = g_layout_values[(size_t)m]; return *out >= 0; }
#if defined(PSX_MENU_HOST_HAS_SESSION)
    if (const int s = session_of(item)) return has_session() ? g_host->session_get(s, out) : 0;
#endif
    if (is(item, RECOMP_RUNTIME_UI_KEY_FULLSCREEN)) *out = g_video.fullscreen;
    else if (is(item, "graphics.renderer")) *out = g_video.renderer;
    else if (is(item, "graphics.render_thread")) *out = g_video.render_thread;
    else if (is(item, "graphics.present_thread")) *out = g_video.present_thread;
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
    else if (is(item, "graphics.vsync")) *out = g_video.vsync;
#endif
    else if (is(item, RECOMP_RUNTIME_UI_KEY_PAUSE_IN_MENU)) *out = g_pause_in_menu ? 1 : 0;
    else if (is(item, "media.disc")) *out = g_disc;
    else return 0;
    return 1;
}

int set_mod_row(int index, int v) {
    const RecompUiPsxMenuRow &r = *g_layout_rows[(size_t)index];
    if (netplay()) { status("Unavailable online"); return 0; }
    if (!g_host->mod_set || v < 0 || v >= g_layout[(size_t)index].maximum + 1) return 0;
    int live;
    if (r.option) {
        if (v) (void)g_host->mod_set(r.package, r.feature, nullptr, "true");
        live = g_host->mod_set(r.package, r.feature, r.option, r.values[v]);
    } else {
        live = g_host->mod_set(r.package, r.feature, nullptr, v ? "true" : "false");
    }
    const std::string name = item_name(r);
    if (live != 1 && at_restart(name, g_layout_values[(size_t)index], v)) status("Applies with a quick restart when you close the menu");
    for (size_t i = 0; i < g_layout.size(); ++i)  // a layout may show one option on two pages
        if (!g_layout_rows[i]->key && item_name(*g_layout_rows[i]) == name) g_layout_values[i] = v;
    return 1;
}

int cb_set(void *, const RecompRuntimeUiItem *item, int v) {
    if (const int m = mod_row(item); m >= 0) return set_mod_row(m, v);
#if defined(PSX_MENU_HOST_HAS_SESSION)
    if (const int s = session_of(item)) {
        int before = 0;
        const bool known = has_session() && g_host->session_get(s, &before);
        const int rc = has_session() ? g_host->session_set(s, v) : 0;
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
        if (rc == PSX_MENU_SESSION_AT_RESTART && at_restart(item->key, known ? before : ~v, v))
            status("Applies with a quick restart when you close the menu");
#endif
        if (!rc && netplay()) status("Unavailable online");
        return rc != 0;
    }
#endif
    if (is(item, RECOMP_RUNTIME_UI_KEY_FULLSCREEN)) g_video.fullscreen = v;
    else if (is(item, "graphics.renderer")) {
        if (v < 0 || v >= g_renderers) return 0;
        g_video.renderer = v;
    }
    else if (is(item, "graphics.render_thread")) g_video.render_thread = v ? 1 : 0;
    else if (is(item, "graphics.present_thread")) g_video.present_thread = v ? 1 : 0;
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
    else if (is(item, "graphics.vsync")) g_video.vsync = v;
#endif
    else if (is(item, RECOMP_RUNTIME_UI_KEY_PAUSE_IN_MENU)) {
        g_pause_in_menu = v != 0;
        const bool want = g_pause_in_menu && recomp_runtime_ui_is_open(g_ui);
        if (g_host && g_host->set_paused) {
            if (want && !g_paused) g_paused = g_host->set_paused(1) != 0;
            else if (!want && g_paused) { g_host->set_paused(0); g_paused = false; }
        }
        return 1;
    } else if (is(item, "media.disc")) {
        if (v < 1 || v > disc_count()) return 0;
        g_disc = v;
        return 1;
    } else {
        return 0;
    }
    apply_video();
    return 1;
}

void close_menu() { recomp_runtime_ui_close(g_ui); }

int cb_action(void *, const RecompRuntimeUiItem *item) {
    if (!g_host) return 0;
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    if (is(item, "system.restart_game")) {
        if (!has_session() || !g_host->session_enabled(PSX_MENU_SESSION_RESTART_GAME)) {
            status("Restart is unavailable online.");
            return 0;
        }
        if (!g_restart_armed) {
            g_restart_armed = true;
            status("Press again to restart the game. Unsaved progress is lost.");
            return 0;
        }
        g_restart_armed = false;
        // Refusal must keep this session and its menu: otherwise a relaunch
        // could reload the original state/replay instead of performing a reset.
        if (!g_host->session_set(PSX_MENU_SESSION_RESTART_GAME, 1)) {
            status("Restart is unavailable in this game mode.");
            return 0;
        }
        g_restart = 0;
        close_menu();
        g_host->request_exit(PSX_MENU_EXIT_RELAUNCH);
        return 0;
    }
#endif
    g_restart_armed = false;
    // The standard menu asks for the second press itself; a title's rows do not.
    if (!g_layout.empty()) {
        if (is(item, RECOMP_RUNTIME_UI_KEY_QUIT) && !recomp_runtime_ui_confirm(g_ui, item, "Press again to quit")) return 0;
        if (is(item, RECOMP_RUNTIME_UI_KEY_RETURN_TO_LAUNCHER) &&
            !recomp_runtime_ui_confirm(g_ui, item, "Press again for the launcher")) return 0;
    }
    if (is(item, RECOMP_RUNTIME_UI_KEY_RESUME)) {
        close_menu();
    } else if (is(item, RECOMP_RUNTIME_UI_KEY_RETURN_TO_LAUNCHER)) {
        close_menu();
        g_host->request_exit(PSX_MENU_EXIT_TO_FRONTEND);
    } else if (is(item, RECOMP_RUNTIME_UI_KEY_QUIT)) {
        close_menu();
        g_host->request_exit(PSX_MENU_EXIT_QUIT);
#if defined(PSX_MENU_HOST_HAS_SESSION)
    } else if (is(item, "media.reinsert")) {
        if (!has_session() || !g_host->session_set(PSX_MENU_SESSION_REINSERT_DISC, 1)) {
            status("Disc changes are unavailable in this game mode.");
            return 0;
        }
        close_menu();  // the lid cycle runs in the game
#endif
    } else if (is(item, "media.insert")) {
        const int rc = g_host->disc_insert ? g_host->disc_insert(g_disc) : -1;
        if (rc != 0) {
            status(rc == 3 ? "Disc changes are unavailable in this game mode." : "That disc could not be inserted.");
            return 0;
        }
        close_menu();  // the lid cycle runs in the game
    }
    return 0;  // keep our own status instead of the generic "Done"
}

int cb_enabled(void *, const RecompRuntimeUiItem *item) {
#if defined(PSX_MENU_HOST_HAS_SESSION)
    if (const int s = session_of(item)) return has_session() && g_host->session_enabled(s);
#endif
    if (is(item, "graphics.render_thread")) return g_video.renderer == 1;
    if (is(item, "graphics.present_thread")) return g_video.renderer == 1 && g_video.render_thread;
    if (is(item, "graphics.vsync")) return !g_vsync_overridden;
    if (item && item->key && !std::strncmp(item->key, "media.", 6)) return disc_count() > 1 && !netplay();
    return 1;
}

void cb_visibility(void *, int open) {
    if (!g_host) return;
    if (open) {
        // Every opening starts at the first section, so the menu reads the
        // same way each time (and key-driven checks are deterministic).
        recomp_runtime_ui_enter_section(g_ui, 0);
        if (!g_look) recomp_runtime_ui_leave_section(g_ui);
        if (g_host->video_get) g_host->video_get(&g_video);
        g_restart = 0;
        g_restart_armed = false;
        const int mounted = g_host->disc_mounted ? g_host->disc_mounted() : 0;
        g_disc = mounted > 0 ? mounted : 1;
        if (disc_count() > 1) std::snprintf(g_subtitle, sizeof g_subtitle, "Mounted: Disc %d", mounted);
        else g_subtitle[0] = 0;
        g_paused = false;
        if (g_pause_in_menu && g_host->set_paused) {
            g_paused = g_host->set_paused(1) != 0;
            if (!g_paused) status("Online: the game keeps running");
        }
    } else {
        if (g_paused && g_host->set_paused) g_host->set_paused(0);
        g_paused = false;
        if (g_restart) {
            g_restart = 0;
            g_host->request_exit(PSX_MENU_EXIT_RELAUNCH);
        }
    }
}

// A title's look lists its pages next to each other: picture pages first,
// System last (the model's own order is the order the rows were added in).
void order_sections() {
    static const char *const kOrder[] = {"Display", "Graphics", "Audio", "Input", "Disc", "System"};
    size_t at = 0;
    for (const char *name : kOrder)
        for (size_t i = at; i < g_ui->section_count; ++i)
            if (!std::strcmp(g_ui->sections[i], name)) {
                const char *found = g_ui->sections[i];
                for (size_t j = i; j > at; --j) g_ui->sections[j] = g_ui->sections[j - 1];
                g_ui->sections[at++] = found;
                break;
            }
}

// A mod option's current choice from the launcher's catalogue; -1 when the
// title has no such option.
int read_mod_row(const RecompLauncherCModProvider *mods, const RecompUiPsxMenuRow &r) {
    if (!mods || !mods->feature_count || !mods->feature_get || !r.package || !r.feature) return -1;
    for (int i = 0; i < mods->feature_count(mods->ctx); ++i) {
        RecompLauncherCModFeature f{};
        if (!mods->feature_get(mods->ctx, i, &f) || std::strcmp(f.package_id, r.package) || std::strcmp(f.id, r.feature)) continue;
        if (!r.option) return f.enabled ? 1 : 0;
        for (int o = 0; mods->feature_option_get && o < f.option_count; ++o) {
            RecompLauncherCModOption option{};
            if (!mods->feature_option_get(mods->ctx, r.package, r.feature, o, &option) || std::strcmp(option.id, r.option)) continue;
            if (!f.enabled) return 0;
            for (int c = 0; c < r.choice_count; ++c)
                if (!std::strcmp(option.value, r.values[c])) return c;
            return r.choice_count;  // a value the row does not list: shown as "?"
        }
        return -1;
    }
    return -1;
}

// Replaces the standard menu with the title's own rows. Keeps the standard
// one when none of them is available.
void use_layout(const RecompLauncherCModProvider *mods) {
    static const char *const kOnOff[] = {"Off", "On"};
    for (int i = 0; i < g_look->row_count; ++i) {
        const RecompUiPsxMenuRow &r = g_look->rows[i];
        RecompRuntimeUiItem item{};
        int value = 0;
        if (r.key) {
            size_t k = 0;
            while (k < g_ui->config.item_count && !is(&g_ui->config.items[k], r.key)) ++k;
            if (k == g_ui->config.item_count) continue;
            item = g_ui->config.items[k];
            if (r.choices && item.maximum - item.minimum + 1 <= r.choice_count) {
                item.type = RECOMP_RUNTIME_UI_CHOICE;
                item.choices = r.choices;
                item.choice_count = (size_t)(item.maximum - item.minimum + 1);
                item.choice_values = nullptr;
            }
            if (r.step) item.step = r.step;
        } else {
            value = read_mod_row(mods, r);
            if (value < 0) continue;
            item.key = r.option ? r.option : r.feature;
            item.type = RECOMP_RUNTIME_UI_CHOICE;
            item.choices = r.choices ? r.choices : kOnOff;
            item.choice_count = r.choices ? (size_t)r.choice_count : 2;
            item.maximum = (int)item.choice_count - 1;
            item.step = 1;
        }
        item.section = r.page;
        item.label = r.label;
        item.description = r.help;
        g_layout.push_back(item);
        g_layout_rows.push_back(&r);
        g_layout_values.push_back(value);
    }
    if (g_layout.empty()) return;
    RecompRuntimeUiConfig cfg = g_ui->config;
    cfg.items = g_layout.data();
    cfg.item_count = g_layout.size();
    if (RecompRuntimeUi *own = recomp_runtime_ui_create(&cfg)) {
        g_base = g_ui;
        g_ui = own;
    } else {
        g_layout.clear();
    }
}

void drop_menu() {
    if (g_ui) recomp_runtime_ui_destroy(g_ui);
    if (g_base) recomp_runtime_ui_destroy(g_base);
    g_ui = g_base = nullptr;
    g_layout.clear();
    g_layout_rows.clear();
    g_layout_values.clear();
    g_waiting.clear();
}

int p_attach(void *, void *, void *, const PsxMenuHost *host) {
    std::lock_guard<std::mutex> lk(lock());
    if (!host || host->abi_version != PSX_MENU_ABI_VERSION) return 0;
    // Chosen by default (the title chose no provider): keep the title's
    // presentation -- recomp-ui's game menu is for multi-disc titles.
#if defined(PSX_MENU_HOST_HAS_DEFAULT_SELECTION)
    if (host->default_selection && (!host->disc_count || host->disc_count() < 2)) return 0;
#endif
    g_host = host;
    drop_menu();
    const int discs = disc_count();
    g_extra[DISC].maximum = discs > 1 ? discs : 1;
    RecompLauncherCGameInfo gi{};
    if (host->launcher_game_info) host->launcher_game_info(&gi);
    g_renderers = gi.num_renderers > 0 && gi.num_renderers <= 3 ? gi.num_renderers : 2;
    g_extra[RENDERER].choice_count = g_renderers;
    g_extra[RENDERER].maximum = g_renderers - 1;
    g_extra[RENDERER].choices = gi.renderer_labels ? gi.renderer_labels : kRenderers;
#ifdef PSX_HOST_VIDEO_HAS_VSYNC
    g_extra[VSYNC].choice_count = gi.has_vsync_vrr ? 4 : 3;
    g_extra[VSYNC].maximum = gi.has_vsync_vrr ? 3 : 2;
#endif
    g_vsync_overridden = false;
    if (gi.mods && gi.mods->feature_count && gi.mods->feature_get) {
        const int count = gi.mods->feature_count(gi.mods->ctx);
        for (int i = 0; i < count; ++i) {
            RecompLauncherCModFeature feature{};
            if (gi.mods->feature_get(gi.mods->ctx, i, &feature) &&
                feature.enabled && feature.forces_vsync_off) g_vsync_overridden = true;
        }
    }
    RecompRuntimeUiStandardConfig cfg{};
    cfg.menu.title = "Game menu";
    cfg.menu.subtitle = g_subtitle;
    cfg.menu.theme = "psx";
    cfg.menu.accept_label = "Enter / Cross";
    cfg.menu.back_label = "Esc / Circle";
    cfg.menu.callbacks.get_value = cb_get;
    cfg.menu.callbacks.set_value = cb_set;
    cfg.menu.callbacks.run_action = cb_action;
    cfg.menu.callbacks.is_enabled = cb_enabled;
    cfg.menu.callbacks.visibility_changed = cb_visibility;
    cfg.features = RECOMP_RUNTIME_UI_STANDARD_FULLSCREEN | RECOMP_RUNTIME_UI_STANDARD_PAUSE_IN_MENU |
                   RECOMP_RUNTIME_UI_STANDARD_RESUME | RECOMP_RUNTIME_UI_STANDARD_RETURN_TO_LAUNCHER |
                   RECOMP_RUNTIME_UI_STANDARD_QUIT;
    // Window size, volume, the controller 1 port, a same-disc reinsert and
    // the look rows come from the runtime's session rows when it has them.
    const bool session = has_session();
    if (session)
        cfg.features |= RECOMP_RUNTIME_UI_STANDARD_WINDOW_SCALE | RECOMP_RUNTIME_UI_STANDARD_VOLUME;
    cfg.window_scale_max = 4;
    size_t n = 0;
    const size_t base = discs > 1 ? INSERT + 1 : DISC;
    for (size_t i = 0; i < base; ++i) g_items[n++] = g_extra[i];
    if (session) {
        if (discs > 0) g_items[n++] = g_session_rows[REINSERT];
        g_items[n++] = g_session_rows[CONTROLLER_PORT];
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
        for (size_t i = LOOK_FIRST; i < kSessionRowCount; ++i) g_items[n++] = g_session_rows[i];
#endif
    }
    cfg.extra_items = g_items;
    cfg.extra_item_count = n;
    g_ui = recomp_runtime_ui_create_standard(&cfg);
    if (!g_ui) { g_host = nullptr; return 0; }
    if (g_look && g_look->rows) use_layout(gi.mods);
    else if (g_look) order_sections();
    return 1;
}

int p_event(void *, const void *ev) { return sdl_event(ev); }
int p_is_open(void *) {
    std::lock_guard<std::mutex> lk(lock());
    return g_ui && recomp_runtime_ui_is_open(g_ui);
}
void p_set_open(void *, int open) {
    std::lock_guard<std::mutex> lk(lock());
    if (!g_ui) return;
    if (open) recomp_runtime_ui_open(g_ui);
    else recomp_runtime_ui_close(g_ui);
}
void p_draw(void *, int w, int h) { draw(w, h); }
void p_detach(void *) {
    release_gl();
    std::lock_guard<std::mutex> lk(lock());
    if (g_ui) {
        recomp_runtime_ui_close(g_ui);   // drops a held pause
    }
    drop_menu();
    g_host = nullptr;
}

const PsxMenuProvider g_provider = {
    PSX_MENU_ABI_VERSION, "recomp-ui", nullptr,
    p_attach, p_event, p_is_open, p_set_open, p_draw, p_detach,
};

}  // namespace

std::mutex &lock() {
    static std::mutex m;
    return m;
}
RecompRuntimeUi *model() { return g_ui; }
const RecompUiPsxMenuLook *look() { return g_look; }

int stick_step(PsxMenuStickState &s, int which, int x, int y, bool open) {
    const int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    const bool centre = ax <= 9000 && ay <= 9000;
    // Another pad is inert until the owner's stick has returned to centre.
    if (s.which != -1 && which != s.which) return -1;
    if (centre) {
        s.which = -1;
        s.x = s.y = 0;
        s.ready = true;
        return -1;
    }
    s.which = which;
    s.x = x;
    s.y = y;
    const int longer = ax > ay ? ax : ay;
    if (!open) {
        // A stick already pushed when the menu opens must centre first.
        if (longer >= 16384) s.ready = false;
        return -1;
    }
    if (longer < 16384 || !s.ready) return -1;
    s.ready = false;
    if (ax > ay) return x < 0 ? RECOMP_RUNTIME_UI_INPUT_LEFT : RECOMP_RUNTIME_UI_INPUT_RIGHT;
    return y < 0 ? RECOMP_RUNTIME_UI_INPUT_UP : RECOMP_RUNTIME_UI_INPUT_DOWN;
}

void stick_removed(PsxMenuStickState &s, int which) {
    if (s.which == which) s = PsxMenuStickState{};
}

bool restart_pending() { return g_restart != 0; }
void step_page(int delta) {
    if (!g_ui || !g_ui->open || !g_ui->section_count) return;
    const size_t n = g_ui->section_count;
    recomp_runtime_ui_enter_section(g_ui, (g_ui->section_index + (delta < 0 ? n - 1 : 1)) % n);
}
void click(int hit, int index) {
    if (!g_ui || !g_ui->open || hit == RECOMP_UI_PSX_MENU_HIT_NONE) return;
    if (hit == RECOMP_UI_PSX_MENU_HIT_BACK) { input(RECOMP_RUNTIME_UI_INPUT_BACK); return; }
    if (hit == RECOMP_UI_PSX_MENU_HIT_CLOSE) { recomp_runtime_ui_close(g_ui); return; }
    if (hit == RECOMP_UI_PSX_MENU_HIT_PAGE) {
        if (index >= 0 && (size_t)index < g_ui->section_count) recomp_runtime_ui_enter_section(g_ui, (size_t)index);
        return;
    }
    if (index < 0 || (size_t)index >= recomp_runtime_ui_page_entry_count(g_ui)) return;
    const RecompRuntimeUiItem *item = recomp_runtime_ui_page_entry(g_ui, (size_t)index, nullptr, 0);
    const bool selected = g_ui->in_section && g_ui->row_index == (size_t)index;
    if (!g_ui->in_section) recomp_runtime_ui_enter_section(g_ui, g_ui->section_index);
    g_ui->row_index = (size_t)index;
    if (item && item->type == RECOMP_RUNTIME_UI_ACTION) {
        if (selected || hit == RECOMP_UI_PSX_MENU_HIT_NEXT) input(RECOMP_RUNTIME_UI_INPUT_ACCEPT);
    } else if (hit != RECOMP_UI_PSX_MENU_HIT_ROW) {
        input(hit == RECOMP_UI_PSX_MENU_HIT_NEXT ? RECOMP_RUNTIME_UI_INPUT_RIGHT : RECOMP_RUNTIME_UI_INPUT_LEFT);
    }
}
void input(int in) {
    if (!g_ui) return;
    if (in == RECOMP_RUNTIME_UI_INPUT_TOGGLE) {
        if (recomp_runtime_ui_is_open(g_ui)) recomp_runtime_ui_close(g_ui);
        else recomp_runtime_ui_open(g_ui);
        return;
    }
    recomp_runtime_ui_handle_input(g_ui, (RecompRuntimeUiInput)in, 1, 0);
}

}  // namespace rui_psx

extern "C" const PsxMenuProvider *recomp_ui_psx_menu_provider(void) { return &rui_psx::g_provider; }
extern "C" void recomp_ui_psx_menu_set_look(const RecompUiPsxMenuLook *look) {
    std::lock_guard<std::mutex> lk(rui_psx::lock());
    rui_psx::g_look = look && look->render && look->width > 0 && look->height > 0 ? look : nullptr;
}
extern "C" void recomp_ui_psx_menu_input(int in) {
    std::lock_guard<std::mutex> lk(rui_psx::lock());
    rui_psx::input(in);
}

#endif  // RUI_PSX_HAS_MENU_HOST
