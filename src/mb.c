//
// Created by gmathix on 3/21/26.
//


#include "mb.h"


#include "cavlc.h"
#include "inter.h"
#include "intra.h"
#include "mvpred.c"


#include "util/sliceutil.h"
#include "util/expgolomb.h"
#include "util/mbutil.h"
#include "util/predutil.h"


/* table 7-11 */
const I_MbInfo i_mb_type_info[26] = {
    /*  0 */ {MB_TYPE_INTRA4x4,   -1,        -1, -1, },
    /*  1 */ {MB_TYPE_INTRA16x16, VERT_PRED,  0,  0, },
    /*  2 */ {MB_TYPE_INTRA16x16, HOR_PRED,   0,  0, },
    /*  3 */ {MB_TYPE_INTRA16x16, DC_PRED,    0,  0, },
    /*  4 */ {MB_TYPE_INTRA16x16, PLANE_PRED, 0,  0, },
    /*  5 */ {MB_TYPE_INTRA16x16, VERT_PRED,  1,  0, },
    /*  6 */ {MB_TYPE_INTRA16x16, HOR_PRED,   1,  0, },
    /*  7 */ {MB_TYPE_INTRA16x16, DC_PRED,    1,  0, },
    /*  8 */ {MB_TYPE_INTRA16x16, PLANE_PRED, 1,  0, },
    /*  9 */ {MB_TYPE_INTRA16x16, VERT_PRED,  2,  0, },
    /* 10 */ {MB_TYPE_INTRA16x16, HOR_PRED,   2,  0, },
    /* 11 */ {MB_TYPE_INTRA16x16, DC_PRED,    2,  0, },
    /* 12 */ {MB_TYPE_INTRA16x16, PLANE_PRED, 2,  0, },
    /* 13 */ {MB_TYPE_INTRA16x16, VERT_PRED,  0, 15, },
    /* 14 */ {MB_TYPE_INTRA16x16, HOR_PRED,   0, 15, },
    /* 15 */ {MB_TYPE_INTRA16x16, DC_PRED,    0, 15, },
    /* 16 */ {MB_TYPE_INTRA16x16, PLANE_PRED, 0, 15, },
    /* 17 */ {MB_TYPE_INTRA16x16, VERT_PRED,  1, 15, },
    /* 18 */ {MB_TYPE_INTRA16x16, HOR_PRED,   1, 15, },
    /* 19 */ {MB_TYPE_INTRA16x16, DC_PRED,    1, 15, },
    /* 20 */ {MB_TYPE_INTRA16x16, PLANE_PRED, 1, 15, },
    /* 21 */ {MB_TYPE_INTRA16x16, VERT_PRED,  2, 15, },
    /* 22 */ {MB_TYPE_INTRA16x16, HOR_PRED,   2, 15, },
    /* 23 */ {MB_TYPE_INTRA16x16, DC_PRED,    2, 15, },
    /* 24 */ {MB_TYPE_INTRA16x16, PLANE_PRED, 2, 15, },
    /* 25 */ {MB_TYPE_INTRA_PCM,  -1,        -1, -1, }
};


/* table 7-13 */
const PB_MbInfo p_mb_type_info[5] = {
    /*  0 */{ MB_TYPE_16x16 | MB_TYPE_P0L0,                               1, 16, 16},
    /*  1 */{ MB_TYPE_16x8  | MB_TYPE_P0L0 | MB_TYPE_P1L0,                2, 16,  8},
    /*  2 */{ MB_TYPE_8x16  | MB_TYPE_P0L0 | MB_TYPE_P1L0,                2,  8, 16},
    /*  3 */{ MB_TYPE_8x8   | MB_TYPE_P0L0 | MB_TYPE_P1L0,                4,  8,  8},
    /*  4 */{ MB_TYPE_8x8   | MB_TYPE_P0L0 | MB_TYPE_P1L0 | MB_TYPE_REF0, 4,  8,  8},
};

