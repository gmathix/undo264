//
// see mvc.h
//

#include "mvc.h"

#include "error.h"
#include "log.h"
#include "ps.h"
#include "util/expgolomb.h"


MvcState *mvc_alloc(Undo264Context *ctx) {
    MvcState *mvc = calloc_check(1, sizeof(MvcState), ctx);
    mvc->dpbs[0] = ctx->dpb;
    return mvc;
}

void mvc_free(Undo264Context *ctx) {
    MvcState *mvc = ctx->mvc;
    if (!mvc) return;

    for (int i = 1; i < MAX_MVC_VIEWS; i++) {
        if (mvc->dpbs[i]) {
            dpb_free(mvc->dpbs[i]);
            mvc->dpbs[i] = NULL;
        }
    }
    ctx->dpb = mvc->dpbs[0];
    free(mvc);
    ctx->mvc = NULL;
}

void mvc_switch_view(Undo264Context *ctx, int view_idx) {
    MvcState *mvc = ctx->mvc;
    if (view_idx == mvc->cur_view_idx && ctx->dpb == mvc->dpbs[view_idx]) return;

    mvc->max_lt_idx[mvc->cur_view_idx] = ctx->maxLongTermFrameIdx;
    LOG_DEBUG(ctx, "view %d -> view %d", mvc->cur_view_idx, view_idx);
    mvc->cur_view_idx = view_idx;
    ctx->dpb = mvc->dpbs[view_idx];
    ctx->maxLongTermFrameIdx = mvc->max_lt_idx[view_idx];
}

void mvc_set_base_dpb(Undo264Context *ctx, DPB *dpb) {
    ctx->mvc->dpbs[0] = dpb;
    ctx->dpb = dpb;
    ctx->mvc->cur_view_idx = 0;
}

void mvc_reset_views(Undo264Context *ctx) {
    MvcState *mvc = ctx->mvc;
    mvc_switch_view(ctx, 0);
    for (int i = 1; i < MAX_MVC_VIEWS; i++) {
        if (mvc->dpbs[i]) {
            dpb_flush(mvc->dpbs[i]);
            dpb_free(mvc->dpbs[i]);
            mvc->dpbs[i] = NULL;
        }
        mvc->max_lt_idx[i] = 0;
    }
    mvc->au_count = 0;
    mvc->au_started = false;
    mvc->au_num_pics = 0;
}

void mvc_flush_all(Undo264Context *ctx) {
    MvcState *mvc = ctx->mvc;
    for (int i = 0; i < MAX_MVC_VIEWS; i++) {
        if (mvc->dpbs[i]) dpb_flush(mvc->dpbs[i]);
    }
    /* the access unit is over */
    mvc->au_count = 0;
    mvc->au_started = false;
    mvc->au_num_pics = 0;
}

void mvc_reset_decoding(Undo264Context *ctx) {
    MvcState *mvc = ctx->mvc;
    mvc_switch_view(ctx, 0);

    DPB *dpbs[MAX_MVC_VIEWS];
    memcpy(dpbs, mvc->dpbs, sizeof(dpbs));
    memset(mvc, 0, sizeof(*mvc));
    memcpy(mvc->dpbs, dpbs, sizeof(dpbs));

    for (int i = 0; i < MAX_MVC_VIEWS; i++) {
        if (mvc->dpbs[i]) dpb_reset(mvc->dpbs[i]);
    }
}

void mvc_on_prefix_nal(Undo264Context *ctx, const NalUnit *nal) {
    /* a prefix NAL unit with svc_extension_flag = 1 belongs to SVC, not to us */
    ctx->mvc->prefix_valid = nal->mvc.valid;
    if (nal->mvc.valid) ctx->mvc->prefix = nal->mvc;
}


/* all the views have to have the dimensions of the base view: pictures come from one pool, and the output of the views
 * has the cropping of the base view */
