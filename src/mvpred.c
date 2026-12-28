//
// Created by gmathix on 5/1/26.
//


#include "global.h"
#include "mb.h"
#include "picture.h"
#include "dpb.h"
#include "util/mbutil.h"




enum {
    REF_UNUSED      = -1, // list not used or macroblock is intra
    REF_UNAVAILABLE = -2,
};

typedef struct Mv {
    int16_t x, y;
} Mv ;

typedef struct Motion {
    Mv  mv;
    int ref;
} Motion ;

/* c is the top left one if the top right one is not available */
typedef struct MotionNeighbors {
    Motion a, b, c;
} MotionNeighbors ;


static always_inline Mv load_mv(int16_t src[2]) {
    return (Mv) {src[0], src[1]};
}
static always_inline bool is_zero_mv(Mv mv) {
    return (mv.x | mv.y) == 0;
}
static always_inline Mv add_mvd(Mv mv, int16_t mvd[2]) {
    return (Mv) {mv.x + mvd[0], mv.y + mvd[1]};
}
static always_inline Motion motion_of(Picture *pic, int mbAddr, int list, int blk4x4) {
    return (Motion) {
        .mv  = load_mv(pic->motion_val[mbAddr][list][blk4x4]),
        .ref = pic->refs[mbAddr].idx[list][blk_8x8_of(blk4x4)]
    };
}


/* 8.4.1.3 */
static always_inline Mv predict_median(MotionNeighbors *n, int ref) {
    /* only the left one is available */
    if (n->b.ref == REF_UNAVAILABLE && n->c.ref == REF_UNAVAILABLE && n->a.ref != REF_UNAVAILABLE) return n->a.mv;

    int a = n->a.ref == ref;
    int b = n->b.ref == ref;
    int c = n->c.ref == ref;
    if (a + b + c == 1) return a ? n->a.mv : b ? n->b.mv : n->c.mv;

    return (Mv) {
        .x = _median(n->a.mv.x, n->b.mv.x, n->c.mv.x),
        .y = _median(n->a.mv.y, n->b.mv.y, n->c.mv.y)
    };
}




/* ==================== WHOLE MACROBLOCKS (16x16 or P_Skip) ===================== */

static always_inline MotionNeighbors mb_motion_neighbors(Macroblock *mb, int list, Undo264Context *ctx) {
    Picture *pic = ctx->curr_pic;
    int mb_addr_b = mb->mbAddr - ctx->mb_width;
    Motion unavailable = {{0, 0}, REF_UNAVAILABLE};

    return (MotionNeighbors) {
        .a = mb->has_mb_a ? motion_of(pic, mb->mbAddr - 1, list, 3) : unavailable,
        .b = mb->has_mb_b ? motion_of(pic, mb_addr_b, list, 12) : unavailable,
        .c = mb->has_mb_c ? motion_of(pic, mb_addr_b + 1, list, 12)
           : mb->has_mb_d ? motion_of(pic, mb_addr_b - 1, list, 15) : unavailable, // fallback to top-left neighbor if C is unavailable
    };
}

static always_inline void set_mb_ref(MbRefs *refs, int list, int idx, Undo264Context *ctx) {
    for (int i = 0; i < 4; i++) {
        refs->idx[list][i] = idx;
        refs->id[list][i]  = ctx->slice_refs.id[list][1+idx];
    }
}

static always_inline void set_mb_motion(Macroblock *mb, int list, Mv mv, int idx, Undo264Context *ctx) {
    int16_t (*dst)[2] = ctx->curr_pic->motion_val[mb->mbAddr][list];
    for (int i = 0; i < 16; i++) {
        dst[i][0] = mv.x;
        dst[i][1] = mv.y;
    }
    set_mb_ref(&ctx->curr_pic->refs[mb->mbAddr], list, idx, ctx);
}

/* 8.4.1.1 */
static void derive_p_skip_mv(Macroblock *mb, Undo264Context *ctx) {
    MotionNeighbors n = mb_motion_neighbors(mb, L0, ctx);
    Mv mv = {0, 0};

    if (mb->has_mb_a && mb->has_mb_b &&
        !(n.a.ref == 0 && is_zero_mv(n.a.mv)) &&
        !(n.b.ref == 0 && is_zero_mv(n.b.mv))) {
        mv = predict_median(&n, 0);
    }
    set_mb_motion(mb, L0, mv, 0, ctx);
    set_mb_motion(mb, L1, (Mv) {0, 0}, REF_UNUSED, ctx);
}

