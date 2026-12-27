//
// see picture_info.h
//

#include "picture_info.h"

#include "dpb.h"
#include "mb.h"
#include "picture.h"
#include "ps.h"
#include "slice.h"
#include "util/mbutil.h"
#include "util/sliceutil.h"


_Static_assert(UNDO264_MAX_REFS == MAX_NUM_REF_PICTURES, "size of the reference lists");
_Static_assert(UNDO264_MAX_DPB_SLOTS == MAX_NUM_REF_PICTURES + 1, "size of the DPB");
_Static_assert((int)UNDO264_REF_SHORT_TERM == (int)SHORT_TERM_REF && (int)UNDO264_REF_LONG_TERM == (int)LONG_TERM_REF,
    "reference markings");


/* ==================== Allocation ==================== */

PictureInfo *picture_info_alloc(const Picture *pic, Undo264Context *ctx) {
    size_t n = (size_t)pic->num_mbs;
    PictureInfo *info = calloc(1, sizeof(PictureInfo));

    bool ok = info &&
        (info->slice_idx         = calloc(n, sizeof(*info->slice_idx))) &&
        (info->mb_type           = calloc(n, sizeof(*info->mb_type))) &&
        (info->sub_mb_type       = calloc(n, sizeof(*info->sub_mb_type))) &&
        (info->qp                = calloc(n, sizeof(*info->qp))) &&
        (info->cbp               = calloc(n, sizeof(*info->cbp))) &&
        (info->transform_8x8     = calloc(n, sizeof(*info->transform_8x8))) &&
        (info->intra_modes       = calloc(n, sizeof(*info->intra_modes))) &&
        (info->intra_chroma_mode = calloc(n, sizeof(*info->intra_chroma_mode))) &&
        (info->pred_lists        = calloc(n, sizeof(*info->pred_lists))) &&
        (info->ref_idx           = calloc(n, sizeof(*info->ref_idx)));
    if (!ok) {
        picture_info_free(info);
        DEC_FAIL(ctx, UNDO264_ERR_NOMEM, "calloc failed");
    }

    Undo264PictureInfo *pub = &info->pub;
    pub->width_mbs         = pic->widthY / 16;
    pub->height_mbs        = pic->heightY / 16;
    pub->slice_idx         = info->slice_idx;
    pub->mb_type           = info->mb_type;
    pub->sub_mb_type       = (const int8_t (*)[4])info->sub_mb_type;
    pub->qp                = info->qp;
    pub->cbp               = info->cbp;
    pub->transform_8x8     = info->transform_8x8;
    pub->intra_modes       = (const int8_t (*)[16])info->intra_modes;
    pub->intra_chroma_mode = info->intra_chroma_mode;
    pub->pred_lists        = (const uint8_t (*)[4])info->pred_lists;
    pub->ref_idx           = (const int8_t (*)[2][4])info->ref_idx;
    pub->mv                = (const int16_t (*)[2][16][2])pic->motion_val;
    return info;
}

void picture_info_free(PictureInfo *info) {
    if (!info) return;
    free(info->sps);
    free(info->pps);
    free(info->slices);
    free(info->slice_idx);
    free(info->mb_type);
    free(info->sub_mb_type);
    free(info->qp);
    free(info->cbp);
    free(info->transform_8x8);
    free(info->intra_modes);
    free(info->intra_chroma_mode);
    free(info->pred_lists);
    free(info->ref_idx);
    free(info);
}

/* array with room for one more entry after its count first ones */
static void *grow(void *array, int count, int *cap, size_t size, Undo264Context *ctx) {
    if (count < *cap) return array;
    int new_cap = *cap ? 2 * *cap : 4;
    void *p = realloc(array, (size_t)new_cap * size);
    DEC_CHECK(ctx, p, UNDO264_ERR_NOMEM, "realloc failed"); // the old array still belongs to the info
    *cap = new_cap;
    return p;
}

void picture_info_begin(Picture *pic) {
    PictureInfo *info = pic->info;
    info->pub.num_sps = info->pub.num_pps = info->pub.num_slices = 0;
    info->pub.dpb_size = 0;
    memset(info->mb_type, UNDO264_MB_NONE, (size_t)pic->num_mbs);
}


/* ==================== Parameter sets ==================== */

/* table E-1 */
static const uint8_t sar_table[17][2] = {
    { 1,  1}, { 1,  1}, {12, 11}, {10, 11}, {16, 11}, { 40, 33}, {24, 11}, {20, 11}, {32, 11},
    {80, 33}, {18, 11}, {15, 11}, {64, 33}, {160, 99}, { 4,  3}, { 3,  2}, { 2,  1},
};

static int64_t gcd(int64_t a, int64_t b) {
    while (b) { int64_t r = a % b; a = b; b = r; }
    return a;
}

