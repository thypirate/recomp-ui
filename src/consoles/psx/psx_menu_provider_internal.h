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

// Presentation side (psx_menu_provider_imgui.cpp; tests stub these).
int  sdl_event(const void *sdl_event);      // main thread
void draw(int framebuffer_w, int framebuffer_h);  // GL thread
void release_gl();                          // detach, GL current

}  // namespace rui_psx
