#ifndef VIEWER_SHAPES_H
#define VIEWER_SHAPES_H

/* Draws lists of lines, arrows and boxes over the picture with OpenGL 3.3, in the current context. They are kept in the video
 * memory: moving or zooming the picture costs nothing, and tens of thousands of arrows can be drawn for each frame. */

#include <stddef.h>

#include "geometry.h"

typedef enum ShapeKind {
    SHAPE_BOX,
    SHAPE_LINE,
    SHAPE_ARROW,             // a line with a head, if it is long enough on the screen
} ShapeKind ;

typedef struct ShapeOptions {
    ShapeKind kind;
    float colour[4];         // red, green, blue, alpha
    float width;             // of the lines, in pixels. The ends are round: a line without length is a dot
    float log_length;        // of the arrows, from 0 (true length) to 1 (logarithmic). Their head stays where it is
    float head_min, head_max;       // length of the head, in samples
    float head_visible;      // length of the shortest arrow with a head, in pixels
} ShapeOptions ;

/* a list in the video memory */
typedef struct ShapeBuffer {
    unsigned buffer, vertex_array;
    int count;
} ShapeBuffer ;

/* on failure, error tells why. gl_load() must have been called */
bool shapes_init(char *error, size_t error_size);
void shapes_shutdown(void);

void shape_buffer_set(ShapeBuffer *b, const ShapeArray *shapes);   // a buffer starts filled with zeros
void shape_buffer_free(ShapeBuffer *b);

/* picture: where the displayed part of the picture is. The first sample that is displayed is crop_left, crop_top, and there are
 * width * height of them. What gets out of the picture or of the area is not drawn */
typedef struct ShapeTransform {
    VideoRect area, picture;
    int framebuffer_height;
    int crop_left, crop_top, width, height;
} ShapeTransform ;

void shapes_begin(const ShapeTransform *t);
void shapes_draw(const ShapeBuffer *b, const ShapeOptions *options);
void shapes_end(void);

#endif // VIEWER_SHAPES_H
