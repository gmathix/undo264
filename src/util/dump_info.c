//
// Created by gmathix on 10/15/26.
//

/*
 * JSON H.264 stream info dumper (only compatible with undo264)
 * written using AI assistance (Claude Sonnet 5.5)
 */

#include "dump_info.h"

#include <stdlib.h>

#include "mbutil.h"
#include "predutil.h"
#include "slice.h"



static const char *const mb_types_code[] = {
    "Intra 4x4",
    "Intra 8x8",
    "Intra 16x16",
    "PCM",
    "Skip",
    "Direct",
    "Inter 16x16",
    "Inter 16x8",
    "Inter 8x16",
    "Inter 8x8"
};
static int mb_type_to_code(int type) {
    if (IS_INTRA4x4   (type))  return 0;
    if (IS_INTRA8x8   (type))  return 1;
    if (IS_INTRA16x16 (type))  return 2;
    if (IS_PCM        (type))  return 3;
    if (IS_SKIP       (type))  return 4;
    if (IS_DIRECT     (type))  return 5;
    if (IS_16x16      (type))  return 6;
    if (IS_16x8       (type))  return 7;
    if (IS_8x16       (type))  return 8;
    if (IS_8x8        (type))  return 9;
    return -1;
}

static const char *const sub_mb_types_code[] = {
    "Direct",
    "8x8",
    "8x4",
    "4x8",
    "4x4"
};
static int sub_mb_type_to_code(int type) {
    if (IS_SUB_DIRECT(type)) return 0;
    if (IS_SUB_8x8(type))    return 1;
    if (IS_SUB_8x4(type))    return 2;
    if (IS_SUB_4x8(type))    return 3;
    if (IS_SUB_4x4(type))    return 4;
    return -1;
}

static const char *const intra_pred_4x4_8x8_mode_code[] = {
    "Vertical",
    "Horizontal",
    "DC",
    "Diagonal down left",
    "Diagonal down right",
    "Vertical right",
    "Horizontal down",
    "Vertical left",
    "Horizontal up"
};
static const char *const intra_pred_16x16_mode_code[] = {
    "Vertical",
    "Horizontal",
    "DC",
    "Plane"
};
static const char *const intra_pred_chroma_mode_code[] = {
    "DC",
    "Horizontal",
    "Vertical",
    "Plane"
};




/* -1 also for the non-existing frames that fill gaps in frame_num: they are not decoded, so their dec_idx is
 * whatever the pool picture held before, which would name another picture */
static int pic_dec_idx(const Picture *pic) {
    return pic && pic != &EMPTY_PICTURE && !pic->non_existing ? (int)pic->dec_idx : -1;
}

/* dec_idx counts the pictures of one view: the view goes with it where the picture can be an inter-view reference */
static int pic_view_idx(const Picture *pic) {
    return pic_dec_idx(pic) >= 0 ? pic->view_idx : -1;
}

// the picture referenced by ref_idx in the current slice's list, NULL if there is none
static const Picture *ref_pic(const DPB *dpb, int list, int ref_idx) {
    if (ref_idx < 0 || (size_t)(ref_idx + 1) >= MAX_NUM_REF_PICTURES) return NULL;
    return dpb->refs[list][ref_idx + 1];
}

// every record is {"type": <name>, "content": { ... }} on its own line
static void begin_record(StrBuf *sb, const char *type) {
    sb_open(sb, NULL, '{');
    sb_kv_str(sb, "type", type);
    sb_open(sb, "content", '{');
}
static void end_record(StrBuf *sb) {
    sb_close(sb, '}');
    sb_close(sb, '}');
    sb_putc(sb, '\n');
}





#define PAYLOAD_BUFFERS(X)                                                                              \
    X(param_sets) X(slices) X(dpb_slots) X(dpb_l0) X(dpb_l1) X(dpb_l0_view_idx) X(dpb_l1_view_idx) X(mb_type) X(sub_mb_type) \
    X(qpy) X(cbp) X(t8x8) X(intra_modes) X(chroma_intra_modes) X(pred_dir) X(mv_l0) X(mv_l1) X(ref_dec_idx_l0) \
    X(ref_dec_idx_l1) X(ref_view_idx_l0) X(ref_view_idx_l1)

PictureJSONPayload *make_picture_json_payload(Undo264Context *ctx) {
    PictureJSONPayload *payload = calloc_check(1, sizeof(PictureJSONPayload), ctx);
    if (!payload) return NULL;

#define X(name) sb_init(&payload->name);
    PAYLOAD_BUFFERS(X)
#undef X
    return payload;
}

