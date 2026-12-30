//
// Created by gmathix on 4/21/26.
//




/*
 * This is quite a big file so here's a guide to help you find your way :
 * - l.35-106  : ref picture list sorting utils
 * - l.110-219 : ref picture numbers management
 * - l.223-357 : internal picture slots management
 * - l.363-478 : MMCOs
 * - l.483-833 : ref picture list management
 * - l.838-end : rest of the public API
 */



#include "dpb.h"

#include "error.h"
#include "log.h"
#include "slice.h"

#include "picture_info.h"
#include "util/dump_info.h"
#include "util/expgolomb.h"
#include "util/formulas.h"
#include "util/sliceutil.h"



/** some java-style sorting abstraction for l0 and l1 initializations because i miss java :( **/

typedef int (*PictureField) (const Picture *pic);
static int returnPicNum(const Picture *pic)   { return pic->pic_num; }
static int returnLTPicNum(const Picture *pic) { return pic->long_term_frame_idx; }
static int returnPoc(const Picture *pic)      { return pic->poc; }

typedef bool (*RefTypeCriteria) (const Picture *pic);
static bool shortTermCriteria(const Picture *pic) { return pic->dpb_status == SHORT_TERM_REF; }
static bool longTermCriteria(const Picture *pic)  { return pic->dpb_status == LONG_TERM_REF; }

typedef bool (*ReferenceComparator) (int field, int ref);
static bool greaterThan(int field, int ref)    { return field > ref; }
static bool lowerThan(int field, int ref)      { return field < ref; }
static bool greaterOrEqual(int field, int ref) { return field >= ref; }
static bool lowerOrEqual(int field, int ref)   { return field <= ref; }
static bool dontGiveAShit(int field, int ref)  { return true || field || ref; } // just to suppress to compiler warning


/* returns how many pictures were added to the dest list */
static int sortToRefList(DPB *dpb, bool descending, int list, int *idx,
    PictureField fieldGetter, RefTypeCriteria criteria, ReferenceComparator comparator, Picture *refPic) {

    int nbAdded = 0;

    int bestIdx = 0;
    int best = descending ? INT32_MIN : INT32_MAX;
    int prevBest = descending ? INT32_MAX : INT32_MIN;

    for (int i = 0; i < dpb->slots_size; i++) {
        for (int j = 0; j < dpb->slots_size; j++) {
            Picture *pic = dpb->slots[j];
            if (pic == NULL) continue;
            int field = (fieldGetter)(pic);
            int fieldRef = (fieldGetter)(refPic);
            bool compareResult = descending ?
                  field < prevBest && field > best
                : field > prevBest && field < best;
            bool criteriaResult = (criteria)(pic);
            bool refCompareResult = (comparator)(field, fieldRef);
            if (criteriaResult && compareResult && refCompareResult) {
                best = field;
                bestIdx = j;
            }
        }
        if ((descending && best > INT32_MIN) || (!descending && best < INT32_MAX)) {
            Picture *pic = dpb->slots[bestIdx];
            dpb->refs[list][1+(*idx)++] = pic;

            nbAdded++;
            prevBest = best;
            best = descending ? INT32_MIN : INT32_MAX;
        } else break;
    }

    return nbAdded;
}

/* finds the picture of this DPB (that is, of this view) whose field is fieldValue among the pictures that
 * 'criteria' accepts: PicNum identifies a short-term picture and LongTermPicNum a long-term one, and
 * decode_pic_nums() gives both of them the same pic_num field, so the type has to be part of the search. */
static Picture *findRefPic(DPB *dpb, PictureField fieldGetter, int fieldValue, RefTypeCriteria criteria) {
    for (int i = 0; i < dpb->slots_size; i++) {
        Picture *pic = dpb->slots[i];
        if (pic == NULL) continue;
        if ((fieldGetter)(pic) == fieldValue && (criteria)(pic)) {
            return pic;
        }
    }
    return NULL;
}



/** ==================== REFERENCE PICTURE NUMBERS MANAGEMENT ==================== **/

/* PicNumF() and LongTermPicNumF() of G.8.2.2.1 and G.8.2.2.2. An inter-view reference is in the DPB of another
 * view, where it is marked short-term and has the PicNum of that view: it must not be mistaken for a short-term
 * picture of the current view (see pic_is_short_term_in()). */
static int picNum(const DPB *dpb, Picture **lX, int idx, int maxPicNum) {
    if (lX[1+idx] != NULL && pic_is_short_term_in(lX[1+idx], dpb->view_idx))
        return lX[1+idx]->pic_num;
    return maxPicNum;
}

static int ltPicNum(const DPB *dpb, Picture **lX, int idx, int maxLtIdx) {
    if (lX[1+idx] != NULL && pic_is_long_term_in(lX[1+idx], dpb->view_idx))
        return lX[1+idx]->long_term_frame_idx;
    return 2 * (maxLtIdx + 1);
}

void derive_poc(DPB *dpb, Picture *pic) {
    if (pic->sh->sps->poc_type == 0) {
        /* most used, provides the most flexibility for complex GOP
         * and handles reordering and gaps in frame numbers gracefully
         */

        if (pic->sh->idr_pic_flag) {
            dpb->prevPocLsb = 0;
            dpb->prevPocMsb = 0;
        }
        int maxPocLsb = 1 << pic->sh->sps->log2_max_poc_lsb;
        int curr_poc_lsb = pic->sh->poc_lsb;
        int pocMsb;
        if (curr_poc_lsb < dpb->prevPocLsb && dpb->prevPocLsb - curr_poc_lsb >= maxPocLsb / 2) {
            pocMsb = dpb->prevPocMsb + maxPocLsb;
        } else if (curr_poc_lsb > dpb->prevPocLsb && curr_poc_lsb - dpb->prevPocLsb > maxPocLsb / 2) {
            pocMsb = dpb->prevPocMsb - maxPocLsb;
        } else {
            pocMsb = dpb->prevPocMsb;
        }
        pic->top_field_order_cnt = pocMsb + curr_poc_lsb;
        pic->poc = pic->top_field_order_cnt;

        dpb->prevPocLsb = curr_poc_lsb;
        dpb->prevPocMsb = pocMsb;

    } else if (pic->sh->sps->poc_type == 1) {
        /* virtually unused, because it's dense and very fragile
         * most encoders found that the bits saved weren't worth the complexity
         * in fact, many hardware decoders have had bugs specifically in their type 1 implementation,
         * just because there is so little content out there to test with
         *
         * this path shouldn't be reached anyway, as undo264 return UNDO264_UNSUPPORTED error in SPS parsing on POC type 1
         */
    } else if (pic->sh->sps->poc_type == 2) {
        /* commonly used (specific use cases)
         * it's extremely efficient because it requires almost no extra bits in the slice header,
         * but it cannot support B frames
         * so if the stream is strictly I-P-P-P, type 2 is the way to go
         */

        int prevFrameNum = dpb->prevPic == NULL ? 0 : dpb->prevPic->frame_num;
        int prevFrameNumOffset = 0;
        if (!pic->sh->idr_pic_flag && dpb->prevPic) { // no previous picture if the stream does not start with an IDR one
            prevFrameNumOffset = dpb->mmco_5_prev_occured ? 0 : dpb->prevPic->frame_num_offset;
        }
        if (pic->sh->idr_pic_flag) {
            pic->frame_num_offset = 0;
        } else if (prevFrameNum > pic->frame_num) {
            pic->frame_num_offset = prevFrameNumOffset + (1 << (pic->sh->sps->log2_max_frame_num_minus4 + 4));
        } else {
            pic->frame_num_offset = prevFrameNumOffset;
        }

        int tmpPoc;
        if (pic->sh->idr_pic_flag) {
            tmpPoc = 0;
        } else if (pic->nal_ref_idc == 0) {
            tmpPoc = 2 * (pic->frame_num_offset + pic->frame_num) - 1;
        } else {
            tmpPoc = 2 * (pic->frame_num_offset + pic->frame_num);
        }

        if (!pic->sh->field_pic_flag) {
            pic->top_field_order_cnt    = tmpPoc;
            pic->bottom_field_order_cnt = tmpPoc;
            pic->poc                    = tmpPoc;
        } else if (pic->sh->bottom_field_flag) {
            pic->bottom_field_order_cnt = tmpPoc;
        } else {
            pic->top_field_order_cnt    = tmpPoc;
        }
    }
}

