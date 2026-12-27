//
// Created by gmathix on 3/12/26.
//




#include "global.h"

#include "ps.h"

#include "dequant.h"
#include "error.h"
#include "log.h"
#include "util/expgolomb.h"
#include "util/formulas.h"







#define MIN_LOG2_MAX_FRAME_NUM    4
#define MAX_LOG2_MAX_FRAME_NUM    (12 + MIN_LOG2_MAX_FRAME_NUM)
#define MAX_PIC_SIZE_MBS          36864 // of the highest level, table A-1



static bool profile_has_chroma_format_info(int profile_idc) {
    switch (profile_idc) {
        case PROFILE_HIGH:
        case PROFILE_HIGH_10:
        case PROFILE_HIGH_422:
        case PROFILE_HIGH_PRED_444:
        case PROFILE_CAVLC_444:
        case PROFILE_SCALABLE_BASELINE:
        case PROFILE_SCALABLE_HIGH:
        case PROFILE_MULTIVIEW_HIGH:
        case PROFILE_STEREO_HIGH:
        case PROFILE_MFC_HIGH:
        case PROFILE_MFC_DEPTH_HIGH:
        case PROFILE_MULTIVIEW_DEPTH_HIGH:
        case PROFILE_ENHANCED_MULTIVIEW_DEPTH:
            return true;
        default:
            return false;
    }
}

/* the profiles undo264 decodes the non-base views of */
static bool profile_is_supported_mvc(int profile_idc) {
    return profile_idc == PROFILE_MULTIVIEW_HIGH || profile_idc == PROFILE_STEREO_HIGH;
}


#define SPS_PARSED   0
#define SPS_IGNORED  1  // valid but out of scope subset SPS


/* a zeroed parameter set to parse into. It must be taken out of ps->parsing once it is complete */
static void *start_parsing(Undo264Context *ctx, size_t size) {
    free(ctx->ps->parsing);
    ctx->ps->parsing = NULL;
    return ctx->ps->parsing = calloc_check(1, size, ctx);
}

