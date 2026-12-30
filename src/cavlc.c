//
// Created by gmathix on 3/30/26.
//

#include "cavlc.h"

#include "picture.h"
#include "vlc.h"

#include "util/expgolomb.h"
#include "util/mbutil.h"


/* Optimization history on branch perf-2
 *
 * Commit be1e39ac:
 * - The VLC tables are read in two steps of 8 bits at most, with 2 bytes per entry (coeff_token had two arrays
 *   128kb per nC range), read at an index whose low bits are the next codes : about every read was out of the L1 cache
 * - The numbers of coeffs that nC is predicted from are in a small grid, filled once per macroblock with those of the neighbors
 * - level_prefix is found with a count of leading zeros, and its suffix comes from the same 32 bits
 * - The coeffs go from the bitstream to their place, interleaved for the 8x8 transform ; there were arrays
 *   for the levels and the runs, then a copy
 * - read_residual() is not shared between CABAC and CAVLC anymore, as they had little in common
 * - too many coeffs for the blocks, or runs longer than the zeros that are left, are errors: they wrote out of the block
 *
 *
 */



/* Table 9-5 */
const uint16_t coeff_token_lengths[4][62]={
    {
        1,
        6, 2,            8, 6, 3,        9, 8, 7, 5,    10, 9, 8, 6,
        11,10, 9, 7,    13,11,10, 8,    13,13,11, 9,    13,13,13,10,
        14,14,13,11,    14,14,14,13,    15,15,14,14,    15,15,15,14,
        16,15,15,15,    16,16,16,15,    16,16,16,16,    16,16,16,16,
    },
    {
        2,
        6, 2,            6, 5, 3,        7, 6, 6, 4,     8, 6, 6, 4,
        8, 7, 7, 5,      9, 8, 8, 6,    11, 9, 9, 6,    11,11,11, 7,
        12,11,11, 9,    12,12,12,11,    12,12,12,11,    13,13,13,12,
        13,13,13,13,    13,14,13,13,    14,14,14,13,    14,14,14,14,
    },
    {
        4,
        6, 4,            6, 5, 4,        6, 5, 5, 4,     7, 5, 5, 4,
        7, 5, 5, 4,      7, 6, 6, 4,     7, 6, 6, 4,     8, 7, 7, 5,
        8, 8, 7, 6,      9, 8, 8, 7,     9, 9, 8, 8,     9, 9, 9, 8,
        10, 9, 9, 9,    10,10,10,10,    10,10,10,10,    10,10,10,10,
    },
    {
        6,
        6, 6,           6, 6, 6,        6, 6, 6, 6,     6, 6, 6, 6,
        6, 6, 6, 6,     6, 6, 6, 6,     6, 6, 6, 6,     6, 6, 6, 6,
        6, 6, 6, 6,     6, 6, 6, 6,     6, 6, 6, 6,     6, 6, 6, 6,
        6, 6, 6, 6,     6, 6, 6, 6,     6, 6, 6, 6,     6, 6, 6, 6,
    }
};
const uint16_t coeff_token_bits[4][62]={
    {
        1,
        5, 1,           7, 4, 1,        7, 6, 5, 3,     7, 6, 5, 3,
        7, 6, 5, 4,    15, 6, 5, 4,    11,14, 5, 4,     8,10,13, 4,
        15,14, 9, 4,    11,10,13,12,    15,14, 9,12,    11,10,13, 8,
        15, 1, 9,12,    11,14,13, 8,     7,10, 9,12,     4, 6, 5, 8,
    },
    {
        3,
        11, 2,           7, 7, 3,        7,10, 9, 5,     7, 6, 5, 4,
        4, 6, 5, 6,     7, 6, 5, 8,    15, 6, 5, 4,    11,14,13, 4,
        15,10, 9, 4,    11,14,13,12,     8,10, 9, 8,    15,14,13,12,
        11,10, 9,12,     7,11, 6, 8,     9, 8,10, 1,     7, 6, 5, 4,
    },
    {
        15,
        15,14,          11,15,13,        8,12,14,12,    15,10,11,11,
        11, 8, 9,10,     9,14,13, 9,     8,10, 9, 8,    15,14,13,13,
        11,14,10,12,    15,10,13,12,    11,14, 9,12,     8,10,13, 8,
        13, 7, 9,12,     9,12,11,10,     5, 8, 7, 6,     1, 4, 3, 2,
    },
    {
        3,
        0, 1,           4, 5, 6,        8, 9,10,11,    12,13,14,15,
        16,17,18,19,    20,21,22,23,    24,25,26,27,    28,29,30,31,
        32,33,34,35,    36,37,38,39,    40,41,42,43,    44,45,46,47,
        48,49,50,51,    52,53,54,55,    56,57,58,59,    60,61,62,63,
    }
};