static void decode_pic_nums(DPB *dpb, int frame_num) {
    for (int i = 0; i < dpb->slots_size; i++) {
        Picture *pic = dpb->slots[i];
        if (pic != NULL) {
            if (pic->dpb_status == SHORT_TERM_REF) {
                if (pic->frame_num > frame_num)
                    pic->frame_num_wrap = pic->frame_num - dpb->ctx->maxFrameNum;
                else
                    pic->frame_num_wrap = pic->frame_num;
                pic->pic_num = pic->frame_num_wrap;
            } else if (pic->dpb_status == LONG_TERM_REF) {
                pic->pic_num = pic->long_term_frame_idx;
            }
        }
    }
}



/** ==================== INTERNAL PICTURE SLOTS MANAGEMENT ==================== **/

static void dpb_empty_ref_lists(DPB *dpb) {
    for (int i = 0; i < dpb->lists_size; i++) {
        dpb->refs[L0][i] = NULL;
        dpb->refs[L1][i] = NULL;
    }
    dpb->effective_ref_idx_l0_active = 0;
    dpb->effective_ref_idx_l1_active = 0;
}

/* the picture goes to the output queue, it is not given back to the pool before the caller is done with it */
static void output_pic(int idx, DPB *dpb) {
    Picture *pic = dpb->slots[idx];

    if (!pic->non_existing) {
        output_queue_append(dpb->ctx->output_queue, pic, dpb->ctx);
    }
    pic->is_output = true;
}

static void remove_unused_pic(int idx, DPB *dpb) {
    Picture *pic = dpb->slots[idx];
    if (!pic || pic->dpb_status != UNUSED_REF) return;

    pic_pool_getback(pic, dpb->ctx->pool);
    dpb->fullness--;
    dpb->slots[idx] = NULL;
}

static void output_and_free_pic(int idx, DPB *dpb) {
    Picture *pic = dpb->slots[idx];
    if (!pic) return;

    if (!pic->is_output) output_pic(idx, dpb);

    pic_pool_getback(pic, dpb->ctx->pool);
    dpb->fullness--;
    dpb->slots[idx] = NULL;
}

static int find_oldest_pic(int min_poc_exclude, DPB *dpb) {
    int min_poc = INT32_MAX;
    int min_idx = -1;
    for (int i = 0; i < dpb->slots_size; i++) {
        Picture *pic = dpb->slots[i];
        if (pic != NULL && pic->poc < min_poc && pic->poc > min_poc_exclude) {
            min_poc = pic->poc;
            min_idx = i;
        }
    }
    return min_idx;
}
static int output_and_free_oldest_pic(DPB *dpb) {
    int idx = find_oldest_pic(INT32_MIN, dpb);
    if (idx != -1) {
        output_and_free_pic(idx, dpb);
    }
    return idx;
}

static int bump(DPB *dpb) {
    for (;;) {
        for (int i = 0; i < dpb->slots_size; i++) {
            if (dpb->slots[i] && dpb->slots[i]->is_output && dpb->slots[i]->dpb_status == UNUSED_REF) {
                remove_unused_pic(i, dpb);
            }
        }
        for (int i = 0; i < dpb->slots_size; i++) {
            if (!dpb->slots[i]) return i;
        }

        int idx = -1, min = INT32_MAX;
        for (int i = 0; i < dpb->slots_size; i++) {
            Picture *pic = dpb->slots[i];
            if (pic && !pic->is_output && pic->poc < min) {
                min = pic->poc;
                idx = i;
            }
        }
        DEC_CHECK(dpb->ctx, idx != -1, UNDO264_ERR_BITSTREAM, "the DPB is full of reference pictures");
        output_pic(idx, dpb);
    }
}

static int sliding_window_marking(SliceHeader *sh, DPB *dpb) {
    int numShortTerm = 0;
    int numLongTerm = 0;
    for (int i = 0; i < dpb->slots_size; i++) {
        if (dpb->slots[i] != NULL && dpb->slots[i]->dpb_status == SHORT_TERM_REF) {
            numShortTerm++;
        } else if (dpb->slots[i] != NULL && dpb->slots[i]->dpb_status == LONG_TERM_REF) {
            numLongTerm++;
        }
    }
    if (numShortTerm + numLongTerm == _max(sh->sps->max_num_ref_frames, 1)) {
        int minFrameNumWrap = INT32_MAX;
        int minIdx = -1;
        for (int i = 0; i < dpb->slots_size; i++) {
            Picture *pic = dpb->slots[i];
            if (pic != NULL && pic->dpb_status == SHORT_TERM_REF && pic->frame_num_wrap < minFrameNumWrap) {
                minFrameNumWrap = pic->frame_num_wrap;
                minIdx = i;
            }
        }
        DEC_CHECK(dpb->ctx, minIdx != -1, UNDO264_ERR_BITSTREAM, "no short-term reference picture to remove from the DPB");
        dpb->slots[minIdx]->dpb_status = UNUSED_REF;
        LOG_DEBUG(dpb->ctx, "view %d: sliding window, frame_num %d (POC %d) is not a reference anymore",
            dpb->view_idx, dpb->slots[minIdx]->frame_num, dpb->slots[minIdx]->poc);
        return minIdx;
    }
    return -1;
}

static void pad_list_with_empty(DPB *dpb, Picture **list) {
    for (int i = 0; i < dpb->lists_size; i++) {
        if (list[i] == NULL) {
            list[i] = &EMPTY_PICTURE;
        }
    }
}





/** ==================== MMCOs (MEMORY CONTROL MANAGEMENT OPERATIONS) ==================== **/