/* seq_parameter_set_data(), 7.3.2.1.1, shared by SPS (subset = false) and subset SPS (subset = true). */
static int parse_sps_data(Undo264Context *ctx, SPS *sps, bool subset) {
    BitReader *br = ctx->br;

    int profile_idc = read_u(br, 8);

    sps->constraint_set0_flag = read_u(br, 1);
    sps->constraint_set1_flag = read_u(br, 1);
    sps->constraint_set2_flag = read_u(br, 1);
    sps->constraint_set3_flag = read_u(br, 1);
    sps->constraint_set4_flag = read_u(br, 1);
    sps->constraint_set5_flag = read_u(br, 1);

    bitreader_skip_bits(br, 2); // reserved zero bits

    sps->level_idc = read_u(br, 8);


    sps->sps_id = read_ue(br);
    DEC_CHECK(ctx, sps->sps_id < MAX_SPS_COUNT, UNDO264_ERR_BITSTREAM,
        "sps_id out of range (0-%d): %u", MAX_SPS_COUNT - 1, sps->sps_id);

    if (subset) {
        /* The base view of an MVC stream decodes without them: ignore what is out of scope instead of failing */
        if (!profile_is_supported_mvc(profile_idc)) {
            LOG_INFO(ctx, "subset SPS %u: ignored, profile_idc %d (%s) is not supported", sps->sps_id, profile_idc,
                profile_to_string(profile_idc));
            return SPS_IGNORED;
        }
    } else {
        DEC_CHECK(ctx,
            (profile_idc == PROFILE_BASELINE || profile_idc == PROFILE_MAIN ||
             profile_idc == PROFILE_EXTENDED || profile_idc == PROFILE_HIGH),
             UNDO264_ERR_UNSUPPORTED,
             "profile_idc %d (%s) is not supported", profile_idc, profile_to_string(profile_idc));
    }

    sps->profile_idc = profile_idc;

    scaling_lists_flat(&sps->scaling);

    if (profile_has_chroma_format_info(sps->profile_idc)) {
        sps->chroma_format_idc = read_ue(br);
        DEC_CHECK(ctx, sps->chroma_format_idc <= 3, UNDO264_ERR_BITSTREAM,
            "chroma_format_idc out of range (0-3): %u", sps->chroma_format_idc);
        if (sps->chroma_format_idc == 3) {
            sps->separate_color_plane_flag = read_u(br, 1);
            // not supported by undo264 anyway
        }

        sps->bit_depth_luma_minus8 = read_ue(br);
        sps->bit_depth_chroma_minus8 = read_ue(br);
        DEC_CHECK(ctx, sps->chroma_format_idc <= 1 && sps->bit_depth_luma_minus8 == 0 && sps->bit_depth_chroma_minus8 == 0,
            UNDO264_ERR_UNSUPPORTED, "only 4:2:0 and monochrome with 8 bits per sample are supported");

        sps->transform_bypass_flag = read_u(br, 1);

        sps->seq_scaling_matrix_present_flag = read_u(br, 1);
        if (sps->seq_scaling_matrix_present_flag) {
            for (int i = 0; i < 8; i++) {
                bool present = read_u(br, 1);
                bool useDefault = false;
                if (present) {
                    if (i < 6) parse_scaling_list(sps->scaling.list4x4[i],   16, &useDefault, br);
                    else       parse_scaling_list(sps->scaling.list8x8[i-6], 64, &useDefault, br);
                }
                /* fall-back rule set A */
                if (!present || useDefault) {
                    scaling_list_fallback(i, useDefault, NULL, &sps->scaling);
                }
            }
        }

    } else {
        sps->chroma_format_idc = 1;
        sps->bit_depth_luma = 8;
        sps->bit_depth_chroma = 8;
    }


    sps->log2_max_frame_num_minus4 =read_ue(br);
    DEC_CHECK(ctx,
        ((sps->log2_max_frame_num_minus4+4) >= MIN_LOG2_MAX_FRAME_NUM &&
         (sps->log2_max_frame_num_minus4+4) <= MAX_LOG2_MAX_FRAME_NUM),
        UNDO264_ERR_BITSTREAM,
        "log2_max_frame_num_minus4 out of range(0-12): %d", sps->log2_max_frame_num_minus4);

    sps->poc_type = read_ue(br);
    if (sps->poc_type == 0) {
        sps->log2_max_poc_lsb_minus4 = read_ue(br);
        DEC_CHECK(ctx, sps->log2_max_poc_lsb_minus4 <= 12, UNDO264_ERR_BITSTREAM,
            "log2_max_pic_order_cnt_lsb_minus4 out of range (0-12): %u", sps->log2_max_poc_lsb_minus4);
    } else if (sps->poc_type == 1) {
        DEC_FAIL(ctx, UNDO264_ERR_UNSUPPORTED, "POC type 1 not supported");

        // leaving them in case I decide to implement POC 1 later
        sps->delta_pic_order_always_zero_flag      = read_u(br, 1);
        sps->offset_for_non_ref_pic                = read_se(br);
        sps->offset_for_top_to_bottom_field        = read_se(br);
        sps->num_ref_frames_in_poc_cycle = read_ue(br);

        sps->offset_for_ref_frame = calloc_check(sps->num_ref_frames_in_poc_cycle, sizeof(int32_t), ctx);
        for (unsigned i = 0; i < sps->num_ref_frames_in_poc_cycle; i++) {
            sps->offset_for_ref_frame[i] = read_se(br);
        }

    } else if (sps->poc_type != 2) {
        DEC_FAIL(ctx, UNDO264_ERR_BITSTREAM, "invalid poc type: %d", sps->poc_type);
    }


    sps->max_num_ref_frames = read_ue(br);
    DEC_CHECK(ctx, sps->max_num_ref_frames <= MAX_NUM_REF_PICTURES, UNDO264_ERR_BITSTREAM,
        "max_num_ref_frames out of range (0-%d): %u", MAX_NUM_REF_PICTURES, sps->max_num_ref_frames);
    sps->gaps_in_frame_num_allowed_flag = read_u(br, 1);


    sps->pic_width_in_mbs_minus1 = read_ue(br);
    sps->pic_height_in_map_units_minus1 = read_ue(br);
    /* the limit of the level is checked when the pictures are allocated, this one is for the products to fit in an int */
    DEC_CHECK(ctx, sps->pic_width_in_mbs_minus1 < MAX_PIC_SIZE_MBS && sps->pic_height_in_map_units_minus1 < MAX_PIC_SIZE_MBS,
        UNDO264_ERR_LIMIT, "picture dimensions too large");
    sps->frame_mbs_only_flag = read_u(br, 1);

    DEC_CHECK(ctx, sps->frame_mbs_only_flag, UNDO264_ERR_UNSUPPORTED,
        "field coding is not supported");



    sps->direct_8x8_inference_flag = read_u(br, 1);
    sps->frame_cropping_flag = read_u(br, 1);
    if (sps->frame_cropping_flag) {
        uint32_t crop_left   = read_ue(br);
        uint32_t crop_right  = read_ue(br);
        uint32_t crop_top    = read_ue(br);
        uint32_t crop_bottom = read_ue(br);
        uint32_t width  = 16 * (sps->pic_width_in_mbs_minus1 + 1);
        uint32_t height = 16 * (sps->pic_height_in_map_units_minus1 + 1);

        int vsub = (sps->chroma_format_idc == 1) ? 1 : 0;
        int hsub = (sps->chroma_format_idc == 1 ||
                    sps->chroma_format_idc == 2) ? 1 : 0;
        int step_x = 1 << hsub;
        int step_y = (2 - sps->frame_mbs_only_flag) << vsub;

        if (crop_left   > (unsigned)INT_MAX / 4 / step_x ||
            crop_right  > (unsigned)INT_MAX / 4 / step_x ||
            crop_top    > (unsigned)INT_MAX / 4 / step_y ||
            crop_bottom > (unsigned)INT_MAX / 4 / step_y ||
            (crop_left + crop_right ) * step_x >= width ||
            (crop_top  + crop_bottom) * step_y >= height)
        {
            DEC_FAIL(ctx, UNDO264_ERR_BITSTREAM,
                "crop values invalid %d %d %d %d / %d %d", crop_left, crop_right, crop_top, crop_bottom, width, height);
        }

        sps->crop_left_offset   = crop_left * step_x;
        sps->crop_right_offset  = crop_right * step_x;
        sps->crop_top_offset    = crop_top * step_y;
        sps->crop_bottom_offset = crop_bottom * step_y;
    } else {
        sps->crop_left_offset   =
        sps->crop_right_offset  =
        sps->crop_top_offset    =
        sps->crop_bottom_offset = 0;
    }


    sps->vui_parameters_present_flag = read_u(br, 1);
    if (sps->vui_parameters_present_flag) {
        decode_vui(sps, ctx);
    }


    // derive params
    sps->bit_depth_luma             = sps->bit_depth_luma_minus8 + 8;
    sps->bit_depth_chroma           = sps->bit_depth_chroma_minus8 + 8;
    sps->log2_max_frame_num         = sps->log2_max_frame_num_minus4 + 4;
    sps->log2_max_poc_lsb           = sps->log2_max_poc_lsb_minus4 + 4;
    sps->pic_width_in_mbs           = sps->pic_width_in_mbs_minus1 + 1;
    sps->pic_height_in_map_units    =
        (sps->pic_height_in_map_units_minus1 + 1) * (2 - sps->frame_mbs_only_flag);
    sps->pic_width_samples_l        = sps->pic_width_in_mbs * 16 ;
    sps->pic_height_samples_l       = sps->pic_height_in_map_units * 16;

    LOG_INFO(ctx, "%sSPS %u: %s profile, level %d.%d, %ux%u%s, %u reference frames", subset ? "subset " : "", sps->sps_id,
        profile_to_string(sps->profile_idc), sps->level_idc / 10, sps->level_idc % 10,
        sps->pic_width_samples_l  - sps->crop_left_offset - sps->crop_right_offset,
        sps->pic_height_samples_l - sps->crop_top_offset  - sps->crop_bottom_offset,
        sps->chroma_format_idc == 0 ? " monochrome" : "", sps->max_num_ref_frames);
    LOG_DEBUG(ctx, "  profile_idc %d, constraint_set flags %d%d%d%d%d%d, chroma_format_idc %u, bit depth %d/%u",
        sps->profile_idc, sps->constraint_set0_flag, sps->constraint_set1_flag, sps->constraint_set2_flag,
        sps->constraint_set3_flag, sps->constraint_set4_flag, sps->constraint_set5_flag,
        sps->chroma_format_idc, sps->bit_depth_luma, sps->bit_depth_chroma);
    LOG_DEBUG(ctx, "  %ux%u macroblocks, crop left %u right %u top %u bottom %u", sps->pic_width_in_mbs,
        sps->pic_height_in_map_units, sps->crop_left_offset, sps->crop_right_offset, sps->crop_top_offset, sps->crop_bottom_offset);
    LOG_DEBUG(ctx, "  log2_max_frame_num %u, gaps_in_frame_num_allowed %d, POC type %u, log2_max_poc_lsb %u",
        sps->log2_max_frame_num, sps->gaps_in_frame_num_allowed_flag, sps->poc_type, sps->log2_max_poc_lsb);
    LOG_DEBUG(ctx, "  direct_8x8_inference %d, scaling matrix %d, VUI %d, max_dec_frame_buffering %d",
        sps->direct_8x8_inference_flag, sps->seq_scaling_matrix_present_flag, sps->vui_parameters_present_flag, sps->max_dec_frame_buffering);

    return SPS_PARSED;
}


