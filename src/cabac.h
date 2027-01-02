//
// Created by gmathix on 7/16/26.
//

#ifndef H264_DECODER_CABAC_H
#define H264_DECODER_CABAC_H


#include "mb.h"

/* Optimization history on branch perf-2
 *
 *
 * Commit a1364f5b:
 * - codIOffset is the top of a 64-bit register, that is refilled 5 bytes at a time. It was read one bit at
 *   a time, through the bit reader and its checks. The position goes back to the bitreader for I_PCM only.
 * - pStateIdx and valMPS are in the same byte, in the context instead of 2 allocations. The next state
 *   comes from a table, and the least probable symbol is selected with a mask.
 * - The coeffs of a block are read by one function, with the engine in registers, that keeps the positions of the
 *   significant ones instead of going over the 64 flags again
 */

extern const int8_t  cabac_init_vars[4][1024][2];
extern const uint8_t range_tab_lps[64][4];
extern const int8_t  trans_idx[2][64];


typedef struct CabacEngine {
    uint64_t value;       // codIOffset, then `bits` bits of the stream that are not used yet
    uint32_t range;       // codIRange
    int      bits;

    const uint8_t *data;
    size_t size, pos;     // in bytes ,pos: next one to load, it can go past the end, where 0 are read
} CabacEngine ;

typedef struct CabacContext {
    CabacEngine engine;
    uint8_t state[1024];         // pStateIdx << 1 | valMPS
    uint8_t next_state[2][128];  // after the most probable symbol, and after the other one
} CabacContext ;


/* a bin uses 6 bits at most: the smallest codIRangeLPS is 6 (2 for the terminating bin, after which nothing is decoded) */
#define CABAC_MIN_BITS 8


CabacContext *make_cabac_ctx(void);
void free_cabac_ctx(CabacContext *cactx);

void cabac_init(Undo264Context *ctx);
void cabac_init_engine(Undo264Context *ctx);

/* gives the position back to the bit reader, once a terminating bin was 1 */
void cabac_leave_engine(Undo264Context *ctx);


static always_inline void cabac_refill(CabacEngine *e) {
    if (e->pos + 8 <= e->size) {
        uint64_t next;
        memcpy(&next, e->data + e->pos, 8);
        e->value = e->value << 40 | __builtin_bswap64(next) >> 24;
    } else {
        for (size_t i = e->pos; i < e->pos + 5; i++) e->value = e->value << 8 | (i < e->size ? e->data[i] : 0);
    }
    e->pos  += 5;
    e->bits += 40;
}

/* more bits were used than there are */
static always_inline bool cabac_overread(CabacEngine *e) {
    return e->pos * 8 > e->size * 8 + (size_t)e->bits;
}


/* 9.3.3.2.1
 * no branch on the bin (except at 84): it is the least predictable thing there is, until branch predictors get smarter */
static always_inline int cabac_decode(CabacEngine *e, uint8_t *state, uint8_t next_state[2][128]) {
    unsigned s         = *state;
    uint32_t range_lps = range_tab_lps[s >> 1][e->range >> 6 & 3];
    uint32_t range_mps = e->range - range_lps;
    uint64_t scaled    = (uint64_t)range_mps << e->bits;

    unsigned lps  = e->value >= scaled;
    uint64_t mask = -(uint64_t)lps; // all 1s for LPS, all 0s for MPS

    e->value -= scaled & mask;
    uint32_t range = (range_lps & (uint32_t)mask) | (range_mps & (uint32_t)(~mask));
    *state = next_state[lps][s];

    /* 9.3.3.2.2 */
    int shift = __builtin_clz(range) - 23;
    e->range = range << shift;
    e->bits -= shift;
    if (e->bits < CABAC_MIN_BITS) cabac_refill(e);

    return (int)((s & 1) ^ lps);
}

/* 9.3.3.2.3 */
static always_inline int cabac_decode_bypass(CabacEngine *e) {
    e->bits--;
    uint64_t scaled = (uint64_t)e->range << e->bits;
    unsigned bin = e->value >= scaled;
    e->value -= scaled & -(uint64_t)bin;
    if (e->bits < CABAC_MIN_BITS) cabac_refill(e);
    return (int)bin;
}


static always_inline int cabac_get_bit(Undo264Context *ctx, int ctxIdx) {
    CabacContext *cactx = ctx->cabac;
    return cabac_decode(&cactx->engine, &cactx->state[ctxIdx], cactx->next_state);
}

static always_inline int cabac_get_bit_bypass(Undo264Context *ctx) {
    return cabac_decode_bypass(&ctx->cabac->engine);
}

/* 9.3.3.2.2.3 */
static always_inline int cabac_get_bit_term(Undo264Context *ctx) {
    CabacEngine *e = &ctx->cabac->engine;

    e->range -= 2;
    if (e->value >= (uint64_t)e->range << e->bits) return 1;

    int shift  = e->range < 256; // it was 256 or more
    e->range <<= shift;
    e->bits   -= shift;
    if (e->bits < CABAC_MIN_BITS) cabac_refill(e);
    return 0;
}

void residual_block_cabac(Macroblock *mb, int blkIdx, int iCbCr, BlockType blockType, int16_t *coeffLevel, int maxNumCoeff,
                          Undo264Context *ctx);


#endif //H264_DECODER_CABAC_H