/* table 7-17 */
const PB_MbInfo p_sub_mb_type_info[4] = {
    /*  0 */ {SUB_MB_TYPE_8x8 | MB_TYPE_P0L0, 1, 8, 8},
    /*  1 */ {SUB_MB_TYPE_8x4 | MB_TYPE_P0L0, 2, 8, 4},
    /*  2 */ {SUB_MB_TYPE_4x8 | MB_TYPE_P0L0, 2, 4, 8},
    /*  3 */ {SUB_MB_TYPE_4x4 | MB_TYPE_P0L0, 4, 4, 4},
};



/* table 7-14 */
const PB_MbInfo b_mb_type_info[23] = {
    /*  0 */{ MB_TYPE_DIRECT  | MB_TYPE_L0L1,                                              1,  8,  8},
    /*  1 */{ MB_TYPE_16x16   | MB_TYPE_P0L0,                                              1, 16, 16},
    /*  2 */{ MB_TYPE_16x16   | MB_TYPE_P0L1,                                              1, 16, 16},
    /*  3 */{ MB_TYPE_16x16   | MB_TYPE_P0L0 | MB_TYPE_P0L1,                               1, 16, 16},
    /*  4 */{ MB_TYPE_16x8    | MB_TYPE_P0L0 | MB_TYPE_P1L0,                               2, 16,  8},
    /*  5 */{ MB_TYPE_8x16    | MB_TYPE_P0L0 | MB_TYPE_P1L0,                               2,  8, 16},
    /*  6 */{ MB_TYPE_16x8    | MB_TYPE_P0L1 | MB_TYPE_P1L1,                               2, 16,  8},
    /*  7 */{ MB_TYPE_8x16    | MB_TYPE_P0L1 | MB_TYPE_P1L1,                               2,  8, 16},
    /*  8 */{ MB_TYPE_16x8    | MB_TYPE_P0L0 | MB_TYPE_P1L1,                               2, 16,  8},
    /*  9 */{ MB_TYPE_8x16    | MB_TYPE_P0L0 | MB_TYPE_P1L1,                               2,  8, 16},
    /* 10 */{ MB_TYPE_16x8    | MB_TYPE_P0L1 | MB_TYPE_P1L0,                               2, 16,  8},
    /* 11 */{ MB_TYPE_8x16    | MB_TYPE_P0L1 | MB_TYPE_P1L0,                               2,  8, 16},
    /* 12 */{ MB_TYPE_16x8    | MB_TYPE_P0L0 | MB_TYPE_P1L0 | MB_TYPE_P1L1,                2, 16,  8},
    /* 13 */{ MB_TYPE_8x16    | MB_TYPE_P0L0 | MB_TYPE_P1L0 | MB_TYPE_P1L1,                2,  8, 16},
    /* 14 */{ MB_TYPE_16x8    | MB_TYPE_P0L1 | MB_TYPE_P1L0 | MB_TYPE_P1L1,                2, 16,  8},
    /* 15 */{ MB_TYPE_8x16    | MB_TYPE_P0L1 | MB_TYPE_P1L0 | MB_TYPE_P1L1,                2,  8, 16},
    /* 16 */{ MB_TYPE_16x8    | MB_TYPE_P0L0 | MB_TYPE_P0L1 | MB_TYPE_P1L0,                2, 16,  8},
    /* 17 */{ MB_TYPE_8x16    | MB_TYPE_P0L0 | MB_TYPE_P0L1 | MB_TYPE_P1L0,                2,  8, 16},
    /* 18 */{ MB_TYPE_16x8    | MB_TYPE_P0L0 | MB_TYPE_P0L1 | MB_TYPE_P1L1,                2, 16,  8},
    /* 19 */{ MB_TYPE_8x16    | MB_TYPE_P0L0 | MB_TYPE_P0L1 | MB_TYPE_P1L1,                2,  8, 16},
    /* 20 */{ MB_TYPE_16x8    | MB_TYPE_P0L0 | MB_TYPE_P0L1 | MB_TYPE_P1L0 | MB_TYPE_P1L1, 2, 16,  8},
    /* 21 */{ MB_TYPE_8x16    | MB_TYPE_P0L0 | MB_TYPE_P0L1 | MB_TYPE_P1L0 | MB_TYPE_P1L1, 2,  8, 16},
    /* 22 */{ MB_TYPE_8x8     | MB_TYPE_P0L0 | MB_TYPE_P0L1 | MB_TYPE_P1L0 | MB_TYPE_P1L1, 4,  8,  8},
};