/* 7.3.2.1.1 */
int decode_sps(Undo264Context *ctx) {
    ParamSets *ps = ctx->ps;
    SPS *sps = start_parsing(ctx, sizeof(SPS));

    parse_sps_data(ctx, sps, false);

    /* it does not become the active SPS yet: that depends on the SPS the next pictures refer to */
    free(ps->sps_list[sps->sps_id]);
    ps->sps_list[sps->sps_id] = sps;
    ps->parsing = NULL;
    ps->generation++;

    return 0;
}

void ps_set_active_sps(ParamSets *ps, const SPS *sps) {
    ps->active_sps = *sps;
    ps->sps = &ps->active_sps;
}


/* seq_parameter_set_mvc_extension(), G.7.3.2.1.4 */
static void parse_sps_mvc_extension(Undo264Context *ctx, SPSMvcExt *mvc) {
    BitReader *br = ctx->br;

    unsigned num_views_minus1 = read_ue(br);
    DEC_CHECK(ctx, num_views_minus1 <= 1023, UNDO264_ERR_BITSTREAM,
        "num_views_minus1 out of range (0-1023): %u", num_views_minus1);
    DEC_CHECK(ctx, num_views_minus1 < MAX_MVC_VIEWS, UNDO264_ERR_UNSUPPORTED,
        "%u views, undo264 supports up to %d", num_views_minus1 + 1, MAX_MVC_VIEWS);
    mvc->num_views = num_views_minus1 + 1;

    for (unsigned i = 0; i < mvc->num_views; i++) {
        unsigned view_id = read_ue(br);
        DEC_CHECK(ctx, view_id <= 1023, UNDO264_ERR_BITSTREAM, "view_id out of range (0-1023): %u", view_id);
        mvc->view_id[i] = view_id;
    }

    /* the base view (i = 0) has no inter-view references: nothing is signaled for it.
     * Anchor references of every view first, then non-anchor ones */
    for (int anchor = 1; anchor >= 0; anchor--) {
        for (unsigned i = 1; i < mvc->num_views; i++) {
            for (int list = 0; list < 2; list++) {
                unsigned num_refs = read_ue(br);
                /* the bound is Min(15, num_views_minus1) */
                DEC_CHECK(ctx, num_refs <= MAX_INTER_VIEW_REFS && num_refs <= num_views_minus1,
                    UNDO264_ERR_BITSTREAM, "num_%sanchor_refs_l%d[%u] out of range: %u",
                    anchor ? "" : "non_", list, i, num_refs);

                uint16_t *refs = anchor ? mvc->anchor_ref[i][list] : mvc->non_anchor_ref[i][list];
                for (unsigned j = 0; j < num_refs; j++) {
                    unsigned ref_view_id = read_ue(br);
                    DEC_CHECK(ctx, ref_view_id <= 1023, UNDO264_ERR_BITSTREAM,
                        "inter-view reference view_id out of range (0-1023): %u", ref_view_id);
                    refs[j] = ref_view_id;
                }
                if (anchor) mvc->num_anchor_refs[i][list]     = num_refs;
                else        mvc->num_non_anchor_refs[i][list] = num_refs;
            }
        }
    }

    if (LOG_ENABLED(ctx, UNDO264_LOG_DEBUG)) {
        for (unsigned i = 0; i < mvc->num_views; i++) {
            LogLine line = {0};
            for (int list = 0; list < 2; list++) {
                for (int anchor = 1; anchor >= 0; anchor--) {
                    int             num_refs = anchor ? mvc->num_anchor_refs[i][list] : mvc->num_non_anchor_refs[i][list];
                    const uint16_t *refs     = anchor ? mvc->anchor_ref[i][list]      : mvc->non_anchor_ref[i][list];
                    if (num_refs) log_line_add(&line, ", %sanchor L%d refs:", anchor ? "" : "non-", list);
                    for (int j = 0; j < num_refs; j++) log_line_add(&line, " %u", refs[j]);
                }
            }
            LOG_DEBUG(ctx, "  view %u: view_id %u%s", i, mvc->view_id[i], line.text);
        }
    }

    /* level values and the operation points they apply to: not needed to decode, parsed to validate them
     * and stay aligned (the SPS ends right after) */
    unsigned num_level_values_signalled_minus1 = read_ue(br);
    DEC_CHECK(ctx, num_level_values_signalled_minus1 <= 63, UNDO264_ERR_BITSTREAM,
        "num_level_values_signalled_minus1 out of range (0-63): %u", num_level_values_signalled_minus1);
    for (unsigned i = 0; i <= num_level_values_signalled_minus1; i++) {
        read_u(br, 8); // level_idc[i]
        unsigned num_applicable_ops_minus1 = read_ue(br);
        DEC_CHECK(ctx, num_applicable_ops_minus1 <= 1023, UNDO264_ERR_BITSTREAM,
            "num_applicable_ops_minus1 out of range (0-1023): %u", num_applicable_ops_minus1);
        for (unsigned j = 0; j <= num_applicable_ops_minus1; j++) {
            read_u(br, 3); // applicable_op_temporal_id
            unsigned num_target_views_minus1 = read_ue(br);
            DEC_CHECK(ctx, num_target_views_minus1 <= 1023, UNDO264_ERR_BITSTREAM,
                "applicable_op_num_target_views_minus1 out of range (0-1023): %u", num_target_views_minus1);
            for (unsigned k = 0; k <= num_target_views_minus1; k++) {
                read_ue(br); // applicable_op_target_view_id
            }
            read_ue(br);     // applicable_op_num_views_minus1
        }
    }
}


