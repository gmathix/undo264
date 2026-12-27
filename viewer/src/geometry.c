#include "geometry.h"

#include <stdlib.h>


void shape_push(ShapeArray *a, float x, float y, float dx, float dy) {
    if (a->count == a->capacity) {
        const int capacity = a->capacity ? 2 * a->capacity : 64;
        Shape *items = realloc(a->items, capacity * sizeof(*items));
        if (!items) return;
        a->items    = items;
        a->capacity = capacity;
    }
    a->items[a->count++] = (Shape) { x, y, dx, dy };
}

void shape_push_line(ShapeArray *a, float x0, float y0, float x1, float y1) {
    shape_push(a, x1, y1, x1 - x0, y1 - y0);
}

void shape_push_outline(ShapeArray *a, float x, float y, float width, float height) {
    const float right = x + width, bottom = y + height;
    shape_push_line(a, x, y, right, y);
    shape_push_line(a, right, y, right, bottom);
    shape_push_line(a, right, bottom, x, bottom);
    shape_push_line(a, x, bottom, x, y);
}
