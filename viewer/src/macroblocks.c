#include "macroblocks.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>


bool mb_is_intra(const Undo264PictureInfo *info, int mb) {
    return info->mb_type[mb] >= UNDO264_MB_I4x4 && info->mb_type[mb] <= UNDO264_MB_PCM;
}

bool mb_is_inter(const Undo264PictureInfo *info, int mb) {
    return info->mb_type[mb] >= UNDO264_MB_SKIP;
}


/* ---------------------------------------------------------------------------------------------------------------
 * Partitions
 * --------------------------------------------------------------------------------------------------------------- */

/* do two 4x4 blocks (raster order) have the same prediction? */
static bool same_motion(const Undo264PictureInfo *info, int mb, int a, int b) {
    const int a8 = (a >> 3) * 2 + (a >> 1 & 1), b8 = (b >> 3) * 2 + (b >> 1 & 1);
    if (info->pred_lists[mb][a8] != info->pred_lists[mb][b8]) return false;
    for (int l = 0; l < 2; l++) {
        if (!(info->pred_lists[mb][a8] >> l & 1)) continue;
        if (info->ref_idx[mb][l][a8] != info->ref_idx[mb][l][b8]) return false;
        if (memcmp(info->mv[mb][l][a], info->mv[mb][l][b], sizeof(info->mv[mb][l][a]))) return false;
    }
    return true;
}

static bool is_uniform(const Undo264PictureInfo *info, int mb) {
    for (int b = 1; b < 16; b++) {
        if (!same_motion(info, mb, 0, b)) return false;
    }
    return true;
}

/* Undo264SubMbType of an 8x8 block, direct ones being given the shape they turn out to have */
static int sub_mb_shape(const Undo264PictureInfo *info, int mb, int blk8) {
    if (info->sub_mb_type[mb][blk8] >= UNDO264_SUB_MB_8x8) return info->sub_mb_type[mb][blk8];

    const int first = (blk8 >> 1) * 8 + (blk8 & 1) * 2;
    const bool top    = same_motion(info, mb, first, first + 1), bottom = same_motion(info, mb, first + 4, first + 5);
    const bool left   = same_motion(info, mb, first, first + 4), right  = same_motion(info, mb, first + 1, first + 5);
    if (top && bottom && left) return UNDO264_SUB_MB_8x8;
    if (top && bottom)         return UNDO264_SUB_MB_8x4;
    if (left && right)         return UNDO264_SUB_MB_4x8;
    return UNDO264_SUB_MB_4x4;
}

/* cuts a block in partitions of the same size. Returns the new number of partitions */
static int split(Partition *partitions, int count, int x, int y, int size, int width, int height) {
    for (int dy = 0; dy < size; dy += height) {
        for (int dx = 0; dx < size; dx += width) {
            partitions[count] = (Partition) { x + dx, y + dy, width, height, count };
            count++;
        }
    }
    return count;
}

int mb_partitions(const Undo264PictureInfo *info, int mb, Partition partitions[MB_MAX_PARTITIONS]) {
    static const int sub_width[]  = { 0, 8, 8, 4, 4 };  // by Undo264SubMbType
    static const int sub_height[] = { 0, 8, 4, 8, 4 };

    switch (info->mb_type[mb]) {
        case UNDO264_MB_NONE:  return 0;
        case UNDO264_MB_I4x4:  return split(partitions, 0, 0, 0, 16, 4, 4);
        case UNDO264_MB_I8x8:  return split(partitions, 0, 0, 0, 16, 8, 8);
        case UNDO264_MB_16x8:  return split(partitions, 0, 0, 0, 16, 16, 8);
        case UNDO264_MB_8x16:  return split(partitions, 0, 0, 0, 16, 8, 16);
        case UNDO264_MB_SKIP:
        case UNDO264_MB_DIRECT:
            if (is_uniform(info, mb)) break;
            /* fall through */
        case UNDO264_MB_8x8: {
            int count = 0;
            for (int b = 0; b < 4; b++) {
                const int shape = sub_mb_shape(info, mb, b);
                count = split(partitions, count, (b & 1) * 8, (b >> 1) * 8, 8, sub_width[shape], sub_height[shape]);
            }
            return count;
        }
        default: break;
    }
    return split(partitions, 0, 0, 0, 16, 16, 16);
}

