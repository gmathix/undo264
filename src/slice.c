//
// Created by gmathix on 3/20/26.
//

// this file is compiled once for CAVLC and once for CABAC

#include "util/mbutil.h"
#include "util/sliceutil.h"
#include "cavlc.h"
#include "cabac.h"
#include "util/predutil.h"
#include "loopfilter.h"
#include "picture_info.h"

#undef CAFUNC
#undef CACALL
#include "mb.h"


#if CABAC
    #define CAFUNC(name, ...) name##_cabac(__VA_ARGS__)
    #define CACALL(name, ...) name##_cabac(__VA_ARGS__)
#else
    #define CAFUNC(name, ...) name##_cavlc(__VA_ARGS__)
    #define CACALL(name, ...) name##_cavlc(__VA_ARGS__)
#endif





/* The blocks that have no coefficients are only cleared where the transform reads them: Intra16x16 and chroma */
#if CABAC

/* 7.3.5.3.1 */
static void read_residual_luma_cabac(Macroblock *mb, int type, int cbp_luma, Undo264Context *ctx) {
    MacroblockResiduals *res = &mb->residuals;

    if (IS_INTRA16x16(type)) {
        residual_block_cabac(mb, 0, 0, LUMA_INTRA_16x16_DC_LEVEL, res->luma_16x16_DC, 16, ctx);
    }

    for (int i8x8 = 0; i8x8 < 4; i8x8++) {
        const bool coded = cbp_luma & (1 << i8x8);

        if (mb->t_8x8_flag) {
            if (coded) residual_block_cabac(mb, i8x8, 0, LUMA_LEVEL_8x8, res->luma_8x8_coeffs[i8x8], 64, ctx);
            continue;
        }
        for (int i4x4 = 0; i4x4 < 4; i4x4++) {
            const int blk = map_4x4[i8x8*4 + i4x4];
            if (!coded) {
                if (IS_INTRA16x16(type)) memset(res->luma_16x16_AC[blk], 0, sizeof(res->luma_16x16_AC[blk]));
            } else if (IS_INTRA16x16(type)) {
                residual_block_cabac(mb, blk, 0, LUMA_INTRA_16x16_AC_LEVEL, res->luma_16x16_AC[blk], 15, ctx);
            } else {
                residual_block_cabac(mb, blk, 0, LUMA_LEVEL_4x4, res->luma_4x4_coeffs[blk], 16, ctx);
            }
        }
    }
}

/* 7.3.5.3. 4:2:0 or monochrome */
static void read_residual_cabac(Macroblock *mb, int type, int cbp_luma, int cbp_chroma, SliceHeader *sh, Undo264Context *ctx) {
    MacroblockResiduals *res = &mb->residuals;

    read_residual_luma_cabac(mb, type, cbp_luma, ctx);
    if (sh->sps->chroma_format_idc == 0) return;

    for (int c = 0; c < 2 && cbp_chroma; c++) {
        residual_block_cabac(mb, 0, c, CHROMA_DC_LEVEL, res->chroma_DC[c], 4, ctx);
    }
    if (cbp_chroma == 1) memset(res->chroma_AC, 0, sizeof(res->chroma_AC));
    if (!(cbp_chroma & 2)) return;

    for (int c = 0; c < 2; c++) {
        for (int blk = 0; blk < 4; blk++) {
            residual_block_cabac(mb, blk, c, CHROMA_AC_LEVEL, res->chroma_AC[c][blk], 15, ctx);
        }
    }
}

#else

/* Puts the number of coefficients of the neighbours around a grid of w x w blocks. The ones of a macroblock are at the same
 * place in the two others: `counts` points at those of this macroblock, for the plane */
static always_inline void read_neighbor_counts(uint8_t grid[GRID_SIZE], const uint8_t (*counts)[24], int offset, int w,
                                               const Macroblock *mb, const Undo264Context *ctx) {
    for (int i = 0; i < w; i++) {
        grid[1 + i]                 = mb->has_mb_b ? counts[-ctx->mb_width][offset + (w-1)*w + i] : COEFFS_UNAVAILABLE;
        grid[(1 + i) * GRID_STRIDE] = mb->has_mb_a ? counts[-1][offset + i*w + w-1]               : COEFFS_UNAVAILABLE;
    }
}

/* 7.3.5.3.1 */
static void read_residual_luma_cavlc(Macroblock *mb, int type, int cbp_luma, uint8_t counts[24], Undo264Context *ctx) {
    MacroblockResiduals *res = &mb->residuals;

    uint8_t grid[GRID_SIZE] = {0};
    read_neighbor_counts(grid, (const uint8_t (*)[24])counts, 0, 4, mb, ctx);

    if (IS_INTRA16x16(type)) {
        memset(res->luma_16x16_DC, 0, sizeof(res->luma_16x16_DC));
        residual_block_cavlc(res->luma_16x16_DC, 1, 16, cavlc_predict_nC(&grid[grid_pos(0)]), ctx);
        memset(res->luma_16x16_AC, 0, sizeof(res->luma_16x16_AC));
    }

    uint32_t coded = 0;
    for (int i8x8 = 0; i8x8 < 4; i8x8++) {
        if (!(cbp_luma & (1 << i8x8))) continue;
        if (mb->t_8x8_flag) memset(res->luma_8x8_coeffs[i8x8], 0, sizeof(res->luma_8x8_coeffs[i8x8]));

        for (int i4x4 = 0; i4x4 < 4; i4x4++) {
            const int blk  = map_4x4[i8x8*4 + i4x4];
            uint8_t *count = &grid[grid_pos(blk)];
            const int nC   = cavlc_predict_nC(count);

            int total;
            if (mb->t_8x8_flag) { // the 4 blocks are interleaved
                total = residual_block_cavlc(&res->luma_8x8_coeffs[i8x8][i4x4], 4, 16, nC, ctx);
                if (total) coded |= CODED_LUMA_8X8(i8x8); // they are only one for the deblocking filter
            } else {
                if (IS_INTRA16x16(type)) {
                    total = residual_block_cavlc(res->luma_16x16_AC[blk], 1, 15, nC, ctx);
                } else {
                    memset(res->luma_4x4_coeffs[blk], 0, sizeof(res->luma_4x4_coeffs[blk]));
                    total = residual_block_cavlc(res->luma_4x4_coeffs[blk], 1, 16, nC, ctx);
                }
                if (total) coded |= CODED_LUMA(blk);
            }
            *count = counts[blk] = (uint8_t)total;
        }
    }
    mb->meta->coded_blocks |= coded;
}

