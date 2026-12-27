#ifndef VIEWER_INSPECTOR_H
#define VIEWER_INSPECTOR_H

/* What is being inspected: a picture, the macroblocks and the partition that are selected in it, what is highlighted.
 * The choices are kept from one picture to the next. It knows nothing about the player, the window, nor how it is drawn.
 *
 * The coordinates are in samples of the coded picture: those of the displayed one, plus crop_left and crop_top. */

#include "macroblocks.h"
#include "player.h"

enum { INSPECTOR_MAX_USED_REFS = 64 };

typedef struct Inspector {
    /* to read only. picture and info are NULL if there is nothing to inspect */
    const Undo264Picture     *picture;
    const Undo264PictureInfo *info;
    int crop_left, crop_top;
    int num_used_refs;                       // pictures it is really predicted from
    Undo264PictureRef used_refs[INSPECTOR_MAX_USED_REFS];

    int       hovered_mb;                    // -1 if there is none, like the other ones
    int       mb;                            // the selected one, or the first one of the selection
    MBRect    selection;                     // if mb is not -1
    int       num_partitions;                // of mb, 0 if several macroblocks are selected
    Partition partitions[MB_MAX_PARTITIONS];
    int       partition;                     // the selected one, -1 for all of them

    unsigned  kinds;                         // of the macroblocks to highlight (MB_KIND_...), 0 for none
    Undo264PictureRef highlighted_ref;       // the blocks that are predicted from it are highlighted, see inspector_active_ref().
                                             // decode_idx -1: none

    unsigned  changes;                       // counts them, but for hovered_mb

    /* private */
    int  drag_x, drag_y;                     // macroblock the selection started from, -1 if it is not being dragged
    bool drag_partition;                     // it was already selected: a click selects one of its partitions
} Inspector ;

void inspector_init(Inspector *ins);         // also to forget everything
/* The pictures have to stay valid until the next call. Both are NULL if there is no picture */
void inspector_set_picture(Inspector *ins, const Undo264Picture *picture, const Undo264PictureInfo *info);

int  inspector_mb_at(const Inspector *ins, double x, double y);  // -1 out of the displayed part of the picture
void inspector_hover(Inspector *ins, double x, double y);

/* mouse button pressed, moved while it is down, released: selects a macroblock, a rectangle of them, or a partition of the one
 * that is already selected. Out of the picture, a press clears the selection */
void inspector_press(Inspector *ins, double x, double y);
void inspector_drag(Inspector *ins, double x, double y);
void inspector_release(Inspector *ins, double x, double y);

void inspector_clear_selection(Inspector *ins);
void inspector_select_partition(Inspector *ins, int partition);
void inspector_set_kinds(Inspector *ins, unsigned kinds);
void inspector_toggle_ref(Inspector *ins, Undo264PictureRef ref);     // highlights it, or stops if it already is
void inspector_highlight_ref(Inspector *ins, Undo264PictureRef ref);
/* highlighted_ref if the picture has it among its references. It is kept for the next pictures if it does not: decode_idx is -1 */
Undo264PictureRef inspector_active_ref(const Inspector *ins);

/* the partition whose details are shown: the selected one, or the first one. NULL if there is not exactly one macroblock */
const Partition *inspector_partition(const Inspector *ins);
/* and its motion. False if it does not use this list */
bool inspector_motion(const Inspector *ins, int list, Motion *motion);
/* the slice whose reference lists are shown: the one of mb, or the first one that has some. NULL without a picture */
const Undo264SliceInfo *inspector_slice(const Inspector *ins);

#endif // VIEWER_INSPECTOR_H