void vui_to_public(const SPS *sps, Undo264VUI *out) {
    const VUI *vui = &sps->vui; // zeroed if there is none, like the fields that are not sent

    *out = (Undo264VUI) {
        .present = sps->vui_parameters_present_flag,
        .fps_num = 0, .fps_den = 1,
        .sar_width = 1, .sar_height = 1,
        .matrix_coefficients = 2, .colour_primaries = 2, .transfer_characteristics = 2,
        .video_format = 5,
    };

    if (vui->timing_info_present_flag) {
        out->fixed_frame_rate  = vui->fixed_frame_rate_flag;
        out->num_units_in_tick = vui->num_units_in_tick;
        out->time_scale        = vui->time_scale;
        if (vui->num_units_in_tick && vui->time_scale) {
            int64_t num = vui->time_scale;
            int64_t den = 2 * (int64_t)vui->num_units_in_tick;
            int64_t div = gcd(num, den);
            out->fps_num = num / div;
            out->fps_den = den / div;
        }
    }

    if (vui->aspect_ratio_info_present_flag) {
        int idc = out->aspect_ratio_idc = vui->aspect_ratio_idc;
        if (idc == EXTENDED_SAR) {
            /* unspecified if one of them is 0 */
            if (vui->sar_width && vui->sar_height) {
                out->sar_width  = vui->sar_width;
                out->sar_height = vui->sar_height;
            }
        } else if (idc < 17) {
            out->sar_width  = sar_table[idc][0];
            out->sar_height = sar_table[idc][1];
        }
    }

    if (vui->video_signal_type_present_flag) {
        out->video_format = vui->video_format;
        out->full_range   = vui->video_full_range_flag;
        if (vui->colour_description_present_flag) {
            out->colour_primaries         = vui->colour_primaries;
            out->transfer_characteristics = vui->transfer_characteristics;
            out->matrix_coefficients      = vui->matrix_coefficients;
        }
    }

    if (vui->chroma_loc_info_present_flag && vui->chroma_sample_loc_type_top_field <= 5) {
        out->chroma_sample_loc_type = (int)vui->chroma_sample_loc_type_top_field;
    }
}

static void fill_sps(Undo264SPSInfo *out, const SPS *sps, bool subset) {
    *out = (Undo264SPSInfo) {
        .sps_id                    = (int)sps->sps_id,
        .subset                    = subset,
        .profile_idc               = sps->profile_idc,
        .profile_name              = profile_to_string(sps->profile_idc),
        .constraint_flags          = sps->constraint_set0_flag      | sps->constraint_set1_flag << 1 |
                                     sps->constraint_set2_flag << 2 | sps->constraint_set3_flag << 3 |
                                     sps->constraint_set4_flag << 4 | sps->constraint_set5_flag << 5,
        .level_idc                 = sps->level_idc,
        .chroma_format_idc         = (int)sps->chroma_format_idc,
        .max_frame_num             = 1 << sps->log2_max_frame_num,
        .poc_type                  = (int)sps->poc_type,
        .max_poc_lsb               = sps->poc_type == 0 ? 1 << sps->log2_max_poc_lsb : 0,
        .max_num_ref_frames        = (int)sps->max_num_ref_frames,
        .gaps_in_frame_num_allowed = sps->gaps_in_frame_num_allowed_flag,
        .width_mbs                 = (int)sps->pic_width_in_mbs,
        .height_mbs                = (int)sps->pic_height_in_map_units,
        .direct_8x8_inference      = sps->direct_8x8_inference_flag,
        .frame_cropping            = sps->frame_cropping_flag,
        .crop_left                 = (int)sps->crop_left_offset,
        .crop_right                = (int)sps->crop_right_offset,
        .crop_top                  = (int)sps->crop_top_offset,
        .crop_bottom               = (int)sps->crop_bottom_offset,
        .scaling_matrix            = sps->seq_scaling_matrix_present_flag,
    };
    vui_to_public(sps, &out->vui);
}

static void fill_pps(Undo264PPSInfo *out, const PPS *pps) {
    *out = (Undo264PPSInfo) {
        .pps_id                            = (int)pps->pps_id,
        .sps_id                            = (int)pps->sps_id,
        .cabac                             = pps->cabac_flag,
        .num_ref_idx_default_active        = { (int)pps->num_ref_idx_l0_default_active, (int)pps->num_ref_idx_l1_default_active },
        .weighted_pred                     = pps->weighted_pred_flag,
        .weighted_bipred_idc               = pps->weighted_bipred_idc,
        .pic_init_qp                       = pps->pic_init_qp,
        .pic_init_qs                       = pps->pic_init_qs,
        .chroma_qp_index_offset            = { pps->chroma_qp_index_offset, pps->second_chroma_qp_index_offset },
        .deblocking_filter_control_present = pps->deblocking_filter_control_present_flag,
        .constrained_intra_pred            = pps->constrained_intra_pred_flag,
        .redundant_pic_cnt_present         = pps->redundant_pic_cnt_present_flag,
        .transform_8x8_mode                = pps->transform_8x8_mode_flag,
        .scaling_matrix                    = pps->pic_scaling_matrix_present_flag,
    };
}

