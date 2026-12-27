#ifndef VIEWER_MACROBLOCKS_H
#define VIEWER_MACROBLOCKS_H

/* What the inspector shows, computed from the info that undo264 gives about a picture. mb is always a macroblock address */

#include <stdbool.h>

#include "geometry.h"
#include "undo264.h"

enum { MB_MAX_PARTITIONS = 16 };

/* a block of a macroblock with its own prediction, in samples inside of the macroblock */
typedef struct Partition {
    int x, y, width, height;
    int index;               // in intra_modes, if the macroblock is intra
} Partition ;

/* in macroblocks */
typedef struct MBRect {
    int x, y, width, height;
} MBRect ;

/* kinds of macroblocks. One whose sub-macroblocks have several shapes is of several kinds */
enum {
    MB_KIND_I16x16  = 1 << 0,        // PCM too
    MB_KIND_I8x8    = 1 << 1,
    MB_KIND_I4x4    = 1 << 2,
    MB_KIND_P16x16  = 1 << 3,
    MB_KIND_P16x8   = 1 << 4,        // 8x16 too
    MB_KIND_SKIP    = 1 << 5,
    MB_KIND_DIRECT  = 1 << 6,
    MB_KIND_SUB_8x8 = 1 << 7,        // shapes of the sub-macroblocks
    MB_KIND_SUB_8x4 = 1 << 8,
    MB_KIND_SUB_4x8 = 1 << 9,
    MB_KIND_SUB_4x4 = 1 << 10,

    MB_KINDS_INTRA  = MB_KIND_I16x16 | MB_KIND_I8x8 | MB_KIND_I4x4,
    MB_KINDS_SUB    = MB_KIND_SUB_8x8 | MB_KIND_SUB_8x4 | MB_KIND_SUB_4x8 | MB_KIND_SUB_4x4,
    MB_KINDS_INTER  = MB_KIND_P16x16 | MB_KIND_P16x8 | MB_KIND_SKIP | MB_KIND_DIRECT | MB_KINDS_SUB,
};

bool mb_is_intra(const Undo264PictureInfo *info, int mb);
bool mb_is_inter(const Undo264PictureInfo *info, int mb);  // both are false if the macroblock is missing
unsigned mb_kinds(const Undo264PictureInfo *info, int mb);

/* Returns their number, 0 if the macroblock is missing. What the stream does not tell (direct prediction and B_Skip) is found
 * from the motion: the biggest blocks that have a single one */
int mb_partitions(const Undo264PictureInfo *info, int mb, Partition partitions[MB_MAX_PARTITIONS]);

/* motion of an inter partition with list 0 or 1. False if it does not use this list */
typedef struct Motion {
    int mv[2];               // quarter samples
    int ref_idx;
    Undo264PictureRef ref;
} Motion ;
bool mb_motion(const Undo264PictureInfo *info, int mb, const Partition *partition, int list, Motion *motion);

/* where the prediction of an intra partition comes from: unit vector, y going down. 0, 0 if it has no direction */
void mb_intra_direction(const Undo264PictureInfo *info, int mb, const Partition *partition, float *dx, float *dy);

/* names. Static strings */
const char *mb_type_name(int mb_type);
const char *mb_luma_mode_name(const Undo264PictureInfo *info, int mb, const Partition *partition);
const char *mb_chroma_mode_name(int mode);
const char *slice_type_name(int slice_type);

static inline bool same_ref(Undo264PictureRef a, Undo264PictureRef b) {
    return a.decode_idx == b.decode_idx && a.view_idx == b.view_idx;
}


/* Geometry of a whole picture. The shapes are added to the arrays */

/* the motion of the macroblocks of a region (of all of them if it is NULL): one line per partition and per list, from the block of
 * the reference it points to, to the partition. The ones that do not move have none */
void picture_vectors(const Undo264PictureInfo *info, const MBRect *region, ShapeArray lists[2]);

/* the directions of the intra modes in a region: one line per partition, as long as given, from its middle to where the prediction
 * goes. It has no length for the modes that have no direction */
void picture_directions(const Undo264PictureInfo *info, const MBRect *region, float length, ShapeArray *lines);

/* the edges between macroblocks of different slices */
void picture_slice_edges(const Undo264PictureInfo *info, ShapeArray *lines);

/* the macroblocks of some kinds (of all of them if it is 0), or only their blocks that are predicted from a picture if
 * ref.decode_idx is not -1. outline is around them, and the boxes of others cover the rest of the picture */
void picture_highlight(const Undo264PictureInfo *info, unsigned kinds, Undo264PictureRef ref, ShapeArray *outline, ShapeArray *others);

/* the pictures that at least one block is predicted from. Returns their number, at most max */
int picture_used_refs(const Undo264PictureInfo *info, Undo264PictureRef *refs, int max);

/* whether a picture is in the DPB or in the reference lists of another one, of the view view_idx */
bool picture_has_ref(const Undo264PictureInfo *info, int view_idx, Undo264PictureRef ref);

#endif // VIEWER_MACROBLOCKS_H
