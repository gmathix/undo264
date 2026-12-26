//
// Created by gmathix on 4/7/26.
//
#include "picture.h"

#include "error.h"
#include "log.h"
#include "mvc.h"
#include "slice.h"
#include "util/dump_info.h"
#include "util/formulas.h"


Picture EMPTY_PICTURE = {0};



/** table A-1 in Annex A (page 292) */
static int get_max_pic_size_mbs(SPS *sps, Undo264Context *ctx) {
    if ((sps->profile_idc == PROFILE_BASELINE || sps->profile_idc == PROFILE_MAIN || sps->profile_idc == PROFILE_HIGH) &&
        sps->constraint_set3_flag == 1 && sps->level_idc == 11) {
        return 99;
    } else {
        switch (sps->level_idc) {
            case  9:
            case 10: return 99;
            case 11:
            case 12:
            case 13:
            case 20: return 396;
            case 21: return 792;
            case 22:
            case 30: return 1620;
            case 31: return 3600;
            case 32: return 5120;
            case 40:
            case 41: return 8192;
            case 42: return 8704;
            case 50: return 22080;
            case 51: 
            case 52: return 36864;
            default: {
                DEC_FAIL(ctx, UNDO264_ERR_BITSTREAM, "invalid level_idc: %d", sps->level_idc);
                return -1;
            }
        }
    }
}


Picture *picture_alloc(SPS *sps, Undo264Context *ctx) {
    int num_mbs = (int32_t)sps->pic_width_in_mbs * (int32_t)sps->pic_height_in_map_units;
    int max_size = get_max_pic_size_mbs(sps, ctx);
    DEC_CHECK(ctx, num_mbs <= max_size, UNDO264_ERR_LIMIT,
        "SPS requested picture size exceeds max size defined by level_idc (max %d, got %d)", max_size, num_mbs)

    Picture *p  = calloc_check(1, sizeof(Picture), ctx);

	p->widthY      = sps->pic_width_samples_l;
	p->heightY     = sps->pic_height_samples_l;
	p->widthC      = p->widthY / 2;
	p->heightC     = p->heightY / 2;
	p->chroma_format_idc = (int)sps->chroma_format_idc;
    p->num_mbs     = num_mbs;

    p->luma        = calloc_check(p->widthY * p->heightY, 1, ctx);

    p->cb          = calloc_check(p->widthY/2 * (p->heightY/2), 1, ctx);
    p->cr          = calloc_check(p->widthY/2 * (p->heightY/2), 1, ctx);

    p->mb_types     = calloc_check(p->num_mbs, sizeof( int ), ctx);
    p->pred_flags   = calloc_check(p->num_mbs, sizeof( bool [2][4] ), ctx);

    p->motion_val   = calloc_check(p->num_mbs, sizeof(int16_t  [2][16][2]), ctx);
    p->ref_idx      = calloc_check(p->num_mbs, sizeof(int8_t   [2][16]), ctx);
    p->ref_pics     = calloc_check(p->num_mbs, sizeof(Picture* [2][16]), ctx);

    p->sh = calloc_check(1, sizeof(SliceHeader), ctx);

    p->json_payload = NULL; // allocated by the first picture that is dumped, see picture_set_dump_info()

    return p;
}

void picture_set_crop(Picture *p, const SPS *sps) {
	p->widthCropY  = p->widthY - sps->crop_right_offset - sps->crop_left_offset;
	p->heightCropY = p->heightY - sps->crop_bottom_offset - sps->crop_top_offset;
	p->widthCropC  = p->widthCropY / 2;
	p->heightCropC = p->heightCropY / 2;
	p->cropLeftY   = sps->crop_left_offset;
	p->cropTopY    = sps->crop_top_offset;
}

void picture_set_dump_info(Picture *p, bool enable, Undo264Context *ctx) {
    p->dump_info = enable;
    if (enable && !p->json_payload)
        p->json_payload = make_picture_json_payload(ctx);
}



/* must not allocate, nor fail in any other way: it is also reached from undo264_get_frame(), outside of any setjmp */
void picture_reset(Picture *p) {
    p->frame_num = 0;
    p->frame_num_offset = 0;
    p->frame_num_wrap = 0;
    p->pic_num = 0;
    p->poc = 0;
    p->dpb_pic_id = 0;
    p->view_idx = 0;
    p->view_id = 0;
    p->anchor_pic_flag = false;
    p->inter_view_flag = false;
    memset(p->in_list, false, 2);
    memset(p->lowest_list_index, 0, 2 * sizeof(int));
    p->au_idx = 0;
    p->au_num_views = 0;

    p->dpb_status = UNUSED_REF;
    p->long_term_frame_idx = 0;
    p->is_output = false;
    p->queued = false;
    p->dpb_released = false;
    p->top_field_order_cnt = 0;
    p->bottom_field_order_cnt = 0;

    memset(p->sh, 0, sizeof(SliceHeader));

    p->dump_info = false;
    reset_picture_json_payload(p->json_payload); // empties the buffers but keeps them for the next picture
}

void picture_free(Picture *p) {
    free(p->luma);
    free(p->cb);
    free(p->cr);

    free(p->mb_types);
    free(p->pred_flags);
    free(p->motion_val);
    free(p->ref_idx);
    free(p->ref_pics);

    free(p->sh);

    if (p->json_payload)
        free_picture_json_payload(p->json_payload);

    free(p);
}




