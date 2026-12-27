/*
 * Test of undo264_get_picture_info() and of the VUI of the frames, with the public API only.
 *
 * The info is checked against the samples rather than against the decoder's own idea of it: without the deblocking
 * filter, an inter block that has no residual and a motion vector in whole samples is a copy of the block that its vector
 * points to in its reference. This fails if a vector, a reference, a list, a CBP or a block order is wrong.
 *
 * Exit code is the number of failed checks.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "undo264.h"
#include "picture_info_stream.h"

#define W 96
#define H 80
#define NUM_MBS (W/16 * H/16)
#define NUM_FRAMES 12

static int failures = 0;

#define CHECK_(cond, ...) do { \
    if (!(cond)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } \
} while (0)

static uint64_t fnv(uint64_t h, const void *data, size_t n) {
    const uint8_t *p = data;
    while (n--) h = (h ^ *p++) * UINT64_C(1099511628211);
    return h;
}
#define FNV_INIT UINT64_C(14695981039346656037)

static uint64_t hash_picture(uint64_t h, const Undo264Picture *pic) {
    for (int y = 0; y < pic->height_y; y++) h = fnv(h, pic->planes[0] + y * pic->stride_y, pic->width_y);
    for (int c = 1; c < 3; c++) {
        for (int y = 0; y < pic->height_c; y++) h = fnv(h, pic->planes[c] + y * pic->stride_c, pic->width_c);
    }
    return h;
}

/* everything the info points to. The vectors of the unused lists are undefined, so they are left out */
static uint64_t hash_info(const Undo264PictureInfo *info) {
    uint64_t h = FNV_INIT;
    int n = info->width_mbs * info->height_mbs;
    for (int i = 0; i < info->num_slices; i++) {
        const Undo264SliceInfo *s = &info->slices[i];
        h = fnv(h, &s->first_mb, sizeof(int));
        h = fnv(h, &s->num_mbs, sizeof(int));
        h = fnv(h, s->ref_list, sizeof(s->ref_list));
    }
    for (int i = 0; i < info->dpb_size; i++) h = fnv(h, &info->dpb[i], sizeof(info->dpb[i]));
    h = fnv(h, &info->sps[0].width_mbs, sizeof(int));
    h = fnv(h, &info->pps[0].pic_init_qp, sizeof(int));
    h = fnv(h, info->slice_idx, n * sizeof(*info->slice_idx));
    h = fnv(h, info->mb_type, n);
    h = fnv(h, info->sub_mb_type, n * sizeof(*info->sub_mb_type));
    h = fnv(h, info->qp, n);
    h = fnv(h, info->cbp, n);
    h = fnv(h, info->transform_8x8, n);
    h = fnv(h, info->intra_modes, n * sizeof(*info->intra_modes));
    h = fnv(h, info->intra_chroma_mode, n);
    h = fnv(h, info->pred_lists, n * sizeof(*info->pred_lists));
    h = fnv(h, info->ref_idx, n * sizeof(*info->ref_idx));
    for (int mb = 0; mb < n; mb++) for (int list = 0; list < 2; list++) for (int blk = 0; blk < 16; blk++) {
        if (info->pred_lists[mb][blk/8*2 + blk%4/2] >> list & 1) h = fnv(h, info->mv[mb][list][blk], 4);
    }
    return h;
}


/* ---- the info of one picture --------------------------------------------- */

static void check_parameter_sets(const Undo264PictureInfo *info) {
    CHECK_(info->num_sps == 1 && info->num_pps == 1, "%d SPS, %d PPS", info->num_sps, info->num_pps);
    const Undo264SPSInfo *sps = &info->sps[0];
    const Undo264PPSInfo *pps = &info->pps[0];
    CHECK_(sps->profile_idc == 100 && !strcmp(sps->profile_name, "High") && !sps->subset, "profile");
    CHECK_(sps->width_mbs == W/16 && sps->height_mbs == H/16 && !sps->frame_cropping, "dimensions");
    CHECK_(sps->chroma_format_idc == 1 && sps->max_num_ref_frames == 4 && sps->direct_8x8_inference, "SPS");
    CHECK_(pps->cabac && pps->transform_8x8_mode && !pps->weighted_pred && pps->weighted_bipred_idc == 0, "PPS");
}