/* table 7-18 */
const PB_MbInfo b_sub_mb_type_info[13] = {
    /*  0 */ {SUB_MB_TYPE_DIRECT | SUB_MB_TYPE_8x8 | PRED_DIRECT,    4, 4, 4},
    /*  1 */ {SUB_MB_TYPE_8x8    | MB_TYPE_P0L0,                     1, 8, 8},
    /*  2 */ {SUB_MB_TYPE_8x8    | MB_TYPE_P0L1,                     1, 8, 8},
    /*  3 */ {SUB_MB_TYPE_8x8    | MB_TYPE_P0L0 | MB_TYPE_P0L1,      1, 8, 8},
    /*  4 */ {SUB_MB_TYPE_8x4    | MB_TYPE_P0L0,                     2, 8, 4},
    /*  5 */ {SUB_MB_TYPE_4x8    | MB_TYPE_P0L0,                     2, 4, 8},
    /*  6 */ {SUB_MB_TYPE_8x4    | MB_TYPE_P0L1,                     2, 8, 4},
    /*  7 */ {SUB_MB_TYPE_4x8    | MB_TYPE_P0L1,                     2, 4, 8},
    /*  8 */ {SUB_MB_TYPE_8x4    | MB_TYPE_P0L0 | MB_TYPE_P0L1,      2, 8, 4},
    /*  9 */ {SUB_MB_TYPE_4x8    | MB_TYPE_P0L0 | MB_TYPE_P0L1,      2, 4, 8},
    /* 10 */ {SUB_MB_TYPE_4x4    | MB_TYPE_P0L0,                     4, 4, 4},
    /* 11 */ {SUB_MB_TYPE_4x4    | MB_TYPE_P0L1,                     4, 4, 4},
    /* 12 */ {SUB_MB_TYPE_4x4    | MB_TYPE_P0L0 | MB_TYPE_P0L1,      4, 4, 4},

};


/* table 6-1 */
const int sub_width_c_info[4]  = {
    -1, /* monochrome */
     2, /*   4:2:0    */
     2, /*   4:2:2    */
     1, /*   4:4:4    */
};
const int sub_height_c_info[4] = {-1, 2, 1, 1};


const int QPcTable[52] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,
   10, 11, 12, 13, 14, 15, 16, 17, 18, 19,
   20, 21, 22, 23, 24, 25, 26, 27, 28, 29,
   29, 30, 31, 32, 32, 33, 34, 34, 35, 35,
   36, 36, 37, 37, 37, 38, 38, 38, 39, 39,
   39, 39
};
const uint8_t map_4x4[16] = { // this little fucker is bound to be trapped in L1 forever
     0,  1,  4,  5,
     2,  3,  6,  7,
     8,  9, 12, 13,
    10, 11, 14, 15,
};

/* table 6-2 */
const int luma_location_diff[4][2] = {
    /* N    {xD, yD} */

    /* A */ {-1,  0},
    /* B */ { 0, -1},
    /* C */ {-2, -1},
    /* D */ {-1, -1},
};



// macroblock neighbors for each 4x4 block in 4x4 grid
const int16_t blk_4x4_mb_neighbors[16][4] = {
    //  1 = right macroblock    0 = current macroblock    -1 = A neighbor
    // -2 = C neighbor         -3 = B neighbor            -4 = D neighbor
    // -5 = not available
    // see fig 6-14

    // {left, top, top right, top left}
    {-1, -3, -3, -4},    { 0, -3, -3, -3},    { 0, -3, -3, -3},    { 0, -3, -2, -3},
    {-1,  0,  0, -1},    { 0,  0, -5,  0},    { 0,  0,  0,  0},    { 0,  0, -5,  0},
    {-1,  0,  0, -1},    { 0,  0,  0,  0},    { 0,  0,  0,  0},    { 0,  0, -5,  0},
    {-1,  0,  0, -1},    { 0,  0, -5,  0},    { 0,  0,  0,  0},    { 0,  0, -5,  0}
};