void reset_picture_json_payload(PictureJSONPayload *payload) {
    if (!payload) return;
    payload->sps_written = 0;
    memset(payload->pps_written, 0, sizeof(payload->pps_written));

#define X(name) sb_clear(&payload->name);
    PAYLOAD_BUFFERS(X)
#undef X
}

void free_picture_json_payload(PictureJSONPayload *payload) {
    if (!payload) return;

#define X(name) sb_free(&payload->name);
    PAYLOAD_BUFFERS(X)
#undef X
    free(payload);
}


/* info, SPS and PPS records */

static void put_string_array(StrBuf *sb, const char *key, const char *const *names, size_t n) {
    sb_open(sb, key, '[');
    for (size_t i = 0; i < n; i++)
        sb_val_str(sb, names[i]);
    sb_close(sb, ']');
}

void write_info_header_json(StrBuf *sb, const Undo264Settings *settings) {
    begin_record(sb, "info");

    sb_kv_str(sb, "schema_version", "1.0");

    sb_open   (sb, "undo264 settings", '{');
    sb_kv_bool(sb, "dump_info",   settings->dump_info);
    sb_kv_bool(sb, "deblock", settings->deblock);
    sb_kv_bool(sb, "SIMD_ALL", settings->simd & UNDO264_SIMD_ALL);
    sb_kv_bool(sb, "SIMD_SSE", settings->simd & UNDO264_SIMD_SSE);
    sb_kv_bool(sb, "SIMD_AVX2", settings->simd & UNDO264_SIMD_AVX2);
    sb_close(sb, '}');

    put_string_array(sb, "mb_types_code",                mb_types_code,                10);
    put_string_array(sb, "sub_mb_types_code",            sub_mb_types_code,             5);
    put_string_array(sb, "intra_pred_4x4_8x8_mode_code", intra_pred_4x4_8x8_mode_code,  9);
    put_string_array(sb, "intra_pred_16x16_mode_code",   intra_pred_16x16_mode_code,    4);
    put_string_array(sb, "intra_pred_chroma_mode_code",  intra_pred_chroma_mode_code,   4);

    end_record(sb);
}

static void write_sps_json(StrBuf *sb, const SPS *sps) {
    begin_record(sb, "sps");

    sb_kv_str (sb, "profile",                 profile_to_string(sps->profile_idc));
    sb_kv_int (sb, "level_idc",                 sps->level_idc);
    sb_kv_int (sb, "sps_id",                    sps->sps_id);
    sb_kv_int (sb, "max_frame_num",             1 << sps->log2_max_frame_num);
    sb_kv_int (sb, "poc_type",                  sps->poc_type);
    if (sps->poc_type == 0)
        sb_kv_int(sb, "max_pic_order_cnt_lsb",  1 << sps->log2_max_poc_lsb);
    sb_kv_int (sb, "max_num_ref_frames",        sps->max_num_ref_frames);
    sb_kv_bool(sb, "gaps_in_frame_num_allowed", sps->gaps_in_frame_num_allowed_flag);
    sb_kv_int (sb, "pic_width_in_mbs",          sps->pic_width_in_mbs);
    sb_kv_int (sb, "pic_height_in_mbs",         sps->pic_height_in_map_units);
    sb_kv_int (sb, "pic_height_luma",           sps->pic_height_samples_l);
    sb_kv_int (sb, "pic_width_luma",            sps->pic_width_samples_l);
    sb_kv_bool(sb, "direct_8x8_inference",      sps->direct_8x8_inference_flag);
    sb_kv_bool(sb, "frame_cropping_flag",       sps->frame_cropping_flag);
    if (sps->frame_cropping_flag) {
        sb_kv_int(sb, "frame_crop_left_offset_samples",   sps->crop_left_offset);
        sb_kv_int(sb, "frame_crop_right_offset_samples",  sps->crop_right_offset);
        sb_kv_int(sb, "frame_crop_top_offset_samples",    sps->crop_top_offset);
        sb_kv_int(sb, "frame_crop_bottom_offset_samples", sps->crop_bottom_offset);
    }

    end_record(sb);
}