/* 7.3.5.3. 4:2:0 or monochrome */
static void read_residual_cavlc(Macroblock *mb, int type, int cbp_luma, int cbp_chroma, SliceHeader *sh, Undo264Context *ctx) {
    MacroblockResiduals *res = &mb->residuals;
    uint8_t *counts = ctx->total_coeffs[mb->mbAddr];

    memset(counts, 0, sizeof(ctx->total_coeffs[0]));
    read_residual_luma_cavlc(mb, type, cbp_luma, counts, ctx);
    if (sh->sps->chroma_format_idc == 0) return;

    if (cbp_chroma) {
        memset(res->chroma_DC, 0, sizeof(res->chroma_DC));
        memset(res->chroma_AC, 0, sizeof(res->chroma_AC));
        for (int c = 0; c < 2; c++) residual_block_cavlc(res->chroma_DC[c], 1, 4, -1, ctx);
    }
    if (!(cbp_chroma & 2)) return;

    for (int c = 0; c < 2; c++) {
        uint8_t grid[GRID_SIZE] = {0};
        read_neighbor_counts(grid, (const uint8_t (*)[24])counts, 16 + 4*c, 2, mb, ctx);

        for (int blk = 0; blk < 4; blk++) {
            uint8_t *count = &grid[GRID_STRIDE + 1 + (blk & 1) + (blk >> 1) * GRID_STRIDE];
            const int total = residual_block_cavlc(res->chroma_AC[c][blk], 1, 15, cavlc_predict_nC(count), ctx);
            *count = counts[16 + 4*c + blk] = (uint8_t)total;
        }
    }
}

#endif




//===== CABAC/CAVLC syntax element parsing =====//

int CAFUNC(read_I_mb_type,
    Macroblock *mb, int ctxIdx, const Undo264Context *ctx) {

    #if CABAC
        // maxBinIdx=6 ctxIdxOffset=3 for I slice
        // maxBinIdx=5 ctxIdxOffset=17 for P slice
        // maxBinIdx=5 ctxIdxOffset=32 for B slice
        int8_t ctxIdxIncI[7]  = {0, 0, 3, 4, 5, 6, 7};
        int8_t ctxIdxIncPB[7] = {0, 0, 1, 2, 2, 3, 3};
        if (ctxIdx == 3) { // I slice, needs computed ctxIdxInc for first bin
            ctxIdxIncI[0] = (mb->has_mb_a && !IS_INTRANxN(mb->left->mb_type)) +
                            (mb->has_mb_b && !IS_INTRANxN(mb->top->mb_type));
        }
        int8_t *ctxIdxInc = ctxIdx == 3 ? ctxIdxIncI : ctxIdxIncPB;

        int mb_type;
        if (!cabac_get_bit(ctx, ctxIdx + ctxIdxInc[0])) { // I_4x4
            mb_type = 0;
        } else {
            if (cabac_get_bit_term(ctx)) { // I_PCM
                mb_type = 25;
            } else { // I_16x16
                int str = 0;
                static const int str2mbtype1[12] = {
                    1, 2, 3, 4, -1, -1, -1, -1, 13, 14, 15, 16
                };
                static const int str2mbtype2[32] = {
                    -1, -1, -1, -1, -1, -1, -1, -1,
                    5, 6, 7, 8, 9, 10, 11, 12,
                    -1, -1, -1, -1, -1, -1, -1, -1,
                    17, 18, 19, 20, 21, 22, 23, 24,
                };
                str += str + cabac_get_bit(ctx, ctxIdx + ctxIdxInc[2]);
                str += str + cabac_get_bit(ctx, ctxIdx + ctxIdxInc[3]);
                int inc = ctxIdxInc[4] + !(str & 1);
                str += str + cabac_get_bit(ctx, ctxIdx + inc);
                inc = ctxIdx == 3 ? ctxIdxInc[5] + !(str >> 1 & 1) : ctxIdxInc[5];
                str += str + cabac_get_bit(ctx, ctxIdx + inc);
                if (!((str >= 0 && str <= 3) || (str >= 8 && str <= 11))) {
                    str += str + cabac_get_bit(ctx, ctxIdx + ctxIdxInc[6]);
                    mb_type = str2mbtype2[str];
                } else {
                    mb_type = str2mbtype1[str];
                }
            }
        }
    #else
        dontuse(mb) dontuse(ctxIdx)
        int mb_type = read_ue(ctx->br);
    #endif

    return mb_type;
}

int CAFUNC(read_P_mb_type,
    Macroblock *mb, const Undo264Context *ctx) {

    #if CABAC
        // prefix: maxBinIdxCtx=2 ctxIdxOffset=14
        // suffix: maxBinIdxCtx=5 ctxIdxOffset=17
        static const int str2P_mbtype[4] = {0, 3, 2, 1};
        int mb_type = 0, str = 0;
        if (str += str + cabac_get_bit(ctx, 14), str == 0) { // P macroblock
            str += str + cabac_get_bit(ctx, 14 + 1);
            int inc = 2 + (str & 1);
            str += str + cabac_get_bit(ctx, 14 + inc);
            mb_type = str2P_mbtype[str];
        } else { // I macroblock
            mb_type = read_I_mb_type_cabac(mb, 17, ctx) + 5;
        }
        return mb_type;
    #else
        dontuse(mb)
        return read_ue(ctx->br);
    #endif
}

