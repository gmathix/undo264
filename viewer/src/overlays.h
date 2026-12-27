#ifndef VIEWER_OVERLAYS_H
#define VIEWER_OVERLAYS_H

/* What the inspector draws over the picture: grid, slices, vectors, selection, highlighted blocks. The colours and the
 * thicknesses are in style.c */

#include <stddef.h>

#include "app.h"

bool overlays_init(char *error, size_t error_size);   // after app_init(). On failure, error tells why
void overlays_shutdown(void);

/* over the video. pixels: size of a unit of ImGui in the framebuffer */
void overlays_draw(const App *app, int framebuffer_height, float pixels);

#endif // VIEWER_OVERLAYS_H
