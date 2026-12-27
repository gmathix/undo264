#ifndef VIEWER_VIEWPORT_H
#define VIEWER_VIEWPORT_H

/* Where the picture is in the window: zoom and position */

#include "geometry.h"

typedef struct Viewport {
    /* to read only */
    VideoRect area;          // part of the framebuffer the picture is drawn in
    int    width, height;    // of the picture, 0 if there is none
    double sample_aspect;    // width / height of a sample
    bool   fit;              // the whole picture is shown, as big as possible

    /* when it is not */
    double scale;            // pixels per row of the picture
    double x, y;             // the point of the picture that is in the middle of the area, in samples
} Viewport ;

void viewport_set_area(Viewport *v, VideoRect area);
void viewport_set_picture(Viewport *v, int width, int height, double sample_aspect);  // fits it if it has another size

void viewport_fit(Viewport *v);
void viewport_actual_size(Viewport *v);                                   // one row of the picture per pixel
void viewport_zoom(Viewport *v, double factor, double pixel_x, double pixel_y);  // this pixel does not move
void viewport_pan(Viewport *v, double pixels_x, double pixels_y);         // moves the picture. No effect when it is fitted

double viewport_scale(const Viewport *v);
/* the whole picture, that can be bigger than the area */
VideoRect viewport_rect(const Viewport *v);
/* the point of the picture under a pixel, that can be out of it */
void viewport_to_picture(const Viewport *v, double pixel_x, double pixel_y, double *x, double *y);

#endif // VIEWER_VIEWPORT_H