static void derive_16x16_mv(Macroblock *mb, Undo264Context *ctx) {
    for (int list = 0; list < 2; list++) {
        if (mb->mb_type & (list == L0 ? MB_TYPE_P0L0 : MB_TYPE_P0L1)) {
            int ref = mb->u.pb.ref_idx[list][0];
            MotionNeighbors n = mb_motion_neighbors(mb, list, ctx);
            Mv median         = predict_median(&n, ref);
            Mv final          = add_mvd(median, mb->u.pb.mvd[list][0][0]);
            set_mb_motion(mb, list, final, ref, ctx);
        } else {
            set_mb_motion(mb, list, (Mv) {0, 0}, REF_UNUSED, ctx);
        }
    }
}




/* ==================== DIRECT ==================== */

/* this decoder does not support MBAFF and field pictures and is not intended to,
 * so this greatly simplifies the colocated motion vector derivation as the colocated picture has identical
 * geometry.
 */
typedef struct Colocated {
    MbRefs *refs;
    int16_t (*mv)[16][2]; // [list][blk4x4]
} Colocated ;

static always_inline Colocated get_colocated(Macroblock *mb, Undo264Context *ctx) {
    Picture *pic = dpb_get_ref(ctx, L1, 0);
    return (Colocated) {
        .refs = &pic->refs[mb->mbAddr],
        .mv   = pic->motion_val[mb->mbAddr]
    };
}

static always_inline Motion colocated_motion(Colocated *col, int blk4x4, int *id) {
    int part = blk_8x8_of(blk4x4);
    int list = col->refs->idx[L0][part] >= 0 ? L0 : L1;
    *id = col->refs->id[list][part];
    return (Motion) {
        .mv  = load_mv(col->mv[list][blk4x4]),
        .ref = col->refs->idx[list][part]
    };
}


typedef struct DirectMotion {
    int8_t ref[2][4]; // [list][blk8x8]
    Mv     mv[2][16]; // [list][blk4x4]
} DirectMotion ;

#define MIN(a, b) (a < b ? a : b)
/* parts: 8x8 partitions that are needed, a bit for each */
static void derive_spatial_direct(Macroblock *mb, unsigned parts, bool inference, DirectMotion *out, Undo264Context *ctx) {
    /* the references and the predictions are the same in the whole macroblock */
    int ref[2];
    Mv  mv[2] = {{0, 0}, {0, 0}};
    MotionNeighbors n[2];
    for (int list = 0; list < 2; list++) {
        n[list] = mb_motion_neighbors(mb, list, ctx);
        unsigned a = n[list].a.ref;
        unsigned b = n[list].b.ref;
        unsigned c = n[list].c.ref;
        int lowest = (int) MIN(a, MIN(b, c));
        ref[list] = lowest >= 0 ? lowest : REF_UNUSED;
    }

    Colocated col = get_colocated(mb, ctx);
    bool check_col = false;
    if (ref[L0] < 0 && ref[L1] < 0) {
        ref[L0] = ref[L1] = 0;
    } else {
        for (int list = 0; list < 2; list++) {
            if (ref[list] >= 0) mv[list] = predict_median(&n[list], ref[list]);
            check_col |= ref[list] == 0 && !is_zero_mv(mv[list]);
        }
        check_col = check_col && pic_is_short_term_in(ctx->dpb->refs[L1][1+0], ctx->curr_pic->view_idx);
    }

    for (int part = 0; part < 4; part++) {
        if (!(parts >> part & 1)) continue;
        out->ref[L0][part] = ref[L0];
        out->ref[L1][part] = ref[L1];

        for (int sub = 0; sub < 4; sub++) {
            int blk = map_4x4[4*part + sub];
            bool col_zero = false;
            if (check_col) {
                int id;
                Motion m = colocated_motion(&col, inference ? map_4x4[5*part] : blk, &id);
                col_zero = m.ref == 0 && m.mv.x >= -1 && m.mv.x <= 1 && m.mv.y >= -1 && m.mv.y <= 1;
            }
            for (int list = 0; list < 2; list++) {
                out->mv[list][blk] = col_zero && ref[list] == 0 ? (Mv) {0, 0} : mv[list];
            }
        }
    }
}

static void derive_temporal_direct(Macroblock *mb, unsigned parts, bool inference, DirectMotion *out, Undo264Context *ctx) {
    Colocated col = get_colocated(mb, ctx);

    for (int part = 0; part < 4; part++) {
        if (!(parts >> part & 1)) continue;

        for (int sub = 0; sub < 4; sub++) {
            int blk = map_4x4[4*part + sub];
            int id;
            Motion m = colocated_motion(&col, inference ? map_4x4[5*part] : blk, &id);

            int ref = m.ref < 0 ? 0 : ctx->slice_refs.l0_idx[id];
            dpb_get_ref(ctx, L0, ref); // only to trigger an error if the picture is missing in the list

            int scale = ctx->slice_refs.temporal_scale[ref];
            Mv mv0 = {(int16_t)((scale * m.mv.x + 128) >> 8), (int16_t)((scale * m.mv.y + 128) >> 8)};
            out->mv[L0][blk]   = mv0;
            out->mv[L1][blk]   = (Mv) {mv0.x - m.mv.x, mv0.y - m.mv.y};
            out->ref[L0][part] = ref;
            out->ref[L1][part] = 0;
        }
    }
}

