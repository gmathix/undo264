#ifndef VIEWER_STYLE_H
#define VIEWER_STYLE_H

/* The look of the GUI: colours, sizes, font. All of it is in style.c, and nothing else is there.
 * gui*.c say what there is in the window and what it does, widgets.c draws what ImGui does not have, and overlays.c what goes over
 * the picture. */

#include <stdbool.h>

/* 0xRRGGBB */
typedef unsigned Colour;

typedef struct Style {
    const char *name;        // of the theme

    /* colours */
    Colour window;           // menus, bars, docks
    Colour popup;
    Colour title;            // of the docks and the windows that are not on top
    Colour row;              // one row of the tables out of two
    Colour control, control_hovered, control_active;   // buttons, combos
    Colour border;
    Colour text, text_dim;
    Colour accent;           // what is on, selected, or played
    Colour accent_text;      // over it
    Colour warning;
    Colour error;
    Colour viewport;         // around the picture
    Colour timeline, timeline_decoded;

    Colour intra, inter, skipped;                      // badges of the macroblock types
    Colour badge_text;
    Colour map_background, map_block, map_border, map_selected, map_direction;       // partitions of a macroblock
    Colour ref_cell, ref_empty, ref_used;              // reference pictures: used is the colour of the text
    Colour ref_l0, ref_l1, ref_slot;                   // the ones of the selected partition
    Colour ref_selected, ref_selected_text;            // the one whose blocks are highlighted

    /* over the picture: the same ones in every theme. direction: of the intra modes, that are not motion vectors */
    Colour grid, slices, l0, l1, direction, hovered, selected, outline, highlight, peek;
    float  grid_alpha, dim_alpha;                      // dim: what is not highlighted
    float  selected_alpha, partition_alpha, selected_partition_alpha, outline_alpha;

    /* sizes, in points: they are scaled with the interface */
    const char *font_path;   // a .ttf file, NULL for the font of ImGui
    float font_size;
    float padding_x, padding_y;             // inside of the controls
    float cell_padding_x, cell_padding_y;   // inside of the tables
    float spacing_x, spacing_y;             // between the controls
    float bar_padding_x, bar_padding_y;     // around the bars and the docks
    float section_spacing;                  // above the titles
    float rounding;
    float border_width;
    float icon_size;
    float timeline_height, timeline_grab_radius;
    float message_padding;
    float speed_width;                      // of the speed menu
    float shift_width;                      // of the slider for the shift between the views
    float log_width;                        // of the slider for the length of the vectors
    float left_dock_width, right_dock_width;
    float map_size;
    float badge_padding;
    float check_padding;                    // above and below the text of the check boxes, that gives their size
    float dialog_width, dialog_height;      // of the windows that are not docked, when they open

    /* lines over the picture */
    float grid_width, slices_width, vector_width, marker_width, partition_width;
    float selected_vector_width, selected_vector_outline;    // the vectors of the selected macroblock are thicker
    float dot_size;                         // for the vectors that are 0
    float head_visible;                     // the vectors that are shorter than this have no head
} Style ;

extern Style style;          // of the current theme

/* the themes, by number */
int         style_num_themes(void);
const char *style_theme_name(int theme);
/* style_apply() must be called after it. Returns false if there is no theme with this name */
bool        style_set_theme(const char *name);

/* gives the colours and the sizes to ImGui, whose context must exist. Can be called again when the scale changes */
void style_apply(float scale);

/* a size of style in the coordinates of ImGui */
float style_scaled(float size);

#endif // VIEWER_STYLE_H