unsigned mb_kinds(const Undo264PictureInfo *info, int mb) {
    static const unsigned sub_kinds[] = { 0, MB_KIND_SUB_8x8, MB_KIND_SUB_8x4, MB_KIND_SUB_4x8, MB_KIND_SUB_4x4 };

    switch (info->mb_type[mb]) {
        case UNDO264_MB_I4x4:   return MB_KIND_I4x4;
        case UNDO264_MB_I8x8:   return MB_KIND_I8x8;
        case UNDO264_MB_I16x16:
        case UNDO264_MB_PCM:    return MB_KIND_I16x16;
        case UNDO264_MB_SKIP:   return MB_KIND_SKIP;
        case UNDO264_MB_DIRECT: return MB_KIND_DIRECT;
        case UNDO264_MB_16x16:  return MB_KIND_P16x16;
        case UNDO264_MB_16x8:
        case UNDO264_MB_8x16:   return MB_KIND_P16x8;
        case UNDO264_MB_8x8: {
            unsigned kinds = 0;
            for (int b = 0; b < 4; b++) kinds |= sub_kinds[sub_mb_shape(info, mb, b)];
            return kinds;
        }
        default: return 0;
    }
}

bool mb_motion(const Undo264PictureInfo *info, int mb, const Partition *partition, int list, Motion *motion) {
    const int blk8 = (partition->y >> 3) * 2 + (partition->x >> 3);
    const int blk4 = (partition->y >> 2) * 4 + (partition->x >> 2);
    if (!mb_is_inter(info, mb) || !(info->pred_lists[mb][blk8] >> list & 1)) return false;
    *motion = (Motion) {
        .mv      = { info->mv[mb][list][blk4][0], info->mv[mb][list][blk4][1] },
        .ref_idx = info->ref_idx[mb][list][blk8],
        .ref     = undo264_block_ref(info, mb, list, blk8),
    };
    return true;
}

void mb_intra_direction(const Undo264PictureInfo *info, int mb, const Partition *partition, float *dx, float *dy) {
    /* I4x4 and I8x8. The first two are the same for I16x16, whose other modes (DC and plane) have no direction */
    static const float directions[9][2] = {
        { 0, 1 }, { 1, 0 }, { 0, 0 }, { -1, 1 }, { 1, 1 }, { 0.5f, 1 }, { 1, 0.5f }, { -0.5f, 1 }, { 1, -0.5f },
    };
    const int type = info->mb_type[mb], mode = info->intra_modes[mb][partition->index];
    *dx = *dy = 0;
    if (!mb_is_intra(info, mb) || type == UNDO264_MB_PCM || mode < 0 || mode > (type == UNDO264_MB_I16x16 ? 1 : 8)) return;
    const float length = hypotf(directions[mode][0], directions[mode][1]);
    if (length > 0) {
        *dx = directions[mode][0] / length;
        *dy = directions[mode][1] / length;
    }
}


/* ---------------------------------------------------------------------------------------------------------------
 * Names
 * --------------------------------------------------------------------------------------------------------------- */

static const char *name_in(const char *const *names, int count, int i) {
    return i >= 0 && i < count ? names[i] : "?";
}

const char *mb_type_name(int mb_type) {
    static const char *const names[] = {
        "Intra 4x4", "Intra 8x8", "Intra 16x16", "PCM", "Skip", "Direct 16x16", "Inter 16x16", "Inter 16x8", "Inter 8x16", "Inter 8x8",
    };
    return mb_type == UNDO264_MB_NONE ? "Missing" : name_in(names, 10, mb_type);
}