int CAFUNC(read_B_mb_type,
    Macroblock *mb, const Undo264Context *ctx) {

    #if CABAC
        // prefix: maxBinIdxCtx=3 ctxIdxOffset=27
        // suffix: maxBinIdxCtx=5 ctxIdxOffset=32
        static const int str2B_mb_type[26] = { // only for mb_type >= 3
             3,  4,  5,  6,  7,
             8,  9, 10, -1, -1,
            -1, -1, -1, -1, 11,
            22, 12, 13, 14, 15,
            16, 17, 18, 19, 20, 21
        };
        int mb_type = 0, str = 0;

        int inc = (mb->has_mb_a && !(mb->left->mb_type & (MB_TYPE_SKIP | MB_TYPE_DIRECT))) +
                  (mb->has_mb_b && !(mb->top->mb_type  & (MB_TYPE_SKIP | MB_TYPE_DIRECT)));
        if (str += str + cabac_get_bit(ctx, 27 + inc), str == 0) {
            mb_type = 0; // B_Direct_16x16
        } else {
            str = 0;
            if (str += str + cabac_get_bit(ctx, 27 + 3), str == 0) { // L0_16x16 or L1_16x16
                str += str + cabac_get_bit(ctx, 27 + 5);
                mb_type = str + 1;
            } else {
                str = 0;
                str += str + cabac_get_bit(ctx, 27 + 4);
                str += str + cabac_get_bit(ctx, 27 + 5);
                str += str + cabac_get_bit(ctx, 27 + 5);
                str += str + cabac_get_bit(ctx, 27 + 5);
                if (str == 13) { // I macroblock
                    mb_type = read_I_mb_type_cabac(mb, 32, ctx) + 23;
                } else if (!(str & 8) || str == 14 || str == 15) { // mb_type 3..10, L1_L0_8x16 or 8x8
                    mb_type = str2B_mb_type[str];
                } else {
                    str += str + cabac_get_bit(ctx, 27 + 5);
                    mb_type = str2B_mb_type[str];
                }
            }
        }
        return mb_type;
    #else
        dontuse(mb)
        return read_ue(ctx->br);
    #endif
}

int CAFUNC(read_P_sub_mb_type,
    const Undo264Context *ctx) {

    #if CABAC
        // maxBinIdxCtx=2 ctxIdxOffset=21
        int sub_mb_type = 0, str = 0;
        if (str += str + cabac_get_bit(ctx, 21), str == 1) {
            sub_mb_type = 0;
        } else {
            if (str += str + cabac_get_bit(ctx, 21 + 1), str == 0) {
                sub_mb_type = 1;
            } else {
                str += str + cabac_get_bit(ctx, 21 + 2);
                sub_mb_type = 5 - str;
            }
        }
    #else
        int sub_mb_type = read_ue(ctx->br);
    #endif

    return sub_mb_type;
}

int CAFUNC(read_B_sub_mb_type,
    const Undo264Context *ctx) {

    #if CABAC
        // maxBinIdxCtx=3 ctxIdxOffset=36
        static const int str2B_sub_mb_type[12] = {
              3,  4,  5,  6,
             -1, -1, 11, 12,
              7,  8,  9, 10,
        };
        int sub_mb_type = 0, str = 0;
        if (str += str + cabac_get_bit(ctx, 36), str == 0) {
            sub_mb_type = 0;
        } else {
            str = 0;
            if (str += str + cabac_get_bit(ctx, 36 + 1), str == 0) {
                str += str + cabac_get_bit(ctx, 36 + 3);
                sub_mb_type = str + 1;
            } else {
                str = 0;
                str += str + cabac_get_bit(ctx, 36 + 2);
                str += str + cabac_get_bit(ctx, 36 + 3);
                str += str + cabac_get_bit(ctx, 36 + 3);
                if (!(str & 4) || str == 7 || str == 6) {
                    sub_mb_type = str2B_sub_mb_type[str];
                } else {
                    str += str + cabac_get_bit(ctx, 36 + 3);
                    sub_mb_type = str2B_sub_mb_type[str];
                }
            }
        }
    #else
        int sub_mb_type = read_ue(ctx->br);
    #endif

    return sub_mb_type;
}

int CAFUNC(read_ref_idx,
    Macroblock *mb, int list, int blk8x8, int num_ref_active_minus1, const Undo264Context *ctx) {

    #if CABAC
        int ref_idx = 0;

        /* historical note
         * These two lines were the last bug fixes. when I wrote them down, I prayed to the h264 gods,
         * ran it, and it finally worked.
         * The last bug was that a neighbouring 8x8 Direct partition would infer condTermN = true,
         * whereas the spec (9.3.3.1.1.6, predModeFlagN derivation) says that you should not infer true for Direct.
         * This required adding sub_mb_type to mb_metadata.
         *
         * After days of debugging CABAC painfully and mechanically, efforts finally paid and this was insanely gratifying.
         *
         * oh wow you're still reading this! you'd better go read mvpred.h to learn something about over-duplication
         * I'm still hyped because I'm writing this while watching the working decoded video over and over again asfdk;ljasf
         * i'm so happy
         *
         *
         * mathis
         */
        // (the bits of ref_gt0 are only set by a ref_idx that was sent, so Direct partitions do not have them)
        int shift = 4*list + blk8x8;
        int a = blk8x8 & 1  ? mb->meta->ref_gt0 >> (shift - 1) : mb->left->ref_gt0 >> (shift + 1);
        int b = blk8x8 >> 1 ? mb->meta->ref_gt0 >> (shift - 2) : mb->top->ref_gt0  >> (shift + 2);

        int inc = (a & 1) + 2*(b & 1);
        while (cabac_get_bit(ctx, 54 + inc)) {
            ref_idx++;
            if (ref_idx > num_ref_active_minus1) break; // the bins could go on
            inc = ref_idx == 1 ? 4 : 5;
        }
    #else
        dontuse(list) dontuse(blk8x8)
        uint32_t ref_idx = read_te(ctx->br, num_ref_active_minus1);
    #endif

    DEC_CHECK(ctx, (uint32_t)ref_idx <= (uint32_t)num_ref_active_minus1, UNDO264_ERR_BITSTREAM,
        "ref_idx out of range (0-%d) (mbAddr %d)", num_ref_active_minus1, mb->mbAddr);
    return (int)ref_idx;
}

