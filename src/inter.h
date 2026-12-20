//
// Created by gmathix on 5/2/26.
//

#ifndef H264_DECODER_INTER_H
#define H264_DECODER_INTER_H


#include "emmintrin.h"

#include "global.h"

#include "undo264_internal.h"
#include "slice.h"
#include "picture.h"


static always_inline void derive_pred_weights(int refL0, int refL1, bool predFlagL0, bool predFlagL1, Undo264Context *ctx) {
    Picture *currPic = ctx->curr_pic;
    SliceHeader *sh  = currPic->sh;
    PPS *pps         = sh->pps;

    bool implicitMode = (pps->weighted_bipred_idc == 2 && IS_B_SLICE(sh->slice_type) && predFlagL0 && predFlagL1);
    bool explicitMode = !implicitMode &&
                        ((pps->weighted_bipred_idc == 1 && IS_B_SLICE(sh->slice_type) && (predFlagL0 || predFlagL1)) ||
                        (pps->weighted_pred_flag == 1 && IS_P_SLICE(sh->slice_type) && predFlagL0));

    ctx->wpred.is_active = implicitMode || explicitMode;


    if (implicitMode) {
        for (int i = 0; i < 3; i++) {
            ctx->wpred.logWD[i] = 5;
            ctx->wpred.offset[L0][i] = ctx->wpred.offset[L1][i] = 0;
        }

        Picture *pic0 = ctx->dpb->refs[L0][1+refL0];
        Picture *pic1 = ctx->dpb->refs[L1][1+refL1];

        int td = _clip3(-128, 127, pic1->poc - pic0->poc);

        if (td == 0 ||
            pic_is_long_term_in(pic0, currPic->view_idx) || pic_is_long_term_in(pic1, currPic->view_idx)) {
            for (int i = 0; i < 3; i++) {
                ctx->wpred.weight[L0][i] = ctx->wpred.weight[L1][i] = 32;
            }
        } else {
            int tb = _clip3(-128, 127, currPic->poc - pic0->poc);
            int tx = (16384 + _abs(td / 2)) / td;
            int distScaleFactor = _clip3(-1024, 1023, (tb * tx + 32) >> 6);

            if (((distScaleFactor >> 2) < -64) || ((distScaleFactor >> 2) > 128)) {
                for (int i = 0; i < 3; i++) {
                    ctx->wpred.weight[L0][i] = ctx->wpred.weight[L1][i] = 32;
                }
            } else {
                for (int i = 0; i < 3; i++) {
                    ctx->wpred.weight[L0][i] = 64 - (distScaleFactor >> 2);
                    ctx->wpred.weight[L1][i] = distScaleFactor >> 2;
                }
            }
        }
    }
    else if (explicitMode) {
        ctx->wpred.logWD[0]      = ctx->wpred.luma_log2_weight_denom;
        ctx->wpred.weight[L0][0] = ctx->wpred.luma_weight[L0][refL0];
        ctx->wpred.weight[L1][0] = ctx->wpred.luma_weight[L1][refL1];
        ctx->wpred.offset[L0][0] = ctx->wpred.luma_offset[L0][refL0];
        ctx->wpred.offset[L1][0] = ctx->wpred.luma_offset[L1][refL1];

        for (int i = 0; i < 2; i++) {
            ctx->wpred.logWD[1+i]      = ctx->wpred.chroma_log2_weight_denom;
            ctx->wpred.weight[L0][1+i] = ctx->wpred.chroma_weight[L0][refL0][i];
            ctx->wpred.weight[L1][1+i] = ctx->wpred.chroma_weight[L1][refL1][i];
            ctx->wpred.offset[L0][1+i] = ctx->wpred.chroma_offset[L0][refL0][i];
            ctx->wpred.offset[L1][1+i] = ctx->wpred.chroma_offset[L1][refL1][i];
        }
    }
}






#endif //H264_DECODER_INTER_H