// neighbor 4x4 block index (raster) inside neighbor macroblock
const int8_t blk_4x4_neighbor_idx[16][4] = {
    { 3, 12, 13, 15},    { 0, 13, 14, 12},    { 1, 14, 15, 13},    { 2, 15, 12, 14},
    { 7,  0,  1,  3},    { 4,  1, -1,  0},    { 5,  2,  3,  1},    { 6,  3, -1,  2},
    {11,  4,  5,  7},    { 8,  5,  6,  4},    { 9,  6,  7,  5},    {10,  7, -1,  6},
    {15,  8,  9, 11},    {12,  9, -1,  8},    {13, 10, 11,  9},    {14, 11, -1, 10}
};

// neighbor 4x4 block coords inside neighbor macroblock
const int8_t blk_4x4_neighbor_coords[16][4][2] = {
    // {y,x}
    { { 0,12},{12, 0},{12, 4},{12,12} },   { { 0, 0},{12, 4},{12, 8},{12, 0} },   { { 0, 4},{12, 8},{12,12},{12, 4} },   { { 0, 8},{12,12},{12, 0},{12, 8} },
    { { 4,12},{ 0, 0},{ 0, 4},{ 0,12} },   { { 4, 0},{ 0, 4},{ 0, 8},{ 0, 0} },   { { 4, 4},{ 0, 8},{ 0,12},{ 0, 4} },   { { 4, 8},{ 0,12},{ 0, 0},{ 0, 8} },
    { { 8,12},{ 4, 0},{ 4, 4},{ 4,12} },   { { 8, 0},{ 4, 4},{ 4, 8},{ 4, 0} },   { { 8, 4},{ 4, 8},{ 4,12},{ 4, 4} },   { { 8, 8},{ 4,12},{ 4, 0},{ 4, 8} },
    { {12,12},{ 8, 0},{ 8, 4},{ 8,12} },   { {12, 0},{ 8, 4},{ 8, 8},{ 8, 0} },   { {12, 4},{ 8, 8},{ 8,12},{ 8, 4} },   { {12, 8},{ 8,12},{ 8, 0},{ 8, 8} },
};


// macroblock neighbors for each 4x4 block in 2x2 grid
const int16_t blk_2x2_mb_neighbors[4][4] = {
    {-1, -3, -3, -4},   { 0, -3, -2, -3},
    {-1,  0,  0, -1},   { 0,  0, -5,  0}
};

// neighbor 4x4 block index (raster) inside neighbor macroblock
const int8_t blk_2x2_neighbor_idx[4][4] = {
    { 1,  2,  3,  3},   { 0,  3,  2,  2},
    { 3,  0,  1,  1},   { 2,  1, -1,  0},
};

// neighbor 4x4 block coords inside neighbor macroblock
const int8_t blk_2x2_neighbor_coords[4][4][2] = {
    { {0,4},{4,0},{4,4},{4,4} },   { {0,0},{4,4},{4,0},{4,0} },
    { {4,4},{0,0},{0,4},{0,4} },   { {4,0},{0,4},{0,0},{0,0} }
};





// time for some well-earned shit now

#define WIDTH 16
#define HEIGHT 16
#include "inter_template.c"        // 16x16
#undef HEIGHT
#define HEIGHT 8
#include "inter_template.c"        // 16x8
#undef WIDTH
#define WIDTH 8
#include "inter_template.c"        // 8x8
#include "inter_chroma_template.c"
#undef HEIGHT
#define HEIGHT 16
#include "inter_template.c"        // 8x16
#undef HEIGHT
#define HEIGHT 4
#include "inter_template.c"        // 8x4
#include "inter_chroma_template.c"
#undef WIDTH
#define WIDTH 4
#include "inter_template.c"        // 4x4
#include "inter_chroma_template.c"
#undef HEIGHT
#define HEIGHT 8
#include "inter_template.c"        // 4x8
#include "inter_chroma_template.c"
#undef HEIGHT
#define HEIGHT 2
#include "inter_chroma_template.c" // 4x2
#undef WIDTH
#define WIDTH 2
#include "inter_chroma_template.c" // 2x2
#undef HEIGHT
#define HEIGHT 4
#include "inter_chroma_template.c" // 2x4



