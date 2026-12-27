//
// Created by gmathix on 3/20/26.
//

/* Implementation of the public API functions in undo264.h
 * Public functions are marked PUBLIC, the other ones PRIVATE. What exports them from a shared library is UNDO264_API,
 * on their declarations in undo264.h */



#include "util/dump_info.h"

#include "undo264_internal.h"

#include "annexb.h"
#include "dequant.h"
#include "loopfilter.h"
#include "dpb.h"
#include "mvc.h"
#include "mb.h"
#include "ps.h"
#include "dsp_init.h"
#include "util/bitreader.h"



#include "cavlc.h"
#include "cabac.h"
#include "picture.h"
#include "picture_info.h"

#include "util/mbutil.h"

#include "error.h"
#include "log.h"

#define CABAC 1
#include "slice.c"
#undef CABAC
#define CABAC 0
#include "slice.c"
#undef CABAC

#define PRIVATE
#define PUBLIC


void *calloc_check(size_t nb, size_t size, Undo264Context *ctx) {
    void *p = calloc(nb, size);
    DEC_CHECK(ctx, p, UNDO264_ERR_NOMEM, "calloc failed");
    return p;
}

PUBLIC const char *undo264_status_string(int status) {
    switch (status) {
        case UNDO264_OK:              return "UNDO264_OK";
        case UNDO264_ERR_BITSTREAM:   return "UNDO264_ERR_BITSTREAM";
        case UNDO264_ERR_UNSUPPORTED: return "UNDO264_ERR_UNSUPPORTED";
        case UNDO264_ERR_LIMIT:       return "UNDO264_ERR_LIMIT";
        case UNDO264_ERR_INTERNAL:    return "UNDO264_ERR_INTERNAL";
        case UNDO264_ERR_NOMEM:       return "UNDO264_ERR_NOMEM";
        case UNDO264_ERR_INVALID:     return "UNDO264_ERR_INVALID";
        case UNDO264_AGAIN:           return "UNDO264_AGAIN";
        case UNDO264_END:             return "UNDO264_END";
        default:                      return "UNKNOWN";
    }
}

PUBLIC void undo264_default_settings(Undo264Settings *settings) {
    if (!settings) return;
    settings->all_views    = false;
    settings->deblock      = true;
    settings->dump_info    = false;
    settings->simd         = UNDO264_SIMD_ALL;
    settings->verbosity    = UNDO264_LOG_QUIET;
    settings->log_callback = NULL;
    settings->log_opaque   = NULL;
}

/* false if out of memory: what was allocated stays in ctx */
PRIVATE static bool alloc_members(Undo264Context *ctx) {
    /* some of these allocations go through calloc_check(), which does not return if it fails */
    if (setjmp(ctx->err_jmp) != 0) return false;

    ctx->cabac         = make_cabac_ctx();
    ctx->cavlc         = make_cavlc_ctx();
    ctx->current_slice = slice_alloc(ctx);
    ctx->dpb           = make_dpb(ctx);
    ctx->mvc           = mvc_alloc(ctx);

    ctx->br            = calloc(1, sizeof(BitReader));
    ctx->nal_br        = calloc(1, sizeof(BitReader));
    ctx->dsp           = calloc(1, sizeof(DSPContext));
    ctx->output_queue  = calloc(1, sizeof(FrameOutputQueue));
    ctx->ps            = calloc(1, sizeof(ParamSets));
    ctx->pool          = calloc(1, sizeof(PicturePool));
    ctx->scratchMb     = calloc(1, sizeof(Macroblock));
    ctx->currMb        = calloc(1, sizeof(Macroblock));
    ctx->next_nal_unit = calloc(1, sizeof(NalUnit));

    ctx->nal_payload   = calloc(DEFAULT_NAL_BUFFER_SIZE, sizeof(uint8_t));
    ctx->levelScale4x4 = calloc(6, sizeof( int16_t[52][4][4] ));
    ctx->levelScale8x8 = calloc(2, sizeof( int16_t[52][8][8] ));

    if (!ctx->cavlc) return false;
    cavlc_init(ctx, ctx->cavlc);

    return ctx->cabac && ctx->cavlc && ctx->dsp && ctx->br && ctx->ps && ctx->current_slice &&
        ctx->dpb && ctx->mvc && ctx->pool && ctx->scratchMb && ctx->currMb && ctx->output_queue &&
        ctx->next_nal_unit && ctx->nal_payload && ctx->nal_br && ctx->levelScale4x4 && ctx->levelScale8x8;
}

