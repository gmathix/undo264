//
// Created by gmathix on 4/15/26.
//

#ifndef H264_DEQUANT_H
#define H264_DEQUANT_H


#include "global.h"

#include "undo264_internal.h"
#include "util/bitreader.h"


/* default scaling lists */

extern const int16_t flat_4x4_16[16];
extern const int16_t default_4x4_intra[16];
extern const int16_t default_4x4_inter[16];

extern const int16_t flat_8x8_16[64];
extern const int16_t default_8x8_intra[64];
extern const int16_t default_8x8_inter[64];

extern const int norm_adjust_4x4[6][3];
extern const int norm_adjust_8x8[6][6];


extern const uint8_t scaling_list_indices[2][2][3];





void parse_scaling_list(int16_t *scaling_list, int size, bool *useDefault, BitReader *br);

/* all lists set to Flat_4x4_16 / Flat_8x8_16 (what a stream without any scaling matrix uses) */
void scaling_lists_flat(ScalingLists *lists);

/* derives list 'index' (0-5: 4x4, 6-7: 8x8) of 'cur' when it is not signalled, or when it is signalled
 * with useDefaultScalingMatrixFlag = 1 (then pass useDefault = true), see Table 7-2.
 * seq == NULL selects fall-back rule set A (lists 0, 3, 6, 7 fall back to the Default lists),
 * otherwise rule set B (they fall back to the lists of 'seq', the sequence-level lists).
 * Lists that fall back to the previous list (1, 2, 4, 5) read it from 'cur', so lists must be
 * derived in index order. */
void scaling_list_fallback(int index, bool useDefault, const ScalingLists *seq, ScalingLists *cur);

void precompute_4x4_scales(int16_t (*scalingList4x4)[16], const Undo264Context *ctx);
void precompute_8x8_scales(int16_t (*scalingList8x8)[64], const Undo264Context *ctx);



#endif //H264_DEQUANT_H