#define BLOCK_TYPE3(w, h) BLOCK_ ## w ## x ## h
#define BLOCK_TYPE2(w, h) BLOCK_TYPE3(w, h)


#define DISPATCH_PART_LUMA(func, w, h, ...) \
    switch (((w) << 8) | (h)) { \
        case (16<<8)|16: func ## _16x16(__VA_ARGS__); break; \
        case (16<<8)|8:  func ## _16x8(__VA_ARGS__);  break; \
        case ( 8<<8)|16: func ## _8x16(__VA_ARGS__);  break; \
        case ( 8<<8)|8:  func ## _8x8(__VA_ARGS__);   break; \
        case ( 8<<8)|4:  func ## _8x4(__VA_ARGS__);   break; \
        case ( 4<<8)|8:  func ## _4x8(__VA_ARGS__);   break; \
        case ( 4<<8)|4:  func ## _4x4(__VA_ARGS__);   break; \
    } \

#define DISPATCH_PART_CHROMA(func, w, h, ...) \
    switch (((w) << 8) | (h)) { \
        case ( 8<<8)|8:  func ## _8x8(__VA_ARGS__);   break; \
        case ( 8<<8)|4:  func ## _8x4(__VA_ARGS__);   break; \
        case ( 4<<8)|8:  func ## _4x8(__VA_ARGS__);   break; \
        case ( 4<<8)|4:  func ## _4x4(__VA_ARGS__);   break; \
        case ( 4<<8)|2:  func ## _4x2(__VA_ARGS__);   break; \
        case ( 2<<8)|4:  func ## _2x4(__VA_ARGS__);   break; \
        case ( 2<<8)|2:  func ## _2x2(__VA_ARGS__);   break; \
    } \


const MacroblockMetadata unavailable_mb = {
    .cbp_luma           = 15,
    .mb_skip_flag       = 1,
    .intra_modes_right  = {DC_PRED, DC_PRED, DC_PRED, DC_PRED},
    .intra_modes_bottom = {DC_PRED, DC_PRED, DC_PRED, DC_PRED},
};


void init_blk_off_tables(Undo264Context *ctx) {
    memcpy(ctx->blk_off.blk_4x4_mb_neighbors, blk_4x4_mb_neighbors, sizeof(blk_4x4_mb_neighbors));
    memcpy(ctx->blk_off.blk_4x4_neighbor_idx, blk_4x4_neighbor_idx, sizeof(blk_4x4_neighbor_idx));
    memcpy(ctx->blk_off.blk_4x4_neighbor_coords, blk_4x4_neighbor_coords, sizeof(blk_4x4_neighbor_coords));
    memcpy(ctx->blk_off.blk_2x2_mb_neighbors, blk_2x2_mb_neighbors, sizeof(blk_2x2_mb_neighbors));
    memcpy(ctx->blk_off.blk_2x2_neighbor_idx, blk_2x2_neighbor_idx, sizeof(blk_2x2_neighbor_idx));
    memcpy(ctx->blk_off.blk_2x2_neighbor_coords, blk_2x2_neighbor_coords, sizeof(blk_2x2_neighbor_coords));

    // replace -3 by -mb_width, -2 by -mb_width+1 and -4 by -mb_width-1

    int mb_width = ctx->ps->sps->pic_width_in_mbs;
    for (int i = 0; i < 16; i++) {
        for (int m = 0; m < 4; m++) {
            if      (blk_4x4_mb_neighbors[i][m] == -2) ctx->blk_off.blk_4x4_mb_neighbors[i][m] = -mb_width+1;
            else if (blk_4x4_mb_neighbors[i][m] == -3) ctx->blk_off.blk_4x4_mb_neighbors[i][m] = -mb_width;
            else if (blk_4x4_mb_neighbors[i][m] == -4) ctx->blk_off.blk_4x4_mb_neighbors[i][m] = -mb_width-1;
        }
    }
    for (int i = 0; i < 4; i++) {
        for (int m = 0; m < 4; m++) {
            if      (blk_2x2_mb_neighbors[i][m] == -2) ctx->blk_off.blk_2x2_mb_neighbors[i][m] = -mb_width+1;
            else if (blk_2x2_mb_neighbors[i][m] == -3) ctx->blk_off.blk_2x2_mb_neighbors[i][m] = -mb_width;
            else if (blk_2x2_mb_neighbors[i][m] == -4) ctx->blk_off.blk_2x2_mb_neighbors[i][m] = -mb_width-1;
        }
    }
}




