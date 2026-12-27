#include "viewport.h"

#include <math.h>


#define MIN_SCALE 0.05
#define MAX_SCALE 80.0


static double clamp(double v, double min, double max) {
    return v < min ? min : v > max ? max : v;
}

void viewport_set_area(Viewport *v, VideoRect area) {
    v->area = area;
}

void viewport_set_picture(Viewport *v, int width, int height, double sample_aspect) {
    if (width != v->width || height != v->height || sample_aspect != v->sample_aspect) viewport_fit(v);
    v->width  = width;
    v->height = height;
    v->sample_aspect = sample_aspect;
}

double viewport_scale(const Viewport *v) {
    if (!v->fit) return v->scale;
    if (v->width <= 0 || v->height <= 0 || v->area.width <= 0 || v->area.height <= 0) return 1;
    return fmin(v->area.width / (v->width * v->sample_aspect), (double)v->area.height / v->height);
}

void viewport_fit(Viewport *v) {
    v->fit = true;
}

/* keeps the middle of the area on the picture, for it to not get lost */
static void set_position(Viewport *v, double x, double y) {
    v->x = clamp(x, 0, v->width);
    v->y = clamp(y, 0, v->height);
}

static void stop_fitting(Viewport *v) {
    if (!v->fit) return;
    v->scale = viewport_scale(v);
    v->fit   = false;
    set_position(v, v->width / 2.0, v->height / 2.0);
}

void viewport_actual_size(Viewport *v) {
    stop_fitting(v);
    v->scale = 1;
}

void viewport_zoom(Viewport *v, double factor, double pixel_x, double pixel_y) {
    double x, y;
    stop_fitting(v);
    viewport_to_picture(v, pixel_x, pixel_y, &x, &y);
    v->scale = clamp(v->scale * factor, MIN_SCALE, MAX_SCALE);
    set_position(v, x - (pixel_x - v->area.x - v->area.width / 2.0) / (v->scale * v->sample_aspect),
                    y - (pixel_y - v->area.y - v->area.height / 2.0) / v->scale);
}

void viewport_pan(Viewport *v, double pixels_x, double pixels_y) {
    if (v->fit) return;
    set_position(v, v->x - pixels_x / (v->scale * v->sample_aspect), v->y - pixels_y / v->scale);
}

VideoRect viewport_rect(const Viewport *v) {
    const double scale = viewport_scale(v);
    const double x = v->fit ? v->width / 2.0 : v->x, y = v->fit ? v->height / 2.0 : v->y;

    /* whole pixels: at 1:1, each sample is exactly one of them */
    const int width  = (int)fmax(1, round(v->width * scale * v->sample_aspect));
    const int height = (int)fmax(1, round(v->height * scale));
    return (VideoRect) {
        v->area.x + (int)floor(v->area.width / 2.0 - x * scale * v->sample_aspect),
        v->area.y + (int)floor(v->area.height / 2.0 - y * scale),
        width, height,
    };
}

void viewport_to_picture(const Viewport *v, double pixel_x, double pixel_y, double *x, double *y) {
    const VideoRect rect = viewport_rect(v);
    *x = (pixel_x - rect.x) * v->width / rect.width;
    *y = (pixel_y - rect.y) * v->height / rect.height;
}
