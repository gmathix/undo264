//
// Created by gmathix on 4/21/26.
//

#ifndef H264_DPB_H
#define H264_DPB_H


#include "global.h"

#include "picture.h"

#include "util/bitreader.h"

/* enum DpbStatus (UNUSED_REF, SHORT_TERM_REF, LONG_TERM_REF) is declared in picture.h, next to the field
 * of Picture that holds it */

typedef struct DPB {
    bool initialized;

    int slots_size;
    int lists_size;
    int fullness;
    size_t pictures_dumped;
    size_t pictures_decoded;  // pictures of this view that started decoding, the dec_idx of the next one

    Picture **slots;
    Picture *refs[2][1+MAX_NUM_REF_PICTURES+1]; // L0 and L1 ref lists
    int effective_ref_idx_l0_active;
    int effective_ref_idx_l1_active;

    /* last picture in decoding order */
    Picture *prevPic;
    bool mmco_5_prev_occured;

    Undo264Context *ctx;

    int prevPocMsb;
    int prevPocLsb;
    int maxPocLsb;

    int curr_pic_dpb_id; // assign a unique id to each picture currently present in the DPB slots
                         // value 0 is reserved to EMPTY_PIC

    /* MVC: one DPB per view. */
    int view_idx;        // view order index of the view this DPB belongs to, 0 for the base view
    int pic_id_base;     // added to the ids above so that they are unique across the DPBs of all views:
                         // an inter-view reference is in the DPB of another view, and the deblocking filter
                         // tells reference pictures apart by id

    /* inter-view reference pictures that the current slice can use, per list, in the order of the subset SPS
     * (G.8.2.1). Filled by mvc_build_inter_view_refs() before the reference lists of the slice are built */
    Picture *iv_refs[2][MAX_INTER_VIEW_REFS];
    int      num_iv_refs[2];
} DPB ;




static always_inline DPB *make_dpb(Undo264Context *ctx) {
    DPB *dpb = calloc_check(1, sizeof(DPB), ctx);


    dpb->ctx = ctx;
    dpb->slots_size = -1;
    dpb->lists_size = 1+MAX_NUM_REF_PICTURES+1;
    dpb->fullness = 0;

    dpb->maxPocLsb = -1;

    dpb->curr_pic_dpb_id = 1;
    dpb->view_idx = 0;
    dpb->pic_id_base = 0;
    for (int i = 0; i < dpb->lists_size; i++) {
        dpb->refs[L0][i] = &EMPTY_PICTURE;
        dpb->refs[L1][i] = &EMPTY_PICTURE;
    }

    /* start at 0 for first picture */
    dpb->prevPocLsb = 0;
    dpb->prevPocMsb = 0;


    return dpb;
}


void derive_poc(DPB *dpb, Picture *pic);
void store_picture(DPB *dpb, Picture *pic);

void init_ref_pic_lists(DPB *dpb, struct SliceHeader *sh);
void ref_pic_list_modification(uint8_t type, bool mvc, struct Slice *slice, int maxFrameNum, int *maxLtIdx, Undo264Context *ctx);
void dec_ref_pic_marking(DPB *dpb, struct Slice *slice, BitReader *br);

void dpb_init(DPB *dpb, SPS *sps);
void dpb_flush(DPB *dpb);
void dpb_free(DPB *dpb);





#endif //H264_DPB_H