//
// Created by gmathix on 5/12/26.
//




/* Optimization history on branch perf-2
 *
 * Commit 77263061:
 * - The bS of the 32 edges of a macroblock are 2 masks : the blocks with coefficients (coded_blocks, shifted),
 *   and those with a different motion, that a new kernel compares 4 at a time (scalar version and SSE4).
 *   No more copies of the vectors, refs and coeffs in caches.
 * - The motion is not looked at when all the edges have coeffs, the crossed comparison of the lists only when one
 *   finds a difference, and the QPs only for the edges that are filtered. An edge with no bS or with alpha or beta 0
 *   does not reach the kernels.
 * - The filters get the tc0 of the 4 blocks in 32 bits instead of the index of a 212 kb table.
 * - No dummy macroblock anymore (ctx->scratchMb)
 * - A macroblock of a P slice next to one of a B slice (in the same picture) now compares both lists : L1 was ignored,
 *   but no stream of the conformance suites shows it.
 *
 *
 * Commit 452f34a6:
 * - Decode one row of macroblocks behind the decoding instead of everything after the slice.
 *   The samples, vectors and metadata are still in the L2 cache when they are filtered ; it stays one row behind
 *   because intra prediction needs unfiltered sample.
 *   About 12% fewer last-level cache misses, but about 1% fewer cycles, which is within the noise of a busy machine.
 */


#include "loopfilter.h"


#include "dpb.h"
#include "dsp_init.h"
#include "mb.h"

#include "util/mbutil.h"
static const uint8_t alpha_table[52] = {
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   4,   4,   5,   6,   7,   8,   9,  10,  12,  13,
     15,  17,  20,  22,  25,  28,  32,  36,  40,  45,  50,  56,  63,
     71,  80,  90, 101, 113, 127, 144, 162, 182, 203, 226, 255, 255,
};

static const uint8_t beta_table[52] = {
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
     0,  0,  0,  2,  2,  2,  3,  3,  3,  3,  4,  4,  4,
     6,  6,  7,  7,  8,  8,  9,  9, 10, 10, 11, 11, 12,
    12, 13, 13, 14, 14, 15, 15, 16, 16, 17, 17, 18, 18,
};

/* [indexA][bS-1] */
static const uint8_t tc0_table[52][3] = {
    { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0},
    { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0},
    { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  0}, { 0,  0,  1},
    { 0,  0,  1}, { 0,  0,  1}, { 0,  0,  1}, { 0,  1,  1}, { 0,  1,  1}, { 1,  1,  1},
    { 1,  1,  1}, { 1,  1,  1}, { 1,  1,  1}, { 1,  1,  2}, { 1,  1,  2}, { 1,  1,  2},
    { 1,  1,  2}, { 1,  2,  3}, { 1,  2,  3}, { 2,  2,  3}, { 2,  2,  4}, { 2,  3,  4},
    { 2,  3,  4}, { 3,  3,  5}, { 3,  4,  6}, { 3,  4,  6}, { 4,  5,  7}, { 4,  5,  8},
    { 4,  6,  9}, { 5,  7, 10}, { 6,  8, 11}, { 6,  8, 13}, { 7, 10, 14}, { 8, 11, 16},
    { 9, 12, 18}, {10, 13, 20}, {11, 15, 23}, {13, 17, 25},
};



/* for a plane, between two macroblocks or inside of one */
typedef struct {
    int alpha;
    int beta;    // nothing can be filtered if one of them is 0
    const uint8_t *tc0; // for bS 1, 2 and 3
} Thresholds ;

typedef struct {
    Thresholds plane[3];
} EdgeThresholds ;


static always_inline Thresholds thresholds_of(int qp0, int qp1, SliceHeader *sh) {
    int qp     = (qp0 + qp1 + 1) >> 1;
    int indexA = _clip3(0, 51, qp + sh->slice_alpha_c0_offset_div2 * 2);
    int indexB = _clip3(0, 51, qp + sh->slice_beta_offset_div2 * 2);
    return (Thresholds) {
        .alpha = alpha_table[indexA],
        .beta  = beta_table[indexB],
        .tc0   = tc0_table[indexA]
    };
}

static void derive_thresholds(EdgeThresholds *t, MacroblockMetadata *mb, MacroblockMetadata *other, SliceHeader *sh) {
    t->plane[0] = thresholds_of(mb->QPY,    other->QPY,    sh);
    t->plane[1] = thresholds_of(mb->QPC[0], other->QPC[0], sh);
    t->plane[2] = thresholds_of(mb->QPC[1], other->QPC[1], sh);
}


/* 4 bits, one per block along an edge -> 4 bytes */
static const uint32_t bits_to_bytes[16] = {
    0x00000000, 0x000000FF, 0x0000FF00, 0x0000FFFF, 0x00FF0000, 0x00FF00FF, 0x00FFFF00, 0x00FFFFFF,
    0xFF000000, 0xFF0000FF, 0xFF00FF00, 0xFF00FFFF, 0xFFFF0000, 0xFFFF00FF, 0xFFFFFF00, 0xFFFFFFFF,
};


