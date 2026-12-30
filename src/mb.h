//
// Created by gmathix on 3/21/26.
//

#ifndef H264_MB_H
#define H264_MB_H



#include "global.h"
#include "slice.h"

#include "util/formulas.h"


typedef struct I_MbInfo {
    int type;
    int pred_mode;
    int cbp_chroma;
    int cbp_luma;
} I_MbInfo ;
extern const I_MbInfo i_mb_type_info[26];


typedef struct PB_MbInfo {
    int type;
    uint8_t  part_count;
    uint8_t  mb_part_width;
    uint8_t  mb_part_height;
} PB_MbInfo ;
extern const PB_MbInfo p_mb_type_info[5];
extern const PB_MbInfo p_sub_mb_type_info[4];
extern const PB_MbInfo b_mb_type_info[23];
extern const PB_MbInfo b_sub_mb_type_info[13];


extern const int sub_width_c_info[4];
extern const int sub_height_c_info[4];


extern const int QPcTable[52];
extern const int luma_location_diff[4][2];
extern const uint8_t map_4x4[16];

/* 8x8 block the 4x4 block is in (numbered in raster order) */
static always_inline int blk_8x8_of(int blk4x4) {
    return (blk4x4 >> 3) << 1 | (blk4x4 >> 1 & 1);
}

/* where a sub-partition of a 8x8 partition starts, in 4x4 blocks: they are side by side, on top of each other, or both */
static always_inline int sub_part_offset(const PB_MbInfo *info, int sub, int stride) {
    if (info->part_count == 4) return (sub & 1) + (sub >> 1) * stride;
    return sub * (info->mb_part_height == 4 ? stride : 1);
}


extern const int16_t blk_4x4_mb_neighbors        [16][4];
extern const int8_t  blk_4x4_neighbor_idx        [16][4];
extern const int8_t  blk_4x4_neighbor_coords  [16][4][2];

extern const int16_t blk_2x2_mb_neighbors       [4][4];
extern const int8_t  blk_2x2_neighbor_idx       [4][4];
extern const int8_t  blk_2x2_neighbor_coords [4][4][2];


void init_blk_off_tables(Undo264Context *ctx);





typedef struct {
    int cbp_luma;
    int cbp_chroma;

    union {
        struct {
            int16_t luma_4x4_coeffs[16][16]; /* Intra 4x4 */
            int16_t luma_8x8_coeffs[4][64];  /* Intra 8x8 */
            // we need both because 8x8 mode will read into the 4x4 coeffs first, then remap
        };
        struct { /* Intra 16x16 */
            int16_t luma_16x16_DC[16];
            int16_t luma_16x16_AC[16][15];
        };
    };
    int16_t chroma_DC[2][4];
    int16_t chroma_AC[2][4][15];

} MacroblockResiduals ;


/* coded_blocks: bit of a block that has coefficients */
#define CODED_LUMA(blk4x4)         (1u << (blk4x4))                 // raster order
#define CODED_LUMA_8X8(blk8x8)     (0x33u << (((blk8x8) & 1) * 2 + ((blk8x8) >> 1) * 8))
#define CODED_CHROMA_AC_SHIFT(c)   (16 + 4 * (c))                   // c: 0 for Cb, 1 for Cr. 4 blocks, raster order
#define CODED_LUMA_DC              (1u << 24)
#define CODED_CHROMA_DC(c)         (1u << (25 + (c)))

/**
 * What the next macroblocks, the deblocking filter and the picture info need to know about a macroblock. There is one for
 * each macroblock of the picture: keep it small
 */
typedef struct MacroblockMetadata {
    int32_t  mb_type;
    uint32_t coded_blocks;          // bits above. It is coded_block_flag for CABAC (all set for PCM), and tells the deblocking
                                    // filter which blocks have coefficients. With the 8x8 transform, a 8x8 block sets its 4 bits
    uint8_t  QPY;
    uint8_t  QPC[2];
    uint8_t  t_8x8_flag;
    uint8_t  cbp_luma;
    uint8_t  cbp_chroma;
    int8_t   mb_qp_delta;
    uint8_t  mb_skip_flag;
    uint8_t  ref_gt0;               // CABAC: bit list*4 + blk8x8 is set if a ref_idx > 0 was sent for this partition
    uint8_t  intra_chroma_pred_mode;
    uint8_t  intra_modes_right[4];  // modes of the 4x4 blocks that the next macroblocks see: right column, from the top,
    uint8_t  intra_modes_bottom[4]; // and bottom row, from the left. DC_PRED if the macroblock is not I4x4 or I8x8
} MacroblockMetadata ;