static void check_slices(const Undo264Picture *pic, const Undo264PictureInfo *info) {
    CHECK_(info->num_slices == 2, "picture %ld: %d slices", pic->decode_idx, info->num_slices);
    int mb = 0;
    for (int i = 0; i < info->num_slices; i++) {
        const Undo264SliceInfo *s = &info->slices[i];
        CHECK_(s->first_mb == mb && s->sps_idx == 0 && s->pps_idx == 0, "picture %ld, slice %d: first_mb %d", pic->decode_idx, i, s->first_mb);
        for (int n = 0; n < s->num_mbs && mb < NUM_MBS; n++, mb++) {
            CHECK_(info->slice_idx[mb] == i, "picture %ld: slice of macroblock %d", pic->decode_idx, mb);
        }
        CHECK_(s->frame_num == pic->frame_num && s->idr == pic->idr, "slice header");
        CHECK_((s->num_ref_idx_active[0] > 0) == (s->type != UNDO264_SLICE_I) &&
               (s->num_ref_idx_active[1] > 0) == (s->type == UNDO264_SLICE_B), "active references of a slice of type %d", s->type);

        /* the entries that the slice can use name pictures that were decoded before, the first one being closest in
         * the direction of its list. There is none in an I slice */
        for (int list = 0; list < 2; list++) {
            if (s->type == UNDO264_SLICE_I) CHECK_(s->ref_list[list][0].decode_idx == -1, "references in an I slice");
            for (int r = 0; r < s->num_ref_idx_active[list]; r++) {
                Undo264PictureRef ref = s->ref_list[list][r];
                CHECK_(ref.view_idx == 0 && ref.decode_idx >= 0 && ref.decode_idx < pic->decode_idx,
                    "picture %ld: L%d reference %d is picture %d", pic->decode_idx, list, r, ref.decode_idx);

                int slot = 0;
                while (slot < info->dpb_size && info->dpb[slot].decode_idx != ref.decode_idx) slot++;
                CHECK_(slot < info->dpb_size && info->dpb[slot].marking == UNDO264_REF_SHORT_TERM, "a reference is not in the DPB");
                if (r == 0 && slot < info->dpb_size) {
                    CHECK_(list ? info->dpb[slot].poc > pic->poc : info->dpb[slot].poc < pic->poc, "first reference of L%d", list);
                }
            }
        }
    }
    CHECK_(mb == NUM_MBS, "picture %ld: %d macroblocks in the slices", pic->decode_idx, mb);
}

static void check_macroblocks(const Undo264PictureInfo *info) {
    for (int mb = 0; mb < NUM_MBS; mb++) {
        int type = info->mb_type[mb];
        int slice_type = info->slices[info->slice_idx[mb]].type;
        bool inter = type >= UNDO264_MB_SKIP;
        CHECK_(type != UNDO264_MB_NONE && (!inter || slice_type != UNDO264_SLICE_I), "macroblock type %d", type);
        CHECK_(info->qp[mb] <= 51 && info->cbp[mb] <= 47 && info->transform_8x8[mb] <= 1, "QP, CBP or transform");
        CHECK_((info->intra_chroma_mode[mb] >= 0) == !inter, "intra chroma mode");
        if (type == UNDO264_MB_SKIP) CHECK_(info->cbp[mb] == 0, "CBP of a skipped macroblock");
        if (type == UNDO264_MB_I8x8) CHECK_(info->transform_8x8[mb], "transform of an I8x8 macroblock");

        int modes = type == UNDO264_MB_I4x4 ? 16 : type == UNDO264_MB_I8x8 ? 4 : type == UNDO264_MB_I16x16 ? 1 : 0;
        for (int i = 0; i < 16; i++) CHECK_((info->intra_modes[mb][i] >= 0) == (i < modes), "intra mode %d", i);

        for (int blk = 0; blk < 4; blk++) {
            CHECK_((info->sub_mb_type[mb][blk] >= 0) == (type == UNDO264_MB_8x8), "sub macroblock type");
            CHECK_((info->pred_lists[mb][blk] != 0) == inter, "lists of a block");
            for (int list = 0; list < 2; list++) {
                bool used = info->pred_lists[mb][blk] >> list & 1;
                int ref_idx = info->ref_idx[mb][list][blk];
                CHECK_(used ? ref_idx >= 0 && ref_idx < info->slices[info->slice_idx[mb]].num_ref_idx_active[list] : ref_idx == -1,
                    "ref_idx %d", ref_idx);
                CHECK_((undo264_block_ref(info, mb, list, blk).decode_idx >= 0) == used, "undo264_block_ref");
            }
        }
    }
}