void decode_i_macroblock(Macroblock *mb, Slice *slice, Undo264Context *ctx) {
    int chroma_at = slice->sh->sps->chroma_format_idc;

    if (IS_INTRA4x4(mb->mb_type)) {
        for (int i8x8 = 0; i8x8 < 4; i8x8++) {
            for (int i4x4 = 0; i4x4 < 4; i4x4++) {
                int blkIdx = map_4x4[i8x8*4 + i4x4];
                int pred_mode = mb->intra_modes[blkIdx];
                intra_pred_4x4(mb, blkIdx, pred_mode, ctx);
                if (mb->residuals.cbp_luma & (1 << i8x8)) {
                    ctx->dsp->transform_4x4(mb, blkIdx, ctx);
                }
            }
        }
        if (chroma_at != 0) {
            intra_chroma_pred(mb, ctx);
            ctx->dsp->transform_chroma(mb, ctx);
        }
    } else if (IS_INTRA16x16(mb->mb_type)) {
        intra_pred_16x16(mb, ctx);
        ctx->dsp->transform_16x16(mb, ctx);
        if (chroma_at != 0) {
            intra_chroma_pred(mb, ctx);
            ctx->dsp->transform_chroma(mb, ctx);
        }
    } else if (IS_INTRA8x8(mb->mb_type)) {
        for (int i8x8 = 0; i8x8 < 4; i8x8++) {
            int pred_mode = mb->intra_modes[i8x8];
            intra_pred_8x8(mb, i8x8, pred_mode, ctx);
            if (mb->residuals.cbp_luma & (1 << i8x8)) {
                ctx->dsp->transform_8x8(mb, i8x8, ctx);
            }
        }
        if (chroma_at != 0) {
            intra_chroma_pred(mb, ctx);
            ctx->dsp->transform_chroma(mb, ctx);
        }
    }


    reset_motion_info(mb->mbAddr, ctx);
}





/* inter prediction of the block of w x h pixels that starts at the 4x4 block blk */
static void predict_block(Macroblock *mb, int blk, int w, int h, bool chroma, Undo264Context *ctx) {
    MbRefs *refs = &mb->p_pic->refs[mb->mbAddr];
    int part = blk_8x8_of(blk);

    MotionVector mv[2];
    for (int list = 0; list < 2; list++) {
        int16_t *v = mb->p_pic->motion_val[mb->mbAddr][list][blk];
        mv[list] = (MotionVector) {refs->idx[list][part], v[0], v[1]};
    }
    bool l0 = mv[L0].ref_idx >= 0;
    bool l1 = mv[L1].ref_idx >= 0;

    uint8_t *scratch_buf        = ctx->mc_scratch_buffers[(w * h) / 4 - 1];
    uint8_t *scratch_buf_chroma = ctx->mc_scratch_buffers[(w * h) / 8 - 1];
    int16_t *qpel_pass_buf      = ctx->qpel_pass_buffers[w / 4 - 1];

    if (l0 && l1) {
        uint8_t *temp_bi_buf        = ctx->mc_temp_bi_buffers[(w * h) / 4 - 1];
        uint8_t *temp_bi_buf_chroma = ctx->mc_temp_bi_buffers[(w * h) / 8 - 1];
        derive_pred_weights(mv[L0].ref_idx, mv[L1].ref_idx, true, true, ctx);

        DISPATCH_PART_LUMA(inter_pred_bi, w, h, mb, blk, mv[L0], mv[L1], scratch_buf, temp_bi_buf, qpel_pass_buf, ctx);
        if (chroma) {
            DISPATCH_PART_CHROMA(inter_pred_chroma_bi, w / 2, h / 2, mb, blk, mv[L0], mv[L1], scratch_buf_chroma, temp_bi_buf_chroma, ctx);
        }
    } else {
        int list = l0 ? L0 : L1;
        derive_pred_weights(mv[list].ref_idx, mv[list].ref_idx, l0, l1, ctx);

        DISPATCH_PART_LUMA(inter_pred_single, w, h, mb, blk, mv[list], list, scratch_buf, qpel_pass_buf, ctx);
        if (chroma) {
            DISPATCH_PART_CHROMA(inter_pred_chroma_single, w / 2, h / 2, mb, blk, mv[list], list, scratch_buf_chroma, ctx);
        }
    }
}