/* neighbour that is not available: what the syntax elements infer from it. mb_type is 0, that no IS_xxx() is true for */
extern const MacroblockMetadata unavailable_mb;


/* Small grids that hold a value for each 4x4 block of a macroblock, with the row above and the column on the left, so that the
 * neighbours of a block are always at the same offsets: left is -1, top is -GRID_STRIDE */
#define GRID_STRIDE 8
#define GRID_SIZE   (5 * GRID_STRIDE)
static always_inline int grid_pos(int blk4x4) { return GRID_STRIDE + 1 + (blk4x4 & 3) + (blk4x4 >> 2) * GRID_STRIDE; }


typedef struct Macroblock {
    struct Picture *p_pic;

    uint32_t slice_type;
    int table_idx;
    int mb_type;
    int mbAddr;
    int mb_y, mb_x;
    int mb_width_c;
    int mb_height_c;
    int num_parts;
    int num_sub_parts;

    int has_mb_a, has_mb_b, has_mb_c, has_mb_d;
    int mb_a_off, mb_b_off, mb_c_off, mb_d_off;

    MacroblockMetadata       *meta;       // of this macroblock
    const MacroblockMetadata *left, *top; // of its neighbours, or unavailable_mb
    uint32_t left_blocks, top_blocks;     // CABAC: their coded_blocks, or what is inferred if they are not available

    int32_t mb_qp_delta, QPY, QPC[2];
    int     t_8x8_flag;

    uint8_t intra_modes[16];              // I4x4: of each block in raster order. I8x8: only the first 4
    uint8_t mvd_grid[2][GRID_SIZE][2];    // CABAC: absolute vector differences, up to 255

    MacroblockResiduals residuals;


    union {
        struct {
            I_MbInfo mb_info;
        } i ;
        struct {
            PB_MbInfo mb_info;
            PB_MbInfo sub_mb_info[4];
            uint8_t   ref_idx[2][4];
            int16_t   mvd[2][4][4][2];
        } pb ;
    } u ;
} Macroblock ;


typedef struct {
    bool active;
    int  logWD;
    int  w[2];
    int  o[2];
} Weights ;


static always_inline void derive_pred_weights(Weights weights[3], int refL0, int refL1, Undo264Context *ctx) {
    int mode = ctx->wpred.mode;

    if (mode == WEIGHTS_EXPLICIT) {
        for (int c = 0; c < 3; c++) {
            Weights *p = &weights[c];
            p->logWD  = ctx->wpred.logWD[c];
            p->active = false;
            int ref_idx[2] = {refL0, refL1};
            for (int list = 0; list < 2; list++) {
                if (ref_idx[list] < 0) continue;
                p->w[list] = ctx->wpred.weight[list][ref_idx[list]][c];
                p->o[list] = ctx->wpred.offset[list][ref_idx[list]][c];
                p->active |= p->w[list] != 1 << p->logWD || p->o[list] != 0;
            }
        }
    } else if (mode == WEIGHTS_IMPLICIT && refL0 >= 0 && refL1 >= 0) {
        const int w1 = ctx->wpred.implicit_w1[refL0][refL1];
        for (int c = 0; c < 3; c++) weights[c] = (Weights) { .active = w1 != 32, .logWD = 5, .w = {64 - w1, w1} };
    } else {
        for (int c = 0; c < 3; c++) weights[c].active = false;
    }
}


typedef struct Neighbor {
    int mb_off;
    int8_t idx;
    Coord c;
    bool av;
} Neighbor ;

typedef struct Neighbors {
    Neighbor a, b, c, d;
} Neighbors ;


