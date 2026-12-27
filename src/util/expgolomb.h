//
// Created by gmathix on 3/18/26.
//

#ifndef H264_EXPGOLOMB_H
#define H264_EXPGOLOMB_H


#include <stdint.h>

#include "bitreader.h"

//
// Created by gmathix on 3/18/26.
//

#include "expgolomb.h"

#include <stdio.h>


static const uint8_t cbp_tableA_intra[48] = {
    47, 31, 15,  0, 23, 27, 29, 30,
     7, 11, 13, 14, 39, 43, 45, 46,
    16,  3,  5, 10, 12, 19, 21, 26,
    28, 35, 37, 42, 44,  1,  2,  4,
     8, 17, 18, 20, 24,  6,  9, 22,
    25, 32, 33, 34, 36, 40, 38, 41
};

static const uint8_t cbp_tableA_inter[48] = {
     0, 16,  1,  2,  4,  8, 32,  3,
     5, 10, 12, 15, 47,  7, 11, 13,
    14,  6,  9, 31, 35, 37, 42, 44,
    33, 34, 36, 40, 39, 43, 45, 46,
    17, 18, 20, 24, 19, 21, 26, 28,
    23, 27, 29, 30, 22, 25, 38, 41

};

static const uint8_t cbp_tableB_intra[16] = {
    15,  0,  7, 11, 13, 14,  3,  5,
    10, 12,  1,  2,  4,  8,  6,  9
};

static const uint8_t cbp_tableB_inter[16] = {
    0,  1,  2,  4,  8,  3,  5, 10,
   12, 15,  7, 11, 13, 14,  6,  9
};


static always_inline uint32_t read_u(BitReader *br, int n) {
    return bitreader_read_bits(br, n);
}

/* parsing process described in §9.1 */
static always_inline uint32_t read_ue(BitReader *br) {
    int leadingZeroBits = 0;
    while (!bitreader_read_bits(br, 1)) {
        /* codeNum goes up to 2^32 - 2, so there can not be more than 31 */
        if (UNLIKELY(++leadingZeroBits > 31)) {
            if (br->jmp_armed) FAIL(br->err, br->err_jmp, UNDO264_ERR_BITSTREAM, "invalid Exp-Golomb code");
            return UINT32_MAX;
        }
    }

    return (UINT32_C(1) << leadingZeroBits) - 1 + bitreader_read_bits(br, leadingZeroBits);
}

static always_inline int32_t read_se(BitReader *br) {
    uint32_t ue = read_ue(br);

    return ue & 1 ? (int32_t)(ue / 2 + 1) : -(int32_t)(ue / 2);
}

static always_inline uint32_t read_te(BitReader *br, int max) {
    if (max == 1) return !read_u(br, 1);
    return read_ue(br);
}

static always_inline uint32_t map_coded_block_pattern(uint32_t codeNum, int chromaArrayType, int isIntra) {
    if (chromaArrayType == 1 || chromaArrayType == 2) {
        if (codeNum > 47) return -1;
        return isIntra
            ? cbp_tableA_intra[codeNum]
            : cbp_tableA_inter[codeNum];
    }
    if (chromaArrayType == 0 || chromaArrayType == 3) {
        if (codeNum > 15) return -1;
        return isIntra
            ? cbp_tableB_intra[codeNum]
            : cbp_tableB_inter[codeNum];
    }
    return -1;
}



#endif //H264_EXPGOLOMB_H