#if CABAC
/* one component of a vector difference. ctxIdx: 40 for x, 47 for y. sum: of the absolute values of the left and top ones */
static int read_mvd_component(int ctxIdx, int sum, int mbAddr, const Undo264Context *ctx) {
    if (!cabac_get_bit(ctx, ctxIdx + (sum > 2) + (sum > 32))) return 0;

    int mvd = 1;
    int inc = 3;
    while (mvd < 9 && cabac_get_bit(ctx, ctxIdx + inc)) {
        mvd++;
        if (inc < 6) inc++;
    }

    if (mvd == 9) { // the rest is an Exp-Golomb code
        int k = 3;
        while (cabac_get_bit_bypass(ctx)) {
            DEC_CHECK(ctx, k < 16, UNDO264_ERR_BITSTREAM, "mvd out of range (mbAddr %d)", mbAddr);
            mvd += 1 << k;
            k++;
        }
        while (k--) mvd += cabac_get_bit_bypass(ctx) << k;
    }
    return cabac_get_bit_bypass(ctx) ? -mvd : mvd;
}

static always_inline void load_mvd_grid(Macroblock *mb, int num_lists, const Undo264Context *ctx) {
    for (int list = 0; list < num_lists; list++) {
        uint8_t (*grid)[2] = mb->mvd_grid[list];
        memset(grid, 0, sizeof(mb->mvd_grid[list]));
        if (mb->has_mb_b) memcpy(grid[1], ctx->mvd[mb->mbAddr - ctx->mb_width][list][0], 4 * 2);
        if (mb->has_mb_a) {
            for (int y = 0; y < 4; y++) memcpy(grid[(y+1) * GRID_STRIDE], ctx->mvd[mb->mbAddr - 1][list][4+y], 2);
        }
    }
}
static always_inline void save_mvd_grid(const Macroblock *mb, int num_lists, const Undo264Context *ctx) {
    for (int list = 0; list < num_lists; list++) {
        const uint8_t (*grid)[2] = (const uint8_t (*)[2])mb->mvd_grid[list];
        uint8_t (*edges)[2] = ctx->mvd[mb->mbAddr][list];
        memcpy(edges[0], grid[grid_pos(12)], 4 * 2);
        for (int y = 0; y < 4; y++) memcpy(edges[4+y], grid[grid_pos(3) + y * GRID_STRIDE], 2);
    }
}
#endif

/* vector difference of the block of w x h 4x4 blocks that starts at blk4x4 */
static always_inline void CAFUNC(read_mvd,
    Macroblock *mb, int list, int blk4x4, int w, int h, int16_t mvd[2], const Undo264Context *ctx) {

    #if CABAC
        uint8_t (*grid)[2] = &mb->mvd_grid[list][grid_pos(blk4x4)];
        for (int xy = 0; xy < 2; xy++) {
            mvd[xy] = read_mvd_component(40 + 7*xy, grid[-1][xy] + grid[-GRID_STRIDE][xy], mb->mbAddr, ctx);
        }
        uint8_t abs_mvd[2] = {_min(_abs(mvd[0]), 255), _min(_abs(mvd[1]), 255)};
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) memcpy(grid[y * GRID_STRIDE + x], abs_mvd, 2);
        }
    #else
        dontuse(mb) dontuse(list) dontuse(blk4x4) dontuse(w) dontuse(h)
        mvd[0] = read_se(ctx->br);
        mvd[1] = read_se(ctx->br);
    #endif
}


int CAFUNC(read_intra_chroma_pred_mode,
    Macroblock *mb, const Undo264Context *ctx) {

    #if CABAC
        // maxBinIdxCtx=1 ctxIdxOffset=64. The mode is 0 for the neighbours that are not intra, or PCM
        int inc = (mb->left->intra_chroma_pred_mode != 0) + (mb->top->intra_chroma_pred_mode != 0);
        if (!cabac_get_bit(ctx, 64 + inc)) return 0;
        if (!cabac_get_bit(ctx, 64 + 3))   return 1;
        return 2 + cabac_get_bit(ctx, 64 + 3);
    #else
        dontuse(mb)
        return read_ue(ctx->br);
    #endif
}

int CAFUNC(read_coded_block_pattern,
    Macroblock *mb, SliceHeader *sh, const Undo264Context *ctx) {
    #if CABAC
        // prefix : maxBinIdxCtx=3 ctxIdxOffset=73. A bit that is not set in a neighbour increases the context
        // suffix : maxBinIdxCtx=1 ctxIdxOffset=77
        const int left = ~mb->left->cbp_luma;
        const int top  = ~mb->top->cbp_luma;

        int cbp = cabac_get_bit(ctx, 73 + (left >> 1 & 1) + 2*(top  >> 2 & 1));
        cbp |= cabac_get_bit(ctx, 73 + (~cbp & 1)         + 2*(top  >> 3 & 1)) << 1;
        cbp |= cabac_get_bit(ctx, 73 + (left >> 3 & 1)    + 2*(~cbp & 1))      << 2;
        cbp |= cabac_get_bit(ctx, 73 + (~cbp >> 2 & 1)    + 2*(~cbp >> 1 & 1)) << 3;

        if (sh->sps->chroma_format_idc != 0) {
            const int a = mb->left->cbp_chroma;
            const int b = mb->top->cbp_chroma;
            if (cabac_get_bit(ctx, 77 + (a != 0) + 2*(b != 0))) {
                cbp |= (1 + cabac_get_bit(ctx, 77 + 4 + (a == 2) + 2*(b == 2))) << 4;
            }
        }
        return cbp;
    #else
        return map_coded_block_pattern(read_ue(ctx->br), sh->sps->chroma_format_idc, IS_INTRA(mb->mb_type));
    #endif
}

int CAFUNC(read_mb_qp_delta,
    Macroblock *mb, const Undo264Context *ctx) {

    #if CABAC
        // maxBinIdxCtx=2 ctxIdxOffset=60
        // previous macroblock in decoding order: not available for the first one of a slice, and 0 if it did not send any
        bool first_in_slice = mb->mbAddr == (int)ctx->current_slice->sh->first_mb;
        int inc = !first_in_slice && mb->meta[-1].mb_qp_delta != 0;

        int val = 0;
        while (cabac_get_bit(ctx, 60 + inc)) {
            val++;
            if (val > 52) break; // out of range already, and the bins could go on
            inc = val == 1 ? 2 : 3;
        }
        return val & 1 ? (val + 1) >> 1 : -(val >> 1);
    #else
        dontuse(mb)
        return read_se(ctx->br);
    #endif
}