static const uint8_t total_coeffs[62] = {
     0, 1, 1, 2, 2, 2, 3, 3,
     3, 3, 4, 4, 4, 4, 5, 5,
     5, 5, 6, 6, 6, 6, 7, 7,
     7, 7, 8, 8, 8, 8, 9, 9,
     9, 9,10,10,10,10,11,11,
    11,11,12,12,12,12,13,13,
    13,13,14,14,14,14,15,15,
    15,15,16,16,16,16,
};
static const uint8_t trailing_ones[62] = {
    0,0,1,0,1,2,0,1,2,3,
    0,1,2,3,0,1,2,3,0,1,
    2,3,0,1,2,3,0,1,2,3,
    0,1,2,3,0,1,2,3,0,1,
    2,3,0,1,2,3,0,1,2,3,
    0,1,2,3,0,1,2,3,0,1,2,3
};

const uint16_t coeff_token_cr420_lengths[14] = {
     2,
     6,  1,            6,  6,  3,         6,  7,  7,  6,     6,  8,  8,  7
};
const uint16_t coeff_token_cr420_bits[14] = {
    1,
    7,  1,             4,  6,  1,         3,  3,  2,  5,     2,  3,  2,  0
};

const uint16_t coeff_token_cr422_lengths[30] = {
     1,
     7,  2,            7,  7,  3,         9,  7,  7,  5,    9,  9,  7,  6,
    10, 10,  9,  7,   11, 11, 10,  7,    12, 12, 11, 10,   13, 12, 12, 11
};
const uint16_t coeff_token_cr422_bits[30] = {
     1,
    15,  1,            14, 13,  1,        7, 12, 11,  1,    6,  5, 10,  1,
     7,  6,  4,  9,     7,  6,  5,  8,    7,  6,  5,  4,    7,  5,  4,  4
};





/* Table 9-7/8 */
const uint16_t total_zeros_lengths[15][16]= {
    {1,3,3,4,4,5,5,6,6,7,7,8,8,9,9,9},
    {3,3,3,3,3,4,4,4,4,5,5,6,6,6,6},
    {4,3,3,3,4,4,3,3,4,5,5,6,5,6},
    {5,3,4,4,3,3,3,4,3,4,5,5,5},
    {4,4,4,3,3,3,3,3,4,5,4,5},
    {6,5,3,3,3,3,3,3,4,3,6},
    {6,5,3,3,3,2,3,4,3,6},
    {6,4,5,3,2,2,3,3,6},
    {6,6,4,2,2,3,2,5},
    {5,5,3,2,2,2,4},
    {4,4,3,3,1,3},
    {4,4,2,1,3},
    {3,3,1,2},
    {2,2,1},
    {1,1},
};

const uint16_t total_zeros_bits[15][16]= {
    {1,3,2,3,2,3,2,3,2,3,2,3,2,3,2,1},
    {7,6,5,4,3,5,4,3,2,3,2,3,2,1,0},
    {5,7,6,5,4,3,4,3,2,3,2,1,1,0},
    {3,7,5,4,6,5,4,3,3,2,2,1,0},
    {5,4,3,7,6,5,4,3,2,1,1,0},
    {1,1,7,6,5,4,3,2,1,1,0},
    {1,1,5,4,3,3,2,1,1,0},
    {1,1,1,3,3,2,2,1,0},
    {1,0,1,3,2,1,1,1},
    {1,0,1,3,2,1,1},
    {0,1,1,2,1,3},
    {0,1,1,1,1},
    {0,1,1,1},
    {0,1,1},
    {0,1},
};



