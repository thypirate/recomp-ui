// psx_menu_provider_imgui.cpp -- SDL input and Dear ImGui presentation for
// recomp-ui's psxrecomp menu provider (recomp_ui_psx_menu.h). The model and
// its wiring to the runtime live in psx_menu_provider.cpp.
#if defined(__has_include)
#if __has_include("psx_menu_host.h")
#define RUI_PSX_HAS_MENU_HOST 1
#endif
#endif

#if defined(RUI_PSX_HAS_MENU_HOST)
#include "psx_menu_provider_internal.h"
#include "recomp_ui_psx_menu.h"
#include "common/recomp_runtime_ui_internal.h"

#include "imgui.h"
#include "imgui_impl_opengl3.h"

#if defined(LNG_SDL3)
#include <SDL3/SDL.h>
#else
#include <SDL.h>
#endif

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <vector>

namespace rui_psx {
namespace {

ImGuiContext *g_ctx = nullptr;   // GL thread
bool g_gl_ready = false;
uint64_t g_last_ns = 0;
unsigned g_pad_held = 0;         // main thread
PsxMenuStickState g_stick;       // main thread, left-stick menu navigation

// The title's look: one texture holding the picture it painted. The few GL
// calls it needs come from SDL, so no GL header or loader is involved.
#if defined(_WIN32)
#define RUI_GL __stdcall
#else
#define RUI_GL
#endif
struct LookGl {
    void (RUI_GL *GenTextures)(int, unsigned *) = nullptr;
    void (RUI_GL *DeleteTextures)(int, const unsigned *) = nullptr;
    void (RUI_GL *BindTexture)(unsigned, unsigned) = nullptr;
    void (RUI_GL *TexParameteri)(unsigned, unsigned, int) = nullptr;
    void (RUI_GL *TexImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *) = nullptr;
    void (RUI_GL *PixelStorei)(unsigned, int) = nullptr;
    void (RUI_GL *GetIntegerv)(unsigned, int *) = nullptr;
    void (RUI_GL *BindBuffer)(unsigned, unsigned) = nullptr;
    bool ready = false;
} g_gl;
unsigned g_look_texture = 0;
const RecompUiPsxMenuLook *g_look_drawn = nullptr;
std::vector<unsigned> g_look_pixels;
struct { float x = 0, y = 0, scale = 0; int w = 0, h = 0; } g_look_at;  // where draw_look put it (lock())

template <class F> bool gl_load(F &f, const char *name) {
    f = reinterpret_cast<F>(SDL_GL_GetProcAddress(name));
    return f != nullptr;
}

bool gl_ready() {
    if (g_gl.ready) return true;
    g_gl.ready = gl_load(g_gl.GenTextures, "glGenTextures") && gl_load(g_gl.DeleteTextures, "glDeleteTextures") &&
                 gl_load(g_gl.BindTexture, "glBindTexture") && gl_load(g_gl.TexParameteri, "glTexParameteri") &&
                 gl_load(g_gl.TexImage2D, "glTexImage2D") && gl_load(g_gl.PixelStorei, "glPixelStorei") &&
                 gl_load(g_gl.GetIntegerv, "glGetIntegerv") && gl_load(g_gl.BindBuffer, "glBindBuffer");
    return g_gl.ready;
}

void look_upload(int w, int h) {
    enum : unsigned { TEXTURE_2D = 0x0DE1, BINDING = 0x8069, MAG = 0x2800, MIN = 0x2801, WRAP_S = 0x2802, WRAP_T = 0x2803,
                      BGRA = 0x80E1, UBYTE = 0x1401, UNPACK_BUFFER = 0x88EC, UNPACK_BINDING = 0x88EF };
    enum : int { RGBA8 = 0x8058, NEAREST = 0x2600, CLAMP_TO_EDGE = 0x812F };
    static const unsigned kStore[] = {0x0CF2, 0x0CF3, 0x0CF4, 0x0CF5};  // row length, skip rows, skip pixels, alignment
    static const int kWanted[] = {0, 0, 0, 4};
    int texture = 0, buffer = 0, store[4];
    g_gl.GetIntegerv(BINDING, &texture);
    g_gl.GetIntegerv(UNPACK_BINDING, &buffer);
    g_gl.BindBuffer(UNPACK_BUFFER, 0);
    for (int i = 0; i < 4; ++i) { g_gl.GetIntegerv(kStore[i], &store[i]); g_gl.PixelStorei(kStore[i], kWanted[i]); }
    if (!g_look_texture) g_gl.GenTextures(1, &g_look_texture);
    g_gl.BindTexture(TEXTURE_2D, g_look_texture);
    g_gl.TexParameteri(TEXTURE_2D, MIN, NEAREST);
    g_gl.TexParameteri(TEXTURE_2D, MAG, NEAREST);
    g_gl.TexParameteri(TEXTURE_2D, WRAP_S, CLAMP_TO_EDGE);
    g_gl.TexParameteri(TEXTURE_2D, WRAP_T, CLAMP_TO_EDGE);
    g_gl.TexImage2D(TEXTURE_2D, 0, RGBA8, w, h, 0, BGRA, UBYTE, g_look_pixels.data());
    for (int i = 0; i < 4; ++i) g_gl.PixelStorei(kStore[i], store[i]);
    g_gl.BindBuffer(UNPACK_BUFFER, (unsigned)buffer);
    g_gl.BindTexture(TEXTURE_2D, (unsigned)texture);
}

// Paints the title's look over the frame; false falls back to the built-in menu.
bool draw_look(RecompRuntimeUi *ui, int w, int h) {
    const RecompUiPsxMenuLook *l = look();
    if (!l || !gl_ready()) return false;
    recomp_runtime_ui_advance_status(ui, ImGui::GetIO().DeltaTime * 60.0f);
    g_look_pixels.resize((size_t)l->width * (size_t)l->height);
    const bool fresh = l != g_look_drawn || !g_look_texture;
    if (l->render(l->context, ui, g_look_pixels.data(), restart_pending() ? 1 : 0) || fresh) look_upload(l->width, l->height);
    g_look_drawn = l;
    // Whole pixels when that loses little of the window; else fill it.
    float scale = std::min((float)w / (float)l->width, (float)h / (float)l->height);
    const float whole = std::floor(scale);
    if (whole >= 1.0f && whole / scale >= 0.9f) scale = whole;
    const float dw = l->width * scale, dh = l->height * scale;
    const float x = std::floor(((float)w - dw) * 0.5f), y = std::floor(((float)h - dh) * 0.5f);
    g_look_at.x = x; g_look_at.y = y; g_look_at.scale = scale; g_look_at.w = w; g_look_at.h = h;
    ImDrawList *list = ImGui::GetBackgroundDrawList();
    list->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(0, 0, 0, 255));
    // At scales like 1.5 some samples fall exactly between two pixels, where the
    // quad's two triangles may round apart: a hair of offset settles them.
    const float u = 0.03f / (float)l->width, v = 0.03f / (float)l->height;
    list->AddImage((ImTextureID)(intptr_t)g_look_texture, ImVec2(x, y), ImVec2(x + dw, y + dh), ImVec2(u, v), ImVec2(1 + u, 1 + v));
    return true;
}

#if defined(LNG_SDL3)
constexpr unsigned kBack = 1u << SDL_GAMEPAD_BUTTON_BACK;
constexpr unsigned kL3 = 1u << SDL_GAMEPAD_BUTTON_LEFT_STICK;
#endif

int key_input(int key) {
    switch (key) {
    case SDLK_UP: return RECOMP_RUNTIME_UI_INPUT_UP;
    case SDLK_DOWN: return RECOMP_RUNTIME_UI_INPUT_DOWN;
    case SDLK_LEFT: return RECOMP_RUNTIME_UI_INPUT_LEFT;
    case SDLK_RIGHT: return RECOMP_RUNTIME_UI_INPUT_RIGHT;
    case SDLK_RETURN: case SDLK_SPACE: case SDLK_KP_ENTER: return RECOMP_RUNTIME_UI_INPUT_ACCEPT;
    case SDLK_ESCAPE: case SDLK_BACKSPACE: return RECOMP_RUNTIME_UI_INPUT_BACK;
    default: return -1;
    }
}

#if defined(LNG_SDL3)
void click_look(RecompRuntimeUi *ui, const SDL_MouseButtonEvent &e) {
    const RecompUiPsxMenuLook *l = look();
    SDL_Window *window = SDL_GetWindowFromID(e.windowID);
    int w = 0, h = 0, index = 0;
    if (!l || !l->hit || g_look_at.scale <= 0 || !window || !SDL_GetWindowSize(window, &w, &h) || w <= 0 || h <= 0) return;
    const float x = (e.x * (float)g_look_at.w / (float)w - g_look_at.x) / g_look_at.scale;
    const float y = (e.y * (float)g_look_at.h / (float)h - g_look_at.y) / g_look_at.scale;
    if (x < 0 || y < 0 || x >= (float)l->width || y >= (float)l->height) return;
    const int hit = l->hit(l->context, ui, (int)x, (int)y, &index);
    click(hit, index);
}
#endif

}  // namespace

