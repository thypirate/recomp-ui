// psx_menu_provider_test: recomp-ui's psxrecomp menu provider against a fake
// PsxMenuHost (psx_menu_host.h from the psxrecomp runtime include path).
// Exercises: default-selection decline, open/pause, netplay pause refusal,
// no texture/FMV/linear filtering rows (psxrecomp's Image Filtering mod owns
// them), restart-only relaunch on close, after-match edits never relaunch,
// disc insert through the host's tray, netplay disc refusal, exits.
// With the runtime's session rows: controller 1 port, window size, volume,
// reinsert, live look rows, a restart-only look row, and Restart game.
#include "psx_menu_host.h"
#include "recomp_launcher.h"
#include "recomp_runtime_ui.h"
#include "recomp_ui_psx_menu.h"
#include "../src/consoles/psx/psx_menu_provider_internal.h"
#include "common/recomp_runtime_ui_internal.h"

#include <cstdio>
#include <cstring>

// Presentation stubs (the real ones need SDL + a GL context).
namespace rui_psx {
int sdl_event(const void *) { return 0; }
void draw(int, int) {}
void release_gl() {}
}

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static PsxHostVideoSettings g_now{}, g_applied{};
static int g_applies = 0, g_paused = 0, g_pause_calls = 0, g_netplay = 0, g_exit = -1;
static int g_discs = 3, g_mounted = 1, g_inserted = 0;
static unsigned g_bits_next = 0;

static int h_set_paused(int p) { ++g_pause_calls; if (p && g_netplay) return 0; g_paused = p; return 1; }
static int h_netplay(void) { return g_netplay; }
static void h_video_get(PsxHostVideoSettings *o) { *o = g_now; }
static unsigned h_video_apply(const PsxHostVideoSettings *n) {
    g_applied = *n; ++g_applies;
    unsigned bits = psx_host_video_restart_bits(&g_now, n);
    if (g_netplay && n->render_thread != g_now.render_thread) bits |= PSX_MENU_RESTART_AFTER_MATCH;
    return bits | g_bits_next;
}
// One mod feature "f" of package "p" with the option "shape" (4_3, wide, fit).
static int g_mod_enabled = 1, g_mod_live = 0, g_mod_sets = 0;
static char g_shape[16] = "wide";
static int h_mod_set(const char *package, const char *feature, const char *option, const char *value) {
    ++g_mod_sets;
    if (std::strcmp(package, "p") || std::strcmp(feature, "f")) return 0;
    if (option) std::snprintf(g_shape, sizeof g_shape, "%s", value);
    else g_mod_enabled = !std::strcmp(value, "true");
    return g_mod_live;
}
static int m_count(void *) { return 1; }
static int m_get(void *, int, RecompLauncherCModFeature *f) {
    std::strcpy(f->package_id, "p"); std::strcpy(f->id, "f"); f->enabled = g_mod_enabled; f->option_count = 1;
    return 1;
}
static int m_option(void *, const char *, const char *, int, RecompLauncherCModOption *o) {
    std::strcpy(o->id, "shape"); std::strcpy(o->value, g_shape);
    return 1;
}
static void h_reload(void) {}
static void h_exit(int how) { g_exit = how; }
static int h_disc_count(void) { return g_discs; }
static int h_disc_mounted(void) { return g_mounted; }
static const char *h_disc_path(int) { return "disc.cue"; }
static int h_disc_insert(int n) { if (g_netplay) return 3; g_inserted = n; return 0; }
static void h_game_info(RecompLauncherCGameInfo *gi) {
    static const char* const names[] = {"Software", "OpenGL", "Vulkan"};
    gi->renderer_labels = names;
    gi->num_renderers = 3;
    gi->has_vsync_vrr = 1;
    static RecompLauncherCModProvider mods{};
    mods.feature_count = m_count; mods.feature_get = m_get; mods.feature_option_get = m_option;
    gi->mods = &mods;
}
#if defined(PSX_MENU_HOST_HAS_SESSION)
static int g_scale = 2, g_volume = 80, g_port = 0, g_reinserts = 0, g_fullscreen_host = 0, g_port_ok = 1;
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
static int g_look[32];
static int g_restart_ok = 1;
static int look_row(int s) { return s >= PSX_MENU_SESSION_RESTART_GAME && s <= PSX_MENU_SESSION_DITHERING; }
static int look_at_restart(int s) {
    return s == PSX_MENU_SESSION_PGXP || s == PSX_MENU_SESSION_CRT_FILTER;
}
#endif
static int h_sess_enabled(int s) {
    if (s == PSX_MENU_SESSION_WINDOW_SCALE) return !g_fullscreen_host;
    if (s == PSX_MENU_SESSION_CONTROLLER_PORT) return g_port_ok;
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    if (s == PSX_MENU_SESSION_RESTART_GAME) return !g_netplay;
#endif
    return 1;
}
static int h_sess_get(int s, int *o) {
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    if (look_row(s)) { *o = g_look[s]; return 1; }
#endif
    if (s == PSX_MENU_SESSION_WINDOW_SCALE) *o = g_scale;
    else if (s == PSX_MENU_SESSION_VOLUME) *o = g_volume;
    else if (s == PSX_MENU_SESSION_CONTROLLER_PORT) *o = g_port;
    else return 0;
    return 1;
}
static int h_sess_set(int s, int v) {
    if (!h_sess_enabled(s)) return 0;
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    if (s == PSX_MENU_SESSION_RESTART_GAME && !g_restart_ok) return 0;
    if (look_row(s)) { g_look[s] = v; return look_at_restart(s) ? PSX_MENU_SESSION_AT_RESTART : 1; }
#endif
    if (s == PSX_MENU_SESSION_WINDOW_SCALE) g_scale = v;
    else if (s == PSX_MENU_SESSION_VOLUME) g_volume = v;
    else if (s == PSX_MENU_SESSION_CONTROLLER_PORT) g_port = v;
    else if (s == PSX_MENU_SESSION_REINSERT_DISC) ++g_reinserts;
    else return 0;
    return 1;
}
#endif


