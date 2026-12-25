/* launcher_look.h -- a title's own look for the launcher (and the setup
 * launcher): its theme values, font, window background and empty-cover
 * picture. The launcher keeps its pages, controls and behaviour.
 *
 * Set it before the launcher runs (a constructor); the descriptor and what it
 * points to must stay valid. NULL, the default, changes nothing. */
#ifndef RECOMP_LAUNCHER_LOOK_H
#define RECOMP_LAUNCHER_LOOK_H

#include "launcher_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RecompLauncherLook {
    void* context;
    const unsigned char* font;  /* a TrueType file in memory; NULL keeps the launcher's */
    int font_size;              /* its size in bytes */
    float small_caps;           /* a-z drawn as capitals at this share of the size; 0 = as they are */
    int pixel;                  /* logical units per pixel of the pictures below */
    int margin;                 /* logical units kept free along the window's edges */
    float border;               /* outline of cards and controls; 0 keeps 1 */
    /* Changes the console theme's values (after the game's theme_game.ini). */
    void (*theme)(void* context, LauncherTheme* theme);
    /* Paints the window's background / the slot of a missing cover: w x h
     * pixels, 0xAARRGGBB, top row first. Return 0 to keep the launcher's. */
    int (*background)(void* context, unsigned* argb, int w, int h);
    int (*cover)(void* context, unsigned* argb, int w, int h);
} RecompLauncherLook;

void recomp_launcher_set_look(const RecompLauncherLook* look);
const RecompLauncherLook* recomp_launcher_look(void);

#ifdef __cplusplus
}
#endif
#endif