int sdl_event(const void *p) {
    if (!p) return 0;
    const SDL_Event &e = *static_cast<const SDL_Event *>(p);
    std::lock_guard<std::mutex> lk(lock());
    RecompRuntimeUi *ui = model();
    if (!ui) return 0;
    const bool open = recomp_runtime_ui_is_open(ui) != 0;
#if defined(LNG_SDL3)
    if (e.type == SDL_EVENT_KEY_DOWN) {
        const SDL_Keycode k = e.key.key;
        const bool ctrl = (e.key.mod & SDL_KMOD_CTRL) != 0;
        if (!e.key.repeat && (k == SDLK_F10 || (ctrl && k == SDLK_L))) {
            input(RECOMP_RUNTIME_UI_INPUT_TOGGLE);
            return 1;
        }
        if (!open) return 0;
        if (look()) {
            const int page = k == SDLK_PAGEDOWN || (k == SDLK_TAB && !(e.key.mod & SDL_KMOD_SHIFT)) ? 1
                           : k == SDLK_PAGEUP || k == SDLK_TAB ? -1 : 0;
            if (page) { if (!e.key.repeat) step_page(page); return 1; }
        }
        const int in = key_input((int)k);
        if (in >= 0) recomp_runtime_ui_handle_input(ui, (RecompRuntimeUiInput)in, 1, e.key.repeat ? 1 : 0);
        return 1;
    }
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        const unsigned bit = 1u << e.gbutton.button;
        const bool down = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        const unsigned before = g_pad_held;
        g_pad_held = down ? (g_pad_held | bit) : (g_pad_held & ~bit);
        if (down && (g_pad_held & (kBack | kL3)) == (kBack | kL3) && (before & (kBack | kL3)) != (kBack | kL3)) {
            input(RECOMP_RUNTIME_UI_INPUT_TOGGLE);
            return 1;
        }
        if (!open) return 0;
        if (down) {
            int in = -1;
            switch (e.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: in = RECOMP_RUNTIME_UI_INPUT_UP; break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: in = RECOMP_RUNTIME_UI_INPUT_DOWN; break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: in = RECOMP_RUNTIME_UI_INPUT_LEFT; break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: in = RECOMP_RUNTIME_UI_INPUT_RIGHT; break;
            case SDL_GAMEPAD_BUTTON_SOUTH: in = RECOMP_RUNTIME_UI_INPUT_ACCEPT; break;
            case SDL_GAMEPAD_BUTTON_EAST: in = RECOMP_RUNTIME_UI_INPUT_BACK; break;
            // Triangle backs out too: the button many PS1 games' own menus use.
            case SDL_GAMEPAD_BUTTON_NORTH: in = RECOMP_RUNTIME_UI_INPUT_BACK; break;
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: if (look()) step_page(-1); break;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: if (look()) step_page(1); break;
            default: break;
            }
            if (in >= 0) recomp_runtime_ui_handle_input(ui, (RecompRuntimeUiInput)in, 1, 0);
        }
        return 1;
    }
    if (e.type == SDL_EVENT_GAMEPAD_REMOVED) stick_removed(g_stick, (int)e.gdevice.which);
    if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
        (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY)) {
        const int x = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX ? e.gaxis.value : g_stick.x;
        const int y = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY ? e.gaxis.value : g_stick.y;
        const int step = stick_step(g_stick, (int)e.gaxis.which, x, y, open);
        // Closed: the state still tracks the stick, but the game gets the event.
        if (!open) return 0;
        if (step >= 0) recomp_runtime_ui_handle_input(ui, (RecompRuntimeUiInput)step, 1, 0);
        return 1;
    }
    if (!open) return 0;
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) click_look(ui, e.button);
    switch (e.type) {  // the game sees no input while the menu is open
    case SDL_EVENT_KEY_UP: case SDL_EVENT_TEXT_INPUT: case SDL_EVENT_GAMEPAD_AXIS_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: case SDL_EVENT_MOUSE_WHEEL:
        return 1;
    default:
        return 0;
    }
