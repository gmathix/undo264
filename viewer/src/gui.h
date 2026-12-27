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

/* draws them over what is already in the framebuffer. gui_clear() fills it with the background of the video */
void gui_clear(void);
void gui_draw(void);

#endif // VIEWER_GUI_H