/* 7.3.2.1.3 / G.7.3.2.1.3: subset_seq_parameter_set_rbsp() */
int decode_subset_sps(Undo264Context *ctx) {
    BitReader *br = ctx->br;
    ParamSets *ps = ctx->ps;
    SubsetSPS *ssps = start_parsing(ctx, sizeof(SubsetSPS));

    if (parse_sps_data(ctx, &ssps->sps, true) == SPS_IGNORED) return 0;

    /* only reached for the profiles of profile_is_supported_mvc(), the others have a different extension */
    unsigned bit_equal_to_one = read_u(br, 1);
    DEC_CHECK(ctx, bit_equal_to_one == 1, UNDO264_ERR_BITSTREAM,
        "bit_equal_to_one is 0 in subset SPS, the SPS data was probably misparsed");

    parse_sps_mvc_extension(ctx, &ssps->mvc);

    /* mvc_vui_parameters_present_flag and additional_extension2_flag follow, nothing to keep from them */

    free(ps->subset_sps_list[ssps->sps.sps_id]);
    ps->subset_sps_list[ssps->sps.sps_id] = ssps;
    ps->parsing = NULL;
    ps->generation++;

    return 0;
}


/* 7.3.2.2 */
int decode_pps(Undo264Context *ctx) {
    BitReader *br = ctx->br;
    ParamSets *ps = ctx->ps;

    unsigned pps_id = read_ue(br);
    if (pps_id >= MAX_PPS_COUNT) {
        DEC_FAIL(ctx, UNDO264_ERR_BITSTREAM, "pps id out of range 0-%d: %u", MAX_PPS_COUNT - 1, pps_id);
    }

    PPS *pps = start_parsing(ctx, sizeof(PPS));
    pps->pps_id = pps_id;

    /* the PPS refers to a SPS or to a subset SPS depending on the slices that use it (see SubsetSPS),
     * so it is valid if either exists */
    pps->sps_id = read_ue(br);
    DEC_CHECK(ctx, (pps->sps_id < MAX_SPS_COUNT && (ps->sps_list[pps->sps_id] || ps->subset_sps_list[pps->sps_id])),
        UNDO264_ERR_BITSTREAM, "invalid sps referenced : %d", pps->sps_id);

    pps->cabac_flag = read_u(br, 1);

    pps->bottom_field_pic_order_in_frame_present_flag = read_u(br, 1);
    pps->num_slice_groups_minus1 = read_ue(br);

    DEC_CHECK(ctx, pps->num_slice_groups_minus1 == 0, UNDO264_ERR_UNSUPPORTED,
        "multiple slice groups not supported");



    pps->num_ref_idx_l0_default_active_minus1      = read_ue(br);
    pps->num_ref_idx_l1_default_active_minus1      = read_ue(br);
    /* 7.4.2.2: 0 to 31, and 0 to 15 for the frame coding that undo264 decodes (7.4.3) */
    DEC_CHECK(ctx, pps->num_ref_idx_l0_default_active_minus1 < MAX_NUM_REF_PICTURES &&
                   pps->num_ref_idx_l1_default_active_minus1 < MAX_NUM_REF_PICTURES, UNDO264_ERR_BITSTREAM,
        "num_ref_idx_lX_default_active_minus1 out of range (0-%d): %u, %u", MAX_NUM_REF_PICTURES - 1,
        pps->num_ref_idx_l0_default_active_minus1, pps->num_ref_idx_l1_default_active_minus1);
    pps->weighted_pred_flag                        = read_u(br, 1);
    pps->weighted_bipred_idc                       = read_u(br, 2);
    pps->pic_init_qp_minus26                       = read_se(br);
    pps->pic_init_qs_minus26                       = read_se(br);
    pps->chroma_qp_index_offset                    = read_se(br);
    DEC_CHECK(ctx, pps->pic_init_qp_minus26 >= -26 && pps->pic_init_qp_minus26 <= 25, UNDO264_ERR_BITSTREAM,
        "pic_init_qp_minus26 out of range (-26-25): %d", pps->pic_init_qp_minus26);
    pps->deblocking_filter_control_present_flag    = read_u(br, 1);
    pps->constrained_intra_pred_flag               = read_u(br, 1);
    pps->redundant_pic_cnt_present_flag            = read_u(br, 1);


    if (more_rbsp_data(br)) {
        pps->transform_8x8_mode_flag = read_u(br, 1);
        pps->pic_scaling_matrix_present_flag = read_u(br, 1);
        if (pps->pic_scaling_matrix_present_flag) {
            /* 4:4:4 would have 6 lists of 8x8 instead of 2, not supported */
            for (int i = 0; i < 6 + 2*pps->transform_8x8_mode_flag; i++) {
                bool present = read_u(br, 1);
                pps->pic_scaling_list_present_flag[i] = present;
                if (present) {
                    if (i < 6) parse_scaling_list(pps->pic_scaling_list.list4x4[i],   16, &pps->pic_scaling_list_use_default[i], br);
                    else       parse_scaling_list(pps->pic_scaling_list.list8x8[i-6], 64, &pps->pic_scaling_list_use_default[i], br);
                }
            }

        }
        pps->second_chroma_qp_index_offset = read_se(br);
    } else {
        pps->second_chroma_qp_index_offset = pps->chroma_qp_index_offset;
    }
    DEC_CHECK(ctx, _abs(pps->chroma_qp_index_offset) <= 12 && _abs(pps->second_chroma_qp_index_offset) <= 12, UNDO264_ERR_BITSTREAM,
        "chroma QP offsets out of range (-12-12): %d, %d", pps->chroma_qp_index_offset, pps->second_chroma_qp_index_offset);


    /* derive */
    pps->num_slice_groups              = pps->num_slice_groups_minus1 + 1;
    pps->num_ref_idx_l0_default_active = pps->num_ref_idx_l0_default_active_minus1 + 1;
    pps->num_ref_idx_l1_default_active = pps->num_ref_idx_l1_default_active_minus1 + 1;
    pps->pic_init_qp                   = pps->pic_init_qp_minus26 + 26;
    pps->pic_init_qs                   = pps->pic_init_qs_minus26 + 26;

    LOG_INFO(ctx, "PPS %u: SPS %u, %s%s", pps->pps_id, pps->sps_id, pps->cabac_flag ? "CABAC" : "CAVLC",
        pps->transform_8x8_mode_flag ? ", 8x8 transform" : "");
    LOG_DEBUG(ctx, "  default reference counts %u/%u, weighted_pred %d, weighted_bipred_idc %d",
        pps->num_ref_idx_l0_default_active, pps->num_ref_idx_l1_default_active, pps->weighted_pred_flag, pps->weighted_bipred_idc);
    LOG_DEBUG(ctx, "  pic_init_qp %d, chroma QP offsets %d/%d, scaling matrix %d", pps->pic_init_qp,
        pps->chroma_qp_index_offset, pps->second_chroma_qp_index_offset, pps->pic_scaling_matrix_present_flag);
    LOG_DEBUG(ctx, "  deblocking control %d, constrained_intra_pred %d, redundant_pic_cnt %d, bottom_field_pic_order %d",
        pps->deblocking_filter_control_present_flag, pps->constrained_intra_pred_flag,
        pps->redundant_pic_cnt_present_flag, pps->bottom_field_pic_order_in_frame_present_flag);

    free(ps->pps_list[pps->pps_id]);
    ps->pps_list[pps->pps_id] = pps;
    ps->parsing = NULL;
    ps->generation++;

    return 0;
}


