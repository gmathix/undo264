#ifndef VIEWER_STYLE_H
#define VIEWER_STYLE_H

/* The look of the GUI: colours, sizes, font. All of it is in style.c, and nothing else is there.
 * gui.c says what there is in the window and what it does, widgets.c draws what ImGui does not have. */

/* 0xRRGGBB */
typedef unsigned Colour;

typedef struct Style {
    /* colours */
    Colour window;           // menus, transport bar
    Colour popup;
    Colour control, control_hovered, control_active;   // buttons, combos
    Colour border;
    Colour text, text_dim;
    Colour accent;           // what is on, selected, or played
    Colour warning;
    Colour error;
    Colour viewport;         // around the picture
    Colour timeline, timeline_decoded;

    /* sizes, in points: they are scaled with the interface */
    const char *font_path;   // a .ttf file, NULL for the font of ImGui
    float font_size;
    float padding_x, padding_y;             // inside of the controls
    float spacing_x, spacing_y;             // between them
    float bar_padding_x, bar_padding_y;     // around the transport bar
    float rounding;
    float border_width;
    float icon_size;
    float timeline_height, timeline_grab_radius;
    float message_padding;
    float speed_width;                      // of the speed menu
    float shift_width;                      // of the slider for the shift between the views
} Style ;

extern const Style style;

/* gives the colours and the sizes to ImGui, whose context must exist. Can be called again when the scale changes */
void style_apply(float scale);

/* a size of style in the coordinates of ImGui */
float style_scaled(float size);

#endif // VIEWER_STYLE_H
