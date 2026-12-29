//
// Created by gmathix on 6/26/26.
//

#ifndef H264_DECODER_DEBLOCK_H
#define H264_DECODER_DEBLOCK_H



#include "picture.h"
#include "slice.h"


/* the filters get the tc0 of the 4 blocks along an edge in 32 bits, the first one in the low byte, -1 where there is no filtering */
static always_inline int edge_tc0_of(uint32_t tc0, int blk) {
    return (int8_t)(tc0 >> (8 * blk));
}


/* Same masks as motion_differs() (dsp/deblock.c), for the reference pictures: all the blocks of a 8x8 partition have the same
 * one, so only the edges between the partitions are looked at */
static always_inline uint32_t refs_differ(uint16_t id[4], uint16_t inside[4], uint16_t left[4], uint16_t top[4]) {
    return (id[0] != left[1]   ? 0x00000011u : 0) | (id[1] != inside[0] ? 0x00000044u : 0) |
           (id[2] != left[3]   ? 0x00001100u : 0) | (id[3] != inside[2] ? 0x00004400u : 0) |
           (id[0] != top[2]    ? 0x00030000u : 0) | (id[1] != top[3]    ? 0x000C0000u : 0) |
           (id[2] != inside[0] ? 0x03000000u : 0) | (id[3] != inside[1] ? 0x0C000000u : 0);
}

/* the edges inside the 8x8 partitions, where the pictures only differ if one list is compared with the other */
static always_inline uint32_t lists_differ(MbRefs *refs) {
    return (refs->id[L0][0] != refs->id[L1][0] ? 0x00300022u : 0) | (refs->id[L0][1] != refs->id[L1][1] ? 0x00C00088u : 0) |
           (refs->id[L0][2] != refs->id[L1][2] ? 0x30002200u : 0) | (refs->id[L0][3] != refs->id[L1][3] ? 0xC0008800u : 0);
}

static always_inline bool uses_l1(MbRefs *refs) {
    return (refs->id[L1][0] | refs->id[L1][1] | refs->id[L1][2] | refs->id[L1][3]) != 0;
}

/* Body of the deblock_motion_edges() functions, that tell where bS is 1 when there are no coefficients: on the left (bits 0-15)
 * and top (16-31) edges of the 4x4 blocks where the reference pictures, or their number, or the vectors are different.
 * `mv` and `refs` point at the macroblock, `left` and `top` are the offsets of its neighbours.
 *
 * Which list a picture comes from does not matter: two blocks have the same motion if L0 is like L0 and L1 like L1, or if L0
 * is like L1 and L1 like L0. An unused list has id 0 and a null vector, so it is compared like the others */
#define MOTION_EDGES(mv_differs)                                                                                     \
    MbRefs *l = refs + left, *t = refs + top;                                                                        \
    int16_t (*mv_l)[16][2] = mv[left], (*mv_t)[16][2] = mv[top];                                                     \
                                                                                                                     \
    uint32_t differs = refs_differ(refs->id[L0], refs->id[L0], l->id[L0], t->id[L0])                                 \
                     | mv_differs(mv[0][L0], mv[0][L0], mv_l[L0], mv_t[L0]);                                         \
    if (!uses_l1(refs) && !uses_l1(l) && !uses_l1(t)) return differs;                                                \
                                                                                                                     \
    differs |= refs_differ(refs->id[L1], refs->id[L1], l->id[L1], t->id[L1])                                         \
             | mv_differs(mv[0][L1], mv[0][L1], mv_l[L1], mv_t[L1]);                                                 \
    if (differs == 0) return 0;                                                                                      \
                                                                                                                     \
    uint32_t crossed = lists_differ(refs)                                                                            \
                     | refs_differ(refs->id[L0], refs->id[L1], l->id[L1], t->id[L1])                                 \
                     | refs_differ(refs->id[L1], refs->id[L0], l->id[L0], t->id[L0]);                                \
    if ((differs & ~crossed) == 0) return differs;                                                                   \
    crossed |= mv_differs(mv[0][L0], mv[0][L1], mv_l[L1], mv_t[L1])                                                  \
             | mv_differs(mv[0][L1], mv[0][L0], mv_l[L0], mv_t[L0]);                                                 \
    return differs & crossed;



void deblock_slice(Picture *pic, SliceHeader *sh, Undo264Context *ctx);



#endif //H264_DECODER_DEBLOCK_H