static always_inline void derive_direct(Macroblock *mb, unsigned parts, DirectMotion *out, Undo264Context *ctx) {
    SliceHeader *sh = ctx->current_slice->sh;
    bool inference = sh->sps->direct_8x8_inference_flag;
    if (sh->direct_spatial_mv_pred_flag) derive_spatial_direct(mb, parts, inference, out, ctx);
    else                                 derive_temporal_direct(mb, parts, inference, out, ctx);
}

/* returns whether all the blocks have the same motion */
static bool derive_direct_mb_mv(Macroblock *mb, Undo264Context *ctx) {
    DirectMotion m;
    derive_direct(mb, 0xF, &m, ctx);

    MbRefs *refs = &ctx->curr_pic->refs[mb->mbAddr];
    memcpy(ctx->curr_pic->motion_val[mb->mbAddr], m.mv, sizeof(m.mv));
    memcpy(refs->idx, m.ref, sizeof(m.ref));
    for (int i = 0; i < 4; i++) {
        refs->id[L0][i] = ctx->slice_refs.id[L0][1+m.ref[L0][i]];
        refs->id[L1][i] = ctx->slice_refs.id[L1][1+m.ref[L1][i]];
    }

    /* each value is the same as the next one */
    return !memcmp(&m.mv[L0][0], &m.mv[L0][1], 15 * sizeof(Mv)) &&
           !memcmp(&m.mv[L1][0], &m.mv[L1][1], 15 * sizeof(Mv)) &&
           !memcmp(&m.ref[L0][0], &m.ref[L0][1], 3) &&
           !memcmp(&m.ref[L1][0], &m.ref[L1][1], 3);
}




/* ==================== PARTITIONS ===================== */

typedef struct MotionGrid {
    Mv     mv [GRID_SIZE];
    int8_t ref[GRID_SIZE];
} MotionGrid ;

static void load_motion_grid(MotionGrid *grid, Macroblock *mb, int list, Undo264Context *ctx) {
    Picture *pic = ctx->curr_pic;
    int mb_addr_b = mb->mbAddr - ctx->mb_width;

    memset(grid->ref, REF_UNAVAILABLE, sizeof(grid->ref));
    memset(grid->mv, 0, sizeof(grid->mv));

    if (mb->has_mb_b) {
        int8_t *ref = pic->refs[mb_addr_b].idx[list];
        memcpy(&grid->mv[1], pic->motion_val[mb_addr_b][list][12], 4 * sizeof(Mv));
        grid->ref[1] = grid->ref[2] = ref[2];
        grid->ref[3] = grid->ref[4] = ref[3];
    }
    if (mb->has_mb_c) {
        grid->mv [5] = load_mv(pic->motion_val[mb_addr_b+1][list][12]);
        grid->ref[5] = pic->refs[mb_addr_b+1].idx[list][2];
    }
    if (mb->has_mb_d) {
        grid->mv [0] = load_mv(pic->motion_val[mb_addr_b-1][list][15]);
        grid->ref[0] = pic->refs[mb_addr_b-1].idx[list][3];
    }
    if (mb->has_mb_a) {
        for (int y = 0; y < 4; y++) {
            grid->mv [(y+1) * GRID_STRIDE] = load_mv(pic->motion_val[mb->mbAddr-1][list][4*y + 3]);
            grid->ref[(y+1) * GRID_STRIDE] = pic->refs[mb->mbAddr-1].idx[list][(y & 2) + 1];
        }
    }
}

static void save_motion_grid(MotionGrid *grid, Macroblock *mb, int list, Undo264Context *ctx) {
    MbRefs *refs = &ctx->curr_pic->refs[mb->mbAddr];
    for (int y = 0; y < 4; y++) {
        memcpy(ctx->curr_pic->motion_val[mb->mbAddr][list][4*y], &grid->mv[grid_pos(4*y)], 4 * sizeof(Mv));
    }
    for (int i = 0; i < 4; i++) {
        int ref = grid->ref[grid_pos(map_4x4[4*i])];
        refs->idx[list][i] = ref;
        refs->id [list][i] = ctx->slice_refs.id[list][1+ref];
    }
}