/* 7.3.5.1, prev_intraNxN_pred_mode_flag and rem_intraNxN_pred_mode */
static always_inline int CAFUNC(read_intra_mode, int predicted, const Undo264Context *ctx) {
    #if CABAC
        if (cabac_get_bit(ctx, 68)) return predicted;
        int rem = cabac_get_bit(ctx, 69);
        rem |= cabac_get_bit(ctx, 69) << 1;
        rem |= cabac_get_bit(ctx, 69) << 2;
    #else
        if (read_u(ctx->br, 1)) return predicted;
        int rem = read_u(ctx->br, 3);
    #endif
    return rem + (rem >= predicted);
}

/* modes of the I4x4 and I8x8 macroblocks (8.3.1.1 and 8.3.2.1) */
static void CAFUNC(read_intra_modes,
    Macroblock *mb, SliceHeader *sh, const Undo264Context *ctx) {

    /* -1 for the neighbours that force the prediction to DC, even if the other one has a mode */
    int8_t grid[GRID_SIZE];
    const bool constrained = sh->pps->constrained_intra_pred_flag;
    const bool left_av = mb->has_mb_a && !(constrained && IS_INTER(mb->left->mb_type));
    const bool top_av  = mb->has_mb_b && !(constrained && IS_INTER(mb->top->mb_type));
    for (int i = 0; i < 4; i++) {
        grid[(i+1) * GRID_STRIDE] = left_av ? (int8_t)mb->left->intra_modes_right[i] : -1;
        grid[1+i]                 = top_av  ? (int8_t)mb->top->intra_modes_bottom[i] : -1;
    }

    const bool is_4x4 = IS_INTRA4x4(mb->mb_type);
    for (int i = 0; i < 16; i += is_4x4 ? 1 : 4) {
        int blk = map_4x4[i];
        int8_t *cur = &grid[grid_pos(blk)];

        int predicted = _min(cur[-1], cur[-GRID_STRIDE]);
        int mode = CACALL(read_intra_mode, predicted < 0 ? DC_PRED : predicted, ctx);

        cur[0] = mode;
        if (is_4x4) {
            mb->intra_modes[blk] = mode;
        } else {
            mb->intra_modes[i >> 2] = mode;
            cur[1] = cur[GRID_STRIDE] = cur[GRID_STRIDE + 1] = mode;
        }
    }

    for (int i = 0; i < 4; i++) {
        mb->meta->intra_modes_right[i]  = grid[grid_pos(3 + 4*i)];
        mb->meta->intra_modes_bottom[i] = grid[grid_pos(12 + i)];
    }
}


/* 7.3.5.1 */
void CAFUNC(read_mb_pred,
    Macroblock *mb, SliceHeader *sh, const Undo264Context *ctx) {

    if (IS_INTRA(mb->mb_type)) {
        if (IS_INTRANxN(mb->mb_type)) CACALL(read_intra_modes, mb, sh, ctx);

        if (sh->sps->chroma_format_idc == 1 || sh->sps->chroma_format_idc == 2) {
            int pred_mode = CACALL(read_intra_chroma_pred_mode, mb, ctx);
            DEC_CHECK(ctx, pred_mode >= 0 && pred_mode <= 3, UNDO264_ERR_BITSTREAM,
                "intra_chroma_pred_mode out of range (0-3): %d (mbAddr %d)", pred_mode, mb->mbAddr);
            mb->meta->intra_chroma_pred_mode = pred_mode;
        }
    } else if (!IS_DIRECT(mb->mb_type)) {
        const int type      = mb->u.pb.mb_info.type;
        const int num_parts = mb->u.pb.mb_info.part_count;
        const int w = mb->u.pb.mb_info.mb_part_width  >> 2;
        const int h = mb->u.pb.mb_info.mb_part_height >> 2;
        const int num_lists = IS_B_SLICE(sh->slice_type) ? 2 : 1;
        const int max_ref[2] = {(int)sh->num_ref_idx_l0_active_minus1, (int)sh->num_ref_idx_l1_active_minus1};

        /* 8x8 blocks of the first partition, and what to shift them by for the second one */
        const unsigned blocks  = h == 2 ? 0x3 : w == 2 ? 0x5 : 0xF;
        const int      part_8x8 = h == 2 ? 2 : 1;

        for (int list = 0; list < num_lists; list++) {
            if (max_ref[list] == 0) continue;
            for (int part = 0; part < num_parts; part++) {
                if (!(type & (MB_TYPE_P0L0 << (2*list + part)))) continue;
                int ref_idx = CACALL(read_ref_idx, mb, list, part * part_8x8, max_ref[list], ctx);
                mb->u.pb.ref_idx[list][part] = ref_idx;
                if (ref_idx > 0) mb->meta->ref_gt0 |= blocks << (part * part_8x8) << 4*list;
            }
        }

        #if CABAC
            load_mvd_grid(mb, num_lists, ctx);
        #endif
        for (int list = 0; list < num_lists; list++) {
            for (int part = 0; part < num_parts; part++) {
                if (!(type & (MB_TYPE_P0L0 << (2*list + part)))) continue;
                CACALL(read_mvd, mb, list, part * (h == 2 ? 8 : 2), w, h, mb->u.pb.mvd[list][part][0], ctx);
            }
        }
        #if CABAC
            save_mvd_grid(mb, num_lists, ctx);
        #endif
    }
}
_Static_assert(MB_TYPE_P1L0 == MB_TYPE_P0L0 << 1 && MB_TYPE_P0L1 == MB_TYPE_P0L0 << 2 && MB_TYPE_P1L1 == MB_TYPE_P0L0 << 3,
    "order of the flags of the partitions");


