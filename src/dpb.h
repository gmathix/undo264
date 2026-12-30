//
// Created by gmathix on 4/21/26.
//

#ifndef H264_DPB_H
#define H264_DPB_H


#include "global.h"

#include "picture.h"

#include "util/bitreader.h"
#include "util/strbuf.h"

/* enum DpbStatus (UNUSED_REF, SHORT_TERM_REF, LONG_TERM_REF) is declared in picture.h, next to the field
 * of Picture that holds it */

typedef struct DPB {
    bool initialized;

    int slots_size;
    int lists_size;
    int fullness;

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


/* Output queue: the pictures output by the DPBs of all the views, grouped into frames (one per access unit), in
 * output order. A frame can be handed to the caller once all its views are in it: the DPBs of the views output
 * their pictures independently, so the base view picture of a frame may wait for the other ones.
 *
 * The oldest frame stays in the queue after its last picture is fetched: it is held for the caller, whose pictures
 * must stay valid until the first picture of the next frame is fetched. Queued and held pictures are kept out of
 * the picture pool (see Picture.queued). */

/* a whole DPB flushed at once (slots_size <= MAX_NUM_REF_PICTURES+1 frames), on top of the frame held by the caller
 * and the ones still waiting for their other views. Twice that is plenty */
#define OUTPUT_QUEUE_SIZE (2 * (MAX_NUM_REF_PICTURES + 2))

typedef struct QueuedFrame {
    size_t au_idx;          // access unit of the pictures of the frame
    int    nb_views;        // number of pictures in the frame
    int    nb_views_ready;  // number of them that were output by their DPB and are in views[]
                            // the frame can't be handed out until nb_views_ready == nb_views

    /* frame_info.next_view counts the pictures already returned to the caller */
    Undo264FrameInfo frame_info;
    Picture         *views    [UNDO264_MAX_VIEWS]; // in view order index order, base view first
    Undo264Picture   views_out[UNDO264_MAX_VIEWS]; // what is returned to the caller, same order
} QueuedFrame ;


typedef struct FrameOutputQueue {
    int  fullness;          // frames in the queue, including the held one
    int  oldest_frame_pos;
    long frames_appended;   // output_idx of the next frame

    QueuedFrame frames[OUTPUT_QUEUE_SIZE];

    /* JSON dumps of the pictures of the held frame, same order as its views[]. Empty until they are asked for */
    StrBuf dumps[UNDO264_MAX_VIEWS];
} FrameOutputQueue ;




static always_inline DPB *make_dpb(Undo264Context *ctx) {
    DPB *dpb = calloc_check(1, sizeof(DPB), ctx);


    dpb->ctx = ctx;
    dpb->slots_size = -1;
    dpb->lists_size = 1+MAX_NUM_REF_PICTURES+1;
    dpb->fullness = 0;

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


/* picture that a reference index of the current slice stands for. The lists can have holes (lost pictures, or less
 * references than num_ref_idx_active), which is only an error if a macroblock uses them */
static always_inline Picture *dpb_get_ref(const Undo264Context *ctx, int list, int ref_idx) {
    Picture *pic = ctx->dpb->refs[list][1+ref_idx];
    DEC_CHECK(ctx, pic && pic->luma, UNDO264_ERR_BITSTREAM,
        "reference picture %d of list %d is missing (lost pictures?)", ref_idx, list);
    return pic;
}

void derive_poc(DPB *dpb, Picture *pic);
void store_picture(DPB *dpb, Picture *pic);

void init_ref_pic_lists(DPB *dpb, struct SliceHeader *sh);
void ref_pic_list_modification(uint8_t type, bool mvc, struct Slice *slice, int maxFrameNum, int *maxLtIdx, Undo264Context *ctx);
void setup_slice_refs(Undo264Context *ctx, struct SliceHeader *sh);
void setup_slice_weights(Undo264Context *ctx, struct SliceHeader *sh);
void dec_ref_pic_marking(DPB *dpb, struct Slice *slice, BitReader *br);

void dpb_init(DPB *dpb, SPS *sps);
void dpb_flush(DPB *dpb); // outputs every picture
void dpb_adapt_size(DPB *dpb, const SPS *sps); // at an IDR picture: if the size has to change, outputs every picture and reallocates
void dpb_reset(DPB *dpb); // drops every picture without outputting it, back to the state that dpb_init() leaves
void dpb_free(DPB *dpb);



/* the queue needs no initialization beyond being zeroed (calloc). This does not touch the pictures: use
 * output_queue_clear() before freeing the pool, some of them may only be known to the queue (Picture.retired) */
void output_queue_free(FrameOutputQueue *queue);

/* called by the DPB when it outputs pic: the picture joins the frame of its access unit if that frame is in the
 * queue and still misses views (in practice the newest frame, or an older one when the DPBs of the views are
 * flushed one after the other), otherwise it opens a new frame. Fails with UNDO264_ERR_INTERNAL if the queue is
 * full, which the decoder must prevent by not starting pictures while frames wait for the caller */
void output_queue_append(FrameOutputQueue *queue, Picture *pic, Undo264Context *ctx);

/* info of the frame of the next picture output_queue_get_picture() will return, NULL if no frame is ready */
const Undo264FrameInfo *output_queue_peek_info(const FrameOutputQueue *queue);

/* next picture in output order, NULL if no frame is ready. Fetching the first picture of a frame releases the
 * previous frame, whose pictures go back to the pool if their DPB is done with them */
const Undo264Picture *output_queue_get_picture(FrameOutputQueue *queue, Undo264Context *ctx);

/* info of the picture that output_queue_get_picture() returned last, NULL if there is none or if it was not recorded.
 * Valid as long as the picture is */
const Undo264PictureInfo *output_queue_get_info(const FrameOutputQueue *queue);

/* the same in JSON, also NULL if out of memory. *len can be NULL */
const char *output_queue_get_dump(FrameOutputQueue *queue, size_t *len);

/* releases every frame, held or not, without returning them (undo264_reset) */
void output_queue_clear(FrameOutputQueue *queue, Undo264Context *ctx);




#endif //H264_DPB_H