static void mark_st_pic_unused(DPB *dpb, int picNum) {
    Picture *pic = findRefPic(dpb, returnPicNum, picNum, shortTermCriteria);
    if (pic) {
        pic->dpb_status = UNUSED_REF;
    } else {
        LOG_WARN(dpb->ctx, "MMCO 1: no short-term picture with PicNum %d, ignored", picNum);
    }
}
static void mark_lt_pic_unused(DPB *dpb, int ltPicNum) {
    Picture *pic = findRefPic(dpb, returnLTPicNum, ltPicNum, longTermCriteria);
    if (pic) {
        pic->dpb_status = UNUSED_REF;
    } else {
        LOG_WARN(dpb->ctx, "MMCO 2: no long-term picture with LongTermPicNum %d, ignored", ltPicNum);
    }
}
static void assign_lt_idx_to_st_pic(DPB *dpb, int picNum, int lt_frame_idx) {
    Picture *pic = findRefPic(dpb, returnPicNum, picNum, shortTermCriteria);
    if (pic) {
        for (int i = 0; i < dpb->slots_size; i++) {
            Picture *pic = dpb->slots[i];
            if (pic && pic->dpb_status == LONG_TERM_REF && pic->long_term_frame_idx == lt_frame_idx) {
                pic->dpb_status = UNUSED_REF;
                pic->long_term_frame_idx = -1;
            }
        }
        pic->dpb_status = LONG_TERM_REF;
        pic->long_term_frame_idx = lt_frame_idx;
    } else {
        LOG_WARN(dpb->ctx, "MMCO 3: no short-term picture with PicNum %d, ignored", picNum);
    }
}
static void decode_max_lt_frame_idx(DPB *dpb, int max_lt_frame_idx) {
    dpb->ctx->maxLongTermFrameIdx = max_lt_frame_idx;
    for (int i = 0; i < dpb->slots_size; i++) {
        Picture *pic = dpb->slots[i];
        if (pic != NULL && pic->dpb_status == LONG_TERM_REF && pic->long_term_frame_idx > max_lt_frame_idx) {
            pic->dpb_status = UNUSED_REF;
        }
    }
}
static void mark_all_unused(DPB *dpb) {
    dpb->ctx->maxLongTermFrameIdx = 0;
    for (int i = 0; i < dpb->slots_size; i++) {
        if (dpb->slots[i] != NULL) {
            dpb->slots[i]->dpb_status = UNUSED_REF;
        }
    }
}
static void mark_curr_pic_lt(DPB *dpb, int lt_frame_idx) {
    for (int i = 0; i < dpb->slots_size; i++) {
        Picture *pic = dpb->slots[i];
        if (pic && pic->dpb_status == LONG_TERM_REF && pic->long_term_frame_idx == lt_frame_idx) {
            pic->dpb_status = UNUSED_REF;
            pic->long_term_frame_idx = -1;
        }
    }
    dpb->ctx->curr_pic->dpb_status = LONG_TERM_REF;
    dpb->ctx->curr_pic->long_term_frame_idx = lt_frame_idx;
}


static void process_mmcos(Picture *pic, const Undo264Context *ctx) {
    if (pic->sh->adaptive_ref_pic_marking_mode_flag) {

        /* use a new bitreader to read back at the MMCO position in the bitstream */
        BitReader *mmco_br = make_br(ctx->br->data, ctx->br->size);

        mmco_br->byte_pos = pic->sh->mmco_position_bits / 8;
        mmco_br->cache_pos  = pic->sh->mmco_position_bits % 8;
        bitreader_refill(mmco_br);

        uint32_t mmco = 0;
        do {
            mmco = read_ue(mmco_br);

            if (mmco == 1) {
                uint32_t diff_pic_nums = read_ue(mmco_br) + 1;
                LOG_DEBUG(ctx, "MMCO 1: short-term picture with PicNum %d marked as unused", (int)(pic->frame_num - diff_pic_nums));
                mark_st_pic_unused(ctx->dpb, pic->frame_num - diff_pic_nums);
            }
            if (mmco == 2) {
                uint32_t lt_pic_num = read_ue(mmco_br);
                LOG_DEBUG(ctx, "MMCO 2: long-term picture with LongTermPicNum %u marked as unused", lt_pic_num);
                mark_lt_pic_unused(ctx->dpb, lt_pic_num);
            }
            if (mmco == 3) {
                uint32_t diff_pic_nums = read_ue(mmco_br) + 1;
                uint32_t lt_frame_idx = read_ue(mmco_br);
                LOG_DEBUG(ctx, "MMCO 3: short-term picture with PicNum %d becomes long-term, LongTermFrameIdx %u",
                    (int)(pic->frame_num - diff_pic_nums), lt_frame_idx);
                assign_lt_idx_to_st_pic(ctx->dpb, pic->frame_num - diff_pic_nums, lt_frame_idx);
            }
            if (mmco == 4) {
                uint32_t max_lt_frame_idx = read_ue(mmco_br) - 1;
                LOG_DEBUG(ctx, "MMCO 4: long-term pictures with LongTermFrameIdx > %d marked as unused", (int)max_lt_frame_idx);
                decode_max_lt_frame_idx(ctx->dpb, max_lt_frame_idx);
            }
            if (mmco == 5) {
                LOG_DEBUG(ctx, "MMCO 5: every reference picture marked as unused, DPB flushed");
                mark_all_unused(ctx->dpb);
                ctx->dpb->mmco_5_prev_occured = true;
                pic->frame_num = 0;
                for (int i = 0; i < ctx->dpb->slots_size; i++) {
                    output_and_free_oldest_pic(ctx->dpb);
                }
                for (int i = 0; i < ctx->dpb->slots_size; i++) {
                    if (ctx->dpb->slots[i] && ctx->dpb->slots[i]->non_existing) {
                        output_and_free_pic(i, ctx->dpb);
                    }
                }
                ctx->curr_pic->poc = 0;
            }
            if (mmco == 6) {
                uint32_t lt_frame_idx = read_ue(mmco_br);
                LOG_DEBUG(ctx, "MMCO 6: current picture becomes long-term, LongTermFrameIdx %u", lt_frame_idx);
                mark_curr_pic_lt(ctx->dpb, lt_frame_idx);
            }
        } while (mmco != 0);

        free(mmco_br);
    }
}




/** ==================== REFERENCE PICTURE LISTS MANAGEMENT ==================== **/

/* the final reference lists of a slice, one line per list: "refIdx: picture" */
static void log_ref_lists(const SliceHeader *sh, const DPB *dpb) {
    for (int list = L0; list <= (IS_B_SLICE(sh->slice_type) ? L1 : L0); list++) {
        LogLine line = {0};
        unsigned size = (list == L0 ? sh->num_ref_idx_l0_active_minus1 : sh->num_ref_idx_l1_active_minus1) + 1;

        for (unsigned i = 0; i < size; i++) {
            const Picture *pic = dpb->refs[list][1+i];
            log_line_add(&line, "%s%u: ", i ? ", " : "", i);
            if (pic == NULL || pic == &EMPTY_PICTURE) log_line_add(&line, "missing");
            else if (pic->view_idx != dpb->view_idx)  log_line_add(&line, "view %d", pic->view_idx);
            else if (pic->dpb_status == LONG_TERM_REF) log_line_add(&line, "POC %d (long-term %d)", pic->poc, pic->long_term_frame_idx);
            else                                      log_line_add(&line, "POC %d (PicNum %d)", pic->poc, pic->pic_num);
        }
        LOG_DEBUG(dpb->ctx, "  RefPicList%d: %s", list, line.text);
    }
}

/* G.8.2.1: the inter-view reference pictures come after the temporal references of the initial lists.
 * They are put right after them whatever num_ref_idx_active is: what is past it is dropped anyway, so this
 * is the same as truncating the temporal list first and appending the inter-view ones to what is left. */
static void append_inter_view_refs(DPB *dpb, int list, int *num_entries) {
    for (int j = 0; j < dpb->num_iv_refs[list] && *num_entries < MAX_NUM_REF_PICTURES; j++) {
        Picture *pic = dpb->iv_refs[list][j];
        if (!pic) continue;  // a reference that is not there is skipped, it takes no position in the list
        dpb->refs[list][1 + (*num_entries)++] = pic;
    }
}