const char *mb_luma_mode_name(const Undo264PictureInfo *info, int mb, const Partition *partition) {
    static const char *const names[] = {
        "Vertical", "Horizontal", "DC", "Diagonal down left", "Diagonal down right", "Vertical right", "Horizontal down",
        "Vertical left", "Horizontal up",
    };
    static const char *const names_16x16[] = { "Vertical", "Horizontal", "DC", "Plane" };
    const int mode = info->intra_modes[mb][partition->index];
    if (info->mb_type[mb] == UNDO264_MB_PCM) return "none (PCM)";
    return info->mb_type[mb] == UNDO264_MB_I16x16 ? name_in(names_16x16, 4, mode) : name_in(names, 9, mode);
}

const char *mb_chroma_mode_name(int mode) {
    static const char *const names[] = { "DC", "Horizontal", "Vertical", "Plane" };
    return name_in(names, 4, mode);
}

const char *slice_type_name(int slice_type) {
    static const char *const names[] = { "P", "B", "I", "SP", "SI" };
    return name_in(names, 5, slice_type);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Whole picture
 * --------------------------------------------------------------------------------------------------------------- */

void picture_vectors(const Undo264PictureInfo *info, const MBRect *region, ShapeArray lists[2]) {
    const MBRect all = { 0, 0, info->width_mbs, info->height_mbs };
    if (!region) region = &all;

    for (int y = region->y; y < region->y + region->height; y++) {
        for (int x = region->x; x < region->x + region->width; x++) {
            Partition partitions[MB_MAX_PARTITIONS];
            const int mb = y * info->width_mbs + x;
            const int count = mb_is_inter(info, mb) ? mb_partitions(info, mb, partitions) : 0;
            for (int i = 0; i < count; i++) {
                const Partition *p = &partitions[i];
                for (int l = 0; l < 2; l++) {
                    Motion m;
                    if (!mb_motion(info, mb, p, l, &m) || (m.mv[0] == 0 && m.mv[1] == 0)) continue;
                    shape_push(&lists[l], (float)(x * 16 + p->x) + (float)p->width / 2, (float)(y * 16 + p->y) + (float)p->height / 2,
                               -(float)m.mv[0] / 4, -(float)m.mv[1] / 4);
                }
            }
        }
    }
}

void picture_directions(const Undo264PictureInfo *info, const MBRect *region, float length, ShapeArray *lines) {
    const MBRect all = { 0, 0, info->width_mbs, info->height_mbs };
    if (!region) region = &all;

    for (int y = region->y; y < region->y + region->height; y++) {
        for (int x = region->x; x < region->x + region->width; x++) {
            Partition partitions[MB_MAX_PARTITIONS];
            const int mb = y * info->width_mbs + x;
            const int count = mb_is_intra(info, mb) ? mb_partitions(info, mb, partitions) : 0;
            for (int i = 0; i < count; i++) {
                const Partition *p = &partitions[i];
                float dx, dy;
                mb_intra_direction(info, mb, p, &dx, &dy);
                dx *= length;
                dy *= length;
                shape_push(lines, (float)(x * 16 + p->x) + (float)p->width / 2 + dx, (float)(y * 16 + p->y) + (float)p->height / 2 + dy, dx, dy);
            }
        }
    }
}

/* the edges between the cells of a grid that have different values: horizontal runs first, then vertical ones. With border, also
 * those between the cells that are not 0 and the outside */
static void push_edges(const int *cells, int width, int height, int size, bool border, ShapeArray *lines) {
#define CELL(x, y) ((x) >= 0 && (y) >= 0 && (x) < width && (y) < height ? cells[(y) * width + (x)] : 0)
    const int margin = border ? 0 : 1;
    for (int y = margin; y <= height - margin; y++) {
        for (int x = 0, start = 0; x <= width; x++) {
            if (x < width && CELL(x, y - 1) != CELL(x, y)) continue;
            if (x > start) shape_push_line(lines, (float)(start * size), (float)(y * size), (float)(x * size), (float)(y * size));
            start = x + 1;
        }
    }
    for (int x = margin; x <= width - margin; x++) {
        for (int y = 0, start = 0; y <= height; y++) {
            if (y < height && CELL(x - 1, y) != CELL(x, y)) continue;
            if (y > start) shape_push_line(lines, (float)(x * size), (float)(start * size), (float)(x * size), (float)(y * size));
            start = y + 1;
        }
    }
#undef CELL
}

void picture_slice_edges(const Undo264PictureInfo *info, ShapeArray *lines) {
    const int mbs = info->width_mbs * info->height_mbs;
    int *slices = malloc(mbs * sizeof(*slices));
    if (!slices) return;
    for (int mb = 0; mb < mbs; mb++) slices[mb] = info->mb_type[mb] == UNDO264_MB_NONE ? -1 : info->slice_idx[mb];
    push_edges(slices, info->width_mbs, info->height_mbs, 16, false, lines);
    free(slices);
}

void picture_highlight(const Undo264PictureInfo *info, unsigned kinds, Undo264PictureRef ref, ShapeArray *outline, ShapeArray *others) {
    const int width = 2 * info->width_mbs, height = 2 * info->height_mbs;
    int *cells = calloc((size_t)width * height, sizeof(*cells));  // 8x8 blocks. 1: highlighted
    if (!cells) return;

    for (int mb = 0; mb < info->width_mbs * info->height_mbs; mb++) {
        if (kinds && !(mb_kinds(info, mb) & kinds)) continue;
        for (int b = 0; b < 4; b++) {
            const int x = mb % info->width_mbs * 2 + (b & 1), y = mb / info->width_mbs * 2 + (b >> 1);
            cells[y * width + x] = ref.decode_idx < 0 || same_ref(undo264_block_ref(info, mb, 0, b), ref)
                                                      || same_ref(undo264_block_ref(info, mb, 1, b), ref);
        }
    }

    push_edges(cells, width, height, 8, true, outline);
    for (int y = 0; y < height; y++) {
        for (int x = 0, start = 0; x <= width; x++) {
            if (x < width && !cells[y * width + x]) continue;
            if (x > start) shape_push(others, (float)(start * 8), (float)(y * 8), (float)((x - start) * 8), 8);
            start = x + 1;
        }
    }
    free(cells);
}

int picture_used_refs(const Undo264PictureInfo *info, Undo264PictureRef *refs, int max) {
    unsigned (*used)[2] = calloc(info->num_slices, sizeof(*used));  // per slice and list, bit i: ref_idx i is used
    if (!used) return 0;
    for (int mb = 0; mb < info->width_mbs * info->height_mbs; mb++) {
        if (!mb_is_inter(info, mb)) continue;
        for (int l = 0; l < 2; l++) {
            for (int b = 0; b < 4; b++) {
                if (info->ref_idx[mb][l][b] >= 0) used[info->slice_idx[mb]][l] |= 1u << info->ref_idx[mb][l][b];
            }
        }
    }

    int count = 0;
    for (int s = 0; s < info->num_slices; s++) {
        for (int i = 0; i < 2 * UNDO264_MAX_REFS; i++) {
            const int l = i / UNDO264_MAX_REFS, ref_idx = i % UNDO264_MAX_REFS;
            const Undo264PictureRef ref = info->slices[s].ref_list[l][ref_idx];
            if (!(used[s][l] >> ref_idx & 1) || ref.decode_idx < 0) continue;
            int known = 0;
            while (known < count && !same_ref(refs[known], ref)) known++;
            if (known == count && count < max) refs[count++] = ref;
        }
    }
    free(used);
    return count;
}

bool picture_has_ref(const Undo264PictureInfo *info, int view_idx, Undo264PictureRef ref) {
    if (ref.decode_idx < 0) return false;
    for (int i = 0; i < info->dpb_size && view_idx == ref.view_idx; i++) {
        if (info->dpb[i].decode_idx == ref.decode_idx) return true;
    }
    for (int s = 0; s < info->num_slices; s++) {
        const Undo264SliceInfo *slice = &info->slices[s];
        for (int l = 0; l < 2; l++) {
            for (int i = 0; i < slice->num_ref_idx_active[l]; i++) {
                if (same_ref(slice->ref_list[l][i], ref)) return true;
            }
        }
    }
    return false;
}
