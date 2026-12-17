//
// Created by gmathix on 4/7/26.
//
#include "picture.h"

#include "error.h"
#include "slice.h"
#include "util/dump_info.h"


Picture EMPTY_PICTURE = {0};



/** table A-1 in Annex A (page 292) */
static int get_max_pic_size_mbs(SPS *sps, Undo264Context *ctx) {
    if ((sps->profile_idc == PROFILE_BASELINE || sps->profile_idc == PROFILE_MAIN || sps->profile_idc == PROFILE_HIGH) &&
        sps->constraint_set3_flag == 1 && sps->level_idc == 11) {
        return 99;
    } else {
        switch (sps->level_idc) {
            case  9: return 99;
            case 10: return 99;
            case 11: return 396;
            case 12: return 396;
            case 13: return 396;
            case 20: return 396;
            case 21: return 792;
            case 22: return 1620;
            case 30: return 1620;
            case 31: return 3600;
            case 32: return 5120;
            case 40: return 8192;
            case 41: return 8192;
            case 42: return 8704;
            case 50: return 22080;
            case 51: return 36864;
            case 52: return 36864;
            default: {
                DEC_FAIL(ctx, UNDO_ERR_BITSTREAM, "invalid level_idc: %d", sps->level_idc);
                return -1;
            }
        }
    }
}


Picture *picture_alloc(SPS *sps, Undo264Context *ctx) {
    int num_mbs = (int32_t)sps->pic_width_in_mbs * (int32_t)sps->pic_height_in_map_units;
    int max_size = get_max_pic_size_mbs(sps, ctx);
    DEC_CHECK(ctx, num_mbs <= max_size, UNDO_ERR_LIMIT,
        "SPS requested picture size exceeds max size defined by level_idc (max %d, got %d)", max_size, num_mbs)

    Picture *p  = calloc_check(1, sizeof(Picture), ctx);

	p->widthY      = sps->pic_width_samples_l;
	p->heightY     = sps->pic_height_samples_l;
	p->widthC      = p->widthY / 2;
	p->heightC     = p->heightY / 2;
	p->widthCropY  = p->widthY - sps->crop_right_offset - sps->crop_left_offset;
	p->heightCropY = p->heightY - sps->crop_bottom_offset - sps->crop_top_offset;
	p->widthCropC  = p->widthCropY / 2;
	p->heightCropC = p->heightCropY / 2;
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

    if (ctx->cli_options->dump_info)
        p->json_payload = make_picture_json_payload(ctx);
    else
        p->json_payload = NULL;

    return p;
}