void CAFUNC(read_sub_mb_pred,
    Macroblock *mb, SliceHeader *sh, const Undo264Context *ctx) {

    const bool p_slice  = IS_P_SLICE(sh->slice_type);
    const int num_lists = p_slice ? 1 : 2;
    const int max_ref[2] = {(int)sh->num_ref_idx_l0_active_minus1, (int)sh->num_ref_idx_l1_active_minus1};

    for (int part = 0; part < 4; part++) {
        int sub_mb_type = p_slice
            ? CACALL(read_P_sub_mb_type, ctx)
            : CACALL(read_B_sub_mb_type, ctx);
        DEC_CHECK(ctx, sub_mb_type >= 0 && sub_mb_type <= (p_slice ? 3 : 12), UNDO264_ERR_BITSTREAM,
            "sub_mb_type out of range: %d (mbAddr %d)", sub_mb_type, mb->mbAddr);
        mb->u.pb.sub_mb_info[part] = p_slice
            ? p_sub_mb_type_info[sub_mb_type]
            : b_sub_mb_type_info[sub_mb_type];
    }

    for (int list = 0; list < num_lists; list++) {
        if (max_ref[list] == 0 || (mb->mb_type & MB_TYPE_REF0)) continue;
        for (int part = 0; part < 4; part++) {
            int type = mb->u.pb.sub_mb_info[part].type;
            if (IS_SUB_DIRECT(type) || !(type & (list == L0 ? MB_TYPE_P0L0 : MB_TYPE_P0L1))) continue;
            int ref_idx = CACALL(read_ref_idx, mb, list, part, max_ref[list], ctx);
            mb->u.pb.ref_idx[list][part] = ref_idx;
            if (ref_idx > 0) mb->meta->ref_gt0 |= 1 << (4*list + part);
        }
    }

    #if CABAC
        load_mvd_grid(mb, num_lists, ctx);
    #endif
    for (int list = 0; list < num_lists; list++) {
        for (int part = 0; part < 4; part++) {
            const PB_MbInfo *info = &mb->u.pb.sub_mb_info[part];
            if (IS_SUB_DIRECT(info->type) || !(info->type & (list == L0 ? MB_TYPE_P0L0 : MB_TYPE_P0L1))) continue;

            const int w = info->mb_part_width  >> 2;
            const int h = info->mb_part_height >> 2;
            for (int sub = 0; sub < info->part_count; sub++) {
                int blk = map_4x4[part * 4] + sub_part_offset(info, sub, 4);
                CACALL(read_mvd, mb, list, blk, w, h, mb->u.pb.mvd[list][part][sub], ctx);
            }
        }
    }
    #if CABAC
        save_mvd_grid(mb, num_lists, ctx);
    #endif
}









/* values that hold for a macroblock which does not send any of them. mb_skip_flag is not changed, nor are the QP */
static always_inline void CAFUNC(reset_metadata, MacroblockMetadata *meta, int mb_type) {
    meta->mb_type      = mb_type;
    meta->coded_blocks = 0;
    meta->t_8x8_flag   = 0;
    meta->cbp_luma     = 0;
    meta->cbp_chroma   = 0;
    meta->mb_qp_delta  = 0;
    meta->ref_gt0      = 0;
    meta->intra_chroma_pred_mode = 0;
    memset(meta->intra_modes_right,  DC_PRED, sizeof(meta->intra_modes_right));
    memset(meta->intra_modes_bottom, DC_PRED, sizeof(meta->intra_modes_bottom));
}

