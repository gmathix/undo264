//
// Created by gmathix on 3/30/26.
//

#ifndef H264_CAVLC_H
#define H264_CAVLC_H



#include "global.h"
#include "mb.h"
#include "slice.h"
#include "vlc.h"


extern const uint16_t coeff_token_lengths      [4][62];
extern const uint16_t coeff_token_bits         [4][62];

extern const uint16_t coeff_token_cr420_lengths   [14];
extern const uint16_t coeff_token_cr420_bits      [14];

extern const uint16_t coeff_token_cr422_lengths   [30];
extern const uint16_t coeff_token_cr422_bits      [30];

extern const uint16_t total_zeros_lengths     [15][16];
extern const uint16_t total_zeros_bits        [15][16];

extern const uint16_t total_zeros_cr420_lengths [3][4];
extern const uint16_t total_zeros_cr420_bits    [3][4];
extern const uint16_t total_zeros_cr422_lengths [7][8];
extern const uint16_t total_zeros_cr422_bits    [7][8];

extern const uint16_t run_before_lengths        [7][15];
extern const uint16_t run_before_bits           [7][15];



typedef struct CavlcContext {
    int vlc_initialized;

    MultiVLC coeff_token_vlc;
    MultiVLC coeff_token_cr420_vlc;
    MultiVLC coeff_token_cr422_vlc;

    MultiVLC total_zeros_vlc;
    MultiVLC total_zeros_cr420_vlc;
    MultiVLC total_zeros_cr422_vlc;

    MultiVLC run_before_vlc;
} CavlcContext;


CavlcContext *make_cavlc_ctx(void);
void free_cavlc_ctx(CavlcContext *cavlc);
void cavlc_init(Undo264Context *ctx, CavlcContext *cavlc);


/* returns how many coeffs are not 0 */
int residual_block_cavlc(int16_t *coeffs, int step, int max_coeffs, int nC, Undo264Context *ctx);


/* number of coefficients of the neighbors that are not available, in the grids given to cavlc_predict_nC() */
#define COEFFS_UNAVAILABLE 64

/*  counts: position of the block in a grid (GRID_STRIDE) of the number of coefficients of each block */
static always_inline int cavlc_predict_nC(uint8_t *counts) {
    int sum = counts[-1] + counts[-GRID_STRIDE];
    return sum < COEFFS_UNAVAILABLE ? (sum + 1) >> 1 : sum % COEFFS_UNAVAILABLE;
}

#endif //H264_CAVLC_H