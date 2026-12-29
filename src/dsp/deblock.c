//
// Created by gmathix on 8/31/26.
//


#include "../loopfilter.h"
#include "../global.h"


void deblock_edge_weak_luma_h(uint8_t *dst, int stride, int alpha, int beta, uint32_t tc0_edge) {

    uint8_t p0, p1, p2, q0, q1, q2;
    int aP, aQ;

    for (int edge = 0; edge < 4; edge++) {
        int tc0 = edge_tc0_of(tc0_edge, edge);
        if (tc0 < 0) {
            dst += 4;
            continue;
        }

        for (int i = 0; i < 4; i++) {
            p0 = dst[-1*stride];  p1 = dst[-2*stride];  p2 = dst[-3*stride];
            q0 = dst[ 0*stride];  q1 = dst[ 1*stride];  q2 = dst[ 2*stride];

            if (ABS(p0 - q0) < alpha &&
                ABS(p1 - p0) < beta &&
                ABS(q1 - q0) < beta) {

                aP = ABS(p2 - p0);
                aQ = ABS(q2 - q0);

                int t = tc0 + ((aP < beta) + (aQ < beta));
                int delta = CLIP3(-t, t, (((q0 - p0) * (1 << 2)) + (p1 - q1) + 4) >> 3);

                if (aP < beta) {
                    /*p1*/ dst[-2*stride] += CLIP3(-tc0, tc0, (p2 + ((p0 + q0 + 1) >> 1) - (p1 << 1)) >> 1);
                }
                if (aQ < beta) {
                    /*q1*/ dst[ 1*stride] += CLIP3(-tc0, tc0, (q2 + ((p0 + q0 + 1) >> 1) - (q1 << 1)) >> 1);
                }
                /*p0*/     dst[-1*stride] = CLIP3(0, MAX_U8, p0 + delta);
                /*q0*/     dst[ 0*stride] = CLIP3(0, MAX_U8, q0 - delta);
            }

            dst++;
        }
    }
}

void deblock_edge_weak_luma_v(uint8_t *dst, int stride, int alpha, int beta, uint32_t tc0_edge) {

    uint8_t p0, p1, p2, q0, q1, q2;
    int aP, aQ;

    for (int edge = 0; edge < 4; edge++) {
        int tc0 = edge_tc0_of(tc0_edge, edge);
        if (tc0 < 0) {
            dst += 4*stride;
            continue;
        }

        for (int i = 0; i < 4; i++) {
            p0 = dst[-1];  p1 = dst[-2];  p2 = dst[-3];
            q0 = dst[ 0];  q1 = dst[ 1];  q2 = dst[ 2];

            if (ABS(p0 - q0) < alpha &&
                ABS(p1 - p0) < beta &&
                ABS(q1 - q0) < beta) {

                aP = ABS(p2 - p0);
                aQ = ABS(q2 - q0);

                int t = tc0 + ((aP < beta) + (aQ < beta));
                int delta = CLIP3(-t, t, (((q0 - p0) * (1 << 2)) + (p1 - q1) + 4) >> 3);

                if (aP < beta) {
                    /*p1*/ dst[-2] += CLIP3(-tc0, tc0, (p2 + ((p0 + q0 + 1) >> 1) - (p1 << 1)) >> 1);
                }
                if (aQ < beta) {
                    /*q1*/ dst[ 1] += CLIP3(-tc0, tc0, (q2 + ((p0 + q0 + 1) >> 1) - (q1 << 1)) >> 1);
                }
                /*p0*/     dst[-1] = CLIP3(0, MAX_U8, p0 + delta);
                /*q0*/     dst[ 0] = CLIP3(0, MAX_U8, q0 - delta);
            }

            dst += stride;
        }
    }
}