static PsxMenuHost make_host(int default_selection) {
    PsxMenuHost h{};
    h.abi_version = PSX_MENU_ABI_VERSION;
    h.set_paused = h_set_paused; h.netplay_active = h_netplay;
    h.video_get = h_video_get; h.video_apply = h_video_apply;
    h.mod_set = h_mod_set; h.reload_bindings = h_reload; h.request_exit = h_exit;
    h.disc_count = h_disc_count; h.disc_mounted = h_disc_mounted;
    h.disc_path = h_disc_path; h.disc_insert = h_disc_insert;
    h.launcher_game_info = reinterpret_cast<void (*)(struct RecompLauncherCGameInfo *)>(h_game_info);
#if defined(PSX_MENU_HOST_HAS_DEFAULT_SELECTION)
    h.default_selection = default_selection;
#else
    (void)default_selection;
#endif
    return h;
}

static void in(int i) { recomp_ui_psx_menu_input(i); }
enum { T = RECOMP_RUNTIME_UI_INPUT_TOGGLE, B = RECOMP_RUNTIME_UI_INPUT_BACK, U = RECOMP_RUNTIME_UI_INPUT_UP,
       D = RECOMP_RUNTIME_UI_INPUT_DOWN, L = RECOMP_RUNTIME_UI_INPUT_LEFT, R = RECOMP_RUNTIME_UI_INPUT_RIGHT,
       A = RECOMP_RUNTIME_UI_INPUT_ACCEPT };