/* for a decoder whose creation failed, undo264_free() needs a complete one */
PRIVATE static void free_members(Undo264Context *ctx) {
    if (ctx->cabac) free_cabac_ctx(ctx->cabac);
    if (ctx->cavlc) free_cavlc_ctx(ctx->cavlc);
    free(ctx->dsp);
    free(ctx->br);
    free(ctx->ps);
    free(ctx->current_slice);
    free(ctx->dpb);
    free(ctx->mvc);
    free(ctx->pool);
    free(ctx->output_queue);
    free(ctx->scratchMb);
    free(ctx->currMb);
    free(ctx->next_nal_unit);
    free(ctx->nal_payload);
    free(ctx->nal_br);
    free(ctx->levelScale4x4);
    free(ctx->levelScale8x8);
}

PUBLIC Undo264Decoder *undo264_alloc(const Undo264Settings *settings) {
    Undo264Context *ctx = calloc(1, sizeof(Undo264Context));
    if (!ctx) return NULL;

    if (settings) {
        memcpy(&ctx->settings, settings, sizeof(Undo264Settings));
    } else {
        undo264_default_settings(&ctx->settings);
    }

    if (!alloc_members(ctx)) {
        free_members(ctx);
        free(ctx);
        return NULL;
    }
    dsp_init(ctx);

    ctx->pic_pool_initialized = false;
    ctx->prevQPY              = 0;
    ctx->nal_payload_size     = DEFAULT_NAL_BUFFER_SIZE;


    ctx->mc_scratch_buffers[(16 * 16) / 4 - 1] = ctx->buf_16x16;
    ctx->mc_scratch_buffers[(16 *  8) / 4 - 1] = ctx->buf_16x8;
    ctx->mc_scratch_buffers[( 8 *  8) / 4 - 1] = ctx->buf_8x8;
    ctx->mc_scratch_buffers[( 8 *  4) / 4 - 1] = ctx->buf_8x4;
    ctx->mc_scratch_buffers[( 4 *  4) / 4 - 1] = ctx->buf_4x4;
    ctx->mc_scratch_buffers[( 4 *  2) / 4 - 1] = ctx->buf_4x2;
    ctx->mc_scratch_buffers[ (2 *  2) / 4 - 1] = ctx->buf_2x2;

    ctx->mc_temp_bi_buffers[(16 * 16) / 4 - 1] = ctx->temp_bi_buf_16x16;
    ctx->mc_temp_bi_buffers[(16 *  8) / 4 - 1] = ctx->temp_bi_buf_16x8;
    ctx->mc_temp_bi_buffers[( 8 *  8) / 4 - 1] = ctx->temp_bi_buf_8x8;
    ctx->mc_temp_bi_buffers[( 8 *  4) / 4 - 1] = ctx->temp_bi_buf_8x4;
    ctx->mc_temp_bi_buffers[( 4 *  4) / 4 - 1] = ctx->temp_bi_buf_4x4;
    ctx->mc_temp_bi_buffers[( 4 *  2) / 4 - 1] = ctx->temp_bi_buf_4x2;
    ctx->mc_temp_bi_buffers[( 2 *  2) / 4 - 1] = ctx->temp_bi_buf_2x2;

    ctx->qpel_pass_buffers[16 / 4 - 1] = ctx->qpel_pass_buf_16;
    ctx->qpel_pass_buffers[ 8 / 4 - 1] = ctx->qpel_pass_buf_8;
    ctx->qpel_pass_buffers[ 4 / 4 - 1] = ctx->qpel_pass_buf_4;


    ctx->initialized = true;
    LOG_DEBUG(ctx, "decoder created: %s, deblocking %s, info dump %s, SIMD mask 0x%x",
        ctx->settings.all_views ? "all views" : "base view only", ctx->settings.deblock ? "on" : "off",
        ctx->settings.dump_info ? "on" : "off", ctx->settings.simd);

    return (Undo264Decoder*)ctx;
}


