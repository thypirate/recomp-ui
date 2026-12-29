/* psx_menu_provider_internal.h -- shared between the provider's model logic
 * (psx_menu_provider.cpp, no SDL/ImGui) and its SDL+ImGui presentation
 * (psx_menu_provider_imgui.cpp). */
#pragma once

#include "recomp_runtime_ui.h"

#include <mutex>

struct PsxMenuHost;
struct RecompUiPsxMenuLook;

namespace rui_psx {

std::mutex &lock();
RecompRuntimeUi *model();           // NULL when not attached
void input(int recomp_runtime_ui_input);  // caller holds lock()
const RecompUiPsxMenuLook *look();  // the title's own drawing, or NULL
bool restart_pending();             // closing the menu restarts the game
void step_page(int delta);          // a look's page keys; caller holds lock()
void click(int hit, int index);     // a look's hit(); caller holds lock()

// Left-stick navigation, in the model so tests need no SDL. which is the SDL
// gamepad id; x/y are its latest SDL-range axes. open says whether the menu is
// open. Returns a RECOMP_RUNTIME_UI_INPUT_* direction, or -1 for no step.
struct PsxMenuStickState {
    int which = -1;       // pad that owns the current deflection; -1 at centre
    int x = 0, y = 0;     // that pad's latest axes
    bool ready = true;    // a centre since the last step allows the next one
};
int stick_step(PsxMenuStickState &state, int which, int x, int y, bool open);
// A pad unplugged with its stick pushed sends no centre: free the state, or no
// other pad's stick would work again.
void stick_removed(PsxMenuStickState &state, int which);

// Presentation side (psx_menu_provider_imgui.cpp; tests stub these).
int  sdl_event(const void *sdl_event);      // main thread
void draw(int framebuffer_w, int framebuffer_h);  // GL thread
void release_gl();                          // detach, GL current

}  // namespace rui_psx