typedef struct {
    unsigned bS1; // bits of the blocks where bS is 1
    unsigned bS2; // where it is 2
} EdgeStrength ;

static always_inline uint32_t edge_tc0(Thresholds *t, EdgeStrength s) {
    uint32_t bS1 = bits_to_bytes[s.bS1];
    uint32_t bS2 = bits_to_bytes[s.bS2];
    return ~(bS1 | bS2) | (bS1 & t->tc0[0] * 0x01010101u) | (bS2 & t->tc0[1] * 0x01010101u);
}

/* bits x, x+4, x+8 and x+12 of a mask of 4x4 blocks */
static always_inline unsigned mask_column(uint32_t mask, int x) {
    return ((mask >> x & 0x1111) * 0x1248 >> 12) & 15;
}
static always_inline unsigned mask_row(uint32_t mask, int y) {
    return mask >> (4*y) & 15;
}


#define VERTICAL   0
#define HORIZONTAL 1

/* replaces the old scratchMb that used to sit in Undo264Context */
typedef struct {
    uint8_t *luma, *cb, *cr;
    int widthY, widthC;
    DSPContext *dsp;
} DeblockedMb ;

static always_inline void filter_strong(DeblockedMb *mb, int direction, EdgeThresholds *t) {
    DSPContext *dsp = mb->dsp;
    Thresholds *y   = &t->plane[0],
               *cb  = &t->plane[1],
               *cr  = &t->plane[2];

    void (*deblock)(uint8_t *dst, int stride, int alpha, int beta);
    if (y->alpha && y->beta) {
        deblock = direction == VERTICAL ? dsp->deblock_edge_strong_luma_v : dsp->deblock_edge_strong_luma_h;
        deblock(mb->luma, mb->widthY, y->alpha, y->beta);
    }
    if (cb->alpha && cb->beta) {
        deblock = direction == VERTICAL ? dsp->deblock_edge_strong_chroma_v : dsp->deblock_edge_strong_chroma_h;
        deblock(mb->cb, mb->widthC, cb->alpha, cb->beta);
    }
    if (cr->alpha && cr->beta) {
        deblock = direction == VERTICAL ? dsp->deblock_edge_strong_chroma_v : dsp->deblock_edge_strong_chroma_h;
        deblock(mb->cr, mb->widthC, cr->alpha, cr->beta);
    }
}

/* pos: luma position of the edge in the macroblock */
static always_inline void filter_weak(DeblockedMb *mb, int direction, int pos, EdgeThresholds *t, uint32_t tc0[3]) {
    DSPContext *dsp = mb->dsp;
    Thresholds *y = &t->plane[0], *cb = &t->plane[1], *cr = &t->plane[2];
    int posY = direction == VERTICAL ? pos : pos * mb->widthY;
    int posC = direction == VERTICAL ? pos/2 : pos/2 * mb->widthC;

    void (*deblock)(uint8_t *dst, int stride, int alpha, int beta, uint32_t tc0);
    if (y->alpha && y->beta) {
        deblock = direction == VERTICAL ? dsp->deblock_edge_weak_luma_v : dsp->deblock_edge_weak_luma_h;
        deblock(mb->luma + posY, mb->widthY, y->alpha, y->beta, tc0[0]);
    }
    if (pos & 4) return;
    if (cb->alpha && cb->beta) {
        deblock = direction == VERTICAL ? dsp->deblock_edge_weak_chroma_v : dsp->deblock_edge_weak_chroma_h;
        deblock(mb->cb + posC, mb->widthC, cb->alpha, cb->beta, tc0[1]);
    }
    if (cr->alpha && cr->beta) {
        deblock = direction == VERTICAL ? dsp->deblock_edge_weak_chroma_v : dsp->deblock_edge_weak_chroma_h;
        deblock(mb->cr + posC, mb->widthC, cr->alpha, cr->beta, tc0[2]);
    }
}


/* the 4 edges of a macroblock in one direction */
static always_inline void filter_edges_intra(DeblockedMb *mb, int direction, bool t_8x8, EdgeThresholds *border, EdgeThresholds *in) {
    if (border) filter_strong(mb, direction, border);

    uint32_t tc0[3];
    for (int i = 0; i < 3; i++) tc0[i] = in->plane[i].tc0[2] * 0x01010101u;
    for (int edge = 1; edge < 4; edge++) {
        if (!(edge & 1 && t_8x8)) filter_weak(mb, direction, 4*edge, in, tc0);
    }
}

static always_inline void filter_edges_inter(DeblockedMb *mb, int direction, uint32_t bS1, uint32_t bS2, bool strong_border,
                                             EdgeThresholds *border, EdgeThresholds *in) {
    for (int edge = 0; edge < 4; edge++) {
        EdgeThresholds *t = edge == 0 ? border : in;
        if (edge == 0 && strong_border) {
            filter_strong(mb, direction, border);
            continue;
        }

        EdgeStrength s = direction == VERTICAL
            ? (EdgeStrength) { mask_column(bS1, edge), mask_column(bS2, edge) }
            : (EdgeStrength) { mask_row(bS1, edge), mask_row(bS2, edge) };
        if ((s.bS1 | s.bS2) == 0) continue;

        uint32_t tc0[3];
        for (int i = 0; i < 3; i++) tc0[i] = edge_tc0(&t->plane[i], s);
        filter_weak(mb, direction, 4*edge, t, tc0);
    }
}


