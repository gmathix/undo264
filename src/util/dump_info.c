//
// Created by gmathix on 10/15/26.
//

/*
 * JSON H.264 stream info dumper (only compatible with undo264)
 * written using AI assistance (Claude Sonnet 5.5)
 */

#include "dump_info.h"



/* names of the codes of undo264.h, in their order */
static const char *const mb_types_code[] = { // Undo264MbType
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
static const char *const sub_mb_types_code[] = { // Undo264SubMbType
    "Direct",
    "8x8",
    "8x4",
    "4x8",
    "4x4"
};
static const char *const slice_types_code[] = { "P", "B", "I", "SP", "SI" }; // Undo264SliceType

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

static void write_sps_json(StrBuf *sb, const Undo264SPSInfo *sps) {
    begin_record(sb, "sps");

    sb_kv_str (sb, "profile",                   sps->profile_name);
    sb_kv_int (sb, "level_idc",                 sps->level_idc);
    sb_kv_int (sb, "sps_id",                    sps->sps_id);
    sb_kv_int (sb, "max_frame_num",             sps->max_frame_num);
    sb_kv_int (sb, "poc_type",                  sps->poc_type);
    if (sps->poc_type == 0)
        sb_kv_int(sb, "max_pic_order_cnt_lsb",  sps->max_poc_lsb);
    sb_kv_int (sb, "max_num_ref_frames",        sps->max_num_ref_frames);
    sb_kv_bool(sb, "gaps_in_frame_num_allowed", sps->gaps_in_frame_num_allowed);
    sb_kv_int (sb, "pic_width_in_mbs",          sps->width_mbs);
    sb_kv_int (sb, "pic_height_in_mbs",         sps->height_mbs);
    sb_kv_int (sb, "pic_height_luma",           sps->height_mbs * 16);
    sb_kv_int (sb, "pic_width_luma",            sps->width_mbs * 16);
    sb_kv_bool(sb, "direct_8x8_inference",      sps->direct_8x8_inference);
    sb_kv_bool(sb, "frame_cropping_flag",       sps->frame_cropping);
    if (sps->frame_cropping) {
        sb_kv_int(sb, "frame_crop_left_offset_samples",   sps->crop_left);
        sb_kv_int(sb, "frame_crop_right_offset_samples",  sps->crop_right);
        sb_kv_int(sb, "frame_crop_top_offset_samples",    sps->crop_top);
        sb_kv_int(sb, "frame_crop_bottom_offset_samples", sps->crop_bottom);
    }

    end_record(sb);
}

static void write_pps_json(StrBuf *sb, const Undo264PPSInfo *pps) {
    begin_record(sb, "pps");

    sb_kv_int (sb, "pps_id",                            pps->pps_id);
    sb_kv_int (sb, "sps_id",                            pps->sps_id);
    sb_kv_str (sb, "entropy_coding_mode",               pps->cabac ? "CABAC" : "CAVLC");
    sb_kv_int (sb, "num_ref_idx_l0_default_active",     pps->num_ref_idx_default_active[0]);
    sb_kv_int (sb, "num_ref_idx_l1_default_active",     pps->num_ref_idx_default_active[1]);
    sb_kv_bool(sb, "weighted_pred",                     pps->weighted_pred);
    sb_kv_int (sb, "weighted_bipred_idc",               pps->weighted_bipred_idc);
    sb_kv_int (sb, "pic_init_qp",                       pps->pic_init_qp);
    sb_kv_int (sb, "pic_init_qs",                       pps->pic_init_qs);
    sb_kv_int (sb, "chroma_qp_index_offset",            pps->chroma_qp_index_offset[0]);
    sb_kv_bool(sb, "deblocking_filter_control_present", pps->deblocking_filter_control_present);
    sb_kv_bool(sb, "constrained_intra_pred",            pps->constrained_intra_pred);
    sb_kv_bool(sb, "redundant_pic_cnt_present",         pps->redundant_pic_cnt_present);
    sb_kv_bool(sb, "transform_8x8_mode",                pps->transform_8x8_mode);
    sb_kv_int (sb, "second_chroma_qp_index_offset",     pps->chroma_qp_index_offset[1]);

    end_record(sb);
}


/* frame record */

static void write_dpb_status_json(StrBuf *sb, const Undo264PictureInfo *info, bool put_views) {
    static const char *const list_keys[2] = { "l0",          "l1"          };
    static const char *const view_keys[2] = { "l0_view_idx", "l1_view_idx" };

    sb_open   (sb, "dpb_status", '{');
    sb_kv_int (sb, "slots_size", info->dpb_size);
    sb_kv_int (sb, "lists_size", UNDO264_MAX_REFS);

    sb_open(sb, "slots", '[');
    for (int i = 0; i < info->dpb_size; i++) sb_val_int(sb, info->dpb[i].decode_idx);
    sb_close(sb, ']');

    /* there is one pair of lists per picture here: those of its last slice */
    const Undo264SliceInfo *slice = &info->slices[info->num_slices - 1];
    for (int list = 0; list < 2; list++) {
        sb_open(sb, list_keys[list], '[');
        for (int i = 0; i < UNDO264_MAX_REFS; i++) sb_val_int(sb, slice->ref_list[list][i].decode_idx);
        sb_close(sb, ']');
    }
    for (int list = 0; list < 2 && put_views; list++) {
        sb_open(sb, view_keys[list], '[');
        for (int i = 0; i < UNDO264_MAX_REFS; i++) sb_val_int(sb, slice->ref_list[list][i].view_idx);
        sb_close(sb, ']');
    }
    sb_close(sb, '}');
}

static void write_slice_header_json(StrBuf *sb, const Undo264PictureInfo *info, const Undo264SliceInfo *slice) {
    const Undo264SPSInfo *sps = &info->sps[slice->sps_idx];
    const Undo264PPSInfo *pps = &info->pps[slice->pps_idx];
    bool b_slice = slice->type == UNDO264_SLICE_B;
    bool inter   = slice->type == UNDO264_SLICE_P || b_slice;

    sb_open(sb, NULL, '{');

    sb_kv_int (sb, "first_mb",   slice->first_mb);
    sb_kv_str (sb, "slice_type", slice_types_code[slice->type]);
    sb_kv_int (sb, "pps_id",     pps->pps_id);
    sb_kv_int (sb, "frame_num",  slice->frame_num);
    sb_kv_bool(sb, "idr_pic",    slice->idr);
    if (slice->idr)
        sb_kv_int(sb, "idr_pic_id", slice->idr_pic_id);
    if (sps->poc_type == 0)
        sb_kv_int(sb, "poc_lsb", slice->poc_lsb);
    if (b_slice)
        sb_kv_str(sb, "direct_mv_pred_mode", slice->direct_spatial_mv_pred ? "spatial" : "temporal");
    if (inter) {
        sb_kv_bool(sb, "num_ref_idx_active_override", slice->num_ref_idx_active_override);
        if (slice->num_ref_idx_active_override) {
            sb_kv_int(sb, "num_ref_idx_l0_active", slice->num_ref_idx_active[0]);
            if (b_slice)
                sb_kv_int(sb, "num_ref_idx_l1_active", slice->num_ref_idx_active[1]);
        }
    }
    if (pps->cabac && slice->type != UNDO264_SLICE_I)
        sb_kv_int(sb, "cabac_init_idc", slice->cabac_init_idc);

    sb_kv_int(sb, "slice_qp", slice->qp);

    if (pps->deblocking_filter_control_present) {
        sb_kv_int(sb, "disable_deblocking_filter_idc", slice->disable_deblocking_filter_idc);
        if (slice->disable_deblocking_filter_idc != 1) {
            sb_kv_int(sb, "slice_alpha_c0_offset", slice->alpha_c0_offset);
            sb_kv_int(sb, "slice_beta_offset",     slice->beta_offset);
        }
    }

    sb_close(sb, '}');
}


/* Macroblock data: one array per field, with one entry per macroblock */

/* 4x4 blocks of each 8x8 block, in raster order: puts them in the order of the bitstream (luma4x4BlkIdx) */
static const uint8_t blk_4x4[4][4] = { {0, 1, 4, 5}, {2, 3, 6, 7}, {8, 9, 12, 13}, {10, 11, 14, 15} };

static bool mb_is_inter(const Undo264PictureInfo *info, int mb) { return info->mb_type[mb] >= UNDO264_MB_SKIP; }

/* 1 value (16x16), 4 (8x8), 16 (4x4), none otherwise */
static void write_intra_modes_json(StrBuf *sb, const Undo264PictureInfo *info, int mb) {
    int n = info->mb_type[mb] == UNDO264_MB_I4x4 ? 16 : info->mb_type[mb] == UNDO264_MB_I8x8 ? 4 :
            info->mb_type[mb] == UNDO264_MB_I16x16 ? 1 : 0;
    sb_open(sb, NULL, '[');
    for (int i = 0; i < n; i++) sb_val_int(sb, info->intra_modes[mb][i]);
    sb_close(sb, ']');
}

/* per 4x4 block, in luma4x4BlkIdx order: [x,y] in quarter samples, or [] if the list is unused */
static void write_mvs_json(StrBuf *sb, const Undo264PictureInfo *info, int mb, int list) {
    sb_open(sb, NULL, '[');
    for (int part = 0; part < 4 && mb_is_inter(info, mb); part++) {
        bool used = info->pred_lists[mb][part] >> list & 1;
        for (int i = 0; i < 4; i++) {
            const int16_t *mv = info->mv[mb][list][blk_4x4[part][i]];
            sb_open(sb, NULL, '[');
            if (used) {
                sb_val_int(sb, mv[0]);
                sb_val_int(sb, mv[1]);
            }
            sb_close(sb, ']');
        }
    }
    sb_close(sb, ']');
}

/* per 8x8 partition: decode_idx (or view_idx) of the referenced picture, -1 if the list is unused */
static void write_refs_json(StrBuf *sb, const Undo264PictureInfo *info, int mb, int list, bool view) {
    sb_open(sb, NULL, '[');
    for (int part = 0; part < 4 && mb_is_inter(info, mb); part++) {
        Undo264PictureRef ref = undo264_block_ref(info, mb, list, part);
        sb_val_int(sb, view ? ref.view_idx : ref.decode_idx);
    }
    sb_close(sb, ']');
}

void write_picture_json(StrBuf *sb, const Undo264Picture *pic, const Undo264PictureInfo *info) {
    const int  num_mbs   = info->width_mbs * info->height_mbs;
    const bool put_views = pic->view_idx > 0;

    for (int i = 0; i < info->num_sps; i++) write_sps_json(sb, &info->sps[i]);
    for (int i = 0; i < info->num_pps; i++) write_pps_json(sb, &info->pps[i]);

    /* decoded_idx and output_idx must come first, for the readers that index the file from the start of the lines */
    begin_record(sb, "frame");
    sb_kv_int (sb, "decoded_idx", pic->decode_idx);
    sb_kv_int (sb, "output_idx",  pic->output_idx);
    sb_kv_int (sb, "POC",         pic->poc);
    sb_kv_int (sb, "frame_num",   pic->frame_num);
    sb_kv_bool(sb, "IDR",         pic->idr);
    sb_kv_int (sb, "view_idx",    pic->view_idx);
    sb_kv_int (sb, "view_id",     pic->view_id);

    write_dpb_status_json(sb, info, put_views);

    sb_open(sb, "slices", '[');
    for (int i = 0; i < info->num_slices; i++) write_slice_header_json(sb, info, &info->slices[i]);
    sb_close(sb, ']');

#define COLUMN(key, write_entry) do {                       \
        sb_open(sb, key, '[');                              \
        for (int mb = 0; mb < num_mbs; mb++) write_entry;   \
        sb_close(sb, ']');                                  \
    } while (0)

    COLUMN("mb_type", sb_val_int(sb, info->mb_type[mb]));

    sb_open(sb, "sub_mb_type", '[');
    for (int mb = 0; mb < num_mbs; mb++) {
        sb_open(sb, NULL, '[');
        for (int i = 0; i < 4; i++) sb_val_int(sb, info->sub_mb_type[mb][i]);
        sb_close(sb, ']');
    }
    sb_close(sb, ']');

    COLUMN("qpy",                sb_val_int(sb, info->qp[mb]));
    COLUMN("cbp",                sb_val_int(sb, info->cbp[mb]));
    COLUMN("t8x8",               sb_val_int(sb, info->transform_8x8[mb]));
    COLUMN("intra_modes",        write_intra_modes_json(sb, info, mb));
    COLUMN("chroma_intra_modes", sb_val_int(sb, info->intra_chroma_mode[mb]));

    /* 0: no prediction, 1: L0, 2: L1, 3: both */
    sb_open(sb, "pred_dir", '[');
    for (int mb = 0; mb < num_mbs; mb++) {
        sb_open(sb, NULL, '[');
        for (int part = 0; part < 4 && mb_is_inter(info, mb); part++) sb_val_int(sb, info->pred_lists[mb][part]);
        sb_close(sb, ']');
    }
    sb_close(sb, ']');

    COLUMN("mv_l0",          write_mvs_json (sb, info, mb, 0));
    COLUMN("mv_l1",          write_mvs_json (sb, info, mb, 1));
    COLUMN("ref_dec_idx_l0", write_refs_json(sb, info, mb, 0, false));
    COLUMN("ref_dec_idx_l1", write_refs_json(sb, info, mb, 1, false));
    if (put_views) {
        COLUMN("ref_view_idx_l0", write_refs_json(sb, info, mb, 0, true));
        COLUMN("ref_view_idx_l1", write_refs_json(sb, info, mb, 1, true));
    }
#undef COLUMN

    end_record(sb);
}