static void write_pps_json(StrBuf *sb, const PPS *pps) {
    begin_record(sb, "pps");

    sb_kv_int (sb, "pps_id",                            pps->pps_id);
    sb_kv_int (sb, "sps_id",                            pps->sps_id);
    sb_kv_str (sb, "entropy_coding_mode",             pps->cabac_flag ? "CABAC" : "CAVLC");
    sb_kv_int (sb, "num_ref_idx_l0_default_active",     pps->num_ref_idx_l0_default_active);
    sb_kv_int (sb, "num_ref_idx_l1_default_active",     pps->num_ref_idx_l1_default_active);
    sb_kv_bool(sb, "weighted_pred",                     pps->weighted_pred_flag);
    sb_kv_int (sb, "weighted_bipred_idc",               pps->weighted_bipred_idc);
    sb_kv_int (sb, "pic_init_qp",                       pps->pic_init_qp);
    sb_kv_int (sb, "pic_init_qs",                       pps->pic_init_qs);
    sb_kv_int (sb, "chroma_qp_index_offset",            pps->chroma_qp_index_offset);
    sb_kv_bool(sb, "deblocking_filter_control_present", pps->deblocking_filter_control_present_flag);
    sb_kv_bool(sb, "constrained_intra_pred",            pps->constrained_intra_pred_flag);
    sb_kv_bool(sb, "redundant_pic_cnt_present",         pps->redundant_pic_cnt_present_flag);
    sb_kv_bool(sb, "transform_8x8_mode",                pps->transform_8x8_mode_flag);
    sb_kv_int (sb, "second_chroma_qp_index_offset",     pps->second_chroma_qp_index_offset);

    end_record(sb);
}


/* while decoding : parameter sets, DPB status, slices */

void write_param_sets_json(const SliceHeader *sh, PictureJSONPayload *payload) {
    const SPS *sps = sh->sps;
    const PPS *pps = sh->pps;

    if (!(payload->sps_written & (1u << sps->sps_id))) {
        payload->sps_written |= 1u << sps->sps_id;
        write_sps_json(&payload->param_sets, sps);
    }
    if (!(payload->pps_written[pps->pps_id / 32] & (1u << pps->pps_id % 32))) {
        payload->pps_written[pps->pps_id / 32] |= 1u << pps->pps_id % 32;
        write_pps_json(&payload->param_sets, pps);
    }
}

void write_dpb_status_json(const DPB *dpb, const SliceHeader *sh, PictureJSONPayload *payload) {
    /* a picture with several slices calls this once per slice: keep only the latest state
     * instead of appending copy to the arrays */
    payload->dpb_slots_size = dpb->slots_size;
    payload->dpb_lists_size = MAX_NUM_REF_PICTURES;
    sb_clear(&payload->dpb_slots);
    sb_clear(&payload->dpb_l0);
    sb_clear(&payload->dpb_l1);
    sb_clear(&payload->dpb_l0_view_idx);
    sb_clear(&payload->dpb_l1_view_idx);



    for (int i = 0; i < dpb->slots_size; i++)
        sb_val_int(&payload->dpb_slots, pic_dec_idx(dpb->slots[i]));

    /* the reference lists are not built for I slices: dpb->refs still holds the lists of the previous slice, whose
     * pictures may have been given back to the pool since (one of them may even be the current picture) */
    bool has_lists = !IS_I_SLICE(sh->slice_type);
    for (size_t i = 0; i < MAX_NUM_REF_PICTURES; i++) {
        const Picture *l0 = has_lists ? dpb->refs[L0][1+i] : NULL;
        const Picture *l1 = has_lists ? dpb->refs[L1][1+i] : NULL;
        sb_val_int(&payload->dpb_l0, pic_dec_idx(l0));
        sb_val_int(&payload->dpb_l1, pic_dec_idx(l1));
        if (dpb->view_idx > 0) {
            sb_val_int(&payload->dpb_l0_view_idx, pic_view_idx(l0));
            sb_val_int(&payload->dpb_l1_view_idx, pic_view_idx(l1));
        }
    }
}

