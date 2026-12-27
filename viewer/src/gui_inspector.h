#ifndef VIEWER_GUI_INSPECTOR_H
#define VIEWER_GUI_INSPECTOR_H

/* The windows of the inspector, that can be docked around the video: stream info, macroblock, and the details of a reference.
 * Part of gui.c */

#include "app.h"

#define STREAM_WINDOW     "Stream info"
#define MACROBLOCK_WINDOW "Macroblock"

/* *open becomes false when the window is closed */
void gui_stream_window(App *app, bool *open);
void gui_macroblock_window(App *app, bool *open);
void gui_reference_window(App *app);  // if app->reference is a picture

#endif // VIEWER_GUI_INSPECTOR_H