void init_ref_pic_lists(DPB *dpb, SliceHeader *sh) {
    dpb_empty_ref_lists(dpb);

    decode_pic_nums(dpb, sh->frame_num);

    Picture *curr_pic = dpb->ctx->curr_pic;

    /* an IDR view component of a non-base view has no temporal reference: it is only predicted from other views */
    bool no_temporal_refs = sh->idr_pic_flag && dpb->view_idx > 0;

    if (no_temporal_refs) {
        /* nothing */
    } else if (IS_P_SLICE(sh->slice_type) || IS_SP_SLICE(sh->slice_type)) {
        /* short-term ref frames first, sorted by descending PicNum
         * long-term ref frames second, sorted by ascending PicNum
         */

        int idx = 0;
        int nbAdded = 0;
        nbAdded += sortToRefList(dpb, true, L0, &idx,
            returnPicNum,
            shortTermCriteria,
            dontGiveAShit,
            curr_pic);
        nbAdded += sortToRefList(dpb, false, L0,
            &idx, returnPicNum,
            longTermCriteria,
            dontGiveAShit,
            curr_pic);

        dpb->effective_ref_idx_l0_active += nbAdded;

    } else if (IS_B_SLICE(sh->slice_type)) {
        /* l0:
         *   1. short term pics with POC < CurrentPOC, sorted by descending POC
         *      short term pics with POC >= CurrentPoc, sorted by ascending POC
         *   2. long term pics sorted by ascending LongTermPicNum
         *
         * l1:
         *   1. short term pics with POC > CurrentPOC, sorted by ascending POC
         *      short term pics with POC <= CurrentPOC, sorted by descending POC
         *   2. long term pics sorted by ascending LongTermPicNum
         *   3. if l1 == l0, switch l1[0] and l1[1]
         */

        int idx = 0;

        int nbAdded = 0;
        nbAdded += sortToRefList(dpb, true,  L0, &idx,
            returnPoc,
            shortTermCriteria,
            lowerThan,
            curr_pic);
        nbAdded += sortToRefList(dpb, false, L0, &idx,
            returnPoc,
            shortTermCriteria,
            greaterOrEqual,
            curr_pic);
        nbAdded += sortToRefList(dpb, false, L0, &idx,
            returnLTPicNum,
            longTermCriteria,
            dontGiveAShit,
            curr_pic);

        dpb->effective_ref_idx_l0_active += nbAdded;


        idx = 0;
        nbAdded = 0;
        nbAdded += sortToRefList(dpb, false, L1, &idx,
            returnPoc,
            shortTermCriteria,
            greaterThan,
            curr_pic);
        nbAdded += sortToRefList(dpb, true, L1, &idx,
            returnPoc,
            shortTermCriteria,
            lowerOrEqual,
            curr_pic);
        nbAdded += sortToRefList(dpb, false, L1, &idx,
            returnLTPicNum,
            longTermCriteria,
            dontGiveAShit,
            curr_pic);

        dpb->effective_ref_idx_l1_active += nbAdded;


        /* check if l0 == l1 */
        bool equal = true;
        for (int i = 0; i < MAX_NUM_REF_PICTURES; i++) {
            if (dpb->refs[L0][1+i] != dpb->refs[L1][1+i]) {
                equal = false;
                break;
            }
        }
        if (equal && dpb->effective_ref_idx_l1_active > 1) {
            Picture *tmp = dpb->refs[L1][1+0];
            dpb->refs[L1][1+0] = dpb->refs[L1][1+1];
            dpb->refs[L1][1+1] = tmp;
        }
    }

    if (dpb->view_idx > 0) {
        if (IS_P_SLICE(sh->slice_type) || IS_SP_SLICE(sh->slice_type) || IS_B_SLICE(sh->slice_type)) {
            append_inter_view_refs(dpb, L0, &dpb->effective_ref_idx_l0_active);
        }
        if (IS_B_SLICE(sh->slice_type)) {
            append_inter_view_refs(dpb, L1, &dpb->effective_ref_idx_l1_active);
        }
    }

    pad_list_with_empty(dpb, dpb->refs[L0]);
    pad_list_with_empty(dpb, dpb->refs[L1]);
}

// puts a short-term ref picture at position refIdxLX (advancing 0..num_ref_idx_active-1)
static void ref_pic_list_modif_st(Slice *slice, bool is_l0, int *refIdxLX, int modif_idc, int abs_diff, int maxFrameNum, const Undo264Context *ctx) {
    DPB *dpb = ctx->dpb;

    bool rplm_occured = is_l0 ? slice->rplm_occured_l0 : slice->rplm_occured_l1;
    int prevPicNumLXPred = is_l0 ? slice->picNumL0Pred : slice->picNumL1Pred;
    int num_ref_frames_active = (int)(is_l0 ? slice->sh->num_ref_idx_l0_active_minus1+1: slice->sh->num_ref_idx_l1_active_minus1+1);

    int picNumLXPred = rplm_occured
        ? prevPicNumLXPred
        : ctx->curr_pic->pic_num;
    Picture **lX = is_l0 ? dpb->refs[L0] : dpb->refs[L1];

    int picNumLXNoWrap = 0;
    if (modif_idc == 0) {
        picNumLXNoWrap = (picNumLXPred - abs_diff) < 0
            ? picNumLXPred - abs_diff + maxFrameNum
            : picNumLXPred - abs_diff;
    } else {
        picNumLXNoWrap = (picNumLXPred + abs_diff) >= maxFrameNum
            ? picNumLXPred + abs_diff - maxFrameNum
            : picNumLXPred + abs_diff;
    }

    if (is_l0) {
        slice->rplm_occured_l0 = true;
        slice->picNumL0Pred = picNumLXNoWrap;
    } else {
        slice->rplm_occured_l1 = true;
        slice->picNumL1Pred = picNumLXNoWrap;
    }

    int picNumLX = picNumLXNoWrap > ctx->curr_pic->pic_num
        ? picNumLXNoWrap - maxFrameNum
        : picNumLXNoWrap;

    Picture *refpic = findRefPic(dpb, returnPicNum, picNumLX, shortTermCriteria);
    if (!refpic) {
        LOG_WARN(ctx, "RefPicList%d modification: no short-term picture with PicNum %d, ignored", is_l0 ? L0 : L1, picNumLX);
        return;
    }
    for (int cIdx = num_ref_frames_active; cIdx > *refIdxLX; cIdx--) {
        lX[1+cIdx] = lX[1+cIdx-1];
    }
    lX[1+(*refIdxLX)++] = refpic;
    int nIdx = *refIdxLX;
    for (int cIdx = *refIdxLX; cIdx <= num_ref_frames_active; cIdx++) {
        if (picNum(dpb, lX, cIdx, maxFrameNum) != picNumLX) {
            lX[1+nIdx] = lX[1+cIdx];
            nIdx++;
        }
    }
}

// puts a long-term ref picture at position refIdxLX (advancing 0..num_ref_idx_active-1)
static void ref_pic_list_modif_lt(Slice *slice, bool is_l0,  int *refIdxLX, int lt_pic_num, int *maxLtIdx, const Undo264Context *ctx) {
    DPB *dpb = ctx->dpb;

    int num_ref_idx_lX_active = (int)(is_l0 ? slice->sh->num_ref_idx_l0_active_minus1+1 : slice->sh->num_ref_idx_l1_active_minus1+1);
    Picture **lX = is_l0 ? dpb->refs[L0] : dpb->refs[L1];

    Picture *refpic = findRefPic(dpb, returnLTPicNum, lt_pic_num, longTermCriteria);
    if (!refpic) {
        LOG_WARN(ctx, "RefPicList%d modification: no long-term picture with LongTermPicNum %d, ignored", is_l0 ? L0 : L1, lt_pic_num);
        return;
    }
    for (int cIdx = num_ref_idx_lX_active; cIdx > *refIdxLX; cIdx--) {
        lX[1+cIdx] = lX[1+cIdx-1];
    }
    lX[1+(*refIdxLX)++] = refpic;
    int nIdx = *refIdxLX;
    for (int cIdx = *refIdxLX; cIdx <= num_ref_idx_lX_active; cIdx++) {
        if (ltPicNum(dpb, lX, cIdx, *maxLtIdx) != lt_pic_num) {
            lX[1+nIdx++] = lX[1+cIdx];
        }
    }
}

