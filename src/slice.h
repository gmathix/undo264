//
// Created by gmathix on 3/20/26.
//

#ifndef H264_SLICE_H
#define H264_SLICE_H


#include "global.h"

#include "mb.h"
#include "ps.h"
#include "util/expgolomb.h"
#include "util/formulas.h"
#include "util/sliceutil.h"
#include "dpb.h"
#include "mvc.h"
#include "log.h"



typedef struct SliceHeader {
    SPS *sps;
    PPS *pps;

    int nal_type;

    /* position of the MMCO syntax structure in the slice NAL */
    size_t mmco_position_bits; // byte_pos*8 + bit_pos

    uint32_t cabac_init_idc;
    uint32_t disable_deblocking_filter_idc;
    uint32_t first_mb;
    uint32_t frame_num;
    uint32_t idr_pic_id;
    uint32_t num_ref_idx_l1_active_minus1;
    uint32_t num_ref_idx_l0_active_minus1;
    uint32_t pps_id;
    uint32_t redundant_pic_cnt;
    uint32_t slice_type;

    int32_t  delta_poc[2];
    int32_t  delta_poc_bottom;
    int32_t  poc_lsb;
    int32_t  slice_qp_delta;
    int32_t  slice_qs_delta;
    int32_t  slice_alpha_c0_offset_div2;
    int32_t  slice_beta_offset_div2;

    int      adaptive_ref_pic_marking_mode_flag;
    int      bottom_field_flag;
    int      direct_spatial_mv_pred_flag;
    int      field_pic_flag;
    int      idr_pic_flag;
    int      long_term_reference_flag;
    int      num_ref_idx_active_override_flag;
    int      no_output_of_prior_pics_flag;
    int      sp_for_switch_flag;




} SliceHeader ;

typedef struct Slice {
    SliceHeader *sh;

    struct Picture *p_pic;
    int num_mbs;
    int num_deblocked; // how many of them, from the first one, went through the deblocking filter

    int picNumL0Pred;
    int picNumL1Pred;
    bool rplm_occured_l0;
    bool rplm_occured_l1;

    int picViewIdxPred[2];   // picViewIdxLXPred of ref_pic_list_mvc_modification(), -1 at the start of a slice
} Slice ;




static always_inline Slice *slice_alloc(Undo264Context *ctx) {
    Slice *s = calloc_check(1, sizeof(Slice), ctx);
    return s;
}

static always_inline void slice_free(Slice *slice) {
    free(slice);
}

static always_inline void slice_reset(Slice *slice) {
    slice->num_mbs = 0;
    slice->num_deblocked = 0;
    slice->p_pic = NULL;
    slice->sh = NULL;
    slice->rplm_occured_l0 = false;
    slice->rplm_occured_l1 = false;
    slice->picViewIdxPred[0] = slice->picViewIdxPred[1] = -1;
}