PUBLIC const uint8_t *undo264_find_start_code(const uint8_t* buf, const uint8_t *end) {
    if (!buf || !end) return NULL;

    while (buf <= end-3) {
        if (buf[0] == 0 && buf[1] == 0 && buf[2] == 1) return buf+3;
        buf++;
    }
    return end;
}



PRIVATE int dispatch_nal_unit(NalUnit *nal_unit, Undo264Context *ctx) {

    bitreader_init(ctx->br, nal_payload(nal_unit), nal_payload_size(nal_unit));

    LOG_DEBUG(ctx, "NAL unit type %d (%s), nal_ref_idc %d, %zu bytes", nal_unit->type, nal_type_to_string(nal_unit->type),
        nal_unit->ref_idc, nal_unit->size + 1);
    if (nal_unit->mvc.valid) {
        LOG_DEBUG(ctx, "  view_id %u, %s, anchor_pic %d, inter_view %d, temporal_id %u, priority_id %u", nal_unit->mvc.view_id,
            nal_unit->mvc.non_idr_flag ? "non-IDR" : "IDR", nal_unit->mvc.anchor_pic_flag, nal_unit->mvc.inter_view_flag,
            nal_unit->mvc.temporal_id, nal_unit->mvc.priority_id);
    }

    /* MVC NAL units. Without all_views only the base view is decoded, which is what a decoder that does not know
     * about them has to do: they are ignored (they must NOT go through the slice path as base view slices) */
    if (nal_unit->type == NAL_PREFIX) {
        if (ctx->settings.all_views) mvc_on_prefix_nal(ctx, nal_unit);
        return 0;
    }
    if (nal_unit->type == NAL_CODED_SLICE_EXTENSION) {
        if (!ctx->settings.all_views || !mvc_select_ext_slice(ctx, nal_unit)) return 0;
    }

    switch (nal_unit->type) {
        case NAL_SEI: return 0;
        case NAL_SPS:
            decode_sps(ctx); // used from the next picture that refers to it, see activate_sps()
            return 0;
        case NAL_PPS: {
            decode_pps(ctx);
            return 0;
        }


        case NAL_CODED_SLICE_DATA_PARTITION_A:
        case NAL_CODED_SLICE_DATA_PARTITION_B:
        case NAL_CODED_SLICE_DATA_PARTITION_C: {
            DEC_FAIL(ctx, UNDO264_ERR_UNSUPPORTED, "data partitioning unsupported");
            return -1;
        }

        case NAL_CODED_SLICE_OF_NON_IDR_PICTURE:
        case NAL_CODED_SLICE_OF_IDR_PICTURE:
        case NAL_CODED_SLICE_EXTENSION: {


            read_curr_slice_header(nal_unit, ctx);
            SliceHeader *sh = ctx->curr_pic->sh;
            sh->nal_type = nal_unit->type;

            if (ctx->curr_pic->dump_info) picture_info_add_slice(sh, ctx);


            if (IS_P_SLICE(sh->slice_type) || IS_B_SLICE(sh->slice_type)) setup_slice_refs(ctx, sh);

            if (sh->pps->cabac_flag) {
                decode_slice_cabac(sh, ctx);
            } else {
                decode_slice_cavlc(sh, ctx);
            }

            Slice *slice = ctx->current_slice;
            LOG_DEBUG(ctx, "  %d macroblocks decoded", slice->num_mbs);
            if (ctx->settings.deblock && sh->disable_deblocking_filter_idc != 1) {
                deblock_slice(ctx->curr_pic, sh, ctx);
            }


            if (slice->num_mbs + (int)sh->first_mb == slice->p_pic->num_mbs ||
                slice->num_mbs + (int)sh->first_mb == slice->p_pic->num_mbs+1) { // end of picture

                LOG_INFO(ctx, "picture done: view %d, decode_idx %zu, POC %d", ctx->curr_pic->view_idx,
                    ctx->curr_pic->dec_idx, ctx->curr_pic->poc);
                store_picture(ctx->dpb, ctx->curr_pic);
                mvc_end_picture(ctx, ctx->curr_pic);
            }



            return 0;
        }

        case NAL_SUBSET_SPS:
            /* parsed and kept for the non-base views. It does not change the active SPS, and does not (re)initialize the DPB or the picture pool */
            decode_subset_sps(ctx);
            return 0;

        /* alpha planes: they are not part of the primary coded picture, and decoders are free to ignore them (7.4.1.2.3) */
        case NAL_CODED_SLICE_OF_AUX_CODED_PICTURE:
            LOG_DEBUG(ctx, "auxiliary picture ignored");
            return 0;

        case NAL_UNSPECIFIED:
        case NAL_RS16:
        case NAL_RS17:
        case NAL_RS18:
        case NAL_RS21:
        case NAL_RS22:
        case NAL_RS23:
        case NAL_UNSPEC24:
        case NAL_UNSPEC25:
        case NAL_UNSPEC26:
        case NAL_UNSPEC27:
        case NAL_UNSPEC28:
        case NAL_UNSPEC29:
        case NAL_UNSPEC30:
        case NAL_UNSPEC31:        return 0;

        default: return -1;
    }
}