static always_inline Neighbor derive_a_neighbor_4x4(Macroblock *mb, int blkIdx, const Undo264Context *ctx) {
    Neighbor n = {0};

    n.mb_off = ctx->blk_off.blk_4x4_mb_neighbors[blkIdx][0];
    n.idx    = ctx->blk_off.blk_4x4_neighbor_idx[blkIdx][0];
    n.c      = (Coord){ctx->blk_off.blk_4x4_neighbor_coords[blkIdx][0][1], ctx->blk_off.blk_4x4_neighbor_coords[blkIdx][0][0]};
    n.av     = n.mb_off == 0 || mb->has_mb_a;

    return n;
}
static always_inline Neighbor derive_b_neighbor_4x4(Macroblock *mb, int blkIdx, const Undo264Context *ctx) {
    Neighbor n = {0};

    n.mb_off = ctx->blk_off.blk_4x4_mb_neighbors[blkIdx][1];
    n.idx    = ctx->blk_off.blk_4x4_neighbor_idx[blkIdx][1];
    n.c      = (Coord){ctx->blk_off.blk_4x4_neighbor_coords[blkIdx][1][1], ctx->blk_off.blk_4x4_neighbor_coords[blkIdx][1][0]};
    n.av     = n.mb_off == 0 || mb->has_mb_b;

    return n;
}
static always_inline Neighbor derive_c_neighbor_4x4(Macroblock *mb, int blkIdx, const Undo264Context *ctx) {
    Neighbor n = {0};

    int mb_b_off = ctx->blk_off.blk_4x4_mb_neighbors[blkIdx][1];
    int mb_c_off = ctx->blk_off.blk_4x4_mb_neighbors[blkIdx][2];

    n.mb_off = ctx->blk_off.blk_4x4_mb_neighbors[blkIdx][2];
    n.idx    = ctx->blk_off.blk_4x4_neighbor_idx[blkIdx][2];
    n.c      = (Coord){ctx->blk_off.blk_4x4_neighbor_coords[blkIdx][2][1], ctx->blk_off.blk_4x4_neighbor_coords[blkIdx][2][0]};
    n.av     = (mb_c_off == 0 || mb->has_mb_c || ((mb_b_off == 0 || mb->has_mb_b) && blkIdx!=3 && blkIdx!=7 && blkIdx!=11 && blkIdx!=15))
        && n.idx != -1;
    n.av = (mb_c_off == 0 || (mb_c_off == mb_b_off && mb->has_mb_b) || (mb_c_off == mb_b_off+1 && mb->has_mb_c));

    return n;
}
static always_inline Neighbor derive_d_neighbor_4x4(Macroblock *mb, int blkIdx, const Undo264Context *ctx) {
    Neighbor n = {0};

    int mb_a_off = ctx->blk_off.blk_4x4_mb_neighbors[blkIdx][0];
    int mb_b_off = ctx->blk_off.blk_4x4_mb_neighbors[blkIdx][1];

    n.mb_off = ctx->blk_off.blk_4x4_mb_neighbors[blkIdx][3];
    n.idx    = ctx->blk_off.blk_4x4_neighbor_idx[blkIdx][3];
    n.c      = (Coord){ctx->blk_off.blk_4x4_neighbor_coords[blkIdx][3][1], ctx->blk_off.blk_4x4_neighbor_coords[blkIdx][3][0]};
    n.av     = (mb_a_off == 0 || mb->has_mb_a) && (mb_b_off == 0 || mb->has_mb_b) && (mb_a_off == 0 || mb_b_off == 0 || mb->has_mb_d);

    return n;
}


static always_inline Neighbors derive_neighbors_4x4(Macroblock *mb, int blkIdx, const Undo264Context *ctx) {
    Neighbors n = {0};

    n.a = derive_a_neighbor_4x4(mb, blkIdx, ctx);
    n.b = derive_b_neighbor_4x4(mb, blkIdx, ctx);
    n.c = derive_c_neighbor_4x4(mb, blkIdx, ctx);
    n.d = derive_d_neighbor_4x4(mb, blkIdx, ctx);

    return n;
}