static void check_view_sps(Undo264Context *ctx, const SPS *view) {
    const SPS *base = ctx->ps->sps;
    DEC_CHECK(ctx,
        view->pic_width_in_mbs == base->pic_width_in_mbs &&
        view->pic_height_in_map_units == base->pic_height_in_map_units &&
        view->chroma_format_idc == base->chroma_format_idc &&
        view->bit_depth_luma_minus8 == base->bit_depth_luma_minus8 &&
        view->bit_depth_chroma_minus8 == base->bit_depth_chroma_minus8 &&
        view->crop_left_offset == base->crop_left_offset && view->crop_right_offset == base->crop_right_offset &&
        view->crop_top_offset == base->crop_top_offset && view->crop_bottom_offset == base->crop_bottom_offset,
        UNDO264_ERR_UNSUPPORTED, "a non-base view has other dimensions than the base view");
}

bool mvc_select_ext_slice(Undo264Context *ctx, const NalUnit *nal) {
    MvcState *mvc = ctx->mvc;
    ParamSets *ps = ctx->ps;
    BitReader *br = ctx->br;

    if (!nal->mvc.valid || !mvc->au_started || !ctx->pic_pool_initialized) {
        LOG_DEBUG(ctx, "coded slice extension ignored: %s", nal->mvc.valid ? "no base view component before it" : "not a MVC one");
        return false;
    }

    /* first_mb_in_slice, slice_type, pic_parameter_set_id: the PPS gives the subset SPS, which gives the view */
    read_ue(br);
    read_ue(br);
    unsigned pps_id = read_ue(br);
    bitreader_init(br, nal_payload(nal), nal_payload_size(nal));

    if (pps_id >= MAX_PPS_COUNT || !ps->pps_list[pps_id]) {
        LOG_WARN(ctx, "coded slice extension ignored: no PPS %u", pps_id);
        return false;
    }
    unsigned sps_id = ps->pps_list[pps_id]->sps_id;
    if (sps_id >= MAX_SPS_COUNT || !ps->subset_sps_list[sps_id]) {
        LOG_WARN(ctx, "coded slice extension ignored: no supported subset SPS %u", sps_id);
        return false;
    }
    SubsetSPS *ssps = ps->subset_sps_list[sps_id];

    int view_idx = -1;
    for (unsigned i = 1; i < ssps->mvc.num_views; i++) {
        if (ssps->mvc.view_id[i] == nal->mvc.view_id) { view_idx = (int)i; break; }
    }
    if (view_idx < 0) {
        LOG_WARN(ctx, "coded slice extension ignored: view_id %u is not in subset SPS %u", nal->mvc.view_id, sps_id);
        return false;
    }

    if (!mvc->dpbs[view_idx]) {
        check_view_sps(ctx, &ssps->sps);

        DPB *dpb = make_dpb(ctx);
        dpb->view_idx = view_idx;
        dpb->pic_id_base = view_idx * 32; // local ids go up to slots_size+1 <= 18
        dpb_init(dpb, &ssps->sps);
        LOG_INFO(ctx, "view %d (view_id %u): first slice, DPB of %d frames", view_idx, nal->mvc.view_id, dpb->slots_size - 1);
        pic_pool_grow(ctx->pool, dpb->slots_size + 1, &ssps->sps, ctx);
        mvc->dpbs[view_idx] = dpb;
    }

    mvc_switch_view(ctx, view_idx);
    return true;
}

void mvc_begin_picture(Undo264Context *ctx, Picture *pic, const NalUnit *nal) {
    MvcState *mvc = ctx->mvc;
    pic->view_idx = mvc->cur_view_idx;

    if (nal->type == NAL_CODED_SLICE_EXTENSION) {
        pic->view_id         = nal->mvc.view_id;
        pic->anchor_pic_flag = nal->mvc.anchor_pic_flag;
        pic->inter_view_flag = nal->mvc.inter_view_flag;
    } else {
        /* base view: the prefix NAL unit, if there is one, has the MVC information that its slice header lacks.
         * Without it inter_view_flag is inferred to be 1 (G.7.4.1.1) */
        pic->view_id         = mvc->prefix_valid ? mvc->prefix.view_id : 0;
        pic->anchor_pic_flag = mvc->prefix_valid ? mvc->prefix.anchor_pic_flag : false;
        pic->inter_view_flag = mvc->prefix_valid ? mvc->prefix.inter_view_flag : true;

        mvc->au_count = 0;
        mvc->au_started = true;

        mvc->au_num_pics = 0;
        mvc->au_idx++;
        mvc->au_dump_info = ctx->settings.dump_info;
    }
    pic->au_idx = mvc->au_idx;
    pic->au_num_views = 0; // known once the picture is decoded, see mvc_end_picture()
    picture_set_dump_info(pic, mvc->au_dump_info, ctx);
}

