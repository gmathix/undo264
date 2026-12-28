//
// Created by gmathix on 4/6/26.
//

#ifndef H264_Picture_H
#define H264_Picture_H


#include "global.h"

#include "undo264_internal.h"
#include "ps.h"

/* how a picture of the DPB is marked (8.2.5), the dpb_status field of Picture below */
enum DpbStatus {
    UNUSED_REF        = 0,
    SHORT_TERM_REF    = 1,
    LONG_TERM_REF     = 2,
};

/* references of a macroblock
 * all the blocks of a 8x8 partition share the same one.
 * a list that a partition does not use has index -1 and id 0, and so have both lists in intra macroblocks */
typedef struct MbRefs {
    int8_t   idx[2][4]; // ref_idx, in the lists of the slice of the macroblock
    uint16_t id [2][4]; // dpb_pic_id of the picture, which still tells what it was once the lists of the slice are gone
} MbRefs ;

typedef struct Picture {

	uint8_t   *luma;
	uint8_t   *cb;
	uint8_t   *cr;

	int *mb_types;
	int16_t (*motion_val)[2][16][2];
	MbRefs *refs;

	/* see picture_info.h. It is allocated the first time the info of the picture is recorded and then reused, so having
	 * one does not mean that it is filled: dump_info tells */
	struct PictureInfo *info;
	bool dump_info;


    int nal_ref_idc;


	int  non_existing;
    int  frame_num_offset;
    int  frame_num_wrap;
    int  frame_num;
    int  pic_num;
	size_t dec_idx;
	size_t output_idx; // rank of its frame in output order, the same for all the views. Set by the output queue
    int  poc;
    int  dpb_pic_id; // unique among all the pictures of all views that can be in a reference list at once, 0 is EMPTY_PICTURE

    /* MVC */
    int      view_idx;          // view order index (ViewIdx) of the view the picture belongs to, 0 for the base view
    uint16_t view_id;
    bool     anchor_pic_flag;
    bool     inter_view_flag;   // can be used as an inter-view reference by the next views of its access unit

    /* access unit of the picture: the pictures of all the views of one access unit share au_idx, and once the
     * access unit is decoded, au_num_views is the number of its view components that were decoded.
     * The output queue uses them to group the pictures of the views into frames */
    size_t au_idx;
    int    au_num_views;


    /* after dpb storing */
    int dpb_status;
    int long_term_frame_idx;
    bool is_output;

    /* output queue. A queued picture is not given back to the pool when the DPB is done with it, as the caller may
     * not have fetched it yet: dpb_released remembers that the DPB let go of it, and the output queue gives it back
     * to the pool when the caller is done with it */
    bool queued;
    bool dpb_released;
    bool retired;      // not in the pool anymore (the picture size changed): freed instead of being given back to it

    int top_field_order_cnt;
    int bottom_field_order_cnt;



    /* will only be used for attributes that are common for all slices of one picture */
    struct SliceHeader *sh;


    int        num_mbs;

	/* uncropped */
	int widthY, heightY;
	int widthC, heightC;

    /* cropped, from the SPS of the current picture: a new SPS can change it without changing the picture size */
	int widthCropY, heightCropY;
	int widthCropC, heightCropC;
	int cropLeftY, cropTopY;  // luma samples

	int chroma_format_idc;    // from the SPS the picture was allocated with

	Undo264VUI vui;           // from the SPS of the current picture, like the cropping

} Picture ;


extern Picture EMPTY_PICTURE;









/* G.8.4: an inter-view reference in a reference list of the current view is "considered as not being marked as
 * used for short-term reference or used for long-term reference", whatever it is marked as in the DPB of its own
 * view. A picture of another view can only have got into a list as an inter-view reference, so the view order
 * index is all it takes to tell. Use these instead of reading dpb_status wherever the decoding process asks
 * whether a picture of a reference list is a short-term or a long-term reference. */
static always_inline bool pic_is_short_term_in(const Picture *pic, int view_idx) {
    return pic->dpb_status == SHORT_TERM_REF && pic->view_idx == view_idx;
}
static always_inline bool pic_is_long_term_in(const Picture *pic, int view_idx) {
    return pic->dpb_status == LONG_TERM_REF && pic->view_idx == view_idx;
}



typedef struct PicturePool {
	Picture **slots;
	bool     *available;
	int      nb_available;
	int      size;
} PicturePool ;





Picture *picture_alloc(SPS *sps, Undo264Context *ctx);
void     picture_free(Picture *p);
void     picture_reset(Picture *p);
void     picture_set_display(Picture *p, const SPS *sps); // cropping and VUI

/* whether the info of the picture that starts is recorded, allocates it if it is needed */
void     picture_set_dump_info(Picture *p, bool enable, Undo264Context *ctx);

/* (re)creates the pool for the active SPS, once the DPBs are flushed */
void pic_pool_init(PicturePool *pool, Undo264Context *ctx);
void pic_pool_grow(PicturePool *pool, int count, SPS *sps, Undo264Context *ctx);
void pic_pool_free(PicturePool *pool);
Picture *pic_pool_get(PicturePool *pool, Undo264Context *ctx);
void pic_pool_getback(Picture *pic, PicturePool *pool);

/* once all the DPBs are empty: takes back the pictures that were started but never finished, which are in no DPB */
void pic_pool_reclaim(PicturePool *pool);

#endif //H264_Picture_H