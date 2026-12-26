//
// Created by gmathix on 10/15/26.
//

#ifndef UNDO264_DUMP_INFO_H
#define UNDO264_DUMP_INFO_H

#include <stdbool.h>

#include "util/strbuf.h"
#include "picture.h"
#include "ps.h"
#include "slice.h"



/* what is dumped while a picture is decoded: each field below is the content of one JSON array of its frame record.
 * write_picture_json() puts them together once the picture is returned to the caller */
typedef struct PictureJSONPayload {
    /* "sps" and "pps" records of the parameter sets used by the slices. They are written when a slice uses them and not
     * when the picture is returned, as they may have been replaced in the meantime */
    StrBuf   param_sets;
    uint32_t sps_written;                         // bit i: SPS i is in param_sets
    uint32_t pps_written[(MAX_PPS_COUNT+31) / 32];

    StrBuf slices;      // slice header objects

    /* DPB status while decoding the picture */
    int dpb_slots_size;
    int dpb_lists_size;
    StrBuf dpb_slots;
    StrBuf dpb_l0;
    StrBuf dpb_l1;
    StrBuf dpb_l0_view_idx;     // non-base views only, see write_dpb_status_json()
    StrBuf dpb_l1_view_idx;

    /* macroblock information */
    StrBuf mb_type;
    StrBuf sub_mb_type;         // 4 entries per mb, only valid for "Inter 8x8", -1 otherwise
    StrBuf qpy;
    StrBuf cbp;                 // (cbp_chroma << 4) | cbp_luma
    StrBuf t8x8;
    StrBuf intra_modes;         // 1 (Intra16x16), 4 (Intra8x8), 16 (Intra4x4) or 0 entries
    StrBuf chroma_intra_modes;  // -1 for non-intra / PCM macroblocks
    StrBuf pred_dir;            // per 8x8 partition: 0 no pred, 1 L0, 2 L1, 3 bi
    StrBuf mv_l0;               // per 4x4 block in luma4x4BlkIdx order: [x,y] in quarter-pel, [] if list unused
    StrBuf mv_l1;
    StrBuf ref_dec_idx_l0;      // per 8x8 partition: dec_idx of the referenced picture, -1 if list unused
    StrBuf ref_dec_idx_l1;
    StrBuf ref_view_idx_l0;     // non-base views only: view_idx of the same pictures
    StrBuf ref_view_idx_l1;
} PictureJSONPayload;


PictureJSONPayload *make_picture_json_payload(Undo264Context *ctx);
void reset_picture_json_payload(PictureJSONPayload *payload);
void free_picture_json_payload(PictureJSONPayload *payload);

/* A record is one line of JSON, '\n' included. These functions append to a string and can't fail: like every StrBuf
 * function they do nothing once an allocation failed, which sb_ok() / sb_cstr() tell in the end */

/* the "info" record */
void write_info_header_json(StrBuf *sb, const Undo264Settings *settings);

/* while the picture is decoded: once per slice, the last one once per macroblock */
void write_param_sets_json(const SliceHeader *sh, PictureJSONPayload *payload);
void write_dpb_status_json(const DPB *dpb, const SliceHeader *sh, PictureJSONPayload *payload);
void write_slice_header_json(const SliceHeader *sh, PictureJSONPayload *payload);
void write_macroblock_json(const Macroblock *mb, const Picture *pic, const Undo264Context *ctx, PictureJSONPayload *payload);

/* the whole dump of a picture: the records of its parameter sets, then its "frame" record */
void write_picture_json(StrBuf *sb, const Undo264Picture *pic, const PictureJSONPayload *payload);

#endif //UNDO264_DUMP_INFO_H