/* G.8.2.2.3: puts the inter-view reference with index picViewIdxLX (in the list of inter-view references of the
 * slice, in the order of the subset SPS) at position refIdxLX, as the other modification processes do.
 *   idc 4: picViewIdxLX = picViewIdxLXPred - (abs_diff_view_idx_minus1 + 1), wrapping around below 0
 *   idc 5: picViewIdxLX = picViewIdxLXPred + (abs_diff_view_idx_minus1 + 1), wrapping around above maxViewIdx
 * picViewIdxLXPred starts at -1 for each list of each slice and is the last picViewIdxLX after that. */
static void ref_pic_list_modif_view(Slice *slice, bool is_l0, int *refIdxLX, int modif_idc, int abs_diff, const Undo264Context *ctx) {
    DPB *dpb = ctx->dpb;
    int list = is_l0 ? L0 : L1;

    int maxViewIdx = dpb->num_iv_refs[list] - 1;
    int num_ref_idx_lX_active = (int)(is_l0 ? slice->sh->num_ref_idx_l0_active_minus1+1 : slice->sh->num_ref_idx_l1_active_minus1+1);
    Picture **lX = dpb->refs[list];

    if (maxViewIdx < 0) return; // nothing to point at: not a valid stream, but nothing to do either

    int pred = slice->picViewIdxPred[list];
    int picViewIdxLX;
    if (modif_idc == 4) {
        picViewIdxLX = pred - abs_diff;
        if (picViewIdxLX < 0) picViewIdxLX += maxViewIdx + 1;
    } else {
        picViewIdxLX = pred + abs_diff;
        if (picViewIdxLX > maxViewIdx) picViewIdxLX -= maxViewIdx + 1;
    }
    slice->picViewIdxPred[list] = picViewIdxLX;

    if (picViewIdxLX < 0 || picViewIdxLX > maxViewIdx) return; // abs_diff far out of range

    Picture *refpic = dpb->iv_refs[list][picViewIdxLX];
    if (!refpic) {
        /* "an inter-view prediction reference that does not exist shall not be in the modified RefPicListX" */
        LOG_WARN(ctx, "RefPicList%d modification: the inter-view reference %d is missing, ignored", list, picViewIdxLX);
        return;
    }
    for (int cIdx = num_ref_idx_lX_active; cIdx > *refIdxLX; cIdx--) {
        lX[1+cIdx] = lX[1+cIdx-1];
    }
    lX[1+(*refIdxLX)++] = refpic;
    int nIdx = *refIdxLX;
    for (int cIdx = *refIdxLX; cIdx <= num_ref_idx_lX_active; cIdx++) {
        if (lX[1+cIdx] != refpic) {
            lX[1+nIdx++] = lX[1+cIdx];
        }
    }
}

/* 7.3.3.1 and G.7.3.3.1.1: ref_pic_list_modification() and ref_pic_list_mvc_modification() (mvc = true),
 * which only differ by the modification_of_pic_nums_idc values 4 and 5 that the second one allows */
void ref_pic_list_modification(uint8_t type, bool mvc, Slice *slice, int maxFrameNum, int *maxLtIdx, Undo264Context *ctx) {
    BitReader *br = ctx->br;

    for (int list = L0; list <= L1; list++) {
        bool is_l0 = list == L0;

        if (is_l0 ? (type%5 == 2 || type%5 == 4) : (type%5 != 1)) continue;

        int refIdxLX = 0;
        int modif_flag = read_u(br, 1);
        if (!modif_flag) continue;

        uint32_t modif_idc = 0;
        do {
            modif_idc = read_ue(br);
            /* there should not be more of them than num_ref_idx_active, but the ones past it are harmless as long as they
             * stay in the list */
            DEC_CHECK(ctx, modif_idc == 3 || refIdxLX <= MAX_NUM_REF_PICTURES, UNDO264_ERR_BITSTREAM,
                "too many modifications of RefPicList%d", list);
            if (modif_idc == 0 || modif_idc == 1) {
                uint32_t abs_diff = read_ue(br) + 1;
                LOG_DEBUG(ctx, "  RefPicList%d modification: refIdx %d, short-term, abs_diff_pic_num %c%u",
                    list, refIdxLX, modif_idc == 0 ? '-' : '+', abs_diff);
                ref_pic_list_modif_st(slice, is_l0, &refIdxLX, modif_idc, abs_diff, maxFrameNum, ctx);
            } else if (modif_idc == 2) {
                uint32_t lt_pic_num = read_ue(br);
                LOG_DEBUG(ctx, "  RefPicList%d modification: refIdx %d, long-term, LongTermPicNum %u", list, refIdxLX, lt_pic_num);
                ref_pic_list_modif_lt(slice, is_l0, &refIdxLX, lt_pic_num, maxLtIdx, ctx);
            } else if (modif_idc == 4 || modif_idc == 5) {
                DEC_CHECK(ctx, mvc, UNDO264_ERR_BITSTREAM,
                    "modification_of_pic_nums_idc %u is only valid in a coded slice extension", modif_idc);
                uint32_t abs_diff = read_ue(br) + 1; // abs_diff_view_idx_minus1 + 1
                LOG_DEBUG(ctx, "  RefPicList%d modification: refIdx %d, inter-view, abs_diff_view_idx %c%u",
                    list, refIdxLX, modif_idc == 4 ? '-' : '+', abs_diff);
                ref_pic_list_modif_view(slice, is_l0, &refIdxLX, modif_idc, abs_diff, ctx);
            } else if (modif_idc != 3) {
                DEC_FAIL(ctx, UNDO264_ERR_BITSTREAM, "invalid modification_of_pic_nums_idc: %u", modif_idc);
            }
        } while (modif_idc != 3);
    }

    if (LOG_ENABLED(ctx, UNDO264_LOG_DEBUG) && !IS_I_SLICE(type) && !IS_SI_SLICE(type)) {
        log_ref_lists(slice->sh, ctx->dpb);
    }
}

/* DistScaleFactor (8.4.1.2.3). pic0 and pic1 must not have the same POC */
static int dist_scale_factor(Picture *curr, Picture *pic0, Picture *pic1) {
    int td = _clip3(-128, 127, pic1->poc - pic0->poc);
    int tb = _clip3(-128, 127, curr->poc - pic0->poc);
    int tx = (16384 + _abs(td / 2)) / td;
    return _clip3(-1024, 1023, (tb * tx + 32) >> 6);
}

