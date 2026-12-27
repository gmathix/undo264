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

/* text on one line, on the middle of the row */
void widget_text(const char *text, Colour colour);

/* a box with some text in the middle of an area, that lets the mouse go through. title is above, in the given colour */
void widget_message(float x, float y, float width, float height, const char *title, Colour title_colour, const char *text);

#endif // VIEWER_WIDGETS_H