static always_inline Neighbors derive_neighbors_2x2(Macroblock *mb, int blkIdx, const Undo264Context *ctx) {

    Neighbors n = {0};


    n.a.mb_off = ctx->blk_off.blk_2x2_mb_neighbors[blkIdx][0];
    n.b.mb_off = ctx->blk_off.blk_2x2_mb_neighbors[blkIdx][1];
    n.c.mb_off = ctx->blk_off.blk_2x2_mb_neighbors[blkIdx][2];
    n.d.mb_off = ctx->blk_off.blk_2x2_mb_neighbors[blkIdx][3];

    n.a.idx = ctx->blk_off.blk_2x2_neighbor_idx[blkIdx][0];
    n.b.idx = ctx->blk_off.blk_2x2_neighbor_idx[blkIdx][1];
    n.c.idx = ctx->blk_off.blk_2x2_neighbor_idx[blkIdx][2];
    n.d.idx = ctx->blk_off.blk_2x2_neighbor_idx[blkIdx][3];

    n.a.c = (Coord){ctx->blk_off.blk_2x2_neighbor_coords[blkIdx][0][1], ctx->blk_off.blk_2x2_neighbor_coords[blkIdx][0][0]};
    n.b.c = (Coord){ctx->blk_off.blk_2x2_neighbor_coords[blkIdx][1][1], ctx->blk_off.blk_2x2_neighbor_coords[blkIdx][1][0]};
    n.c.c = (Coord){ctx->blk_off.blk_2x2_neighbor_coords[blkIdx][2][1], ctx->blk_off.blk_2x2_neighbor_coords[blkIdx][2][0]};
    n.d.c = (Coord){ctx->blk_off.blk_2x2_neighbor_coords[blkIdx][3][1], ctx->blk_off.blk_2x2_neighbor_coords[blkIdx][3][0]};

    n.a.av = n.a.mb_off == 0 || mb->has_mb_a;
    n.b.av = n.b.mb_off == 0 || mb->has_mb_b;
    n.d.av = n.a.av && n.b.av;
    n.c.av = (n.c.mb_off == 0 || mb->has_mb_c || (n.b.av && blkIdx!=1))
        && n.c.idx != -1;

    return n;
}

/* mb_x and mb_y have to be set. A neighbour is available if it is in the picture and in the slice */
static always_inline void derive_macroblock_neighbors(Macroblock *mb, int first_mb_in_slice, const Undo264Context *ctx) {
    const int width = ctx->mb_width;
    const int first = first_mb_in_slice;
    const int above = mb->mbAddr - width;

    mb->has_mb_a = mb->mb_x > 0 && mb->mbAddr - 1 >= first;
    mb->has_mb_b = above >= first;
    mb->has_mb_c = mb->mb_y > 0 && mb->mb_x + 1 < width && above + 1 >= first;
    mb->has_mb_d = mb->mb_x > 0 && above - 1 >= first;

    mb->mb_a_off = mb->has_mb_a ? -1         : 0;
    mb->mb_b_off = mb->has_mb_b ? -width     : 0;
    mb->mb_c_off = mb->has_mb_c ? -width + 1 : 0;
    mb->mb_d_off = mb->has_mb_d ? -width - 1 : 0;

    mb->meta = &ctx->mb_metadata[mb->mbAddr];
    mb->left = mb->has_mb_a ? mb->meta - 1     : &unavailable_mb;
    mb->top  = mb->has_mb_b ? mb->meta - width : &unavailable_mb;
}

/* mbAddr of a Macroblock before the first one of a slice */
#define NO_MB_ADDR (-2)

static always_inline void reset_mb(Macroblock *mb, int mbAddr, const Undo264Context *ctx) {
    memset(&mb->u, 0, sizeof(mb->u));

    if (mbAddr == mb->mbAddr + 1) {
        if (++mb->mb_x == ctx->mb_width) {
            mb->mb_x = 0;
            mb->mb_y++;
        }
    } else if (mbAddr != mb->mbAddr) {
        mb->mb_y = mbAddr / ctx->mb_width;
        mb->mb_x = mbAddr % ctx->mb_width;
    }
    mb->mbAddr = mbAddr;
    mb->p_pic  = ctx->curr_pic;
}


static always_inline void reset_motion_info(int mbAddr, const Undo264Context *ctx) {
    MbRefs *refs = &ctx->curr_pic->refs[mbAddr];
    memset(ctx->curr_pic->motion_val[mbAddr], 0, 2 * 16 * 2 * sizeof(int16_t));
    memset(refs->idx, -1, sizeof(refs->idx));
    memset(refs->id,   0, sizeof(refs->id));
}


/* mb->QPY has to be set even for PCM macroblocks, because the deblocking filter needs it */
static always_inline void set_mb_qp(Macroblock *mb, bool pcm, PPS *pps) {
    int offsets[2] = {
        pps->chroma_qp_index_offset,
        pps->second_chroma_qp_index_offset
    };

    mb->meta->QPY = pcm ? 0 : mb->QPY;
    for (int c = 0; c < 2; c++) {
        mb->QPC[c]       = QPcTable[_clip3(0, 51, mb->QPY + offsets[c])];
        mb->meta->QPC[c] = pcm ? QPcTable[_clip3(0, 51, offsets[c])] : mb->QPC[c];
    }
}


void decode_i_macroblock(Macroblock *mb, struct Slice *slice, Undo264Context *ctx);
void decode_pb_macroblock(Macroblock *mb, struct Slice *slice, Undo264Context *ctx);

#endif //H264_MB_H