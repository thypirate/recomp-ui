/* recomp_ui_psx_menu.h -- recomp-ui as a psxrecomp in-game menu provider.
 *
 * psxrecomp owns the provider contract (runtime/include/psx_menu_host.h):
 * the runtime keeps every policy (pause, live settings, mod changes,
 * disc/tray, netplay session start and exit) and offers it to any provider
 * through PsxMenuHost. recomp-ui implements PsxMenuProvider with its shared
 * runtime-UI model (recomp_runtime_ui.h) and ImGui presentation:
 *
 *   - Display: fullscreen; Graphics: render thread (restart-only: applied
 *     by a quick relaunch when the menu closes); System: pause in menu,
 *     resume, return to launcher, quit. (Texture, FMV and linear filtering
 *     are psxrecomp's Image Filtering mod now, not menu rows.)
 *     Disc: selected disc and Insert disc and resume (multi-disc titles,
 *     through the runtime's tray policy).
 *   - Opens with F10 or Ctrl+L, or Select + L3 on a controller; arrows,
 *     Enter/Space, Esc/Backspace, D-pad or left stick, Cross/Circle navigate.
 *
 * psxrecomp uses this provider when the title registers none (recomp-ui is
 * the default). Chosen that way (PsxMenuHost.default_selection) it keeps the
 * title's default presentation: it attaches only for multi-disc titles,
 * which is where recomp-ui's game menu appears today.
 *
 * Built only inside a psxrecomp title build (the runtime's include path has
 * psx_menu_host.h); declared here so the runtime can find it with
 * __has_include. */
#ifndef RECOMP_UI_PSX_MENU_H
#define RECOMP_UI_PSX_MENU_H

#ifdef __cplusplus
extern "C" {
#endif

struct PsxMenuProvider;
const struct PsxMenuProvider *recomp_ui_psx_menu_provider(void);

/* For hosts and tests without SDL events: one RecompRuntimeUiInput press
 * (RECOMP_RUNTIME_UI_INPUT_TOGGLE opens/closes). Main thread. */
void recomp_ui_psx_menu_input(int recomp_runtime_ui_input);

/* A title's own drawing of the menu ("look"). The provider keeps the rows,
 * values, input, pause and restarts; the look only paints. render() fills a
 * width x height picture (0xAARRGGBB, rows top to bottom) from the read-only
 * view in recomp_runtime_ui.h (recomp_runtime_ui_view_*) and returns 1, or
 * returns 0 when the picture it drew last still stands. The provider scales
 * the picture to the window without smoothing, centred, whole pixels where
 * they nearly fill it, black around it. restart_pending: an edit made since
 * the menu opened restarts the game when the menu closes. render() runs on
 * the draw thread with the menu locked: no recomp_ui_psx_menu_* call from it.
 *
 * Set it before the runtime attaches the provider (a constructor); the
 * descriptor and what it points to must stay valid. NULL restores the
 * built-in drawing.
 *
 * With a look the menu opens inside its first page, L1/R1, Page Up/Down and
 * Tab change page from anywhere, and a click goes through hit().
 *
 * rows (optional) is the title's own menu: exactly these rows, on these pages,
 * in this order. A row is one the provider has (key, e.g. "graphics.pgxp") or
 * a mod option of the title (package, feature, option and the value behind
 * each choice; option NULL is the feature's switch, "false"/"true"). For an
 * option, choice 0 is also what a feature that is off shows. A row the
 * runtime does not have is left out. Without rows every provider row shows,
 * the pages in the order Display, Graphics, Audio, Input, Disc, System. */
struct RecompRuntimeUi;
typedef struct RecompUiPsxMenuRow {
    const char *page, *label, *help;
    const char *key;
    const char *const *choices;  /* labels; NULL keeps a provider row's own */
    int choice_count;
    int step;                    /* number rows; 0 keeps the provider's */
    const char *package, *feature, *option;
    const char *const *values;   /* choice_count option values */
} RecompUiPsxMenuRow;
enum {  /* hit(): what is under a click; *index is the page or row */
    RECOMP_UI_PSX_MENU_HIT_NONE, RECOMP_UI_PSX_MENU_HIT_PAGE, RECOMP_UI_PSX_MENU_HIT_ROW,
    RECOMP_UI_PSX_MENU_HIT_PREVIOUS, RECOMP_UI_PSX_MENU_HIT_NEXT, RECOMP_UI_PSX_MENU_HIT_BACK,
    RECOMP_UI_PSX_MENU_HIT_CLOSE  /* closes the menu from any page; BACK leaves the page first */
};
typedef struct RecompUiPsxMenuLook {
    int width, height;
    int (*render)(void *context, struct RecompRuntimeUi *ui,
                  unsigned int *argb, int restart_pending);
    void *context;
    const RecompUiPsxMenuRow *rows;
    int row_count;
    /* Optional: x, y in the picture's pixels. Main thread, menu locked. */
    int (*hit)(void *context, struct RecompRuntimeUi *ui, int x, int y, int *index);
} RecompUiPsxMenuLook;
#define RECOMP_UI_PSX_MENU_HAS_LOOK 1
void recomp_ui_psx_menu_set_look(const RecompUiPsxMenuLook *look);

#ifdef __cplusplus
}
#endif
#endif