PUBLIC int undo264_decode_nal(Undo264Decoder *dec, const uint8_t *buf, const uint8_t *end, const uint8_t **next_nal) {
    if (!dec || !buf || !end || !next_nal) return UNDO264_ERR_INVALID;
    if (buf >= end) return UNDO264_END;

    Undo264Context *ctx = (Undo264Context*)dec;
    if (ctx->err.code != UNDO264_OK) return ctx->err.code;


    /* not only when the queue is full: the waiting pictures are missing in the pool, which runs out of them first, and
     * the queue must keep enough room for the DPBs to be flushed at any time (IDR picture, undo264_flush()) */
    if (output_queue_peek_info(ctx->output_queue)) {
        *next_nal = buf;
        return UNDO264_AGAIN;
    }
    ctx->flushed = false;

    bitreader_init(ctx->br, buf, end-buf);

    memset(ctx->next_nal_unit, 0, sizeof(NalUnit));
    ctx->next_nal_unit->data = NULL;


    ctx->err.code = UNDO264_OK;
    ctx->err.msg[0] = '\0';

    if (setjmp(ctx->err_jmp) == 0) {
        ctx->br->err       = &ctx->err;
        ctx->br->err_jmp   = &ctx->err_jmp;
        ctx->br->jmp_armed = true;

        bitreader_init(ctx->nal_br, buf, end-buf);

        process_curr_nal_payload(ctx->nal_br, ctx);
        const uint8_t *next_start_code = ctx->next_nal_unit->next_start_code;
        *next_nal = next_start_code
            ? next_start_code + 3 + (next_start_code[2] == 0)
            : end;

        if (ctx->next_nal_unit->data) {
            dispatch_nal_unit(ctx->next_nal_unit, ctx);

            ctx->jmp_armed = 0;
            return UNDO264_OK;
        }

        ctx->jmp_armed = 0;
        return UNDO264_END;
    }

    // error path: we arrive here after longjmp
    ctx->jmp_armed = 0;
    ctx->failed = 1;
    LOG_INFO(ctx, "error: %s (%s, %s:%d)", ctx->err.msg, undo264_status_string(ctx->err.code), ctx->err.file, ctx->err.line);

    return ctx->err.code;
}


PUBLIC void undo264_flush(Undo264Decoder *dec) {
    if (!dec) return;
    Undo264Context *ctx = (Undo264Context*)dec;

    LOG_DEBUG(ctx, "end of the stream");
    if (setjmp(ctx->err_jmp) == 0) {
        mvc_flush_all(ctx);

        /* the current picture is unfinished if the stream was truncated or if there was an error */
        pic_pool_reclaim(ctx->pool);
        ctx->curr_pic = NULL;
    } else {
        ctx->failed = 1;
    }
    ctx->flushed = true;
}

PUBLIC const char *undo264_error_message(const Undo264Decoder *dec) {
    if (!dec) return "UNKNOWN";
    return ((Undo264Context*)dec)->err.msg;
}

PUBLIC void undo264_set_dump_info(Undo264Decoder *dec, bool enable) {
    if (!dec) return;
    Undo264Context *ctx = (Undo264Context*)dec;
    ctx->settings.dump_info = enable;
    LOG_DEBUG(ctx, "info dump turned %s, from the next access unit", enable ? "on" : "off");
}