/* Scaling lists used to decode with this SPS and PPS (7.4.2.2).
 * The PPS only holds what it signals: lists it does not signal come from the SPS, or from the Default lists,
 * so which ones they are depends on the SPS used with the PPS (the SPS for base view slices, the subset SPS
 * for non-base view ones) and can only be told once a slice picks both. */
void ps_resolve_scaling(const SPS *sps, const PPS *pps, ScalingLists *out) {
    *out = sps->scaling;
    if (!pps->pic_scaling_matrix_present_flag) return;

    /* fall-back rule set B if the SPS has lists, A otherwise */
    const ScalingLists *seq = sps->seq_scaling_matrix_present_flag ? &sps->scaling : NULL;

    /* lists 6 and 7 stay the SPS ones if transform_8x8_mode_flag is 0: not used then anyway */
    for (int i = 0; i < 6 + 2*pps->transform_8x8_mode_flag; i++) {
        bool present    = pps->pic_scaling_list_present_flag[i];
        bool useDefault = present && pps->pic_scaling_list_use_default[i];

        if (present && !useDefault) {
            if (i < 6) memcpy(out->list4x4[i],   pps->pic_scaling_list.list4x4[i],   16 * sizeof(int16_t));
            else       memcpy(out->list8x8[i-6], pps->pic_scaling_list.list8x8[i-6], 64 * sizeof(int16_t));
        } else {
            scaling_list_fallback(i, useDefault, seq, out);
        }
    }
}