/* motion of the partition of w x h blocks that starts at pos */
static always_inline void set_motion(MotionGrid *grid, int pos, int w, int h, Mv mv, int ref) {
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            grid->mv [pos + x] = mv;
            grid->ref[pos + x] = ref;
        }
        pos += GRID_STRIDE;
    }
}

static always_inline MotionNeighbors grid_neighbors(MotionGrid *grid, int pos, int w) {
    int top = pos - GRID_STRIDE;
    int c   = grid->ref[top + w] != REF_UNAVAILABLE ? top + w : top - 1; // fallback to top-left neighbor if top-right is unavailable
    return (MotionNeighbors) {
        .a = {grid->mv[pos-1], grid->ref[pos-1]},
        .b = {grid->mv[top],   grid->ref[top]},
        .c = {grid->mv[c],     grid->ref[c]},
    };
}

/* 16x8 and 8x16: a partition first looks at the neighbor that it is likely to move with */
static void derive_two_parts_mv(Macroblock *mb, Undo264Context *ctx) {
    bool is_16x8 = IS_16x8(mb->mb_type);
    int w = is_16x8 ? 4 : 2;
    int h = is_16x8 ? 2 : 4;

    for (int list = 0; list < 2; list++) {
        if (!(mb->mb_type & (list == L0 ? MB_TYPE_L0 : MB_TYPE_L1))) {
            set_mb_motion(mb, list, (Mv) {0, 0}, REF_UNUSED, ctx);
            continue;
        }

        MotionGrid grid;
        load_motion_grid(&grid, mb, list, ctx);
        for (int part = 0; part < 2; part++) {
            int pos = grid_pos(part * (is_16x8 ? 8 : 2));
            if (!(mb->mb_type & (MB_TYPE_P0L0 << (2*list + part)))) {
                set_motion(&grid, pos, w, h, (Mv) {0, 0}, REF_UNUSED);
                continue;
            }

            int ref = mb->u.pb.ref_idx[list][part];
            MotionNeighbors n = grid_neighbors(&grid, pos, w);
            Motion *likely = is_16x8 ? (part == 0 ? &n.b : &n.a)
                                     : (part == 0 ? &n.a : &n.c);
            Mv mv = likely->ref == ref ? likely->mv : predict_median(&n, ref);
            set_motion(&grid, pos, w, h, add_mvd(mv, mb->u.pb.mvd[list][part][0]), ref);
        }
        save_motion_grid(&grid, mb, list, ctx);
    }
}

static void derive_8x8_mv(Macroblock *mb, Undo264Context *ctx) {
    unsigned direct_parts = 0;
    int types = 0;
    for (int part = 0; part < 4; part++) {
        types |= mb->u.pb.sub_mb_info[part].type;
        if (IS_SUB_DIRECT(mb->u.pb.sub_mb_info[part].type)) direct_parts |= 1u << part;
    }

    DirectMotion direct;
    if (direct_parts) derive_direct(mb, direct_parts, &direct, ctx);

    for (int list = 0; list < 2; list++) {
        int uses_list = list == L0 ? MB_TYPE_P0L0 : MB_TYPE_P0L1;
        if (!direct_parts && !(types & uses_list)) {
            set_mb_motion(mb, list, (Mv) {0, 0}, REF_UNUSED, ctx);
            continue;
        }

        MotionGrid grid;
        load_motion_grid(&grid, mb, list, ctx);
        for (int part = 0; part < 4; part++) {
            PB_MbInfo *info = &mb->u.pb.sub_mb_info[part];
            int blk = map_4x4[4*part];
            int pos = grid_pos(blk);

            if (IS_SUB_DIRECT(info->type)) {
                for (int sub = 0; sub < 4; sub++) {
                    int b = map_4x4[4*part + sub];
                    set_motion(&grid, grid_pos(b), 1, 1, direct.mv[list][b], direct.ref[list][part]);
                }
            } else if (info->type & uses_list) {
                int ref = mb->u.pb.ref_idx[list][part];
                int w = info->mb_part_width  >> 2;
                int h = info->mb_part_height >> 2;
                for (int sub = 0; sub < info->part_count; sub++) {
                    int p = pos + sub_part_offset(info, sub, GRID_STRIDE);
                    MotionNeighbors n = grid_neighbors(&grid, p, w);
                    set_motion(&grid, p, w, h, add_mvd(predict_median(&n, ref), mb->u.pb.mvd[list][part][sub]), ref);
                }
            } else {
                set_motion(&grid, pos, 2, 2, (Mv) {0, 0}, REF_UNUSED);
            }
        }
        save_motion_grid(&grid, mb, list, ctx);
    }
}


// removed the beer comment to make this look more professional