PUBLIC int undo264_get_next_frame_info(Undo264Decoder *dec, Undo264FrameInfo *info_out) {
    if (!dec || !info_out) return UNDO264_ERR_INVALID;

    Undo264Context *ctx = (Undo264Context*)dec;
    FrameOutputQueue *queue = ctx->output_queue;

    const Undo264FrameInfo *info = output_queue_peek_info(queue);
    if (!info) return ctx->flushed ? UNDO264_END : UNDO264_AGAIN;

    memcpy(info_out, info, sizeof(Undo264FrameInfo));
    return UNDO264_OK;
}

PUBLIC int undo264_get_frame(Undo264Decoder *dec, Undo264Picture *out) {
    if (!dec || !out) return UNDO264_ERR_INVALID;

    Undo264Context *ctx = (Undo264Context*)dec;
    FrameOutputQueue *queue = ctx->output_queue;

    const Undo264Picture *frame = output_queue_get_picture(queue, ctx);
    if (!frame) return ctx->flushed ? UNDO264_END : UNDO264_AGAIN;

    memcpy(out, frame, sizeof(Undo264Picture));
    return UNDO264_OK;
}

PUBLIC const Undo264PictureInfo *undo264_get_picture_info(Undo264Decoder *dec) {
    if (!dec) return NULL;
    return output_queue_get_info(((Undo264Context*)dec)->output_queue);
}

PUBLIC const char *undo264_get_dump_header(Undo264Decoder *dec, size_t *len) {
    if (len) *len = 0;
    if (!dec) return NULL;
    StrBuf *sb = &((Undo264Context*)dec)->dump_header;

    /* written once, as the string has to stay valid */
    if (sb->len == 0) {
        write_info_header_json(sb, &((Undo264Context*)dec)->settings);
        if (!sb_cstr(sb)) sb_free(sb);
    }

    if (len) *len = sb->len;
    return sb->data;
}

PUBLIC const char *undo264_get_picture_dump(Undo264Decoder *dec, size_t *len) {
    if (len) *len = 0;
    if (!dec) return NULL;
    return output_queue_get_dump(((Undo264Context*)dec)->output_queue, len);
}


PRIVATE void decoder_alloc_metadata(Undo264Context *ctx) {

    ctx->num_mbs   = (int)ctx->ps->sps->pic_width_in_mbs * (int)ctx->ps->sps->pic_height_in_map_units;
    ctx->mb_height = (int)ctx->ps->sps->pic_height_in_map_units;
    ctx->mb_width  = (int)ctx->ps->sps->pic_width_in_mbs;

    ctx->mb_metadata = calloc_check(ctx->num_mbs, sizeof( MacroblockMetadata), ctx);
    ctx->total_coeffs = calloc_check(ctx->num_mbs, sizeof( uint8_t [24]), ctx);
    ctx->mvd = calloc_check(ctx->num_mbs, sizeof( uint8_t [2][8][2]), ctx);

    init_blk_off_tables(ctx); // they hold offsets to the MBs of the row above, which depend on the width

    ctx->mb_metadata_initialized = true;
}

PRIVATE void decoder_free_metadata(Undo264Context *ctx) {
    free(ctx->mb_metadata);
    free(ctx->total_coeffs);
    free(ctx->mvd);
    ctx->mb_metadata = NULL;
    ctx->mvd = NULL;
    ctx->total_coeffs = NULL;
    ctx->mb_metadata_initialized = false;
}

/* 7.4.1.2.1: a SPS becomes active when a picture refers to it, not when it is received. A stream can send several of
 * them before the one that it uses, and send again the active one, or another one, between any two pictures */
PRIVATE void activate_sps(Undo264Context *ctx, const SPS *sps, bool base_view, bool idr) {
    if (base_view) {
        /* not just the number of MBs: the picture strides and the neighbor tables depend on the width */
        bool new_format = !ctx->pic_pool_initialized ||
            (int)sps->pic_width_in_mbs        != ctx->mb_width ||
            (int)sps->pic_height_in_map_units != ctx->mb_height ||
            sps->chroma_format_idc            != ctx->ps->sps->chroma_format_idc;
        ps_set_active_sps(ctx->ps, sps);

        if (new_format) {
            mvc_reset_views(ctx); // also makes the base view current
            if (ctx->dpb->initialized) {
                dpb_flush(ctx->dpb);
                dpb_free(ctx->dpb);
                ctx->dpb = make_dpb(ctx);
                mvc_set_base_dpb(ctx, ctx->dpb);
            }
            dpb_init(ctx->dpb, ctx->ps->sps);

            pic_pool_init(ctx->pool, ctx);
            LOG_INFO(ctx, "new picture size: %dx%d macroblocks, DPB of %d frames", ctx->mb_width, ctx->mb_height,
                ctx->dpb->slots_size - 1);
            return;
        }
    }

    /* same pictures, but another level or max_dec_frame_buffering. The pool grows by itself if it has to */
    if (idr) dpb_adapt_size(ctx->dpb, sps);
}