/* adds 'count' pictures to the pool. The pool stays consistent if it fails midway */
void pic_pool_grow(PicturePool *pool, int count, SPS *sps, Undo264Context *ctx) {
    Picture **slots = calloc_check(pool->size + count, sizeof(Picture*), ctx);
    if (pool->size) memcpy(slots, pool->slots, pool->size * sizeof(Picture*));
    free(pool->slots);
    pool->slots = slots;

    bool *available = calloc_check(pool->size + count, sizeof(bool), ctx);
    if (pool->size) memcpy(available, pool->available, pool->size * sizeof(bool));
    free(pool->available);
    pool->available = available;

    for (int i = 0; i < count; i++) {
        Picture *pic = picture_alloc(sps, ctx);
        if (sps->chroma_format_idc == 0) {
            memset(pic->cb, 128u, pic->widthC * pic->heightC);
            memset(pic->cr, 128u, pic->widthC * pic->heightC);
        }
        pool->slots[pool->size] = pic;
        pool->available[pool->size] = true;
        pool->size++;
        pool->nb_available++;
    }
    LOG_DEBUG(ctx, "picture pool: %d picture%s added, %d in total", count, count > 1 ? "s" : "", pool->size);
}

/* empties the pool. The pictures that the output queue still has are freed when it releases them */
static void pic_pool_clear(PicturePool *pool) {
    for (int i = 0; i < pool->size; i++) {
        Picture *pic = pool->slots[i];
        if (pic->queued) pic->retired = true;
        else             picture_free(pic);
    }
    free(pool->slots);
    free(pool->available);
    *pool = (PicturePool) {0};
}

void pic_pool_init(PicturePool *pool, Undo264Context *ctx) {
    SPS *sps = ctx->ps->sps;

    /* new picture size: nothing may point to the old pictures anymore, except the output queue. The DPBs were flushed */
    ctx->pic_pool_initialized = false;
    ctx->curr_pic = NULL;
    pic_pool_clear(pool);

    if (!ctx->mb_metadata_initialized ||
        (int)sps->pic_width_in_mbs != ctx->mb_width || (int)sps->pic_height_in_map_units != ctx->mb_height) {
        if (ctx->mb_metadata_initialized) { /* will have to reallocate the buffers, shouldn't happen mid-stream */
            decoder_free_metadata(ctx);
        }
        decoder_alloc_metadata(ctx);
    }

    pic_pool_grow(pool, ctx->dpb->slots_size + 2, sps, ctx);
    ctx->pic_pool_initialized = true;
}

void pic_pool_free(PicturePool *pool) {
    pic_pool_clear(pool);
    free(pool);
}

/* the most pictures that the views can need at once, each of them having :
 * - a full DPB
 * - as many pictures waiting in the output queue for the other views of their frames : when an IDR picture of a view
 *   flushes its DPB, the DPBs of the other views are only flushed later in the access unit. The DPBs of the views may
 *   also have different sizes, and the smallest ones output their pictures earlier
 * - the picture being decoded, and the one of the frame held by the caller */
static int pic_pool_max_size(const Undo264Context *ctx) {
    int nb_views = 0;
    int max_slots = 0;
    for (int i = 0; i < MAX_MVC_VIEWS; i++) {
        const DPB *dpb = ctx->mvc->dpbs[i];
        if (!dpb) continue;
        nb_views++;
        max_slots = _max(max_slots, dpb->slots_size);
    }
    return nb_views * (2 * max_slots + 2);
}

/* The pool starts with what is needed when no picture waits in the output queue, and grows up to pic_pool_max_size()
 * when some do. Returns NULL past that: the stream is corrupted (pictures that were started but never finished), or
 * the caller does not fetch its frames. */
Picture *pic_pool_get(PicturePool *pool, Undo264Context *ctx) {
    if (pool->nb_available == 0) {
        if (!ctx->pic_pool_initialized || pool->size >= pic_pool_max_size(ctx)) return NULL;
        pic_pool_grow(pool, 1, ctx->ps->sps, ctx);
    }

    for (int i = 0; i < pool->size; i++) {
        if (pool->available[i]) {
            pool->available[i] = false;
            pool->nb_available--;
            return pool->slots[i];
        }
    }
    return NULL; // bug
}

void pic_pool_getback(Picture *pic, PicturePool *pool) {
    /* still waiting in the output queue, or held by the caller: the output queue gives it back once released */
    if (pic->queued) {
        pic->dpb_released = true;
        return;
    }
    if (pic->retired) {
        picture_free(pic);
        return;
    }

    int idx = -1;
    for (int i = 0; i < pool->size; i++) {
        if (pool->slots[i] == pic) {
            idx = i;
            break;
        }
    }
    if (idx != -1) {
        pool->available[idx] = true;
        pool->nb_available++;
        picture_reset(pic);
    }
}

void pic_pool_reclaim(PicturePool *pool) {
    for (int i = 0; i < pool->size; i++) {
        if (!pool->available[i] && !pool->slots[i]->queued) pic_pool_getback(pool->slots[i], pool);
    }
}
