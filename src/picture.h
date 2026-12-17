//
// Created by gmathix on 4/6/26.
//

#ifndef H264_Picture_H
#define H264_Picture_H


#include "global.h"

#include "decoder.h"
#include "ps.h"

typedef struct Picture {

	uint8_t   *luma;
	uint8_t   *cb;
	uint8_t   *cr;

	int *mb_types;
	bool (*pred_flags) [2][4];

	int16_t (*motion_val)[2][16][2];
	int8_t (*ref_idx)   [2][16];
	struct Picture *(*ref_pics)[2][16];

	struct PictureJSONPayload *json_payload;


    int nal_ref_idc;


	int  non_existing;
    int  frame_num_offset;
    int  frame_num_wrap;
    int  frame_num;
    int  pic_num;
	size_t dec_idx;
	size_t output_idx;
    int  poc;
    int  dpb_pic_id; // unique among all the pictures of all views that can be in a reference list at once, 0 is EMPTY_PICTURE

    /* MVC */
    int      view_idx;          // view order index (ViewIdx) of the view the picture belongs to, 0 for the base view
    uint16_t view_id;
    bool     anchor_pic_flag;
    bool     inter_view_flag;   // can be used as an inter-view reference by the next views of its access unit
    bool in_list[2];
    int  lowest_list_index[2];


    /* after dpb storing */
    int dpb_status;
    int long_term_frame_idx;
    bool is_output;

    int top_field_order_cnt;
    int bottom_field_order_cnt;



    /* will only be used for attributes that are common for all slices of one picture */
    struct SliceHeader *sh;


    int        num_mbs;

	/* uncropped */
	int widthY, heightY;
	int widthC, heightC;

    /* cropped */
	int widthCropY, heightCropY;
	int widthCropC, heightCropC;

} Picture ;


extern Picture EMPTY_PICTURE;



typedef struct PicturePool {
	Picture **slots;
	bool     *available;
	int      nb_available;
	int      size;
} PicturePool ;





Picture *picture_alloc(SPS *sps, Undo264Context *ctx);
void     picture_free(Picture *p);
void     picture_reset(Picture *p, Undo264Context *ctx);
void     dump_picture(Picture *p, Undo264Context *ctx);

void pic_pool_init(PicturePool *pool, Undo264Context *ctx);
void pic_pool_grow(PicturePool *pool, int count, SPS *sps, Undo264Context *ctx);
void pic_pool_free(PicturePool *pool);
Picture *pic_pool_get(PicturePool *pool);
void pic_pool_getback(Picture *pic, PicturePool *pool, Undo264Context *ctx);

#endif //H264_Picture_H