void mvc_end_picture(Undo264Context *ctx, Picture *pic) {
    MvcState *mvc = ctx->mvc;
    if (pic->inter_view_flag && mvc->au_count < MAX_MVC_VIEWS) {
        mvc->au[mvc->au_count].pic = pic;
        mvc->au[mvc->au_count].view_idx = pic->view_idx;
        mvc->au_count++;
    }

    /* every picture of the access unit learns how many views it has so far. The number is final by the time the
     * output queue reads it: a picture is output either when a later picture of its view is stored (so its access
     * unit is over, store_picture() bumps before the stored picture gets into the DPB), or by a flush, which only
     * happens between access units (new SPS, end of the stream).
     * For the same reason all the pictures of the current access unit are still in their DPB here, none of them
     * went back to the pool */
    if (mvc->au_num_pics < MAX_MVC_VIEWS) {
        mvc->au_pics[mvc->au_num_pics++] = pic;
    }
    for (int i = 0; i < mvc->au_num_pics; i++) {
        mvc->au_pics[i]->au_num_views = mvc->au_num_pics;
    }
}

void mvc_build_inter_view_refs(Undo264Context *ctx, const NalUnit *nal, const SubsetSPS *ssps) {
    MvcState *mvc = ctx->mvc;
    DPB *dpb = ctx->dpb;
    const SPSMvcExt *ext = &ssps->mvc;
    int view_idx = dpb->view_idx;

    /* anchor view components use other references than non-anchor ones (G.8.2.1) */
    bool anchor = nal->mvc.anchor_pic_flag;

    for (int list = 0; list < 2; list++) {
        int num_refs = anchor ? ext->num_anchor_refs[view_idx][list] : ext->num_non_anchor_refs[view_idx][list];
        const uint16_t *ref_view_ids = anchor ? ext->anchor_ref[view_idx][list] : ext->non_anchor_ref[view_idx][list];

        /* the entries keep the positions they have in the subset SPS, because that is what picViewIdxLX of
         * G.8.2.2.3 indexes. An entry is NULL when its view component is not there (an incomplete access unit)
         * or is not an inter-view reference (inter_view_flag = 0): the spec says such a reference "may not
         * exist" when the lists are initialized, it is only skipped there */
        for (int j = 0; j < num_refs; j++) {
            /* the view order index of the reference view, to find it among the view components decoded so far */
            int ref_idx = -1;
            for (unsigned k = 0; k < ext->num_views; k++) {
                if (ext->view_id[k] == ref_view_ids[j]) { ref_idx = (int)k; break; }
            }

            dpb->iv_refs[list][j] = NULL;
            for (int a = 0; a < mvc->au_count && ref_idx >= 0; a++) {
                if (mvc->au[a].view_idx == ref_idx && mvc->au[a].view_idx < view_idx) {
                    dpb->iv_refs[list][j] = mvc->au[a].pic;
                    break;
                }
            }
        }
        dpb->num_iv_refs[list] = num_refs;

        if (num_refs && LOG_ENABLED(ctx, UNDO264_LOG_DEBUG)) {
            LogLine line = {0};
            for (int j = 0; j < num_refs; j++) {
                log_line_add(&line, " %u%s", ref_view_ids[j], dpb->iv_refs[list][j] ? "" : " (missing)");
            }
            LOG_DEBUG(ctx, "  %s inter-view references L%d, by view_id:%s", anchor ? "anchor" : "non-anchor", list, line.text);
        }
    }
}