void deblock_edge_strong_luma_h(uint8_t *dst, int stride, int alpha, int beta) {

    uint8_t p0, p1, p2, p3, q0, q1, q2, q3;
    int aP, aQ;

    for (int edge = 0; edge < 4; edge++) {
        for (int i = 0; i < 4; i++) {
            p0 = dst[-1*stride];  p1 = dst[-2*stride];  p2 = dst[-3*stride];  p3 = dst[-4*stride];
            q0 = dst[ 0*stride];  q1 = dst[ 1*stride];  q2 = dst[ 2*stride];  q3 = dst[ 3*stride];

            if (ABS(p0 - q0) < alpha &&
                ABS(p1 - p0) < beta &&
                ABS(q1 - q0) < beta) {

                aP = ABS(p2 - p0);
                aQ = ABS(q2 - q0);

                if (aP < beta && ABS(p0 - q0) < ((alpha >> 2) + 2)) {
                    /*p0*/ dst[-1*stride] = (p2 + 2*p1 + 2*p0 + 2*q0 + q1 + 4) >> 3;
                    /*p1*/ dst[-2*stride] = (p2 + p1 + p0 + q0 + 2) >> 2;
                    /*p2*/ dst[-3*stride] = (2*p3 + 3*p2 + p1 + p0 + q0 + 4) >> 3;
                } else {
                    /*p0*/ dst[-1*stride] = (2*p1 + p0 + q1 + 2) >> 2;
                }

                if (aQ < beta && ABS(p0 - q0) < ((alpha >> 2) + 2)) {
                    /*q0*/ dst[ 0*stride] = (p1 + 2*p0 + 2*q0 + 2*q1 + q2 + 4) >> 3;
                    /*q1*/ dst[ 1*stride] = (p0 + q0 + q1 + q2 + 2) >> 2;
                    /*q2*/ dst[ 2*stride] = (2*q3 + 3*q2 + q1 + q0 + p0 + 4) >> 3;
                } else {
                    /*q0*/ dst[ 0*stride] = (2*q1 + q0 + p1 + 2) >> 2;
                }
            }

            dst++;
        }
    }
}

void deblock_edge_strong_luma_v(uint8_t *dst, int stride, int alpha, int beta) {

    uint8_t p0, p1, p2, p3, q0, q1, q2, q3;
    int aP, aQ;

    for (int edge = 0; edge < 4; edge++) {
        for (int i = 0; i < 4; i++) {
            p0 = dst[-1];  p1 = dst[-2];  p2 = dst[-3];  p3 = dst[-4];
            q0 = dst[ 0];  q1 = dst[ 1];  q2 = dst[ 2];  q3 = dst[ 3];

            if (ABS(p0 - q0) < alpha &&
                ABS(p1 - p0) < beta &&
                ABS(q1 - q0) < beta) {

                aP = ABS(p2 - p0);
                aQ = ABS(q2 - q0);

                if (aP < beta && ABS(p0 - q0) < ((alpha >> 2) + 2)) {
                    /*p0*/ dst[-1] = (p2 + 2*p1 + 2*p0 + 2*q0 + q1 + 4) >> 3;
                    /*p1*/ dst[-2] = (p2 + p1 + p0 + q0 + 2) >> 2;
                    /*p2*/ dst[-3] = (2*p3 + 3*p2 + p1 + p0 + q0 + 4) >> 3;
                } else {
                    /*p0*/ dst[-1] = (2*p1 + p0 + q1 + 2) >> 2;
                }

                if (aQ < beta && ABS(p0 - q0) < ((alpha >> 2) + 2)) {
                    /*q0*/ dst[ 0] = (p1 + 2*p0 + 2*q0 + 2*q1 + q2 + 4) >> 3;
                    /*q1*/ dst[ 1] = (p0 + q0 + q1 + q2 + 2) >> 2;
                    /*q2*/ dst[ 2] = (2*q3 + 3*q2 + q1 + q0 + p0 + 4) >> 3;
                } else {
                    /*q0*/ dst[ 0] = (2*q1 + q0 + p1 + 2) >> 2;
                }
            }

            dst += stride;
        }
    }
}