/* 7.3.5 */
void CAFUNC(read_macroblock,
    Macroblock *mb, SliceHeader *sh, Undo264Context *ctx) {

    BitReader *br = ctx->br;



    PPS *pps = sh->pps;
    SPS *sps = sh->sps;


    #if CABAC
        int mb_type = 0;
        if (IS_I_SLICE(sh->slice_type))      mb_type = read_I_mb_type_cabac(mb, 3, ctx);
        else if (IS_P_SLICE(sh->slice_type)) mb_type = read_P_mb_type_cabac(mb, ctx);
        else if (IS_B_SLICE(sh->slice_type)) mb_type = read_B_mb_type_cabac(mb, ctx);
    #else
        uint32_t mb_type = read_ue(br);
    #endif


    mb->table_idx = mb_type;


    if ((IS_I_SLICE(sh->slice_type) && mb_type > 25) ||
        (IS_P_SLICE(sh->slice_type) && mb_type > 30)  ||
        (IS_B_SLICE(sh->slice_type) && mb_type > 48)) {

        DEC_FAIL(ctx, UNDO264_ERR_BITSTREAM, "mb_type %d out of range for a macroblock of a %s slice (mbAddr %d)",
            (int)mb_type, slice_type_to_string(sh->slice_type), mb->mbAddr);
    }

    mb->mb_height_c = 16 / sub_height_c_info[sh->sps->chroma_format_idc];
    mb->mb_width_c  = 16 / sub_width_c_info[sh->sps->chroma_format_idc];


    bool intra_mb = IS_I_SLICE(sh->slice_type) || (IS_P_SLICE(sh->slice_type) && mb_type > 4) || (IS_B_SLICE(sh->slice_type) && mb_type > 22);
    if (intra_mb && IS_P_SLICE(sh->slice_type)) {
        mb_type -= 5;
        mb->table_idx -= 5;
    } else if (intra_mb && IS_B_SLICE(sh->slice_type)) {
        mb_type -= 23;
        mb->table_idx -= 23;
    }

    if (intra_mb) {
        mb->u.i.mb_info = i_mb_type_info[mb_type];
        mb->mb_type     = i_mb_type_info[mb_type].type;
    } else if (IS_P_SLICE(sh->slice_type)) {
        mb->u.pb.mb_info = p_mb_type_info[mb_type];
        mb->mb_type      = p_mb_type_info[mb_type].type;
    } else if (IS_B_SLICE(sh->slice_type)) {
        mb->u.pb.mb_info = b_mb_type_info[mb_type];
        mb->mb_type      = b_mb_type_info[mb_type].type;
    }


    ctx->curr_pic->mb_types[mb->mbAddr] = mb->mb_type;
    int type = mb->mb_type;


    mb->slice_type = sh->slice_type;

    int cbp_luma   = intra_mb ? i_mb_type_info[mb_type].cbp_luma   : 0;
    int cbp_chroma = intra_mb ? i_mb_type_info[mb_type].cbp_chroma : 0;

    mb->residuals.cbp_chroma = cbp_chroma;
    mb->residuals.cbp_luma = cbp_luma;
    mb->t_8x8_flag = 0;

    MacroblockMetadata *meta = mb->meta;
    CACALL(reset_metadata, meta, mb->mb_type);
    meta->cbp_luma    = cbp_luma;
    meta->cbp_chroma  = cbp_chroma;

    #if CABAC
        /* the blocks of a neighbour that is not available are taken as coded in intra macroblocks, not in the other ones */
        mb->left_blocks = mb->has_mb_a ? mb->left->coded_blocks : intra_mb ? ~0u : 0;
        mb->top_blocks  = mb->has_mb_b ? mb->top->coded_blocks  : intra_mb ? ~0u : 0;

        /* read_mb_pred() and read_sub_mb_pred() write those of the macroblocks that send some */
        if (!IS_I_SLICE(sh->slice_type)) memset(ctx->mvd[mb->mbAddr], 0, sizeof(ctx->mvd[0]));
    #endif


    if (type == MB_TYPE_INTRA_PCM) { // just inject the samples directly
        #if CABAC
            cabac_leave_engine(ctx);
        #endif
        while (!bitreader_byte_aligned(br)) {
            bitreader_skip_bits(br, 1);
        }

        int widthY = mb->p_pic->widthY;
        int widthC = mb->p_pic->widthC;
        int posY = mb->mb_y*16*widthY+ mb->mb_x*16;
        int posC = mb->mb_y*mb->mb_height_c*widthC + mb->mb_x*mb->mb_width_c;

        for (int i = 0; i < 256; i++) {
            mb->p_pic->luma[posY + (i/16)*widthY + i%16] = read_u(br, 8);
        }
        for (int i = 0; i < mb->mb_width_c * mb->mb_height_c; i++) {
            mb->p_pic->cb[posC + (i/mb->mb_height_c)*widthC + i%mb->mb_width_c] = read_u(br, 8);
        }
        for (int i = 0; i < mb->mb_width_c * mb->mb_height_c; i++) {
            mb->p_pic->cr[posC + (i/mb->mb_height_c)*widthC + i%mb->mb_width_c] = read_u(br, 8);
        }

        mb->QPY = mb->mbAddr == (int)sh->first_mb
                ? _clip3(0, 51, (pps->pic_init_qp + sh->slice_qp_delta + 52) % 52)
                : ctx->prevQPY;

        reset_motion_info(mb->mbAddr, ctx);

        /* what the contexts of the next macroblocks expect */
        meta->coded_blocks = ~0u;
        meta->cbp_luma     = 15;
        meta->cbp_chroma   = 2;
        #if !CABAC
            memset(ctx->total_coeffs[mb->mbAddr], 16, 24);
        #endif

        #if CABAC
            cabac_init_engine(ctx);
        #endif
    } else {

        bool noSubMbPartSizeLessThan8x8 = true;

        if (!intra_mb && mb->u.pb.mb_info.part_count == 4) {
            CACALL(read_sub_mb_pred, mb, sh, ctx);
            for (int part = 0; part < 4; part++) {
                if (!IS_SUB_DIRECT(mb->u.pb.sub_mb_info[part].type)) {
                    if (mb->u.pb.sub_mb_info[part].part_count > 1) {
                        noSubMbPartSizeLessThan8x8 = false;
                    }
                } else if (!sps->direct_8x8_inference_flag) {
                    noSubMbPartSizeLessThan8x8 = false;
                }
            }
        } else {
            if (pps->transform_8x8_mode_flag && IS_INTRA4x4(type)) {
                #if CABAC
                    mb->t_8x8_flag = cabac_get_bit(ctx, 399 + mb->left->t_8x8_flag + mb->top->t_8x8_flag);
                #else
                    mb->t_8x8_flag = read_u(br, 1);
                #endif
                meta->t_8x8_flag = mb->t_8x8_flag;
                if (mb->t_8x8_flag) {
                    mb->mb_type = MB_TYPE_INTRA8x8;
                    meta->mb_type = mb->mb_type;
                    ctx->curr_pic->mb_types[mb->mbAddr]  = mb->mb_type;
                }
            }
            CACALL(read_mb_pred, mb, sh, ctx);
        }

        if (!IS_INTRA16x16(type)) {
            int cbp = CACALL(read_coded_block_pattern, mb, sh, ctx);
            DEC_CHECK(ctx, cbp >= 0, UNDO264_ERR_BITSTREAM, "coded_block_pattern out of range (mbAddr %d)", mb->mbAddr);

            cbp_luma   = cbp % 16;
            cbp_chroma = cbp / 16;
            mb->residuals.cbp_chroma = cbp_chroma;
            mb->residuals.cbp_luma = cbp_luma;
            meta->cbp_luma = cbp_luma;
            meta->cbp_chroma = cbp_chroma;

            if (cbp_luma > 0 && pps->transform_8x8_mode_flag &&
                !IS_INTRA4x4(type) && noSubMbPartSizeLessThan8x8 &&
                (!IS_DIRECT(type) || sps->direct_8x8_inference_flag)) {

                #if CABAC
                    mb->t_8x8_flag = cabac_get_bit(ctx, 399 + mb->left->t_8x8_flag + mb->top->t_8x8_flag);
                #else
                    mb->t_8x8_flag = read_u(br, 1);
                #endif
                meta->t_8x8_flag = mb->t_8x8_flag;
            }
        }

        if (cbp_luma > 0 || cbp_chroma > 0 || IS_INTRA16x16(type)) {
            int mb_qp_delta = CACALL(read_mb_qp_delta, mb, ctx);
            DEC_CHECK(ctx, mb_qp_delta >= -26 && mb_qp_delta <= 25, UNDO264_ERR_BITSTREAM,
                "mb_qp_delta out of range (-26-25): %d (mbAddr %d)", mb_qp_delta, mb->mbAddr);
            mb->mb_qp_delta = mb_qp_delta;
            meta->mb_qp_delta = mb->mb_qp_delta;
            mb->QPY = (uint32_t)mb->mbAddr == sh->first_mb
                ? (pps->pic_init_qp + sh->slice_qp_delta + mb->mb_qp_delta + 52) % 52
                : (ctx->prevQPY + mb->mb_qp_delta + 52) % 52;

            CACALL(read_residual, mb, type, cbp_luma, cbp_chroma, sh, ctx);
        } else {
            mb->QPY = (uint32_t)mb->mbAddr == sh->first_mb
                ? (pps->pic_init_qp + sh->slice_qp_delta + 52) % 52
                : ctx->prevQPY;
            #if !CABAC
                memset(ctx->total_coeffs[mb->mbAddr], 0, 24);
            #endif
        }
    }

    set_mb_qp(mb, IS_PCM(type), pps);

    ctx->prevQPY = mb->QPY;
}