void write_slice_header_json(const SliceHeader *sh, PictureJSONPayload *payload) {
    StrBuf *sb = &payload->slices;
    sb_open(sb, NULL, '{');

    sb_kv_int (sb, "first_mb",   sh->first_mb);
    sb_kv_str (sb, "slice_type", slice_type_to_string(sh->slice_type));
    sb_kv_int (sb, "pps_id",     sh->pps_id);
    sb_kv_int (sb, "frame_num",  sh->frame_num);
    sb_kv_bool(sb, "idr_pic",    sh->idr_pic_flag);
    if (sh->idr_pic_flag)
        sb_kv_int(sb, "idr_pic_id", sh->idr_pic_id);
    if (sh->sps->poc_type == 0)
        sb_kv_int(sb, "poc_lsb", sh->poc_lsb);
    if (IS_B_SLICE(sh->slice_type))
        sb_kv_str(sb, "direct_mv_pred_mode", sh->direct_spatial_mv_pred_flag ? "spatial" : "temporal");
    if (IS_P_SLICE(sh->slice_type) || IS_B_SLICE(sh->slice_type)) {
        sb_kv_bool(sb, "num_ref_idx_active_override", sh->num_ref_idx_active_override_flag);
        if (sh->num_ref_idx_active_override_flag) {
            sb_kv_int(sb, "num_ref_idx_l0_active", sh->num_ref_idx_l0_active_minus1 + 1);
            if (IS_B_SLICE(sh->slice_type))
                sb_kv_int(sb, "num_ref_idx_l1_active", sh->num_ref_idx_l1_active_minus1 + 1);
        }
    }
    if (sh->pps->cabac_flag && !IS_I_SLICE(sh->slice_type))
        sb_kv_int(sb, "cabac_init_idc", sh->cabac_init_idc);

    sb_kv_int(sb, "slice_qp", sh->pps->pic_init_qp + sh->slice_qp_delta);

    if (sh->pps->deblocking_filter_control_present_flag) {
        sb_kv_int(sb, "disable_deblocking_filter_idc", sh->disable_deblocking_filter_idc);
        if (sh->disable_deblocking_filter_idc != 1) {
            sb_kv_int(sb, "slice_alpha_c0_offset", sh->slice_alpha_c0_offset_div2 * 2);
            sb_kv_int(sb, "slice_beta_offset",     sh->slice_beta_offset_div2 * 2);
        }
    }

    sb_close(sb, '}');
}


/* macroblock data */

void write_macroblock_json(const Macroblock *mb, const Picture *pic, const Undo264Context *ctx, PictureJSONPayload *payload) {
    const MacroblockMetadata *meta = &ctx->mb_metadata[mb->mbAddr];
    const int code = mb_type_to_code(mb->mb_type);

    // mb type
    sb_val_int(&payload->mb_type, code);

    // sub-mb types
    sb_open(&payload->sub_mb_type, NULL, '[');
    for (int sub = 0; sub < 4; sub++) {
        sb_val_int(&payload->sub_mb_type,
                   IS_8x8(mb->mb_type) ? sub_mb_type_to_code(mb->u.pb.sub_mb_info[sub].type) : -1);
    }
    sb_close(&payload->sub_mb_type, ']');

    // qpy, cbp, t8x8
    sb_val_int(&payload->qpy,  meta->QPY);
    sb_val_int(&payload->cbp,  (meta->cbp_chroma << 4) | meta->cbp_luma);
    sb_val_int(&payload->t8x8, meta->t_8x8_flag);

    // intra pred modes: 1 value (16x16), 4 (8x8), 16 (4x4), none otherwise
    sb_open(&payload->intra_modes, NULL, '[');
    if (IS_INTRA16x16(mb->mb_type)) {
        sb_val_int(&payload->intra_modes, meta->intra_16x16_pred_mode);
    } else if (IS_INTRANxN(mb->mb_type)) {
        const int n = IS_INTRA4x4(mb->mb_type) ? 16 : 4;
        for (int i = 0; i < n; i++)
            sb_val_int(&payload->intra_modes, meta->intra_NxN_pred_mode[i]);
    }
    sb_close(&payload->intra_modes, ']');

    sb_val_int(&payload->chroma_intra_modes,
               IS_INTRA(mb->mb_type) && !IS_PCM(mb->mb_type) ? meta->intra_chroma_pred_mode : -1);

    /* inter data. per 8x8 partition : prediction direction and referenced picture
     *             per 4x4 block (subpart) : in luma4x4BlkIdx order, the motion vector of each list, or [] if the list is unused
     */
    StrBuf *dirs    =   &payload->pred_dir;
    StrBuf *mvs[2]  = { &payload->mv_l0,          &payload->mv_l1 };
    StrBuf *refs[2] = { &payload->ref_dec_idx_l0, &payload->ref_dec_idx_l1 };
    StrBuf *views[2] = { &payload->ref_view_idx_l0, &payload->ref_view_idx_l1 };
    const bool put_views = pic->view_idx > 0;

    sb_open(dirs,    NULL, '[');
    sb_open(mvs[0],  NULL, '['); sb_open( mvs[1], NULL, '[');
    sb_open(refs[0], NULL, '['); sb_open(refs[1], NULL, '[');
    if (put_views) { sb_open(views[0], NULL, '['); sb_open(views[1], NULL, '['); }

    if (IS_INTER(mb->mb_type)) {
        for (int part = 0; part < 4; part++) {
            bool used[2] = {
                pic->pred_flags[mb->mbAddr][L0][part],
                pic->pred_flags[mb->mbAddr][L1][part],
            };

            sb_val_int(dirs, used[0] | used[1] << 1);

            for (int list = 0; list < 2; list++) {
                const Picture *ref = NULL;
                if (used[list]) {
                    int ref_idx = pic->ref_idx[mb->mbAddr][list][map_4x4[part * 4]];
                    ref = ref_pic(ctx->dpb, list, ref_idx);
                }
                sb_val_int(refs[list], pic_dec_idx(ref));
                if (put_views) sb_val_int(views[list], pic_view_idx(ref));

                for (int subPart = 0; subPart < 4; subPart++) {
                    int pos4x4 = map_4x4[part * 4 + subPart];
                    sb_open(mvs[list], NULL, '[');
                    if (used[list]) {
                        sb_val_int(mvs[list], pic->motion_val[mb->mbAddr][list][pos4x4][0]);
                        sb_val_int(mvs[list], pic->motion_val[mb->mbAddr][list][pos4x4][1]);
                    }
                    sb_close(mvs[list], ']');
                }
            }
        }
    }

    sb_close(dirs, ']');
    sb_close(mvs[0],  ']'); sb_close(mvs[1],  ']');
    sb_close(refs[0], ']'); sb_close(refs[1], ']');
    if (put_views) { sb_close(views[0], ']'); sb_close(views[1], ']'); }
}