void picture_reset(Picture *p, Undo264Context *ctx) {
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

    p->dpb_status = UNUSED_REF;
    p->long_term_frame_idx = 0;
    p->is_output = false;
    p->top_field_order_cnt = 0;
    p->bottom_field_order_cnt = 0;

    memset(p->sh, 0, sizeof(SliceHeader));

    if (p->json_payload)
        free_picture_json_payload(p->json_payload);
    p->json_payload = make_picture_json_payload(ctx);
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

/* output file of a view. The base view goes to out_path, the others to a file next to it, named after
 * their view order index: out.yuv -> out_view1.yuv, out_view2.yuv ... (opened when the first picture is output) */
static FILE *view_out_file(Undo264Context *ctx, int view_idx) {
    if (view_idx == 0) return ctx->out_file;
    if (view_idx >= MAX_MVC_VIEWS) return NULL;
    if (ctx->view_out_files[view_idx]) return ctx->view_out_files[view_idx];

    size_t len = strlen(ctx->out_path);
    char *path = calloc_check(len + 32, 1, ctx);
    const char *dot = strrchr(ctx->out_path, '.');
    const char *slash = strrchr(ctx->out_path, '/');
    size_t stem = (dot && (!slash || dot > slash)) ? (size_t)(dot - ctx->out_path) : len;
    snprintf(path, len + 32, "%.*s_view%d%s", (int)stem, ctx->out_path, view_idx, ctx->out_path + stem);

    FILE *f = fopen(path, "wb");
    free(path);
    DEC_CHECK(ctx, f != NULL, UNDO_ERR_OTHER, "cannot open the output file of view %d", view_idx);
    ctx->view_out_files[view_idx] = f;
    return f;
}

void dump_picture(Picture *p, Undo264Context *ctx) {
    if (!ctx->cli_options->dump_frames) return;

    FILE *out = view_out_file(ctx, p->view_idx);
    if (!out) return;

    /* all views have the same dimensions and cropping as the base view, see mvc_check_view_sps() */
    int top    = ctx->ps->sps->crop_top_offset;
    int bottom = ctx->ps->sps->crop_bottom_offset;
    int left   = ctx->ps->sps->crop_left_offset;


    for (int i = top; i < p->heightY - bottom; i++) {
        fwrite(&p->luma[i*p->widthY + left],   1, p->widthCropY, out);
    }

    if (!ctx->cli_options->dump_monochrome) {
        for (int i = top/2; i < p->heightC - bottom/2; i++) {
            fwrite(&p->cb[i*p->widthC + left/2], 1, p->widthCropC, out);
        }
        for (int i = top/2; i < p->heightC - bottom/2; i++) {
            fwrite(&p->cr[i*p->widthC + left/2], 1, p->widthCropC, out);
        }
    }
}

/* adds 'count' pictures to the pool (for the DPB of an additional view) */
void pic_pool_grow(PicturePool *pool, int count, SPS *sps, Undo264Context *ctx) {
    Picture **slots = calloc_check(pool->size + count, sizeof(Picture*), ctx);
    bool *available = calloc_check(pool->size + count, sizeof(bool), ctx);
    memcpy(slots, pool->slots, pool->size * sizeof(Picture*));
    memcpy(available, pool->available, pool->size * sizeof(bool));
    free(pool->slots);
    free(pool->available);
    pool->slots = slots;
    pool->available = available;

    for (int i = pool->size; i < pool->size + count; i++) {
        pool->slots[i] = picture_alloc(sps, ctx);
        pool->available[i] = true;
        if (sps->chroma_format_idc == 0) {
            Picture *pic = pool->slots[i];
            memset(pic->cb, 128u, pic->widthC * pic->heightC);
            memset(pic->cr, 128u, pic->widthC * pic->heightC);
        }
    }
    pool->size += count;
    pool->nb_available += count;
}

void pic_pool_init(PicturePool *pool, Undo264Context *ctx) {
    SPS *sps = ctx->ps->sps;
    int num_mbs = sps->pic_width_in_mbs * sps->pic_height_in_map_units;

    pool->size = ctx->dpb->slots_size + 2;
    pool->nb_available = pool->size;

    if (!ctx->mb_metadata_initialized || num_mbs != ctx->num_mbs) {
        if (ctx->mb_metadata_initialized) { /* will have to reallocate the buffers, shouldn't happen mid-stream */
            decoder_free_metadata(ctx);
        }
        decoder_alloc_metadata(ctx);
    }

    pool->slots = calloc_check(pool->size, sizeof(Picture*), ctx);

    pool->available = calloc_check(pool->size, sizeof(bool), ctx);

    for (int i = 0; i < pool->size; i++) {
        pool->slots[i] = picture_alloc(sps, ctx);
        if (sps->chroma_format_idc == 0) {
            Picture *pic = pool->slots[i];
            memset(pic->cb, 128u, pic->widthC * pic->heightC);
            memset(pic->cr, 128u, pic->widthC * pic->heightC);
        }

    }
    memset(pool->available, true, pool->size);
    pool->nb_available = pool->size;
}

void pic_pool_free(PicturePool *pool) {
    for (int i = 0; i < pool->size; i++) {
        Picture *pic = pool->slots[i];
        if (pic) {
            picture_free(pic);
        }
    }
    free(pool->slots);
    free(pool->available);
    free(pool);
}

Picture *pic_pool_get(PicturePool *pool) {
    for (int i = 0; i < pool->size; i++) {
        if (pool->available[i]) {
            pool->available[i] = false;
            pool->nb_available--;
            return pool->slots[i];
        }
    }
    return NULL; // bug
}

void pic_pool_getback(Picture *pic, PicturePool *pool, Undo264Context *ctx) {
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
        picture_reset(pic, ctx);
    }
}