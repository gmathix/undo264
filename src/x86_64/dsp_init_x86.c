//
// Created by gmathix on 8/23/26.
//

#include "../dsp_init.h"


#define HEIGHT 16
#include "sse4/weighted_pred_sse4_template.c"
#undef HEIGHT
#define HEIGHT 8
#include "sse4/weighted_pred_sse4_template.c"
#include "sse4/chroma_inter_sse4_template.c"
#undef HEIGHT
#define HEIGHT 4
#include "sse4/weighted_pred_sse4_template.c"
#include "sse4/chroma_inter_sse4_template.c"
#undef HEIGHT
#define HEIGHT 2
#include "sse4/weighted_pred_sse4_template.c"
#include "sse4/chroma_inter_sse4_template.c"
#undef HEIGHT

#include "sse4/transform_sse4.c"
#include "sse4/deblock_sse4.c"
#include "avx2/deblock_avx2.c"




static void dsp_init_x86(const Undo264Context *ctx) {
    DSPContext *dsp = ctx->dsp;

    #ifndef WASM
    __builtin_cpu_init();
    #endif

    /* sse4 */
    #ifdef WASM
        {
    #else
    if (__builtin_cpu_supports("sse4.1") && ctx->settings.simd & UNDO264_SIMD_SSE) {
    #endif
        dsp->weigh_bi_funcs[BLOCK_16x16] = weigh_bi_sse_16x16;
        dsp->weigh_bi_funcs[BLOCK_16x8]  = weigh_bi_sse_16x8;
        dsp->weigh_bi_funcs[BLOCK_8x16]  = weigh_bi_sse_8x16;
        dsp->weigh_bi_funcs[BLOCK_8x8]   = weigh_bi_sse_8x8;
        dsp->weigh_bi_funcs[BLOCK_8x4]   = weigh_bi_sse_8x4;
        dsp->weigh_bi_funcs[BLOCK_4x8]   = weigh_bi_sse_4x8;
        dsp->weigh_bi_funcs[BLOCK_4x4]   = weigh_bi_sse_4x4;
        dsp->weigh_bi_funcs[BLOCK_4x2]   = weigh_bi_sse_4x2;
        dsp->weigh_bi_funcs[BLOCK_2x4]   = weigh_bi_sse_2x4;
        dsp->weigh_bi_funcs[BLOCK_2x2]   = weigh_bi_sse_2x2;

        dsp->weigh_single_funcs[BLOCK_16x16] = weigh_single_sse_16x16;
        dsp->weigh_single_funcs[BLOCK_16x8]  = weigh_single_sse_16x8;
        dsp->weigh_single_funcs[BLOCK_8x16]  = weigh_single_sse_8x16;
        dsp->weigh_single_funcs[BLOCK_8x8]   = weigh_single_sse_8x8;
        dsp->weigh_single_funcs[BLOCK_8x4]   = weigh_single_sse_8x4;
        dsp->weigh_single_funcs[BLOCK_4x8]   = weigh_single_sse_4x8;
        dsp->weigh_single_funcs[BLOCK_4x4]   = weigh_single_sse_4x4;
        dsp->weigh_single_funcs[BLOCK_4x2]   = weigh_single_sse_4x2;
        dsp->weigh_single_funcs[BLOCK_2x4]   = weigh_single_sse_2x4;
        dsp->weigh_single_funcs[BLOCK_2x2]   = weigh_single_sse_2x2;

        dsp->chroma_interpolation_funcs[BLOCK_8x8] = chroma_interpolation_sse_8x8;
        dsp->chroma_interpolation_funcs[BLOCK_8x4] = chroma_interpolation_sse_8x4;
        dsp->chroma_interpolation_funcs[BLOCK_4x8] = chroma_interpolation_sse_4x8;
        dsp->chroma_interpolation_funcs[BLOCK_4x4] = chroma_interpolation_sse_4x4;
        dsp->chroma_interpolation_funcs[BLOCK_4x2] = chroma_interpolation_sse_4x2;
        dsp->chroma_interpolation_funcs[BLOCK_2x4] = chroma_interpolation_sse_2x4;
        dsp->chroma_interpolation_funcs[BLOCK_2x2] = chroma_interpolation_sse_2x2;

        dsp->transform_4x4    = transform_luma_4x4_sse;
        dsp->transform_8x8    = transform_luma_8x8_sse;
        dsp->transform_16x16  = transform_luma_16x16_sse;
        dsp->transform_chroma = transform_chroma_sse;

        dsp->deblock_edge_weak_luma_h     = deblock_edge_weak_luma_h_sse4;
        dsp->deblock_edge_weak_luma_v     = deblock_edge_weak_luma_v_sse4;
        dsp->deblock_edge_strong_luma_h   = deblock_edge_strong_luma_h_sse4;
        dsp->deblock_edge_strong_luma_v   = deblock_edge_strong_luma_v_sse4;
        dsp->deblock_edge_weak_chroma_h   = deblock_edge_weak_chroma_h_sse4;
        dsp->deblock_edge_weak_chroma_v   = deblock_edge_weak_chroma_v_sse4;
        dsp->deblock_edge_strong_chroma_h = deblock_edge_strong_chroma_h_sse4;
        dsp->deblock_edge_strong_chroma_v = deblock_edge_strong_chroma_v_sse4;
        dsp->deblock_motion_edges         = deblock_motion_edges_sse4;
    }

    /* avx2 */
    #ifndef WASM
    if (__builtin_cpu_supports("avx2") && ctx->settings.simd & UNDO264_SIMD_AVX2) { // AVX2 path will probably not be selected at runtime in wasm anyway
        dsp->deblock_edge_weak_luma_h = deblock_edge_weak_luma_h_avx2;
        dsp->deblock_edge_weak_luma_v = deblock_edge_weak_luma_v_avx2;
    }
    #endif
}