/* whole dump of a picture */

static void put_column(StrBuf *sb, const char *key, const StrBuf *values) {
    if (!sb_ok(values)) sb->failed = true; // out of memory while the picture was decoded
    sb_open(sb, key, '[');
    if (values->len) sb_put(sb, values->data, values->len);
    sb_close(sb, ']');
}

void write_picture_json(StrBuf *sb, const Undo264Picture *pic, const PictureJSONPayload *p) {
    size_t size = 1024; // more than enough for the keys and the picture header
#define X(name) size += p->name.len;
    PAYLOAD_BUFFERS(X)
#undef X
    sb_reserve(sb, size);

    if (!sb_ok(&p->param_sets)) sb->failed = true;
    if (p->param_sets.len) sb_put(sb, p->param_sets.data, p->param_sets.len);

    /* decoded_idx and output_idx must come first, the viewer looks for them at the start of the line */
    begin_record(sb, "frame");
    sb_kv_int (sb, "decoded_idx", pic->decode_idx);
    sb_kv_int (sb, "output_idx",  pic->output_idx);
    sb_kv_int (sb, "POC",         pic->poc);
    sb_kv_int (sb, "frame_num",   pic->frame_num);
    sb_kv_bool(sb, "IDR",         pic->idr);
    sb_kv_int (sb, "view_idx",    pic->view_idx);
    sb_kv_int (sb, "view_id",     pic->view_id);

    sb_open   (sb, "dpb_status", '{');
    sb_kv_int (sb, "slots_size", p->dpb_slots_size);
    sb_kv_int (sb, "lists_size", p->dpb_lists_size);
    put_column(sb, "slots",      &p->dpb_slots);
    put_column(sb, "l0",         &p->dpb_l0);
    put_column(sb, "l1",         &p->dpb_l1);
    if (pic->view_idx > 0) {
        put_column(sb, "l0_view_idx", &p->dpb_l0_view_idx);
        put_column(sb, "l1_view_idx", &p->dpb_l1_view_idx);
    }
    sb_close  (sb, '}');

    put_column(sb, "slices",             &p->slices);
    put_column(sb, "mb_type",            &p->mb_type);
    put_column(sb, "sub_mb_type",        &p->sub_mb_type);
    put_column(sb, "qpy",                &p->qpy);
    put_column(sb, "cbp",                &p->cbp);
    put_column(sb, "t8x8",               &p->t8x8);
    put_column(sb, "intra_modes",        &p->intra_modes);
    put_column(sb, "chroma_intra_modes", &p->chroma_intra_modes);
    put_column(sb, "pred_dir",           &p->pred_dir);
    put_column(sb, "mv_l0",              &p->mv_l0);
    put_column(sb, "mv_l1",              &p->mv_l1);
    put_column(sb, "ref_dec_idx_l0",     &p->ref_dec_idx_l0);
    put_column(sb, "ref_dec_idx_l1",     &p->ref_dec_idx_l1);
    if (pic->view_idx > 0) {
        put_column(sb, "ref_view_idx_l0", &p->ref_view_idx_l0);
        put_column(sb, "ref_view_idx_l1", &p->ref_view_idx_l1);
    }
    end_record(sb);
}
