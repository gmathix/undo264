//
// Created by gmathix on 7/16/26.
//

#ifndef H264_DECODER_CABAC_H
#define H264_DECODER_CABAC_H


#include "mb.h"



extern const int8_t  cabac_init_vars[4][1024][2];
extern const int16_t range_tab_lps[64][4];
extern const int8_t  trans_idx[2][64];

extern const int8_t p_state_idx[1024];
extern const int8_t val_mps[1024];

typedef struct CabacContext {
    int16_t codIRange;
    int16_t codIOffset;

    int8_t *p_state_idx;
    int8_t *val_mps;
} CabacContext ;





CabacContext *make_cabac_ctx(Undo264Context *ctx);
void free_cabac_ctx(CabacContext *cactx);




void cabac_init(const Undo264Context *ctx);
void cabac_init_ctx_vars(CabacContext *cactx, Slice *slice, int idc);
void cabac_init_engine(const Undo264Context *ctx);


static always_inline int renorm(int bin, CabacContext *cactx, const Undo264Context *ctx) {
    while (cactx->codIRange < 256) {
        cactx->codIRange <<= 1;
        cactx->codIOffset = (cactx->codIOffset << 1) | read_u(ctx->br, 1);
    }

    return bin;
}

static always_inline int cabac_get_bit(const Undo264Context *ctx, int ctxIdx) {
    CabacContext *cactx = ctx->cabac;


    int qCodIRangeIdx    = (cactx->codIRange >> 6) & 3;
    int8_t  pStateIdx    = cactx->p_state_idx[ctxIdx];
    int8_t  valMPS       = cactx->val_mps[ctxIdx];
    int16_t codIRangeLPS = range_tab_lps[pStateIdx][qCodIRangeIdx];

    cactx->codIRange -= codIRangeLPS;


    int bin;

    if (cactx->codIOffset >= cactx->codIRange) {
        bin = 1 - valMPS;
        cactx->codIOffset -= cactx->codIRange;
        cactx->codIRange = codIRangeLPS;
        if (pStateIdx == 0) {
            cactx->val_mps[ctxIdx] = 1 - valMPS;
        }
        cactx->p_state_idx[ctxIdx] = trans_idx[1][pStateIdx];
    } else {
        bin = valMPS;
        cactx->p_state_idx[ctxIdx] = trans_idx[0][pStateIdx];
    }


    return renorm(bin, cactx, ctx);
}



int cabac_get_bit_term(const Undo264Context *ctx);
int cabac_get_bit_bypass(const Undo264Context *ctx);
void  residual_block_cabac   (Macroblock *mb, int blkIdx, int iCbCr, BlockType blockType, int16_t *coeffLevel,
    int startIdx, int endIdx, int maxNumCoeff, bool isLuma,
    struct SliceHeader *sh, const Undo264Context *ctx);


#endif //H264_DECODER_CABAC_H