/* 7.3.3.2 */
static always_inline void pred_weight_table(uint8_t type, SliceHeader *sh, Undo264Context *ctx) {
    BitReader *br = ctx->br;
    SPS *sps = sh->sps;


    ctx->wpred.luma_log2_weight_denom = read_ue(br);
    ctx->wpred.chroma_log2_weight_denom = sps->chroma_format_idc != 0 ? read_ue(br) : 0;
    DEC_CHECK(ctx, ctx->wpred.luma_log2_weight_denom <= 7 && ctx->wpred.chroma_log2_weight_denom <= 7, UNDO264_ERR_BITSTREAM,
        "log2_weight_denom out of range (0-7): luma %u, chroma %u", ctx->wpred.luma_log2_weight_denom, ctx->wpred.chroma_log2_weight_denom);

    int luma_weight_l0_flag;
    int chroma_weight_l0_flag;

    for (unsigned i = 0; i < sh->num_ref_idx_l0_active_minus1+1; i++) {
        luma_weight_l0_flag = read_u(br, 1);
        if (luma_weight_l0_flag) {
            ctx->wpred.luma_weight[L0][i] = read_se(br);
            ctx->wpred.luma_offset[L0][i] = read_se(br);
        } else {
            ctx->wpred.luma_weight[L0][i] = 1 << ctx->wpred.luma_log2_weight_denom;
            ctx->wpred.luma_offset[L0][i] = 0;
        }

        if (sps->chroma_format_idc != 0) {
            chroma_weight_l0_flag = read_u(br, 1);
            if (chroma_weight_l0_flag) {
                for (int j = 0; j < 2; j++) {
                    ctx->wpred.chroma_weight[L0][i][j] = read_se(br);
                    ctx->wpred.chroma_offset[L0][i][j] = read_se(br);
                }
            } else {
                for (int j = 0; j < 2; j++) {
                    ctx->wpred.chroma_weight[L0][i][j] = 1 << ctx->wpred.chroma_log2_weight_denom;
                    ctx->wpred.chroma_offset[L0][i][j] = 0;
                }
            }
        }
    }


    int luma_weight_l1_flag;
    int chroma_weight_l1_flag;

    if (type%5 == 1) {
        for (unsigned i = 0; i < sh->num_ref_idx_l1_active_minus1+1; i++) {
            luma_weight_l1_flag = read_u(br, 1);
            if (luma_weight_l1_flag) {
                ctx->wpred.luma_weight[L1][i] = read_se(br);
                ctx->wpred.luma_offset[L1][i] = read_se(br);
            } else {
                ctx->wpred.luma_weight[L1][i] = 1 << ctx->wpred.luma_log2_weight_denom;
                ctx->wpred.luma_offset[L1][i] = 0;
            }

            if (sps->chroma_format_idc != 0) {
                chroma_weight_l1_flag = read_u(br, 1);
                if (chroma_weight_l1_flag) {
                    for (int j = 0; j < 2; j++) {
                        ctx->wpred.chroma_weight[L1][i][j] = read_se(br);
                        ctx->wpred.chroma_offset[L1][i][j] = read_se(br);
                    }
                } else {
                    for (int j = 0; j < 2; j++) {
                        ctx->wpred.chroma_weight[L1][i][j] = 1 << ctx->wpred.chroma_log2_weight_denom;
                        ctx->wpred.chroma_offset[L1][i][j] = 0;
                    }
                }
            }
        }
    }
}


static inline void log_pred_weight_table(const SliceHeader *sh, const Undo264Context *ctx) {
    bool chroma = sh->sps->chroma_format_idc != 0;

    LOG_DEBUG(ctx, "  explicit weights (weight/offset): log2 denominator %u luma, %u chroma",
        ctx->wpred.luma_log2_weight_denom, chroma ? ctx->wpred.chroma_log2_weight_denom : 0);
    for (int list = L0; list <= (IS_B_SLICE(sh->slice_type) ? L1 : L0); list++) {
        unsigned size = (list == L0 ? sh->num_ref_idx_l0_active_minus1 : sh->num_ref_idx_l1_active_minus1) + 1;
        for (unsigned i = 0; i < size; i++) {
            LogLine line = {0};
            log_line_add(&line, "Y %d/%d", ctx->wpred.luma_weight[list][i], ctx->wpred.luma_offset[list][i]);
            for (int c = 0; c < 2 && chroma; c++) {
                log_line_add(&line, ", %s %d/%d", c ? "Cr" : "Cb", ctx->wpred.chroma_weight[list][i][c], ctx->wpred.chroma_offset[list][i][c]);
            }
            LOG_DEBUG(ctx, "    L%d refIdx %u: %s", list, i, line.text);
        }
    }
}