PUBLIC void undo264_free(Undo264Decoder **dec) {
    if (!dec || !*dec) return;

    Undo264Context *ctx = (Undo264Context*)*dec;

    /* the DPBs go first, they give the pictures they still hold back to the pool. mvc_free() frees the DPBs
     * of the non-base views and makes ctx->dpb the base view one again, whatever view was being decoded */
    mvc_free(ctx);
    dpb_free(ctx->dpb);
    output_queue_clear(ctx->output_queue, ctx);
    pic_pool_free(ctx->pool);
    free_cabac_ctx(ctx->cabac);
    free_cavlc_ctx(ctx->cavlc);
    ps_uninit(ctx->ps);
    output_queue_free(ctx->output_queue);
    sb_free(&ctx->dump_header);

    decoder_free_metadata(ctx);

    free(ctx->br);
    free(ctx->nal_br);
    free(ctx->dsp);
    free(ctx->currMb);
    free(ctx->scratchMb);
    free(ctx->next_nal_unit);
    free(ctx->ps);
    free(ctx->current_slice);

    free(ctx->nal_payload);
    free(ctx->levelScale4x4);
    free(ctx->levelScale8x8);


    free(ctx);

    *dec = NULL;
}

/* everything stays allocated: the DPBs, the picture pool and the metadata depend on the active SPS, which is kept, so
 * decoding can start again at an IDR picture without parsing it again */
PUBLIC void undo264_reset(Undo264Decoder *dec) {
    if (!dec) return;

    Undo264Context *ctx = (Undo264Context*)dec;

    LOG_DEBUG(ctx, "decoder reset");
    output_queue_clear(ctx->output_queue, ctx);
    ctx->output_queue->frames_appended = 0;
    mvc_reset_decoding(ctx);
    pic_pool_reclaim(ctx->pool);

    ctx->curr_pic            = NULL;
    ctx->maxLongTermFrameIdx = 0;
    ctx->prevQPY             = 0;
    ctx->err                 = (DecError) {0};
    ctx->failed              = 0;
    ctx->flushed             = false;
}


char* profile_to_string(int profile) {
    switch (profile) {
        case PROFILE_CAVLC_444: return "CAVLC_444";
        case PROFILE_BASELINE: return "Baseline";
        case PROFILE_MAIN: return "Main";
        case PROFILE_EXTENDED: return "Extended";
        case PROFILE_HIGH: return "High";
        case PROFILE_HIGH_10: return "High 10-bit";
        case PROFILE_HIGH_422: return "High 4:2:2";
        case PROFILE_HIGH_PRED_444: return "High 4:4:4";
        case PROFILE_MULTIVIEW_HIGH: return "Multiview High";
        case PROFILE_STEREO_HIGH: return "Stereo High";
        default: return "Unknown";
    }
}

char* blockType_to_string(int bt) {
    switch (bt) {
        case LUMA_INTRA_16x16_DC_LEVEL: return "Lum16DC";
        case LUMA_INTRA_16x16_AC_LEVEL: return "Lum16AC";
        case CB_INTRA_16x16_DC_LEVEL: return "Cb16DC";
        case CB_INTRA_16x16_AC_LEVEL: return "Cb16AC";
        case CR_INTRA_16x16_DC_LEVEL: return "Cr16DC";
        case CR_INTRA_16x16_AC_LEVEL: return "Cr16AC";
        case LUMA_LEVEL_4x4: return "Lum4";
        case CHROMA_DC_LEVEL: return "ChrDC";
        case CHROMA_AC_LEVEL: return "ChrAC";
        case CB_LEVEL_4x4: return "Cb4";
        case CR_LEVEL_4x4: return "Cr4";
        case LUMA_LEVEL_8x8: return "Luma8";
        default: return "Block";
    }
}