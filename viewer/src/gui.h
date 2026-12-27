#ifndef VIEWER_GUI_H
#define VIEWER_GUI_H

/* What there is in the window, and which command of app.h each control calls. The look is in style.c */

#include <stdbool.h>

#include <SDL3/SDL.h>

#include "app.h"

bool gui_init(SDL_Window *window, SDL_GLContext context);
void gui_shutdown(void);
void gui_handle_event(const SDL_Event *event);

/* the controls of this frame. Returns the area that is left for the video */
VideoRect gui_update(App *app);

/* gui_clear() fills the framebuffer with the background of the video, gui_draw() draws the overlays of the inspector then the
 * controls over the video */
void gui_clear(void);
void gui_draw(const App *app, int framebuffer_height);

#endif // VIEWER_GUI_H