/* ---- against the samples ------------------------------------------------- */

typedef struct { uint8_t luma[W * H]; } Luma;

/* what has to be compared once all the pictures are there, as the L1 references come out after the picture */
typedef struct { int cur, ref, list, x, y, mvx, mvy; } Copy;
static Copy   copies[NUM_FRAMES * NUM_MBS * 16];
static int    num_copies;
static Luma   lumas[NUM_FRAMES]; // by decode_idx

static void collect_copies(const Undo264Picture *pic, const Undo264PictureInfo *info) {
    for (int mb = 0; mb < NUM_MBS; mb++) {
        if (info->mb_type[mb] < UNDO264_MB_SKIP) continue;
        for (int b = 0; b < 16; b++) {
            int blk = b/8*2 + b%4/2;
            int lists = info->pred_lists[mb][blk];
            if (info->cbp[mb] >> blk & 1 || lists == 3) continue;
            int list = lists - 1;
            const int16_t *mv = info->mv[mb][list][b];
            int x = mb % (W/16) * 16 + b%4 * 4, y = mb / (W/16) * 16 + b/4 * 4;
            if (mv[0] & 3 || mv[1] & 3) continue;
            if (x + mv[0]/4 < 0 || x + mv[0]/4 + 4 > W || y + mv[1]/4 < 0 || y + mv[1]/4 + 4 > H) continue;
            copies[num_copies++] = (Copy) { (int)pic->decode_idx, undo264_block_ref(info, mb, list, blk).decode_idx, list,
                                            x, y, mv[0]/4, mv[1]/4 };
        }
    }
}

static void check_copies(void) {
    int moving[2] = {0}, older = 0;
    for (int i = 0; i < num_copies; i++) {
        const Copy *c = &copies[i];
        bool same = c->ref >= 0;
        for (int row = 0; row < 4 && same; row++) {
            same = !memcmp(lumas[c->cur].luma + (c->y + row) * W + c->x,
                           lumas[c->ref].luma + (c->y + c->mvy + row) * W + c->x + c->mvx, 4);
        }
        CHECK_(same, "picture %d, block (%d, %d): not the block (%+d, %+d) of picture %d", c->cur, c->x, c->y, c->mvx, c->mvy, c->ref);
        if (c->mvx || c->mvy) moving[c->list]++;
        if (c->ref != c->cur - 1) older++;
    }
    /* make sure that the stream has what this is meant to check */
    CHECK_(moving[0] > 20 && moving[1] > 5 && older > 20, "not enough blocks: %d, %d with a vector in L0, L1, %d with an older reference",
        moving[0], moving[1], older);
}


/* ---- whole stream -------------------------------------------------------- */

static void check_vui(const Undo264VUI *vui) {
    CHECK_(vui->present && vui->fps_num == 30000 && vui->fps_den == 1001, "frame rate: %lld/%lld", (long long)vui->fps_num, (long long)vui->fps_den);
    CHECK_(vui->aspect_ratio_idc == 255 && vui->sar_width == 123 && vui->sar_height == 100, "SAR: %d:%d", vui->sar_width, vui->sar_height);
    CHECK_(!vui->full_range && vui->matrix_coefficients == 1 && vui->colour_primaries == 1 && vui->transfer_characteristics == 1, "colours");
}

