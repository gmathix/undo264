//
// MVC (Annex G, H in editions up to 2021): decoding of the non-base views.
//
// A MVC stream is a base view, which is a plain AVC stream, plus other views whose slices are NAL units of type 20
// (coded slice extension). The slices of all the views that show the same instant form an access unit, and a view
// component (one view of an access unit) can be predicted from the ones that were decoded before it in its access
// unit: those are the inter-view references, added to the reference picture lists next to the temporal references.
//
// Each view has its own DPB (frame_num, POC, reference marking and output order are all per view), and the decoding
// code keeps using ctx->dpb: it is switched to the DPB of the view that a slice belongs to before the slice is parsed.
//

#ifndef H264_MVC_H
#define H264_MVC_H

#include "global.h"
#include "dpb.h"
#include "picture.h"

typedef struct MvcState {
    /* indexed by view order index (ViewIdx): the position of the view in the view_id[] of the subset SPS,
     * 0 being the base view. DPBs of non-base views are created when their first slice shows up. */
    DPB *dpbs[MAX_MVC_VIEWS];
    int  max_lt_idx[MAX_MVC_VIEWS];   // ctx->maxLongTermFrameIdx of the views that are not the current one
    int  cur_view_idx;

    /* pictures of each view that started decoding, the dec_idx of the next one. Not in the DPBs, which are recreated
     * when the resolution changes: dec_idx names a picture in the info dump, it has to be unique in the whole stream */
    size_t pictures_decoded[MAX_MVC_VIEWS];

    /* view components of the current access unit that can be used for inter-view prediction (inter_view_flag),
     * in decoding order. An access unit starts with the base view component. */
    struct { Picture *pic; int view_idx; } au[MAX_MVC_VIEWS];
    int  au_count;
    bool au_started;

    /* all the view components of the current access unit that were decoded, whatever their inter_view_flag, in
     * decoding order, and the number of the access unit (incremented by each base view picture, so non-MVC streams
     * have one per picture). Gives the au_idx / au_num_views of the pictures, see picture.h */
    Picture *au_pics[MAX_MVC_VIEWS];
    int      au_num_pics;
    size_t   au_idx;
    bool     au_dump_info; // the dump switch when the access unit started, all its views follow it

    /* nal_unit_header_mvc_extension() of the last prefix NAL unit, which applies to the next base view slice */
    NalMvcExt prefix;
    bool      prefix_valid;
} MvcState ;


MvcState *mvc_alloc(Undo264Context *ctx);
void mvc_free(Undo264Context *ctx);        // frees what is not the base DPB, which belongs to ctx

/* ctx->dpb becomes the DPB of the view, and the per-view state of the context follows */
void mvc_switch_view(Undo264Context *ctx, int view_idx);

/* the base view DPB was (re)created */
void mvc_set_base_dpb(Undo264Context *ctx, DPB *dpb);

/* the sequence changes: nothing of the non-base views can be kept */
void mvc_reset_views(Undo264Context *ctx);

/* outputs every picture of every view, the stream ends */
void mvc_flush_all(Undo264Context *ctx);

/* drops the pictures of all the views and everything about the access units, keeps the DPBs (undo264_reset) */
void mvc_reset_decoding(Undo264Context *ctx);

/* NAL unit type 14 */
void mvc_on_prefix_nal(Undo264Context *ctx, const NalUnit *nal);

/* NAL unit type 20: finds out which view the slice belongs to, makes it the current view (creating its DPB if
 * it is the first slice of that view) and returns true; or returns false if the slice can not be decoded and has
 * to be ignored: no subset SPS (e.g. a profile that undo264 does not decode), a view that is not in the subset SPS,
 * or no base view picture to attach it to. The payload of the NAL unit must be at the start of ctx->br. */
bool mvc_select_ext_slice(Undo264Context *ctx, const NalUnit *nal);

/* start of the first slice of a picture: base view pictures start access units */
void mvc_begin_picture(Undo264Context *ctx, Picture *pic, const NalUnit *nal);

/* end of a picture, once it is stored in the DPB */
void mvc_end_picture(Undo264Context *ctx, Picture *pic);

/* G.8.2.1: finds the inter-view references of a slice of a non-base view, in the DPB of the current view */
void mvc_build_inter_view_refs(Undo264Context *ctx, const NalUnit *nal, const SubsetSPS *ssps);

#endif // H264_MVC_H