/* position of the parameter sets of a slice in the info, which gets them the first time they are used. All the slices
 * of a picture belong to the same view, so an id is enough to tell a SPS from another */
static int add_sps(PictureInfo *info, const SPS *sps, bool subset, Undo264Context *ctx) {
    Undo264PictureInfo *pub = &info->pub;
    for (int i = 0; i < pub->num_sps; i++) {
        if (info->sps[i].sps_id == (int)sps->sps_id) return i;
    }
    info->sps = grow(info->sps, pub->num_sps, &info->cap_sps, sizeof(*info->sps), ctx);
    pub->sps  = info->sps;
    fill_sps(&info->sps[pub->num_sps], sps, subset);
    return pub->num_sps++;
}
static int add_pps(PictureInfo *info, const PPS *pps, Undo264Context *ctx) {
    Undo264PictureInfo *pub = &info->pub;
    for (int i = 0; i < pub->num_pps; i++) {
        if (info->pps[i].pps_id == (int)pps->pps_id) return i;
    }
    info->pps = grow(info->pps, pub->num_pps, &info->cap_pps, sizeof(*info->pps), ctx);
    pub->pps  = info->pps;
    fill_pps(&info->pps[pub->num_pps], pps);
    return pub->num_pps++;
}


/* ==================== Slices ==================== */

/* none also for the non-existing frames that fill gaps in frame_num: they are not decoded, so their dec_idx is
 * whatever the pool picture held before, which would name another picture */
static Undo264PictureRef picture_ref(const Picture *pic) {
    if (!pic || pic == &EMPTY_PICTURE || pic->non_existing) return (Undo264PictureRef) { -1, -1 };
    return (Undo264PictureRef) { (int)pic->dec_idx, pic->view_idx };
}

static void fill_dpb(Undo264PictureInfo *pub, const DPB *dpb) {
    pub->dpb_size = _min(dpb->slots_size, UNDO264_MAX_DPB_SLOTS);
    for (int i = 0; i < pub->dpb_size; i++) {
        const Picture *pic = dpb->slots[i];
        pub->dpb[i] = (Undo264DPBSlot) {
            .decode_idx = picture_ref(pic).decode_idx,
            .poc        = pic ? pic->poc : 0,
            .marking    = pic ? pic->dpb_status : UNDO264_REF_UNUSED,
        };
    }
}

void picture_info_add_slice(const SliceHeader *sh, Undo264Context *ctx) {
    PictureInfo *info = ctx->curr_pic->info;
    Undo264PictureInfo *pub = &info->pub;
    const DPB *dpb = ctx->dpb;
    const PPS *pps = sh->pps;

    int sps_idx = add_sps(info, sh->sps, sh->nal_type == NAL_CODED_SLICE_EXTENSION, ctx);
    int pps_idx = add_pps(info, pps, ctx);

    info->slices = grow(info->slices, pub->num_slices, &info->cap_slices, sizeof(*info->slices), ctx);
    pub->slices  = info->slices;

    bool b_slice = IS_B_SLICE(sh->slice_type);
    bool inter   = b_slice || IS_P_SLICE(sh->slice_type);

    /* the slice header is not cleared between the slices of a picture: what this slice does not send is still the value
     * of a previous one */
    Undo264SliceInfo *slice = &info->slices[pub->num_slices];
    *slice = (Undo264SliceInfo) {
        .sps_idx                       = sps_idx,
        .pps_idx                       = pps_idx,
        .first_mb                      = (int)sh->first_mb,
        .num_mbs                       = 0, // counted by picture_info_add_macroblock()
        .type                          = (int)sh->slice_type % 5,
        .frame_num                     = (int)sh->frame_num,
        .idr                           = sh->idr_pic_flag,
        .idr_pic_id                    = sh->idr_pic_flag ? (int)sh->idr_pic_id : 0,
        .poc_lsb                       = sh->sps->poc_type == 0 ? sh->poc_lsb : 0,
        .direct_spatial_mv_pred        = b_slice && sh->direct_spatial_mv_pred_flag,
        .num_ref_idx_active_override   = inter && sh->num_ref_idx_active_override_flag,
        .num_ref_idx_active            = { inter   ? (int)sh->num_ref_idx_l0_active_minus1 + 1 : 0,
                                           b_slice ? (int)sh->num_ref_idx_l1_active_minus1 + 1 : 0 },
        .cabac_init_idc                = inter && pps->cabac_flag ? (int)sh->cabac_init_idc : 0,
        .qp                            = pps->pic_init_qp + sh->slice_qp_delta,
        .disable_deblocking_filter_idc = (int)sh->disable_deblocking_filter_idc,
    };
    if (sh->disable_deblocking_filter_idc != 1) {
        slice->alpha_c0_offset = sh->slice_alpha_c0_offset_div2 * 2;
        slice->beta_offset     = sh->slice_beta_offset_div2 * 2;
    }

    /* the lists of the DPB are only built for the slices that use them: for an I slice they are still those of a previous
     * slice, whose pictures may have been given back to the pool since */
    for (int list = 0; list < 2; list++) {
        for (int i = 0; i < UNDO264_MAX_REFS; i++) {
            slice->ref_list[list][i] = picture_ref(inter ? dpb->refs[list][1+i] : NULL);
        }
    }

    pub->nal_ref_idc = ctx->curr_pic->nal_ref_idc;
    fill_dpb(pub, dpb);
    pub->num_slices++;
}