static void predict_direct_8x8(Macroblock *mb, int part, bool chroma, Undo264Context *ctx) {
    if (ctx->current_slice->sh->sps->direct_8x8_inference_flag) {
        predict_block(mb, map_4x4[4*part], 8, 8, chroma, ctx);
    } else {
        for (int sub = 0; sub < 4; sub++) predict_block(mb, map_4x4[4*part + sub], 4, 4, chroma, ctx);
    }
}

/* motion, then prediction */
static void predict_inter_mb(Macroblock *mb, bool chroma, Undo264Context *ctx) {
    int type = mb->mb_type;

    if (IS_16x16(type)) {
        derive_16x16_mv(mb, ctx);
        predict_block(mb, 0, 16, 16, chroma, ctx);
    } else if (IS_SKIP(type) || IS_DIRECT(type)) {
        bool same_motion = true;
        if (IS_B_SLICE(mb->slice_type)) same_motion = derive_direct_mb_mv(mb, ctx);
        else                            derive_p_skip_mv(mb, ctx);

        if (same_motion) {
            predict_block(mb, 0, 16, 16, chroma, ctx);
        } else {
            for (int part = 0; part < 4; part++) predict_direct_8x8(mb, part, chroma, ctx);
        }
    } else if (IS_16x8(type)) {
        derive_two_parts_mv(mb, ctx);
        predict_block(mb, 0, 16, 8, chroma, ctx);
        predict_block(mb, 8, 16, 8, chroma, ctx);
    } else if (IS_8x16(type)) {
        derive_two_parts_mv(mb, ctx);
        predict_block(mb, 0, 8, 16, chroma, ctx);
        predict_block(mb, 2, 8, 16, chroma, ctx);
    } else {
        derive_8x8_mv(mb, ctx);
        for (int part = 0; part < 4; part++) {
            PB_MbInfo *info = &mb->u.pb.sub_mb_info[part];
            if (IS_SUB_DIRECT(info->type)) {
                predict_direct_8x8(mb, part, chroma, ctx);
                continue;
            }
            for (int sub = 0; sub < info->part_count; sub++) {
                predict_block(mb, map_4x4[4*part] + sub_part_offset(info, sub, 4), info->mb_part_width, info->mb_part_height, chroma, ctx);
            }
        }
    }
}


void decode_pb_macroblock(Macroblock *mb, Slice *slice, Undo264Context *ctx) {
    if (IS_INTRA(mb->mb_type)) {
        decode_i_macroblock(mb, slice, ctx);
        return;
    }

    bool chroma = slice->sh->sps->chroma_format_idc != 0;
    predict_inter_mb(mb, chroma, ctx);
    if (IS_SKIP(mb->mb_type)) return;

    /* the blocks without coefficients are done already */
    uint32_t coded = mb->meta->coded_blocks;
    if (mb->t_8x8_flag) {
        for (int i = 0; i < 4; i++) {
            if (coded & CODED_LUMA_8X8(i)) ctx->dsp->transform_8x8(mb, i, ctx);
        }
    } else if (mb->residuals.cbp_luma) {
        for (int blk = 0; blk < 16; blk++) {
            if (coded & CODED_LUMA(blk)) ctx->dsp->transform_4x4(mb, blk, ctx);
        }
    }
    if (chroma && mb->residuals.cbp_chroma) ctx->dsp->transform_chroma(mb, ctx);
}