/* the lists of a P or B slice are final: keeps what the macroblocks need of them */
void setup_slice_refs(Undo264Context *ctx, SliceHeader *sh) {
    DPB *dpb = ctx->dpb;
    for (int list = 0; list < 2; list++) {
        ctx->slice_refs.id[list][0] = 0;
        for (int i = 1; i < 1+MAX_NUM_REF_PICTURES+1; i++) {
            Picture *pic = dpb->refs[list][i];
            ctx->slice_refs.id[list][i] = pic ? pic->dpb_pic_id : 0;
        }
    }

    if (IS_B_SLICE(sh->slice_type) && !sh->direct_spatial_mv_pred_flag) {
        memset(ctx->slice_refs.l0_idx, -1, sizeof(ctx->slice_refs.l0_idx));
        for (int i = 0; i <= (int)sh->num_ref_idx_l0_active_minus1; i++) {
            ctx->slice_refs.l0_idx[ctx->slice_refs.id[L0][1+i]] = (int8_t)i;
        }
        ctx->slice_refs.l0_idx[0] = 0; // the colocated block refers to nothing (gap in frame_num, lost picture)

        for (unsigned i = 0; i <= sh->num_ref_idx_l0_active_minus1; i++) {
            Picture *pic0 = dpb->refs[L0][1+i];
            Picture *pic1 = dpb->refs[L1][1+0];
            bool scaled = pic0 && pic1 && !pic_is_long_term_in(pic0, ctx->curr_pic->view_idx) && pic0->poc != pic1->poc;
            ctx->slice_refs.temporal_scale[i] = scaled ? dist_scale_factor(ctx->curr_pic, pic0, pic1) : 256;
        }
    }
}

/* 8.4.2.3.1 */
static int implicit_weight_l1(Picture *currPic, Picture *pic0, Picture *pic1) {
    if (!pic0 || !pic1 || pic0->poc == pic1->poc ||
        pic_is_long_term_in(pic0, currPic->view_idx) || pic_is_long_term_in(pic1, currPic->view_idx)) return 32;

    int w1 = dist_scale_factor(currPic, pic0, pic1) >> 2;
    return w1 < -64 || w1 > 128 ? 32 : w1;
}

void setup_slice_weights(Undo264Context *ctx, SliceHeader *sh) {
    PPS *pps = sh->pps;
    bool b   = IS_B_SLICE(sh->slice_type);

    ctx->wpred.mode = (b ? pps->weighted_bipred_idc == 1 : pps->weighted_pred_flag) ? WEIGHTS_EXPLICIT
                    : b && pps->weighted_bipred_idc == 2                            ? WEIGHTS_IMPLICIT
                    : WEIGHTS_NONE;

    if (ctx->wpred.mode == WEIGHTS_IMPLICIT) {
        for (unsigned i = 0; i <= sh->num_ref_idx_l0_active_minus1; i++) {
            for (unsigned j = 0; j <= sh->num_ref_idx_l1_active_minus1; j++) {
                ctx->wpred.implicit_w1[i][j] = implicit_weight_l1(ctx->curr_pic, ctx->dpb->refs[L0][1+i], ctx->dpb->refs[L1][1+j]);
            }
        }
    }
}

/* 7.3.3.3 */
void dec_ref_pic_marking(DPB *dpb, Slice *slice, BitReader *br) {

    SliceHeader *sh = slice->sh;
    Picture *currPic = dpb->ctx->curr_pic;

    // gaps in frame_num
    if (dpb->prevPic
        && (int)sh->frame_num != dpb->prevPic->frame_num
        && (int)sh->frame_num != (dpb->prevPic->frame_num + 1) % dpb->ctx->maxFrameNum
        && !sh->idr_pic_flag) {

        if (!sh->sps->gaps_in_frame_num_allowed_flag) {
            LOG_WARN(dpb->ctx, "gap in frame_num (%d -> %u) that the SPS does not allow, pictures may have been lost",
                dpb->prevPic->frame_num, sh->frame_num);
        } else {
            LOG_DEBUG(dpb->ctx, "gap in frame_num: %d -> %u", dpb->prevPic->frame_num, sh->frame_num);
        }

        int curr_frame_num = dpb->prevPic->frame_num;
        do {
            curr_frame_num = (curr_frame_num + 1) % dpb->ctx->maxFrameNum;

            decode_pic_nums(dpb, curr_frame_num);
            int idx = sliding_window_marking(sh, dpb);
            if (idx != -1) {
                // picture was marked unused
                Picture *pic = dpb->slots[idx];
                if (pic->non_existing) {
                    output_and_free_pic(idx, dpb);
                } else {
                    idx = -1;
                }
            }


            Picture *nonExistingPic        = pic_pool_get(dpb->ctx->pool, dpb->ctx);
            DEC_CHECK(dpb->ctx, nonExistingPic != NULL, UNDO264_ERR_LIMIT,
                "no free picture in the pool to fill a gap in frame_num");
            /* a non-existing picture belongs to the view whose gap it fills: without it, the short-term
             * pictures of a non-base view would be taken for inter-view references (see picNum()) */
            nonExistingPic->view_idx       = dpb->view_idx;
            nonExistingPic->view_id        = currPic->view_id;
            nonExistingPic->frame_num      = curr_frame_num;
            nonExistingPic->pic_num        = curr_frame_num;
            nonExistingPic->frame_num_wrap = curr_frame_num;
            nonExistingPic->non_existing   = true;
            nonExistingPic->dpb_status     = SHORT_TERM_REF;
            nonExistingPic->is_output      = true;
            nonExistingPic->nal_ref_idc    = currPic->nal_ref_idc;
            nonExistingPic->long_term_frame_idx = -1;

            memcpy(nonExistingPic->sh, currPic->sh, sizeof(SliceHeader));


            derive_poc(dpb, nonExistingPic);


            if (idx == -1) {
                idx = bump(dpb);
            }

            LOG_DEBUG(dpb->ctx, "view %d: non-existing picture with frame_num %d in slot %d", dpb->view_idx, curr_frame_num, idx);
            dpb->slots[idx] = nonExistingPic;
            dpb->prevPic = nonExistingPic;
            dpb->fullness++;
        } while (curr_frame_num != (int)sh->frame_num &&
            ((curr_frame_num + 1) % dpb->ctx->maxFrameNum) != (int)sh->frame_num);
    }

    if (slice->sh->idr_pic_flag) {

        slice->sh->no_output_of_prior_pics_flag  = read_u(br, 1);
        slice->sh->long_term_reference_flag      = read_u(br, 1);

    } else {
        slice->sh->adaptive_ref_pic_marking_mode_flag = read_u(br, 1);
        if (slice->sh->adaptive_ref_pic_marking_mode_flag) {

            /* passive parsing. actual parsing and operations will be done when picture is stored */
            slice->sh->mmco_position_bits = br->byte_pos*8 + br->cache_pos;

            uint32_t mmco = 0;
            do {
                mmco = read_ue(br);

                if (mmco == 1 || mmco == 3) {
                    read_ue(br); // diff_pic_nums - 1
                }
                if (mmco == 2) {
                    read_ue(br); // lt_pic_num
                }
                if (mmco == 3 || mmco == 6) {
                    read_ue(br); // lt_frame_idx
                }
                if (mmco == 4) {
                    read_ue(br); // max_lt_frame_idx + 1
                }
            } while (mmco != 0);
        }
    }
}




/** ==================== MISC UTILS ==================== **/