void ps_activate_scaling(Undo264Context *ctx, const SPS *sps, const PPS *pps) {
    ParamSets *ps = ctx->ps;

    if (ps->scaling_sps == sps && ps->scaling_pps == pps && ps->scaling_generation == ps->generation)
        return;

    ScalingLists lists;
    ps_resolve_scaling(sps, pps, &lists);
    precompute_4x4_scales(lists.list4x4, ctx);
    precompute_8x8_scales(lists.list8x8, ctx);

    ps->scaling_sps        = sps;
    ps->scaling_pps        = pps;
    ps->scaling_generation = ps->generation;
}


void ps_uninit(ParamSets *ps) {
    for (int i = 0; i < MAX_SPS_COUNT; i++) {
        SPS *sps = ps->sps_list[i];
        if (sps) {
            if (sps->poc_type == 1) free(sps->offset_for_ref_frame);
            free(sps);
        }
        SubsetSPS *ssps = ps->subset_sps_list[i];
        if (ssps) {
            if (ssps->sps.poc_type == 1) free(ssps->sps.offset_for_ref_frame);
            free(ssps);
        }
        ps->sps_list[i] = NULL;
        ps->subset_sps_list[i] = NULL;
    }
    for (int i = 0; i < MAX_PPS_COUNT; i++) {
        free(ps->pps_list[i]);
        ps->pps_list[i] = NULL;
    }
    ps->sps = NULL;
    free(ps->parsing);
    ps->parsing = NULL;
}