/* 7.3.3 */
static always_inline void read_curr_slice_header(NalUnit *nal_unit, Undo264Context *ctx) {


    BitReader *br = ctx->br;
    ParamSets *ps = ctx->ps;

    /* slices of non-base views are coded slice extensions: their PPS refers to a subset SPS and they are
     * decoded in the DPB of their view, which mvc_select_ext_slice() made current. Base view slices are
     * preceded by a prefix NAL unit in MVC streams, taken care of just below. */
    bool ext = nal_unit->type == NAL_CODED_SLICE_EXTENSION;
    if (!ext) mvc_switch_view(ctx, 0);

    uint32_t first_mb   = read_ue(br);
    uint32_t slice_type = read_ue(br);
    uint32_t pps_id     = read_ue(br);

    DEC_CHECK(ctx, slice_type <= SLICE_SI_BIS, UNDO264_ERR_BITSTREAM, "slice_type out of range (0-9): %u", slice_type);
    DEC_CHECK(ctx, pps_id < MAX_PPS_COUNT && ps->pps_list[pps_id], UNDO264_ERR_BITSTREAM, "slice with an unknown PPS: %u", pps_id);
    PPS *pps = ps->pps_list[pps_id];
    SPS *sps = ps_get_sps(ps, pps, ext);
    DEC_CHECK(ctx, sps, UNDO264_ERR_BITSTREAM, "slice with an unknown SPS: %u (PPS %u)", pps->sps_id, pps_id);

    /* G.7.4.1.1: in a coded slice extension IdrPicFlag is the opposite of non_idr_flag */
    bool idr_pic_flag = ext ? !nal_unit->mvc.non_idr_flag : nal_unit->type == NAL_CODED_SLICE_OF_IDR_PICTURE;

    if (first_mb == 0) activate_sps(ctx, sps, !ext, idr_pic_flag);
    /* the views share the format of the base view, and it can not change between two slices of a picture */
    DEC_CHECK(ctx, ctx->pic_pool_initialized && (int)sps->pic_width_in_mbs == ctx->mb_width &&
                   (int)sps->pic_height_in_map_units == ctx->mb_height &&
                   sps->chroma_format_idc == ps->sps->chroma_format_idc, UNDO264_ERR_BITSTREAM,
        "the SPS of the slice (%u) does not have the picture format of the active one", sps->sps_id);
    DEC_CHECK(ctx, first_mb < (uint32_t)ctx->num_mbs, UNDO264_ERR_BITSTREAM, "first_mb_in_slice out of range (0-%d): %u",
        ctx->num_mbs - 1, first_mb);

    if (first_mb == 0) {
        ctx->curr_pic = pic_pool_get(ctx->pool, ctx);
        DEC_CHECK(ctx, ctx->curr_pic != NULL, UNDO264_ERR_LIMIT, "no free picture in the pool (corrupted stream?)");
        mvc_begin_picture(ctx, ctx->curr_pic, nal_unit);
    }
    DEC_CHECK(ctx, ctx->curr_pic != NULL, UNDO264_ERR_BITSTREAM, "first_mb_in_slice is %u, but no picture was started", first_mb);
    DEC_CHECK(ctx, ctx->curr_pic->view_idx == ctx->mvc->cur_view_idx && ctx->curr_pic->dpb_pic_id == 0, UNDO264_ERR_BITSTREAM,
        "first_mb_in_slice is %u, but the picture is complete or belongs to another view", first_mb);
    ctx->mvc->prefix_valid = false; // consumed by the first slice of the picture, only applies to one slice
    SliceHeader *sh = ctx->curr_pic->sh;

    sh->first_mb   = first_mb;
    sh->slice_type = slice_type;
    sh->pps_id     = pps_id;


    bool i_slice  = IS_I_SLICE(sh->slice_type);
    bool p_slice  = IS_P_SLICE(sh->slice_type);
    bool b_slice  = IS_B_SLICE(sh->slice_type);
    bool sp_slice = IS_SP_SLICE(sh->slice_type);
    bool si_slice = IS_SI_SLICE(sh->slice_type);


    sh->pps = pps;
    sh->sps = sps;
    ps_activate_scaling(ctx, sps, pps);
    ctx->maxFrameNum = 1 << sps->log2_max_frame_num; // the one of the SPS of the view of this slice

    sh->idr_pic_flag = idr_pic_flag;





    // skip color_plane_id for now
    sh->frame_num = read_u(br, (int32_t)(sps->log2_max_frame_num));

    /* initialize current slice */
    slice_reset(ctx->current_slice);
    ctx->current_slice->sh = sh;
    ctx->current_slice->picNumL0Pred = sh->frame_num;
    ctx->current_slice->picNumL1Pred = sh->frame_num;




    if (!sps->frame_mbs_only_flag) {
        sh->field_pic_flag = read_u(br, 1);
        if (sh->field_pic_flag) {
            sh->bottom_field_flag = read_u(br, 1);
        }
    }


    if (sh->idr_pic_flag) {
        sh->idr_pic_id = read_ue(br);
    }

    if (sps->poc_type == 0) {
        sh->poc_lsb = read_u(br, sps->log2_max_poc_lsb);
        if (pps->bottom_field_pic_order_in_frame_present_flag ) {
            sh->delta_poc_bottom = read_se(br);
        }
    }

    if (sps->poc_type == 1 && !sps->delta_pic_order_always_zero_flag) {
        sh->delta_poc[0] = read_se(br);
        if (pps->bottom_field_pic_order_in_frame_present_flag && !sh->field_pic_flag) {
            sh->delta_poc[1] = read_se(br);
        }
    }

    if (pps->redundant_pic_cnt_present_flag) {
        sh->redundant_pic_cnt = read_ue(br);
    }


    /* initialize current picture */

    if (sh->first_mb == 0) {
        picture_set_display(ctx->curr_pic, sps);
        ctx->curr_pic->nal_ref_idc = nal_unit->ref_idc;
        ctx->curr_pic->pic_num = sh->frame_num;
        ctx->curr_pic->frame_num = sh->frame_num;
        /* the rank of the picture in the decoding order of its view, which the info dump uses to name it:
         * it has to be the same whether the other views are decoded or not */
        ctx->curr_pic->dec_idx = ctx->mvc->pictures_decoded[ctx->mvc->cur_view_idx]++;
        derive_poc(ctx->dpb, ctx->curr_pic);
        ctx->curr_pic->non_existing = false;
    }
    ctx->current_slice->p_pic = ctx->curr_pic;

    LOG_INFO(ctx, "%s slice: view %d, frame_num %u, POC %d, first_mb %u%s", slice_type_to_string(sh->slice_type),
        ctx->curr_pic->view_idx, sh->frame_num, ctx->curr_pic->poc, sh->first_mb, sh->idr_pic_flag ? ", IDR" : "");



    // init l0 and l1
    if (IS_P_SLICE(sh->slice_type) || IS_B_SLICE(sh->slice_type)) {
        if (ext) {
            mvc_build_inter_view_refs(ctx, nal_unit, (const SubsetSPS *)sps);
        }
        init_ref_pic_lists(ctx->dpb, sh);

    }


    if (b_slice) {
        sh->direct_spatial_mv_pred_flag = read_u(br, 1);
    }

    if (p_slice || sp_slice || b_slice) {
        sh->num_ref_idx_active_override_flag = read_u(br, 1);
        if (sh->num_ref_idx_active_override_flag) {
            sh->num_ref_idx_l0_active_minus1 = read_ue(br);
            if (b_slice) {
                sh->num_ref_idx_l1_active_minus1 = read_ue(br);
            }
            /* 7.4.3: 0 to 15 for the frame coding that undo264 decodes. The reference lists have room for
             * one entry more than that, which the modification processes need */
            DEC_CHECK(ctx, sh->num_ref_idx_l0_active_minus1 < MAX_NUM_REF_PICTURES &&
                           sh->num_ref_idx_l1_active_minus1 < MAX_NUM_REF_PICTURES, UNDO264_ERR_BITSTREAM,
                "num_ref_idx_lX_active_minus1 out of range (0-%d): %u, %u", MAX_NUM_REF_PICTURES - 1,
                sh->num_ref_idx_l0_active_minus1, sh->num_ref_idx_l1_active_minus1);
        } else {
            sh->num_ref_idx_l0_active_minus1 = pps->num_ref_idx_l0_default_active_minus1;
            sh->num_ref_idx_l1_active_minus1 = pps->num_ref_idx_l1_default_active_minus1;
        }
    }






    /* ref_pic_list_modification() or, for a coded slice extension, ref_pic_list_mvc_modification() */
    ref_pic_list_modification(sh->slice_type, ext, ctx->current_slice, ctx->maxFrameNum, &ctx->maxLongTermFrameIdx, ctx);


    if ((pps->weighted_pred_flag && (p_slice || sp_slice)) ||
        (pps->weighted_bipred_idc == 1 && b_slice)) {

        pred_weight_table(sh->slice_type, sh, ctx);
        if (LOG_ENABLED(ctx, UNDO264_LOG_DEBUG)) log_pred_weight_table(sh, ctx);
    }

    if (nal_unit->ref_idc != 0) {
        dec_ref_pic_marking(ctx->dpb, ctx->current_slice, ctx->br);
    }


    if (sh->first_mb == 0) {
        // calculate POC only now, because MMCO 5 can occur and infer POC = 0
        derive_poc(ctx->dpb, ctx->curr_pic);
    }


    if (pps->cabac_flag && !i_slice && !si_slice) {
        sh->cabac_init_idc = read_ue(br);
        DEC_CHECK(ctx, sh->cabac_init_idc <= 2, UNDO264_ERR_BITSTREAM, "cabac_init_idc out of range (0-2): %u", sh->cabac_init_idc);
    }

    sh->slice_qp_delta = read_se(br);
    DEC_CHECK(ctx, sh->slice_qp_delta >= -pps->pic_init_qp && sh->slice_qp_delta <= 51 - pps->pic_init_qp, UNDO264_ERR_BITSTREAM,
        "slice_qp_delta out of range (QP 0-51): %d + %d", pps->pic_init_qp, sh->slice_qp_delta);

    if (sp_slice || si_slice) {
        if (sp_slice) {
            sh->sp_for_switch_flag = read_u(br, 1);
        }
        sh->slice_qs_delta = read_se(br);
    }

    if (pps->deblocking_filter_control_present_flag) {
        sh->disable_deblocking_filter_idc = read_ue(br);
        if (sh->disable_deblocking_filter_idc != 1) {
            sh->slice_alpha_c0_offset_div2 = read_se(br);
            sh->slice_beta_offset_div2     = read_se(br);
        }
        DEC_CHECK(ctx, sh->disable_deblocking_filter_idc <= 2 && _abs(sh->slice_alpha_c0_offset_div2) <= 6 &&
                       _abs(sh->slice_beta_offset_div2) <= 6, UNDO264_ERR_BITSTREAM,
            "deblocking parameters out of range: idc %u, offsets %d, %d", sh->disable_deblocking_filter_idc,
            sh->slice_alpha_c0_offset_div2, sh->slice_beta_offset_div2);
    }

    LOG_DEBUG(ctx, "  SPS %u, PPS %u, nal_ref_idc %d, QP %d, poc_lsb %d, idr_pic_id %u", sps->sps_id, pps->pps_id,
        nal_unit->ref_idc, pps->pic_init_qp + sh->slice_qp_delta, sh->poc_lsb, sh->idr_pic_id);
    if (p_slice || sp_slice || b_slice) {
        LOG_DEBUG(ctx, "  reference counts %u/%u, weighted prediction %s%s", sh->num_ref_idx_l0_active_minus1 + 1,
            b_slice ? sh->num_ref_idx_l1_active_minus1 + 1 : 0,
            b_slice ? (pps->weighted_bipred_idc == 1 ? "explicit" : pps->weighted_bipred_idc == 2 ? "implicit" : "off")
                    : (pps->weighted_pred_flag ? "explicit" : "off"),
            !b_slice ? "" : sh->direct_spatial_mv_pred_flag ? ", spatial direct" : ", temporal direct");
    }
    LOG_DEBUG(ctx, "  deblocking %s, alpha offset %d, beta offset %d, cabac_init_idc %u",
        sh->disable_deblocking_filter_idc == 1 ? "off" : sh->disable_deblocking_filter_idc == 2 ? "inside of the slice only" : "on",
        sh->slice_alpha_c0_offset_div2 * 2, sh->slice_beta_offset_div2 * 2, sh->cabac_init_idc);
}

#endif //H264_SLICE_H