/** table A-1 in Annex A (page 292) */
static int get_dpb_size_in_pictures(const SPS *sps, Undo264Context *ctx) {
    int size_mbs = sps->pic_width_in_mbs * sps->pic_height_in_map_units;

    int size = 0; // max dpb size in macroblocks
    if ((sps->profile_idc == PROFILE_BASELINE || sps->profile_idc == PROFILE_MAIN || sps->profile_idc == PROFILE_HIGH) &&
        sps->constraint_set3_flag == 1 && sps->level_idc == 11) {
        size = 396;
    } else {
        switch (sps->level_idc) {
            case  9: size =    396; break;
            case 10: size =    396; break;
            case 11: size =    900; break;
            case 12: size =   2376; break;
            case 13: size =   2376; break;
            case 20: size =   2376; break;
            case 21: size =   4752; break;
            case 22: size =   8100; break;
            case 30: size =   8100; break;
            case 31: size =  18000; break;
            case 32: size =  20480; break;
            case 40: size =  32768; break;
            case 41: size =  32768; break;
            case 42: size =  34816; break;
            case 50: size = 110400; break;
            case 51: size = 184320; break;
            case 52: size = 184320; break;
            default: {
                DEC_FAIL(ctx, UNDO264_ERR_BITSTREAM, "invalid level_idc: %d", sps->level_idc);
            }
        }
    }

    size = _min(16, size /= size_mbs); // get size in pictures
    size = _max(size, sps->max_dec_frame_buffering);

    return size;
}




/** ==================== PRIMARY PUBLIC API ==================== **/

void dpb_init(DPB *dpb, SPS *sps) {
    dpb->slots_size = get_dpb_size_in_pictures(sps, dpb->ctx) + 1;

    dpb->slots = calloc_check(dpb->slots_size, sizeof(Picture*), dpb->ctx);

    dpb->initialized = true;
}

void dpb_flush(DPB *dpb) {
    LOG_DEBUG(dpb->ctx, "view %d: DPB flushed", dpb->view_idx);
	for (int i = 0; i < dpb->slots_size; i++) {
		output_and_free_oldest_pic(dpb);
	}
}

void dpb_adapt_size(DPB *dpb, const SPS *sps) {
    int slots_size = get_dpb_size_in_pictures(sps, dpb->ctx) + 1;
    if (slots_size == dpb->slots_size) return;

    Picture **slots = calloc_check(slots_size, sizeof(Picture*), dpb->ctx);
    dpb_flush(dpb);
    free(dpb->slots);
    dpb->slots      = slots;
    dpb->slots_size = slots_size;
    dpb->fullness   = 0;
    dpb->prevPic    = NULL;
    LOG_INFO(dpb->ctx, "view %d: DPB of %d frames now", dpb->view_idx, slots_size - 1);
}

void dpb_reset(DPB *dpb) {
    for (int i = 0; i < dpb->slots_size; i++) {
        if (dpb->slots[i]) pic_pool_getback(dpb->slots[i], dpb->ctx->pool);
        dpb->slots[i] = NULL;
    }
    for (int i = 0; i < dpb->lists_size; i++) {
        dpb->refs[L0][i] = &EMPTY_PICTURE;
        dpb->refs[L1][i] = &EMPTY_PICTURE;
    }
    dpb->effective_ref_idx_l0_active = 0;
    dpb->effective_ref_idx_l1_active = 0;
    dpb->num_iv_refs[L0] = dpb->num_iv_refs[L1] = 0;

    dpb->fullness             = 0;
    dpb->prevPic              = NULL;
    dpb->mmco_5_prev_occured  = false;
    dpb->prevPocMsb           = 0;
    dpb->prevPocLsb           = 0;
    dpb->curr_pic_dpb_id      = 1;
}

void dpb_free(DPB *dpb) {
    for (int i = 0; i < dpb->slots_size; i++) {
        if (dpb->slots[i] != NULL) {
            pic_pool_getback(dpb->slots[i], dpb->ctx->pool);
        }
    }
    free(dpb->slots);
    free(dpb);
}


void store_picture(DPB *dpb, Picture *pic) {
    decode_pic_nums(dpb, pic->sh->frame_num);

    dpb->mmco_5_prev_occured = false;
    if (pic->sh->idr_pic_flag) {
        LOG_DEBUG(dpb->ctx, "view %d: IDR picture, DPB flushed", dpb->view_idx);
        for (int i = 0; i < dpb->slots_size; i++) {
            output_and_free_oldest_pic(dpb);
        }
        for (int i = 0; i < dpb->slots_size; i++) {
            if (dpb->slots[i] && dpb->slots[i]->non_existing) {
                output_and_free_pic(i, dpb);
            }
        }
        dpb->fullness = 0;
        if (pic->sh->long_term_reference_flag) {
            pic->dpb_status = LONG_TERM_REF;
            pic->long_term_frame_idx = 0;
            dpb->ctx->maxLongTermFrameIdx = 0;
        } else {
            pic->dpb_status = SHORT_TERM_REF;
        }
    } else {
        if (!pic->sh->adaptive_ref_pic_marking_mode_flag) {
            if (pic->nal_ref_idc != 0) {
                sliding_window_marking(pic->sh, dpb);
            }
        } else {
            // MMCOs
            process_mmcos(pic, dpb->ctx);
        }
    }


    if (pic->dpb_status != LONG_TERM_REF && pic->nal_ref_idc != 0) {
        pic->dpb_status = SHORT_TERM_REF;
        pic->long_term_frame_idx = -1;
    }


    /* ids are local to the DPB (1..slots_size+1) and offset by pic_id_base, which is different for each view */
    int local_id = dpb->curr_pic_dpb_id;
    while (1) {
        dpb->curr_pic_dpb_id = (dpb->curr_pic_dpb_id + 1) % (dpb->slots_size+2); // 0 reserved for EMPTY_PICTURE
        if (dpb->curr_pic_dpb_id == 0) dpb->curr_pic_dpb_id = 1;

        // check that no other picture has this id (could happen with long-term ref frames)
        int match = 0;
        for (int i = 0; i < dpb->slots_size; i++) {
            if (dpb->slots[i] && dpb->slots[i]->dpb_pic_id - dpb->pic_id_base == local_id && dpb->slots[i] != pic) {
                local_id = dpb->curr_pic_dpb_id;
                match = 1;
            }
        }
        if (!match) break;
    }
    pic->dpb_pic_id = dpb->pic_id_base + local_id;



    int index = bump(dpb);

    dpb->slots[index] = pic;
    dpb->prevPic = pic;
    dpb->fullness++;

    LOG_DEBUG(dpb->ctx, "view %d: POC %d stored in slot %d as %s (%d of %d slots used)", dpb->view_idx, pic->poc, index,
        pic->dpb_status == LONG_TERM_REF ? "a long-term reference" :
        pic->dpb_status == SHORT_TERM_REF ? "a short-term reference" : "a non-reference picture",
        dpb->fullness, dpb->slots_size);
}




/** ==================== OUTPUT QUEUE ==================== **/

/* i-th frame of the queue, 0 being the oldest one */
static always_inline QueuedFrame *queue_frame(FrameOutputQueue *queue, int i) {
    return &queue->frames[(queue->oldest_frame_pos + i) % OUTPUT_QUEUE_SIZE];
}
static always_inline const QueuedFrame *queue_frame_const(const FrameOutputQueue *queue, int i) {
    return &queue->frames[(queue->oldest_frame_pos + i) % OUTPUT_QUEUE_SIZE];
}

/* all its views were output by their DPB, it can be handed out */
static always_inline bool frame_complete(const QueuedFrame *qf) {
    return qf->nb_views_ready == qf->nb_views;
}
/* all its pictures were returned to the caller: it is the held frame */
static always_inline bool frame_fetched(const QueuedFrame *qf) {
    return qf->frame_info.next_view == qf->nb_views;
}

/* the dumps are those of the held frame, their buffers are kept for the next one */
static void clear_dumps(FrameOutputQueue *queue) {
    for (int i = 0; i < UNDO264_MAX_VIEWS; i++) sb_clear(&queue->dumps[i]);
}