/* ==================== Macroblocks ==================== */

static int8_t public_mb_type(int type) {
    if (IS_INTRA4x4   (type)) return UNDO264_MB_I4x4;
    if (IS_INTRA8x8   (type)) return UNDO264_MB_I8x8;
    if (IS_INTRA16x16 (type)) return UNDO264_MB_I16x16;
    if (IS_PCM        (type)) return UNDO264_MB_PCM;
    if (IS_SKIP       (type)) return UNDO264_MB_SKIP;
    if (IS_DIRECT     (type)) return UNDO264_MB_DIRECT;
    if (IS_16x16      (type)) return UNDO264_MB_16x16;
    if (IS_16x8       (type)) return UNDO264_MB_16x8;
    if (IS_8x16       (type)) return UNDO264_MB_8x16;
    if (IS_8x8        (type)) return UNDO264_MB_8x8;
    return UNDO264_MB_NONE;
}

static int8_t public_sub_mb_type(int type) {
    if (IS_SUB_DIRECT (type)) return UNDO264_SUB_MB_DIRECT; // first: it has the flag of the 8x8 ones too
    if (IS_SUB_8x8    (type)) return UNDO264_SUB_MB_8x8;
    if (IS_SUB_8x4    (type)) return UNDO264_SUB_MB_8x4;
    if (IS_SUB_4x8    (type)) return UNDO264_SUB_MB_4x8;
    if (IS_SUB_4x4    (type)) return UNDO264_SUB_MB_4x4;
    return UNDO264_SUB_MB_NONE;
}

void picture_info_add_macroblock(const Macroblock *mb, Undo264Context *ctx) {
    const Picture *pic = ctx->curr_pic;
    PictureInfo *info  = pic->info;
    const int addr     = mb->mbAddr;
    const int type     = mb->mb_type;
    const MacroblockMetadata *meta = &ctx->mb_metadata[addr];

    int slice = info->pub.num_slices - 1;
    info->slices[slice].num_mbs++;

    info->slice_idx[addr]     = slice;
    info->mb_type[addr]       = public_mb_type(type);
    info->qp[addr]            = meta->QPY;
    info->cbp[addr]           = IS_PCM(type) ? 47 : (uint8_t)(meta->cbp_chroma << 4 | meta->cbp_luma); // PCM ones do not have it
    info->transform_8x8[addr] = meta->t_8x8_flag;

    for (int blk = 0; blk < 4; blk++) {
        info->sub_mb_type[addr][blk] = IS_8x8(type) ? public_sub_mb_type(mb->u.pb.sub_mb_info[blk].type) : UNDO264_SUB_MB_NONE;
    }

    int8_t *modes = info->intra_modes[addr];
    memset(modes, -1, 16);
    if (IS_INTRA16x16(type)) {
        modes[0] = (int8_t)meta->intra_16x16_pred_mode;
    } else if (IS_INTRANxN(type)) {
        memcpy(modes, meta->intra_NxN_pred_mode, IS_INTRA4x4(type) ? 16 : 4);
    }
    info->intra_chroma_mode[addr] = IS_INTRA(type) && !IS_PCM(type) ? (int8_t)meta->intra_chroma_pred_mode : -1;

    memset(info->pred_lists[addr], 0, 4);
    memset(info->ref_idx[addr], -1, 8);
    if (IS_INTER(type)) {
        for (int list = 0; list < 2; list++) {
            for (int blk = 0; blk < 4; blk++) {
                if (!pic->pred_flags[addr][list][blk]) continue;
                info->pred_lists[addr][blk] |= 1 << list;

                int ref_idx = pic->ref_idx[addr][list][map_4x4[blk * 4]];
                if (ref_idx >= 0 && ref_idx < UNDO264_MAX_REFS) info->ref_idx[addr][list][blk] = (int8_t)ref_idx;
            }
        }
    }
}
