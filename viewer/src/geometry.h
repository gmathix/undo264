#ifndef VIEWER_GEOMETRY_H
#define VIEWER_GEOMETRY_H

/* Rectangles, and lists of lines or boxes to draw over the picture */

#include <stdbool.h>

/* in pixels of the framebuffer, y going down from its top */
typedef struct VideoRect {
    int x, y, width, height;
} VideoRect ;

/* In samples of the coded picture, before cropping. Either:
 *   a line from (x - dx, y - dy) to (x, y), whose end can have a head
 *   a filled box from (x, y) to (x + dx, y + dy) */
typedef struct Shape {
    float x, y, dx, dy;
} Shape ;

typedef struct ShapeArray {
    Shape *items;
    int count, capacity;
} ShapeArray ;

/* does nothing if out of memory. An array starts filled with zeros, and items is freed by its owner */
void shape_push(ShapeArray *a, float x, float y, float dx, float dy);
void shape_push_line(ShapeArray *a, float x0, float y0, float x1, float y1);
void shape_push_outline(ShapeArray *a, float x, float y, float width, float height);  // four lines

#endif // VIEWER_GEOMETRY_H