// Left-stick model: threshold, centre re-arm, axis choice, closed-menu latch
// and pad ownership. 10000 is outside the 9000 centre but below the step point.
static void test_stick_model() {
    {
        rui_psx::PsxMenuStickState s;
        CHECK(rui_psx::stick_step(s, 1, 16383, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, 16384, 0, true) == R);
        CHECK(rui_psx::stick_step(s, 1, 16384, 0, true) == -1);  // no repeat
        CHECK(rui_psx::stick_step(s, 1, 10000, 0, true) == -1); // not a centre
        CHECK(rui_psx::stick_step(s, 1, 16384, 0, true) == -1); // still no re-arm
        CHECK(rui_psx::stick_step(s, 1, 9000, 9000, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, 16384, 0, true) == R);
        CHECK(rui_psx::stick_step(s, 1, 0, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, -16384, 0, true) == L);
    }
    {
        rui_psx::PsxMenuStickState s;
        CHECK(rui_psx::stick_step(s, 1, 16384, 20000, true) == D);
        CHECK(rui_psx::stick_step(s, 1, 0, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, 20000, 16384, true) == R);
        CHECK(rui_psx::stick_step(s, 1, 0, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, -16384, -16384, true) == U); // equal: vertical
        CHECK(rui_psx::stick_step(s, 1, 0, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, 16384, 16384, true) == D);  // equal: vertical
        CHECK(rui_psx::stick_step(s, 1, 0, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, -20000, 16384, true) == L);
        CHECK(rui_psx::stick_step(s, 1, 0, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, 16384, -20000, true) == U);
    }
    {
        rui_psx::PsxMenuStickState s;
        CHECK(rui_psx::stick_step(s, 1, 20000, 0, false) == -1); // closed: no step
        CHECK(rui_psx::stick_step(s, 1, 20000, 0, true) == -1);  // already pushed on open
        CHECK(rui_psx::stick_step(s, 1, 0, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 1, 20000, 0, true) == R);
        CHECK(rui_psx::stick_step(s, 2, 0, 20000, true) == -1);  // other pad ignored
        CHECK(rui_psx::stick_step(s, 1, 0, 0, true) == -1);
        CHECK(rui_psx::stick_step(s, 2, 0, 20000, true) == D);   // now it owns the stick
    }
    {
        rui_psx::PsxMenuStickState s;
        CHECK(rui_psx::stick_step(s, 1, 10000, 0, false) == -1);
        CHECK(rui_psx::stick_step(s, 1, 16384, 0, true) == R);   // below step while closed is fine
    }
    {
        rui_psx::PsxMenuStickState s;
        CHECK(rui_psx::stick_step(s, 1, 0, 20000, true) == D);
        rui_psx::stick_removed(s, 2);                            // another pad leaves: no change
        CHECK(rui_psx::stick_step(s, 2, 0, 20000, true) == -1);
        rui_psx::stick_removed(s, 1);                            // unplugged while pushed
        CHECK(rui_psx::stick_step(s, 2, 0, 20000, true) == D);
    }
}

// Navigate with the menu's own inputs to a row by section name and item key.
static bool go(const char *section, const char *key) {
    RecompRuntimeUi *ui = rui_psx::model();
    if (ui->in_section) in(B);
    for (size_t i = 0; i < ui->section_count && std::strcmp(ui->sections[ui->section_index], section); ++i) in(D);
    if (std::strcmp(ui->sections[ui->section_index], section)) return false;
    in(A);
    for (size_t i = 0; i < 16; ++i) {
        const RecompRuntimeUiItem *it = recomp_runtime_ui_page_entry(ui, ui->row_index, nullptr, 0);
        if (it && !std::strcmp(it->key, key)) return true;
        in(D);
    }
    return false;
}

