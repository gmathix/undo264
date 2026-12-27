#ifndef VIEWER_WIDGETS_H
#define VIEWER_WIDGETS_H

/* Controls that ImGui does not have, drawn with the colours and the sizes of style.h.
 * They know nothing about the viewer: values in, clicks out. */

#include <stdbool.h>

#include "style.h"

typedef enum Icon {
    ICON_PLAY,
    ICON_PAUSE,
    ICON_STEP_BACK,
    ICON_STEP_FORWARD,
} Icon ;

/* true when it is clicked. With repeat, also regularly as long as it is held down, and *held tells it was not the first
 * time. held can be NULL */
bool widget_icon_button(const char *id, Icon icon, const char *tooltip, bool repeat, bool *held);

typedef enum TimelineEvent {
    TIMELINE_NONE,
    TIMELINE_DRAGGED,        // *value was changed, the mouse button is still down
    TIMELINE_RELEASED,       // *value is final
} TimelineEvent ;

/* a slider from 0 to last, that takes the given width. The part from decoded_from to decoded_to has another colour */
TimelineEvent widget_timeline(const char *id, float width, int *value, int last, int decoded_from, int decoded_to);

/* a button that stays down as long as something is on. True when it is clicked */
bool widget_toggle(const char *label, const char *tooltip, bool on);

/* a title above a group of controls, with space before it if there is something above */
void widget_section(const char *title);

/* text in a rounded box */
void widget_badge(const char *text, Colour background, Colour text_colour);

/* a square with a sample of a colour, then a label. For legends */
void widget_legend(const char *label, Colour colour);

typedef enum CellEvent {
    CELL_NONE,
    CELL_CLICKED,
    CELL_DOUBLE_CLICKED,     // comes after a CELL_CLICKED
} CellEvent ;

/* text in a coloured box, that takes all the width. An empty text can not be clicked */
CellEvent widget_cell(const char *id, const char *text, Colour background, Colour text_colour);

/* a square cut in blocks. true if one of them is clicked, and *selected is its number. -1: none is selected */
typedef struct MapBlock {
    float x, y, width, height;     // fractions of the square
    bool  has_direction;
    float dx, dy;                  // unit vector drawn from the middle of the block, or a dot if it is 0, 0
} MapBlock ;
bool widget_block_map(const char *id, float size, const MapBlock *blocks, int count, int *selected);

/* text on one line, on the middle of the row */
void widget_text(const char *text, Colour colour);

/* a window that is not docked, in the middle of the main one when it opens for the first time. With fit, it has the size of its
 * content. Like igBegin(): igEnd() must be called whatever it returns */
bool widget_begin_dialog(const char *title, bool *open, bool fit);

/* a box with some text in the middle of an area, that lets the mouse go through. title is above, in the given colour */
void widget_message(float x, float y, float width, float height, const char *title, Colour title_colour, const char *text);

#endif // VIEWER_WIDGETS_H