static void deblock_macroblock(Picture *pic, SliceHeader *sh, int mb_x, int mb_y, Undo264Context *ctx) {
    int width  = ctx->mb_width;
    int mbAddr = mb_y * width + mb_x;
    MacroblockMetadata *meta = &ctx->mb_metadata[mbAddr];

    int  first       = sh->disable_deblocking_filter_idc == 2 ? (int)sh->first_mb : 0;
    bool filter_left = mb_x > 0 && mbAddr - 1 >= first;
    bool filter_top  = mbAddr - width >= first;
    int  left        = filter_left ? -1 : 0;
    int  top         = filter_top  ? -width : 0;

    DeblockedMb mb = {
        .luma   = pic->luma + mb_y*16*pic->widthY + mb_x*16,
        .cb     = pic->cb   + mb_y* 8*pic->widthC + mb_x* 8,
        .cr     = pic->cr   + mb_y* 8*pic->widthC + mb_x* 8,
        .widthY = pic->widthY,
        .widthC = pic->widthC,
        .dsp    = ctx->dsp,
    };

    EdgeThresholds t_in, t_left, t_top;


    if (IS_INTRA(meta->mb_type)) {
        derive_thresholds(&t_in, meta, meta, sh);
        if (filter_left) derive_thresholds(&t_left, meta, meta + left, sh);
        if (filter_top)  derive_thresholds(&t_top,  meta, meta + top,  sh);
        filter_edges_intra(&mb, VERTICAL,   meta->t_8x8_flag, filter_left ? &t_left : NULL, &t_in);
        filter_edges_intra(&mb, HORIZONTAL, meta->t_8x8_flag, filter_top  ? &t_top  : NULL, &t_in);
        return;
    }


    bool strong_left = filter_left && IS_INTRA(meta[left].mb_type);
    bool strong_top  = filter_top  && IS_INTRA(meta[top].mb_type);

    // 4x4 blocks that have a left (low half) and top (high half) edge to filter
    uint32_t edges = meta->t_8x8_flag ? 0x0F0F5555 : 0xFFFFFFFF;
    if (!filter_left || strong_left) edges &= ~0x00001111u;
    if (!filter_top  || strong_top)  edges &= ~0x000F0000u;

    // bS 2: one of the blocks has coefficients
    uint32_t coded = meta->coded_blocks & 0xFFFF;
    uint32_t bS2_v = coded | (coded << 1 & 0xEEEE) | (meta[left].coded_blocks >> 3 & 0x1111);
    uint32_t bS2_h = coded | (coded << 4 & 0xFFF0) | (meta[top].coded_blocks >> 12 & 0xF);
    uint32_t bS2   = (bS2_v | bS2_h << 16) & edges;

    // bS 1: they have a different motion
    uint32_t bS1 = 0;
    if (bS2 != edges) {
        bS1 = ctx->dsp->deblock_motion_edges(&pic->motion_val[mbAddr], &pic->refs[mbAddr], left, top) & edges & ~bS2;
    }

    uint32_t filtered = bS1 | bS2;
    if (filtered & 0xFFF0EEEE)                 derive_thresholds(&t_in, meta, meta, sh);
    if (filtered & 0x00001111 || strong_left)  derive_thresholds(&t_left, meta, meta + left, sh);
    if (filtered & 0x000F0000 || strong_top)   derive_thresholds(&t_top,  meta, meta + top,  sh);

    if (filtered & 0xFFFF || strong_left) filter_edges_inter(&mb, VERTICAL,   bS1 & 0xFFFF, bS2 & 0xFFFF, strong_left, &t_left, &t_in);
    if (filtered >> 16    || strong_top)  filter_edges_inter(&mb, HORIZONTAL, bS1 >> 16,    bS2 >> 16,    strong_top,  &t_top,  &t_in);
}


void deblock_rows_above(int mb_y, Undo264Context *ctx) {
    Slice *slice = ctx->current_slice;
    SliceHeader *sh = ctx->curr_pic->sh;
    if (!ctx->settings.deblock || sh->disable_deblocking_filter_idc == 1) return;

    int first = (int)sh->first_mb;
    int end   = _min(first + slice->num_mbs, mb_y * ctx->mb_width);

    int mbAddr = first + slice->num_deblocked;
    if (mbAddr >= end) return;
    slice->num_deblocked = end - first;

    int x = mbAddr % ctx->mb_width;
    int y = mbAddr / ctx->mb_width;
    for (int i = mbAddr; i < end; i++) {
        deblock_macroblock(ctx->curr_pic, sh, x, y, ctx);
        if (++x == ctx->mb_width) {
            x = 0;
            y++;
        }
    }
}