/* Table 9-9a */
const uint16_t total_zeros_cr420_lengths[3][4] = {
    {1, 2, 3, 3},
    {1, 2, 2},
    {1, 1}
};
const uint16_t total_zeros_cr420_bits[3][4] = {
    {1, 1, 1, 0},
    {1, 1, 0},
    {1, 0}
};


/* Table 9-9b */
const uint16_t total_zeros_cr422_lengths[7][8] = {
    {1, 3, 3, 4, 4, 4, 5, 5},
    {3, 2, 3, 3, 3, 3, 3},
    {3, 3, 2, 2, 3, 3},
    {3, 2, 2, 2, 3},
    {2, 2, 2, 2},
    {2, 2, 1},
    {1, 1}
};
const uint16_t total_zeros_cr422_bits[7][8] = {
    {1, 2, 3, 2, 3, 1, 1, 0},
    {0, 1, 1, 4, 5, 6, 7},
    {0, 1, 1, 2, 6, 7},
    {6, 0, 1, 2, 7},
    {0, 1, 2, 3},
    {0, 1, 1},
    {0, 1}
};


/* Table 9-10 */
const uint16_t run_before_lengths[7][15]={
    {1,1},
    {1,2,2},
    {2,2,2,2},
    {2,2,2,3,3},
    {2,2,3,3,3,3},
    {2,3,3,3,3,3,3},
    {3,3,3,3,3,3,3,4,5,6,7,8,9,10,11},
};

const uint16_t run_before_bits[7][15]={
    {1,0},
    {1,1,0},
    {3,2,1,0},
    {3,2,1,1,0},
    {3,2,3,2,1,0},
    {3,0,1,3,2,5,4},
    {7,6,5,4,3,2,1,1,1,1,1,1,1,1,1},
};

static const uint8_t nc_to_index[17] = {
    0,0,1,1,2,2,2,2,3,3,3,3,3,3,3,3,3
};




CavlcContext *make_cavlc_ctx(void) {
    CavlcContext *cavlc = calloc(1, sizeof(CavlcContext));
    if (!cavlc) return NULL;

    return cavlc;
}

void free_cavlc_ctx(CavlcContext *cavlc) {
    if (cavlc->vlc_initialized) {
        free_multi_vlc(&cavlc->coeff_token_cr420_vlc);
        free_multi_vlc(&cavlc->coeff_token_cr422_vlc);
        free_multi_vlc(&cavlc->coeff_token_vlc);
        free_multi_vlc(&cavlc->total_zeros_cr420_vlc);
        free_multi_vlc(&cavlc->total_zeros_cr422_vlc);
        free_multi_vlc(&cavlc->total_zeros_vlc);
        free_multi_vlc(&cavlc->run_before_vlc);
    }
    free(cavlc);
}