#else
    (void)e; (void)open;
    return 0;  // SDL2 hosts: drive it with recomp_ui_psx_menu_input()
#endif
}

void draw(int w, int h) {
    std::lock_guard<std::mutex> lk(lock());
    RecompRuntimeUi *ui = model();
    if (!ui || !recomp_runtime_ui_is_open(ui) || w <= 0 || h <= 0) return;
    ImGuiContext *prev = ImGui::GetCurrentContext();
    if (!g_ctx) {
        g_ctx = ImGui::CreateContext();
        ImGui::SetCurrentContext(g_ctx);
        ImGui::GetIO().IniFilename = nullptr;
    }
    ImGui::SetCurrentContext(g_ctx);
    if (!g_gl_ready) g_gl_ready = ImGui_ImplOpenGL3_Init(nullptr);
    if (!g_gl_ready) { ImGui::SetCurrentContext(prev); return; }
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)w, (float)h);
    io.DisplayFramebufferScale = ImVec2(1, 1);
    // Keyboard/controller driven: no mouse position, so hover never moves the
    // model's selection under the player.
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    const uint64_t now = SDL_GetPerformanceCounter();
    const uint64_t frequency = SDL_GetPerformanceFrequency();
    io.DeltaTime = g_last_ns && now > g_last_ns && frequency
        ? (float)((double)(now - g_last_ns) / (double)frequency) : 1.0f / 60.0f;
    g_last_ns = now;
    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
    if (!draw_look(ui, w, h)) recomp_runtime_ui_render_imgui(ui);
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    ImGui::SetCurrentContext(prev);
}

void release_gl() {
    std::lock_guard<std::mutex> lk(lock());
    if (!g_ctx) return;
    ImGuiContext *prev = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_ctx);
    if (g_look_texture) { g_gl.DeleteTextures(1, &g_look_texture); g_look_texture = 0; }
    g_look_drawn = nullptr;
    if (g_gl_ready) ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext(g_ctx);
    ImGui::SetCurrentContext(prev == g_ctx ? nullptr : prev);
    g_ctx = nullptr;
    g_gl_ready = false;
    g_last_ns = 0;
}

}  // namespace rui_psx

#endif  // RUI_PSX_HAS_MENU_HOST