/* returns the hash of the frames. The info switch is turned on before the access unit info_from is decoded */
static uint64_t decode(bool deblock, int info_from, bool check) {
    Undo264Settings settings;
    undo264_default_settings(&settings);
    settings.deblock   = deblock;
    settings.dump_info = info_from == 0;
    Undo264Decoder *dec = undo264_alloc(&settings);
    CHECK_(undo264_get_picture_info(dec) == NULL, "info before the first picture");

    const uint8_t *end = stream + sizeof(stream);
    const uint8_t *nal = undo264_find_start_code(stream, end);
    uint64_t hash = FNV_INIT, info_hash = 0;
    const Undo264PictureInfo *held = NULL;
    int frames = 0, aus = 0, ret;
    do {
        /* first_mb_in_slice is 0, a single 1 bit, in the first slice of an access unit */
        if (nal < end && ((nal[0] & 31) == 1 || (nal[0] & 31) == 5) && nal[1] & 0x80 && aus++ == info_from) {
            undo264_set_dump_info(dec, true);
        }
        ret = undo264_decode_nal(dec, nal, end, &nal);
        if (ret == UNDO264_AGAIN) aus = -1000; // does not happen, every frame is fetched below
        if (ret == UNDO264_END) undo264_flush(dec);

        /* still there, although other pictures were decoded in the meantime */
        if (held) CHECK_(undo264_get_picture_info(dec) == held && hash_info(held) == info_hash, "the info changed while its picture is held");

        Undo264FrameInfo frame;
        while (undo264_get_next_frame_info(dec, &frame) == UNDO264_OK) {
            check_vui(&frame.vui);
            Undo264Picture pic;
            CHECK_(undo264_get_frame(dec, &pic) == UNDO264_OK, "get_frame");
            hash = hash_picture(hash, &pic);
            frames++;

            const Undo264PictureInfo *info = held = undo264_get_picture_info(dec);
            bool expected = pic.decode_idx >= info_from;
            CHECK_((info != NULL) == expected && frame.has_dump == expected, "picture %ld: info %s", pic.decode_idx, info ? "present" : "missing");
            CHECK_((undo264_get_picture_dump(dec, NULL) != NULL) == expected, "picture %ld: dump", pic.decode_idx);
            if (!info) continue;
            info_hash = hash_info(info);

            if (check && pic.decode_idx < NUM_FRAMES) {
                check_parameter_sets(info);
                check_vui(&info->sps[0].vui);
                check_slices(&pic, info);
                check_macroblocks(info);
                collect_copies(&pic, info);
                for (int y = 0; y < H; y++) memcpy(lumas[pic.decode_idx].luma + y * W, pic.planes[0] + y * pic.stride_y, W);
            }
        }
    } while (ret == UNDO264_OK);

    CHECK_(ret == UNDO264_END, "%s", undo264_error_message(dec));
    CHECK_(frames == NUM_FRAMES, "%d frames", frames);
    undo264_reset(dec);
    CHECK_(undo264_get_picture_info(dec) == NULL, "info after a reset");
    undo264_free(&dec);
    return hash;
}

int main(void) {
    /* also a regression test: mb_qp_delta used to be misparsed in the first macroblock of the slices but the first */
    CHECK_(decode(true, NUM_FRAMES + 1, false) == STREAM_HASH, "the frames are not those of FFmpeg");
    CHECK_(decode(true, 0, false) == STREAM_HASH, "recording the info changes the frames");
    CHECK_(decode(true, 5, false) == STREAM_HASH, "turning the switch on changes the frames");

    decode(false, 0, true);
    check_copies();

    CHECK_(undo264_get_picture_info(NULL) == NULL, "NULL decoder");
    if (!failures) printf("picture_info_test: all checks passed (%d blocks compared with their reference)\n", num_copies);
    return failures;
}