#define BUILD_VLCS(vlc, table) do {                                                                       \
        int num = sizeof(table ## _lengths) / sizeof(table ## _lengths[0]);                         \
        int size = sizeof(table ## _lengths[0]) / sizeof(table ## _lengths[0][0]);                  \
        init_multi_vlc(vlc, num, ctx);                                                                    \
        for (int i = 0; i < num; i++) {                                                                   \
            build_vlc(&(vlc)->tables[i], table ## _lengths[i], table ## _bits[i], size, ctx);             \
        }                                                                                                 \
    } while (0)

void cavlc_init(Undo264Context *ctx, CavlcContext *cavlc) {
    BUILD_VLCS(&cavlc->coeff_token_vlc, coeff_token);
    BUILD_VLCS(&cavlc->total_zeros_vlc, total_zeros);
    BUILD_VLCS(&cavlc->total_zeros_cr420_vlc, total_zeros_cr420);
    BUILD_VLCS(&cavlc->total_zeros_cr422_vlc, total_zeros_cr422);
    BUILD_VLCS(&cavlc->run_before_vlc, run_before);

    init_multi_vlc(&cavlc->coeff_token_cr420_vlc, 1, ctx);
    init_multi_vlc(&cavlc->coeff_token_cr422_vlc, 1, ctx);
    build_vlc(&cavlc->coeff_token_cr420_vlc.tables[0], coeff_token_cr420_lengths, coeff_token_cr420_bits, 14, ctx);
    build_vlc(&cavlc->coeff_token_cr422_vlc.tables[0], coeff_token_cr422_lengths, coeff_token_cr422_bits, 30, ctx);

    cavlc->vlc_initialized = 1;
}


/* 9.2.2 */
static always_inline void read_levels(int16_t level[16], int total, int ones, Undo264Context *ctx) {
    BitReader *br = ctx->br;

    uint32_t bits = bitreader_next32(br);
    for (int i = 0; i < ones; i++) {
        level[i] = (int16_t)(1 - 2 * (int)(bits >> 31));
        bits <<= 1;
    }
    bitreader_skip_bits(br, ones);

    int suffix_length = total > 10 && ones < 3 ? 1 : 0;
    for (int i = ones; i < total; i++) {
        bits = bitreader_next32(br);
        DEC_CHECK(ctx, bits != 0, UNDO264_ERR_BITSTREAM, "level_prefix is too long, or past the end of the data");
        int prefix = __builtin_clz(bits);

        int suffix_size = suffix_length;
        if (prefix == 14 && suffix_length == 0) suffix_size = 4;
        else if (prefix >= 15)                  suffix_size = prefix - 3;

        unsigned suffix = 0;
        if (prefix <= 15) {
            if (suffix_size > 0) suffix = bits << (prefix + 1) >> (32 - suffix_size);
            bitreader_skip_bits(br, prefix + 1 + suffix_size);
        } else {
            bitreader_skip_bits(br, prefix + 1);
            suffix = bitreader_read_bits(br, suffix_size);
        }

        int code = (_min(15, prefix) << suffix_length) + (int)suffix;
        if (prefix >= 15 && suffix_length == 0) code += 15;
        if (prefix >= 16)                       code += (1 << (prefix - 3)) - 4096;
        if (i == ones && ones < 3)              code += 2;

        int abs_level = (code + 2) >> 1;
        level[i] = (int16_t)(code & 1 ? -abs_level : abs_level);

        if (suffix_length == 0) suffix_length = 1;
        if (abs_level > 3 << (suffix_length - 1) && suffix_length < 6) suffix_length++;
    }
}

/* 7.3.5.3.2 */
int residual_block_cavlc(int16_t *coeffs, int step, int max_coeffs, int nC, Undo264Context *ctx) {
    CavlcContext *cavlc = ctx->cavlc;
    BitReader *br = ctx->br;

    VLCTable *token_vlc = nC >= 0  ? &cavlc->coeff_token_vlc.tables[nc_to_index[nC]]
                              : nC == -1 ? &cavlc->coeff_token_cr420_vlc.tables[0]
                              :            &cavlc->coeff_token_cr422_vlc.tables[0];
    int token = read_vlc(token_vlc, br);
    int total = total_coeffs[token];
    if (total == 0) return 0;

    DEC_CHECK(ctx, total <= max_coeffs && bitreader_bits_remaining(br) > 0, UNDO264_ERR_BITSTREAM,
        "%d coefficients in a block of %d, %zu bits left", total, max_coeffs, bitreader_bits_remaining(br));

    int16_t level[16];
    read_levels(level, total, trailing_ones[token], ctx);

    int zeros_left = 0;
    if (total < max_coeffs) {
        MultiVLC *zeros_vlc = max_coeffs > 8 ? &cavlc->total_zeros_vlc
                                  : max_coeffs > 4 ? &cavlc->total_zeros_cr422_vlc : &cavlc->total_zeros_cr420_vlc;
        zeros_left = read_vlc(&zeros_vlc->tables[total-1], br);
    }

    // from the last coeff which comes first
    int pos = total - 1 + zeros_left;
    DEC_CHECK(ctx, pos < max_coeffs, UNDO264_ERR_BITSTREAM, "coefficient %d in a block of %d", pos, max_coeffs);
    coeffs[pos * step] = level[0];
    for (int i = 1; i < total; i++) {
        if (zeros_left > 0) {
            int run = read_vlc(&cavlc->run_before_vlc.tables[_min(zeros_left, 7) - 1], br);
            DEC_CHECK(ctx, run <= zeros_left, UNDO264_ERR_BITSTREAM, "run_before is too long: %d of %d zeros", run, zeros_left);
            zeros_left -= run;
            pos -= run;
        }
        coeffs[--pos * step] = level[i];
    }

    return total;
}
