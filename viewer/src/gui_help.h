#ifndef VIEWER_GUI_HELP_H
#define VIEWER_GUI_HELP_H

/* The list of the keys, and the About window. Part of gui.c. *open becomes false when the window is closed */

#include <stdbool.h>

void gui_controls_window(bool *open);
void gui_about_window(bool *open);

#endif // VIEWER_GUI_HELP_H