/* E.1.2: hrd_parameters(). Nothing is kept: it has to be read for what comes after it in the VUI to be
 * parsed correctly (the bitstream restriction fields, and in a subset SPS the whole MVC extension) */
static void decode_hrd_parameters(Undo264Context *ctx) {
    BitReader *br = ctx->br;

    unsigned cpb_cnt_minus1 = read_ue(br);
    DEC_CHECK(ctx, cpb_cnt_minus1 <= 31, UNDO264_ERR_BITSTREAM,
        "cpb_cnt_minus1 out of range (0-31): %u", cpb_cnt_minus1);

    read_u(br, 4); // bit_rate_scale
    read_u(br, 4); // cpb_size_scale
    for (unsigned i = 0; i <= cpb_cnt_minus1; i++) {
        read_ue(br); // bit_rate_value_minus1[i]
        read_ue(br); // cpb_size_value_minus1[i]
        read_u(br, 1); // cbr_flag[i]
    }
    read_u(br, 5); // initial_cpb_removal_delay_length_minus1
    read_u(br, 5); // cpb_removal_delay_length_minus1
    read_u(br, 5); // dpb_output_delay_length_minus1
    read_u(br, 5); // time_offset_length
}


/* E.1.1 */
int decode_vui (SPS *sps, Undo264Context *ctx) {
    BitReader *br = ctx->br;
    VUI *vui = &sps->vui;

    /* the decoding process only uses max_dec_frame_buffering, the rest is for the caller: see vui_to_public() */

    vui->aspect_ratio_info_present_flag = read_u(br, 1);

    if (vui->aspect_ratio_info_present_flag) {
        vui->aspect_ratio_idc = read_u(br, 8);
        if (vui->aspect_ratio_idc == EXTENDED_SAR) {
            vui->sar_width  = read_u(br, 16);
            vui->sar_height = read_u(br, 16);
        }
    }


    vui->overscan_info_present_flag = read_u(br, 1);
    if (vui->overscan_info_present_flag) {
        vui->overscan_appropriate_flag = read_u(br, 1);
    }


    vui->video_signal_type_present_flag = read_u(br, 1);
    if (vui->video_signal_type_present_flag) {
        vui->video_format = read_u(br, 3);
        vui->video_full_range_flag = read_u(br, 1);
        vui->colour_description_present_flag = read_u(br, 1);
        if (vui->colour_description_present_flag) {
            vui->colour_primaries = read_u(br, 8);
            vui->transfer_characteristics = read_u(br, 8);
            vui->matrix_coefficients = read_u(br, 8);
        }
    }

    vui->chroma_loc_info_present_flag = read_u(br, 1);
    if (vui->chroma_loc_info_present_flag) {
        vui->chroma_sample_loc_type_top_field = read_ue(br);
        vui->chroma_sample_loc_type_bottom_field = read_ue(br);
    }

    vui->timing_info_present_flag = read_u(br, 1);
    if (vui->timing_info_present_flag) {
        vui->num_units_in_tick = read_u(br, 32);
        vui->time_scale = read_u(br, 32);
        vui->fixed_frame_rate_flag = read_u(br, 1);
    }

    vui->nal_hrd_parameters_present_flag = read_u(br, 1);
    if (vui->nal_hrd_parameters_present_flag) {
        decode_hrd_parameters(ctx);
    }


    vui->vcl_hrd_parameters_present_flag = read_u(br, 1);
    if (vui->vcl_hrd_parameters_present_flag) {
        decode_hrd_parameters(ctx);
    }


    if (vui->nal_hrd_parameters_present_flag || vui->vcl_hrd_parameters_present_flag) {
        vui->low_delay_hrd_flag = read_u(br, 1);
    }

    vui->pic_struct_present_flag = read_u(br, 1);
    vui->bitstream_restriction_flag = read_u(br, 1);
    if (vui->bitstream_restriction_flag) {
        vui->motion_vectors_over_pic_boundaries_flag = read_u(br, 1);
        vui->max_bytes_per_pic_denom = read_ue(br);
        vui->max_bits_per_mb_denom = read_ue(br);
        vui->log2_max_mv_length_horizontal = read_ue(br);
        vui->log2_max_mv_length_vertical = read_ue(br);
        vui->max_num_reorder_frames = read_ue(br);
        unsigned max_dec_frame_buffering = read_ue(br);
        DEC_CHECK(ctx, max_dec_frame_buffering <= MAX_NUM_REF_PICTURES, UNDO264_ERR_BITSTREAM,
            "max_dec_frame_buffering out of range (0-%d): %u", MAX_NUM_REF_PICTURES, max_dec_frame_buffering);
        sps->max_dec_frame_buffering = (int)max_dec_frame_buffering;
    }

    return 0;
}