void deblock_edge_weak_chroma_h(uint8_t *dst, int stride, int alpha, int beta, uint32_t tc0_edge) {

    uint8_t p0, p1, q0, q1;

    for (int edge = 0; edge < 4; edge++) {
        int tc0 = edge_tc0_of(tc0_edge, edge);
        if (tc0 < 0) {
            dst += 2;
            continue;
        }

        for (int i = 0; i < 2; i++) {
            p0 = dst[-1*stride];  p1 = dst[-2*stride];
            q0 = dst[ 0*stride];  q1 = dst[ 1*stride];

            if (ABS(p0 - q0) < alpha &&
                ABS(p1 - p0) < beta &&
                ABS(q1 - q0) < beta) {

                int t = tc0 + 1;
                int delta = CLIP3(-t, t, (((q0 - p0) * (1 << 2)) + (p1 - q1) + 4) >> 3);

                /*p0*/     dst[-1*stride] = CLIP3(0, MAX_U8, p0 + delta);
                /*q0*/     dst[ 0*stride] = CLIP3(0, MAX_U8, q0 - delta);
            }

            dst++;
        }
    }
}
void deblock_edge_weak_chroma_v(uint8_t *dst, int stride, int alpha, int beta, uint32_t tc0_edge) {
    uint8_t p0, p1, q0, q1;

    for (int edge = 0; edge < 4; edge++) {
        int tc0 = edge_tc0_of(tc0_edge, edge);
        if (tc0 < 0) {
            dst += 2*stride;
            continue;
        }

        for (int i = 0; i < 2; i++) {
            p0 = dst[-1];  p1 = dst[-2];
            q0 = dst[ 0];  q1 = dst[ 1];

            if (ABS(p0 - q0) < alpha &&
                ABS(p1 - p0) < beta &&
                ABS(q1 - q0) < beta) {

                int t = tc0 + 1;
                int delta = CLIP3(-t, t, (((q0 - p0) * (1 << 2)) + (p1 - q1) + 4) >> 3);

                /*p0*/     dst[-1] = CLIP3(0, MAX_U8, p0 + delta);
                /*q0*/     dst[ 0] = CLIP3(0, MAX_U8, q0 - delta);
                }

            dst += stride;
        }
    }
}

void deblock_edge_strong_chroma_h(uint8_t *dst, int stride, int alpha, int beta) {

    uint8_t p0, p1, q0, q1;

    for (int edge = 0; edge < 4; edge++) {
        for (int i = 0; i < 2; i++) {
            p0 = dst[-1*stride];  p1 = dst[-2*stride];
            q0 = dst[ 0*stride];  q1 = dst[ 1*stride];

            if (ABS(p0 - q0) < alpha &&
                ABS(p1 - p0) < beta &&
                ABS(q1 - q0) < beta) {

                /*p0*/ dst[-1*stride] = (2*p1 + p0 + q1 + 2) >> 2;
                /*q0*/ dst[ 0*stride] = (2*q1 + q0 + p1 + 2) >> 2;
            }

            dst++;
        }
    }
}

void deblock_edge_strong_chroma_v(uint8_t *dst, int stride, int alpha, int beta) {

    uint8_t p0, p1, q0, q1;

    for (int edge = 0; edge < 4; edge++) {
        for (int i = 0; i < 2; i++) {
            p0 = dst[-1];  p1 = dst[-2];
            q0 = dst[ 0];  q1 = dst[ 1];

            if (ABS(p0 - q0) < alpha &&
                ABS(p1 - p0) < beta &&
                ABS(q1 - q0) < beta) {

                /*p0*/ dst[-1] = (2*p1 + p0 + q1 + 2) >> 2;
                /*q0*/ dst[ 0] = (2*q1 + q0 + p1 + 2) >> 2;
                }

            dst += stride;
        }
    }
}


/* Masks of the 4x4 blocks (raster order) whose motion vector is 4 quarter pixels or more away from the one of the block on
 * their left (bits 0-15), and of the block above (bits 16-31). `mv` has the vectors of the macroblock, `inside`, `left` and `top`
 * those that they are compared with, in the macroblock and in its neighbours */
static always_inline uint32_t motion_differs(int16_t (*mv)[2],   int16_t (*inside)[2],
                                             int16_t (*left)[2], int16_t (*top)[2]) {
    uint32_t mask = 0;
    for (int blk = 0; blk < 16; blk++) {
        int16_t *a = blk & 3 ? inside[blk-1] : left[blk+3];
        int16_t *b = blk > 3 ? inside[blk-4] : top[blk+12];
        uint32_t v = ABS(mv[blk][0] - a[0]) >= 4 || ABS(mv[blk][1] - a[1]) >= 4;
        uint32_t h = ABS(mv[blk][0] - b[0]) >= 4 || ABS(mv[blk][1] - b[1]) >= 4;
        mask |= v << blk | h << (16 + blk);
    }
    return mask;
}

uint32_t deblock_motion_edges(int16_t (*mv)[2][16][2], MbRefs *refs, int left, int top) {
    MOTION_EDGES(motion_differs)
}