/* the pictures that their DPB is done with go back to the pool, the others are left to their DPB */
static void release_frame(QueuedFrame *qf, Undo264Context *ctx) {
    for (int i = 0; i < qf->nb_views_ready; i++) {
        Picture *pic = qf->views[i];
        pic->queued = false;
        if (pic->dpb_released) {
            pic->dpb_released = false;
            pic_pool_getback(pic, ctx->pool);
        }
        qf->views[i] = NULL;
    }
    qf->nb_views_ready = 0;
}

static void fill_picture_out(Undo264Picture *out, const Picture *pic, long output_idx) {
    /* the planes start at the first sample of the cropped picture */
    int top  = pic->cropTopY;
    int left = pic->cropLeftY;

    out->planes[0] = pic->luma + top       * pic->widthY + left;
    out->planes[1] = pic->cb   + (top / 2) * pic->widthC + left / 2;
    out->planes[2] = pic->cr   + (top / 2) * pic->widthC + left / 2;
    out->stride_y  = pic->widthY;
    out->stride_c  = pic->widthC;
    out->width_y   = pic->widthCropY;
    out->height_y  = pic->heightCropY;
    out->width_c   = pic->widthCropC;
    out->height_c  = pic->heightCropC;
    out->chroma_format_idc = pic->chroma_format_idc;

    out->view_idx   = pic->view_idx;
    out->view_id    = pic->view_id;
    out->poc        = pic->poc;
    out->frame_num  = pic->frame_num;
    out->decode_idx = (long)pic->dec_idx;
    out->output_idx = output_idx;
    out->idr        = pic->sh->idr_pic_flag;
}


void output_queue_free(FrameOutputQueue *queue) {
    if (!queue) return;
    /* the pictures belong to the pool, the Undo264Picture structs are part of the queue */
    for (int i = 0; i < UNDO264_MAX_VIEWS; i++) sb_free(&queue->dumps[i]);
    free(queue);
}

void output_queue_append(FrameOutputQueue *queue, Picture *pic, Undo264Context *ctx) {
    DEC_CHECK(ctx, pic->au_num_views > 0, UNDO264_ERR_INTERNAL,
        "picture (view %d, POC %d) output before the end of its access unit", pic->view_idx, pic->poc);

    /* a view of a frame that is in the queue and misses views: usually the newest frame, which the base view of
     * the access unit has just opened. But when the DPBs of all the views are flushed (end of the stream, new SPS),
     * every base view picture comes out before the pictures of the other views, which then go to older frames */
    QueuedFrame *qf = NULL;
    for (int i = queue->fullness - 1; i >= 0; i--) {
        QueuedFrame *f = queue_frame(queue, i);
        if (f->au_idx == pic->au_idx && !frame_complete(f)) {
            qf = f;
            break;
        }
    }

    /* otherwise the picture opens the next frame */
    if (!qf) {
        DEC_CHECK(ctx, queue->fullness < OUTPUT_QUEUE_SIZE, UNDO264_ERR_INTERNAL,
            "output queue full (%d frames waiting to be fetched)", queue->fullness);

        qf = queue_frame(queue, queue->fullness++);
        qf->au_idx         = pic->au_idx;
        qf->nb_views       = pic->au_num_views;
        qf->nb_views_ready = 0;

        Undo264FrameInfo *info = &qf->frame_info;
        memset(info, 0, sizeof(*info));
        info->num_views         = qf->nb_views;
        info->next_view         = 0;
        info->width             = pic->widthCropY;  // all the views have the dimensions of the base view
        info->height            = pic->heightCropY;
        info->chroma_format_idc = pic->chroma_format_idc;
        info->output_idx        = queue->frames_appended++;
        info->has_dump          = pic->dump_info;  // the same for all the views of an access unit
    }
    Undo264FrameInfo *info = &qf->frame_info;

    /* the views of a frame are returned in view order index order, base view first, whatever order their DPBs
     * output them in */
    int pos = qf->nb_views_ready;
    while (pos > 0 && qf->views[pos-1]->view_idx > pic->view_idx) {
        qf->views    [pos] = qf->views    [pos-1];
        qf->views_out[pos] = qf->views_out[pos-1];
        info->view_id[pos] = info->view_id[pos-1];
        pos--;
    }
    qf->views[pos] = pic;
    pic->output_idx = (size_t)info->output_idx;
    fill_picture_out(&qf->views_out[pos], pic, info->output_idx);
    info->view_id[pos] = pic->view_id;
    qf->nb_views_ready++;
    pic->queued = true;

    /* the frame's POC, IDR-ness and VUI are those of its base view, or of its first view while the base view is missing */
    if (pos == 0) {
        info->vui = pic->vui;
        info->poc = pic->poc;
        info->idr = pic->sh->idr_pic_flag;
    }

    LOG_DEBUG(ctx, "output: view %d, POC %d in frame %ld (%d of %d views)", pic->view_idx, pic->poc,
        info->output_idx, qf->nb_views_ready, qf->nb_views);
}

const Undo264FrameInfo *output_queue_peek_info(const FrameOutputQueue *queue) {
    if (queue->fullness == 0) return NULL;

    /* skip the held frame */
    int i = frame_fetched(queue_frame_const(queue, 0)) ? 1 : 0;
    if (i >= queue->fullness) return NULL;

    const QueuedFrame *qf = queue_frame_const(queue, i);
    return frame_complete(qf) ? &qf->frame_info : NULL;
}

const Undo264Picture *output_queue_get_picture(FrameOutputQueue *queue, Undo264Context *ctx) {
    if (queue->fullness == 0) return NULL;

    QueuedFrame *qf = queue_frame(queue, 0);
    if (frame_fetched(qf)) {
        /* the held frame is only released when the first picture of the next frame is returned */
        if (queue->fullness < 2 || !frame_complete(queue_frame(queue, 1))) return NULL;

        LOG_DEBUG(ctx, "output: frame %ld released", qf->frame_info.output_idx);
        release_frame(qf, ctx);
        clear_dumps(queue);
        queue->oldest_frame_pos = (queue->oldest_frame_pos + 1) % OUTPUT_QUEUE_SIZE;
        queue->fullness--;
        qf = queue_frame(queue, 0);
    }

    if (!frame_complete(qf)) return NULL;
    return &qf->views_out[qf->frame_info.next_view++];
}

const Undo264PictureInfo *output_queue_get_info(const FrameOutputQueue *queue) {
    if (queue->fullness == 0) return NULL;

    /* the last picture returned is always in the oldest frame, which stays in the queue until the next one is fetched */
    const QueuedFrame *qf = queue_frame_const(queue, 0);
    int view = qf->frame_info.next_view - 1;
    return view >= 0 && qf->views[view]->dump_info ? &qf->views[view]->info->pub : NULL;
}

const char *output_queue_get_dump(FrameOutputQueue *queue, size_t *len) {
    const Undo264PictureInfo *info = output_queue_get_info(queue);
    if (!info) return NULL;

    const QueuedFrame *qf = queue_frame_const(queue, 0);
    int view = qf->frame_info.next_view - 1;
    StrBuf *sb = &queue->dumps[view];
    if (sb->len == 0) write_picture_json(sb, &qf->views_out[view], info);

    const char *dump = sb_cstr(sb);
    if (len) *len = dump ? sb->len : 0;
    return dump;
}

void output_queue_clear(FrameOutputQueue *queue, Undo264Context *ctx) {
    for (int i = 0; i < queue->fullness; i++) {
        release_frame(queue_frame(queue, i), ctx);
    }
    clear_dumps(queue);
    queue->fullness = 0;
    queue->oldest_frame_pos = 0;
}