/* 7.3.4 */
void CAFUNC(decode_slice,
    SliceHeader *sh, Undo264Context *ctx) {

    BitReader *br = ctx->br;


    PPS *pps = sh->pps;


    #if CABAC
        while (!bitreader_byte_aligned(br)) {
            bitreader_skip_bits(br, 1);
        }
        cabac_init(ctx);
    #endif


    ctx->current_slice->num_mbs = 0;
    ctx->current_slice->num_deblocked = 0;
    ctx->currMb->mbAddr = NO_MB_ADDR;

    int mbaff_frame_flag = sh->sps->mb_aff_flag;
    int currMbAddr = sh->first_mb * (1 + mbaff_frame_flag);

    int moreDataFlag = 1;
    int prevMbSkipped = 0;

    int mb_skip_flag = 0;

    do {
        if (!IS_I_SLICE(sh->slice_type) && !IS_SI_SLICE(sh->slice_type)) {
            // preprocessor trick : for CAVLC, loop 0...mb_skip_run-1, for CABAC decode one skipped macroblock at a time per slice loop
            #if CABAC
                Macroblock *mb = ctx->currMb;
                reset_mb(mb, currMbAddr, ctx);
                derive_macroblock_neighbors(mb, sh->first_mb, ctx);
                int inc = !mb->left->mb_skip_flag + !mb->top->mb_skip_flag;
                mb_skip_flag = IS_P_SLICE(sh->slice_type) ? cabac_get_bit(ctx, 11+inc) : cabac_get_bit(ctx, 24+inc);
                mb->meta->mb_skip_flag = mb_skip_flag;
                moreDataFlag = !mb_skip_flag;

                if (mb_skip_flag) {

            #else
                uint32_t mb_skip_run = read_ue(br);
                DEC_CHECK(ctx, mb_skip_run <= (uint32_t)(ctx->num_mbs - currMbAddr), UNDO264_ERR_BITSTREAM,
                    "mb_skip_run goes past the end of the picture: %u (mbAddr %d)", mb_skip_run, currMbAddr);
                prevMbSkipped = mb_skip_run > 0;
                // decode skipped macroblocks
                for (unsigned mbAddr = currMbAddr; mbAddr < currMbAddr + mb_skip_run; mbAddr++) {
                    Macroblock *mb = ctx->currMb;
                    reset_mb(mb, mbAddr, ctx);
                    derive_macroblock_neighbors(mb, sh->first_mb, ctx);
            #endif
                    mb->mb_type = MB_TYPE_SKIP;
                    mb->slice_type = sh->slice_type;
                    mb->QPY = mb->mbAddr == (int)sh->first_mb
                        ? (pps->pic_init_qp + sh->slice_qp_delta + 52) % 52
                        : ctx->prevQPY;
                    mb->residuals.cbp_luma = 0;
                    mb->residuals.cbp_chroma = 0;

                    MacroblockMetadata *meta = mb->meta;
                    CACALL(reset_metadata, meta, MB_TYPE_SKIP);
                    set_mb_qp(mb, false, pps);
                    ctx->curr_pic->mb_types[mb->mbAddr] = mb->mb_type;
                    #if CABAC
                        memset(ctx->mvd[mb->mbAddr], 0, sizeof(ctx->mvd[0]));
                    #else
                        memset(ctx->total_coeffs[mb->mbAddr], 0, 24);
                    #endif

                    decode_pb_macroblock(mb, ctx->current_slice, ctx);

                    if (ctx->curr_pic->dump_info) {
                        picture_info_add_macroblock(mb, ctx);
                    }


                    ctx->prevQPY = mb->QPY;
                    ctx->current_slice->num_mbs++;
                    if (mb->mb_x == ctx->mb_width - 1) deblock_rows_above(mb->mb_y, ctx);
                }

                #if !CABAC
                    currMbAddr += mb_skip_run;

                    if (mb_skip_run > 0) {
                        moreDataFlag = more_rbsp_data(br) && currMbAddr < ctx->num_mbs;
                    }
                #endif
        }
        if (moreDataFlag) {
            if (mbaff_frame_flag && (currMbAddr%2 == 0 ||
                (currMbAddr%2 == 1 && prevMbSkipped))) {

                read_u(br, 1); // mb_field_flag
            }

            Macroblock *mb = ctx->currMb;

            reset_mb(mb, currMbAddr, ctx);
            derive_macroblock_neighbors(mb, sh->first_mb, ctx);

            CACALL(read_macroblock, mb, sh, ctx);
            if (!IS_PCM(mb->mb_type)) {
                if (IS_I_SLICE(sh->slice_type)) {
                    decode_i_macroblock(mb, ctx->current_slice, ctx);
                } else {
                    decode_pb_macroblock(mb, ctx->current_slice, ctx);
                }
            }

            if (ctx->curr_pic->dump_info) {
                picture_info_add_macroblock(mb, ctx);
            }


            ctx->current_slice->num_mbs++;
            if (mb->mb_x == ctx->mb_width - 1) deblock_rows_above(mb->mb_y, ctx);
        }


        if (!pps->cabac_flag) {
            moreDataFlag = more_rbsp_data(br);
        } else {
            if (!IS_I_SLICE(sh->slice_type) && !IS_SI_SLICE(sh->slice_type)) {
                prevMbSkipped = mb_skip_flag;
            }
            int end_of_slice_flag = cabac_get_bit_term(ctx);
            moreDataFlag = !end_of_slice_flag;
            DEC_CHECK(ctx, !cabac_overread(&ctx->cabac->engine), UNDO264_ERR_BITSTREAM,
                "the slice data ends before its last macroblock (mbAddr %d). The stream may have been truncated mid-frame", currMbAddr);
        }

        if (moreDataFlag) {
            currMbAddr++;
            if (currMbAddr >= ctx->num_mbs) {
                moreDataFlag = false;
            }
        }
    } while (moreDataFlag);
}