int main() {
    const PsxMenuProvider *p = recomp_ui_psx_menu_provider();
    CHECK(p && p->abi_version == PSX_MENU_ABI_VERSION && !std::strcmp(p->name, "recomp-ui"));
    test_stick_model();

#if defined(PSX_MENU_HOST_HAS_DEFAULT_SELECTION)
    // Chosen by default for a single-disc title: keep its presentation.
    g_discs = 1;
    PsxMenuHost dh = make_host(1);
    CHECK(p->attach(p->ctx, nullptr, nullptr, &dh) == 0);
#endif
    // Chosen by default for a multi-disc title, or by the title: attach.
    g_discs = 3;
    PsxMenuHost host = make_host(0);
    CHECK(p->attach(p->ctx, nullptr, nullptr, &host) == 1);
    CHECK(!p->is_open(p->ctx));

    // Open: the menu reads the host's values and pauses through it.
    g_now.renderer = 1;
    g_now.vsync = 1;
    g_now.render_thread = 1;
    in(T);
    CHECK(p->is_open(p->ctx) && g_paused == 1);

    // The game's look is not a menu row: texture, FMV and linear filtering
    // are psxrecomp's Image Filtering mod.
    CHECK(!go("Graphics", "graphics.texture_filter"));
    CHECK(!go("Graphics", RECOMP_RUNTIME_UI_KEY_LINEAR_FILTER));
    CHECK(!go("Graphics", RECOMP_RUNTIME_UI_KEY_FMV_FILTER));

    // Close: pause dropped, nothing edited, no relaunch.
    if (rui_psx::model()->in_section) in(B);
    in(B);
    CHECK(!p->is_open(p->ctx) && g_paused == 0 && g_exit == -1 && g_applies == 0);

    // Restart-only edit: render thread off -> quick relaunch on close.
    in(T);
    CHECK(go("Graphics", "graphics.render_thread"));
    in(L);
    CHECK(g_applied.render_thread == 0);
    in(T);
    CHECK(g_exit == PSX_MENU_EXIT_RELAUNCH);
    g_exit = -1;

    // Netplay: pause refused (menu stays open, game runs); an edit that waits
    // for the match end never relaunches; disc changes refused.
    g_netplay = 1;
    in(T);
    CHECK(p->is_open(p->ctx) && g_paused == 0);
    CHECK(go("Graphics", "graphics.render_thread"));
    in(L);
    in(T);
    CHECK(g_exit == -1);
    g_netplay = 0;

    // Every offered API is selectable, including Vulkan; it takes a restart.
    in(T);
    CHECK(go("Graphics", "graphics.renderer"));
    in(R);
    CHECK(g_applied.renderer == 2);
    in(T);
    CHECK(g_exit == PSX_MENU_EXIT_RELAUNCH);
    g_exit = -1;

    // VRR is its own value and applies without restarting the game.
    in(T);
    CHECK(go("Graphics", "graphics.vsync"));
    in(R); in(R);  // On -> Adaptive -> VRR
    CHECK(g_applied.vsync == 2);
    in(T);
    CHECK(g_exit == -1);

    // The presentation thread is independently configurable under OpenGL.
    in(T);
    CHECK(go("Graphics", "graphics.present_thread"));
    in(R);
    CHECK(g_applied.present_thread == 1);
    in(T);
    CHECK(g_exit == PSX_MENU_EXIT_RELAUNCH);
    g_exit = -1;

    // Disc: select disc 2 and insert through the host's tray.
    g_mounted = 1;
    in(T);
    CHECK(go("Disc", "media.disc"));
    in(R);
    CHECK(go("Disc", "media.insert"));
    in(A);
    CHECK(g_inserted == 2 && !p->is_open(p->ctx));

    // Exits (both confirm with a second press).
    in(T);
    CHECK(go("System", RECOMP_RUNTIME_UI_KEY_RETURN_TO_LAUNCHER));
    in(A); in(A);
    CHECK(g_exit == PSX_MENU_EXIT_TO_FRONTEND && !p->is_open(p->ctx));
    in(T);
    CHECK(go("System", RECOMP_RUNTIME_UI_KEY_QUIT));
    in(A); in(A);
    CHECK(g_exit == PSX_MENU_EXIT_QUIT);

#if defined(PSX_MENU_HOST_HAS_SESSION)
    // Without the runtime's session rows the menu has none of them.
    in(T);
    CHECK(!go("Input", "input.controller_port"));
    CHECK(!go("Display", RECOMP_RUNTIME_UI_KEY_WINDOW_SCALE));
    CHECK(!go("Disc", "media.reinsert"));
    if (rui_psx::model()->in_section) in(B);
    in(B);
    p->detach(p->ctx);

    // With them: controller 1 port, window size, volume and reinsert.
    PsxMenuHost sh = make_host(0);
    sh.session_get = h_sess_get; sh.session_set = h_sess_set; sh.session_enabled = h_sess_enabled;
    CHECK(p->attach(p->ctx, nullptr, nullptr, &sh) == 1);
    in(T);
    CHECK(go("Input", "input.controller_port"));
    in(R);
    CHECK(g_port == 1);
    in(L);
    CHECK(g_port == 0);
    g_port_ok = 0;  // netplay or a multitap: the row refuses
    in(R);
    CHECK(g_port == 0);
    g_port_ok = 1;
    CHECK(go("Display", RECOMP_RUNTIME_UI_KEY_WINDOW_SCALE));
    in(R);
    CHECK(g_scale == 3);
    g_fullscreen_host = 1;  // fullscreen owns the window size
    in(R);
    CHECK(g_scale == 3);
    g_fullscreen_host = 0;
    CHECK(go("Audio", RECOMP_RUNTIME_UI_KEY_VOLUME));
    in(L);
    CHECK(g_volume < 80);
    CHECK(go("Disc", "media.reinsert"));
    in(A);
    CHECK(g_reinserts == 1 && !p->is_open(p->ctx));
#if defined(PSX_MENU_HOST_HAS_LOOK_ROWS)
    // Live look rows apply without a relaunch.
    g_exit = -1;
    in(T);
    CHECK(go("Graphics", "graphics.internal_resolution"));
    in(R);
    CHECK(g_look[PSX_MENU_SESSION_INTERNAL_RESOLUTION] == 1);
    CHECK(go("Display", "display.dithering"));
    in(R);
    CHECK(g_look[PSX_MENU_SESSION_DITHERING] == 1);
    CHECK(go("Display", "display.texture_filtering"));
    in(R); in(R);
    CHECK(g_look[PSX_MENU_SESSION_TEXTURE_FILTERING] == 2);
    if (rui_psx::model()->in_section) in(B);
    in(B);
    CHECK(!p->is_open(p->ctx) && g_exit == -1);
    // A restart-only row (PGXP) relaunches when the menu closes.
    in(T);
    CHECK(go("Graphics", "graphics.pgxp"));
    in(R);
    CHECK(g_look[PSX_MENU_SESSION_PGXP] == 1);
    in(T);
    CHECK(!p->is_open(p->ctx) && g_exit == PSX_MENU_EXIT_RELAUNCH);
    g_exit = -1;
    // Restart game asks twice, and is refused online. The second press tells
    // the host the relaunch is a cold boot before it asks for the relaunch.
    g_look[PSX_MENU_SESSION_RESTART_GAME] = 0;
    in(T);
    CHECK(go("System", "system.restart_game"));
    // An enabled row can still be refused by the actual operation. Do not
    // close/unpause or relaunch a still-live session on that refusal.
    g_restart_ok = 0;
    in(A); in(A);
    CHECK(p->is_open(p->ctx) && g_paused && g_exit == -1 &&
          g_look[PSX_MENU_SESSION_RESTART_GAME] == 0);
    g_restart_ok = 1;
    in(A);
    CHECK(p->is_open(p->ctx) && g_exit == -1 && g_look[PSX_MENU_SESSION_RESTART_GAME] == 0);
    in(A);
    CHECK(!p->is_open(p->ctx) && g_exit == PSX_MENU_EXIT_RELAUNCH);
    CHECK(g_look[PSX_MENU_SESSION_RESTART_GAME] == 1);
    g_exit = -1;
    g_look[PSX_MENU_SESSION_RESTART_GAME] = 0;
    g_netplay = 1;
    in(T);
    CHECK(go("System", "system.restart_game"));
    in(A); in(A);
    CHECK(g_exit == -1);
    in(T);
    g_netplay = 0;
    CHECK(!p->is_open(p->ctx));
#endif
#endif

    // Detach while open drops the pause.
    in(T);
    CHECK(g_paused == 1);
    p->detach(p->ctx);
    CHECK(g_paused == 0 && !p->is_open(p->ctx));

    // A title's look: kept, and its pages come picture first, System last.
    static const RecompUiPsxMenuLook look = {4, 4, [](void *, RecompRuntimeUi *, unsigned *, int) { return 1; }, nullptr};
    recomp_ui_psx_menu_set_look(&look);
    CHECK(rui_psx::look() == &look);
    CHECK(p->attach(p->ctx, nullptr, nullptr, &host) == 1);
    RecompRuntimeUi *ui = rui_psx::model();
    const size_t sections = recomp_runtime_ui_view_section_count(ui);
    CHECK(sections >= 4 && !std::strcmp(recomp_runtime_ui_view_section(ui, 0), "Display") &&
          !std::strcmp(recomp_runtime_ui_view_section(ui, 1), "Graphics") &&
          !std::strcmp(recomp_runtime_ui_view_section(ui, sections - 1), "System"));
    in(T);
    CHECK(!rui_psx::restart_pending() && go("Graphics", "graphics.render_thread"));
    g_bits_next = PSX_VIDEO_RESTART_THREADS;
    in(A);
    CHECK(rui_psx::restart_pending());
    g_bits_next = 0;
    p->detach(p->ctx);

    // A title's own rows: only these, in this order, with its names; a row the
    // runtime does not have is left out.
    static const char *const shapes[] = {"4:3", "Wide", "Fit"}, *const values[] = {"4_3", "wide", "fit"};
    static const RecompUiPsxMenuRow rows[] = {
        {"Picture", "Renderer", "Help.", "graphics.renderer", nullptr, 0, 0, nullptr, nullptr, nullptr, nullptr},
        {"Picture", "Missing", "Help.", "no.such.row", nullptr, 0, 0, nullptr, nullptr, nullptr, nullptr},
        {"Game", "Shape", "Help.", nullptr, shapes, 3, 0, "p", "f", "shape", values},
        {"Game", "Missing", "Help.", nullptr, shapes, 3, 0, "p", "other", "shape", values},
        {"Game", "Feature", "Help.", nullptr, nullptr, 0, 0, "p", "f", nullptr, nullptr},
        {"System", "Leave", "Help.", RECOMP_RUNTIME_UI_KEY_QUIT, nullptr, 0, 0, nullptr, nullptr, nullptr, nullptr},
        {"Picture", "Feature again", "Help.", nullptr, nullptr, 0, 0, "p", "f", nullptr, nullptr},
    };
    static const RecompUiPsxMenuLook own = {4, 4, look.render, nullptr, rows, 7, nullptr};
    recomp_ui_psx_menu_set_look(&own);
    CHECK(p->attach(p->ctx, nullptr, nullptr, &host) == 1);
    ui = rui_psx::model();
    CHECK(recomp_runtime_ui_view_section_count(ui) == 3 && !std::strcmp(recomp_runtime_ui_view_section(ui, 0), "Picture") &&
          !std::strcmp(recomp_runtime_ui_view_section(ui, 1), "Game") && !std::strcmp(recomp_runtime_ui_view_section(ui, 2), "System"));
    g_exit = -1;
    in(T);
    RecompRuntimeUiRowView row{};
    CHECK(recomp_runtime_ui_view_in_page(ui) && recomp_runtime_ui_view_page_row(ui, 0, &row) && !std::strcmp(row.label, "Renderer"));
    rui_psx::step_page(1);
    CHECK(recomp_runtime_ui_view_current_section(ui) == 1 && recomp_runtime_ui_view_page_row_count(ui) == 2);
    CHECK(recomp_runtime_ui_view_page_row(ui, 0, &row) && !std::strcmp(row.label, "Shape") && !std::strcmp(row.value, "Wide"));
    // Saved for the next start: closing restarts, unless the value is back.
    in(R);
    CHECK(!std::strcmp(g_shape, "fit") && rui_psx::restart_pending());
    in(L);
    CHECK(!std::strcmp(g_shape, "wide") && !rui_psx::restart_pending());
    in(T);
    CHECK(!p->is_open(p->ctx) && g_exit == -1);
    in(T);
    rui_psx::step_page(-1); rui_psx::step_page(-1);
    CHECK(recomp_runtime_ui_view_current_section(ui) == 1);
    in(L);
    in(T);
    CHECK(!std::strcmp(g_shape, "4_3") && g_exit == PSX_MENU_EXIT_RELAUNCH);
    p->detach(p->ctx);
    // A feature that is off shows the first choice; picking another turns it
    // on. An option that applies at once needs no restart.
    std::strcpy(g_shape, "wide"); g_mod_enabled = 0; g_mod_live = 1; g_exit = -1;
    CHECK(p->attach(p->ctx, nullptr, nullptr, &host) == 1);
    ui = rui_psx::model();
    in(T);
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_PAGE, 1);
    CHECK(recomp_runtime_ui_view_page_row(ui, 0, &row) && !std::strcmp(row.value, "4:3"));
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_NEXT, 0);
    CHECK(g_mod_enabled && !std::strcmp(g_shape, "wide") && !rui_psx::restart_pending());
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_ROW, 1);
    CHECK(recomp_runtime_ui_view_selected_row(ui) == 1);
    // One option on two pages: both rows show it.
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_PAGE, 0);
    CHECK(recomp_runtime_ui_view_page_row(ui, 1, &row) && !std::strcmp(row.label, "Feature again"));
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_NEXT, 1);
    CHECK(recomp_runtime_ui_view_page_row(ui, 1, &row));
    char shown[32];
    std::snprintf(shown, sizeof shown, "%s", row.value);
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_PAGE, 1);
    CHECK(recomp_runtime_ui_view_page_row(ui, 1, &row) && !std::strcmp(row.value, shown));
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_PREVIOUS, 1);
    CHECK(recomp_runtime_ui_view_page_row(ui, 1, &row) && std::strcmp(row.value, shown));
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_PAGE, 0);
    CHECK(recomp_runtime_ui_view_page_row(ui, 1, &row) && std::strcmp(row.value, shown));
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_NEXT, 1);
    CHECK(!rui_psx::restart_pending());
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_PAGE, 1);
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_ROW, 1);
    g_netplay = 1; g_mod_sets = 0;
    in(R); in(L);
    CHECK(g_mod_sets == 0);
    g_netplay = 0;
    // An action takes a click to select it and then asks for the second press.
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_PAGE, 2);
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_ROW, 0);
    CHECK(g_exit == -1 && p->is_open(p->ctx));
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_ROW, 0);
    CHECK(g_exit == PSX_MENU_EXIT_QUIT);
    in(T);
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_BACK, 0);
    CHECK(p->is_open(p->ctx) && !recomp_runtime_ui_view_in_page(ui));
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_BACK, 0);
    CHECK(!p->is_open(p->ctx));
    // The close button leaves the menu from inside a page.
    in(T);
    CHECK(recomp_runtime_ui_view_in_page(ui));
    rui_psx::click(RECOMP_UI_PSX_MENU_HIT_CLOSE, 0);
    CHECK(!p->is_open(p->ctx));
    p->detach(p->ctx);
    recomp_ui_psx_menu_set_look(nullptr);
    CHECK(rui_psx::look() == nullptr);

    if (!g_fail) std::printf("psx_menu_provider_test: ok\n");
    return g_fail ? 1 : 0;
}
