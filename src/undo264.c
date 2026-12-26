//
// Created by gmathix on 3/20/26.
//



#include "util/dump_info.h"

#include "undo264_internal.h"
#include "../include/undo264.h"

#include "annexb.h"
#include "dequant.h"
#include "loopfilter.h"
#include "dpb.h"
#include "mvc.h"
#include "mb.h"
#include "ps.h"
#include "dsp_init.h"
#include "tests/profiler.h"
#include "util/bitreader.h"



#include "cavlc.h"
#include "cabac.h"
#include "picture.h"

#include "util/mbutil.h"


#include <fcntl.h>

#include <sys/stat.h>

#include "error.h"

#ifdef UNIX
#include <unistd.h>
#include <sys/mman.h>
#endif

#ifdef WIN32
#include <Windows.h>
#endif

#define CABAC 1
#include "slice.c"
#undef CABAC
#define CABAC 0
#include "slice.c"
#undef CABAC



const int debugging             = 0;
const int frame_debug           = -1;
const int frame_num_debug       = -1;
const int poc_debug             = -1;
const int mb_debug              = -1;
const int nb_frames_before_stop = -1;






void *calloc_check(size_t nb, size_t size, Undo264Context *ctx) {
    void *p = calloc(nb, size);
    DEC_CHECK(ctx, p, UNDO_ERR_INTERNAL, "calloc failed");
    return p;
}




Undo264Context *undo264_context_make(void) {
    Undo264Context *ctx = calloc(1, sizeof(Undo264Context));
    if (!ctx) {
        perror("calloc");
        return NULL;
    }

    ctx->out_path = "output.yuv";
    ctx->info_out_path = "h264_info.json";

    ctx->cli_options = calloc_check(1, sizeof(CLIOptions), ctx);

    ctx->cli_options->dump_monochrome = false;
    ctx->cli_options->dump_info       = false;

    ctx->cli_options->deblock         = true;
    ctx->cli_options->dump_frames     = true;
    ctx->cli_options->use_simd        = true;
    ctx->cli_options->use_sse         = true;
    ctx->cli_options->use_avx2        = true;

    ctx->err = (DecError) {0};



    return ctx;
}

void decoder_init(Undo264Context *ctx) {
    /* structs initialization */

    CabacContext *cactx = make_cabac_ctx(ctx);
    ctx->cabac = cactx;

    CavlcContext *cavlc = make_cavlc(ctx);
    ctx->cavlc = cavlc;
    cavlc_init(ctx, cavlc);

    DSPContext *dsp_context = calloc_check(1, sizeof(DSPContext), ctx);
    ctx->dsp = dsp_context;
    dsp_init(ctx);

    BitReader *br = calloc_check(1, sizeof(BitReader), ctx);
    br->err       = &ctx->err;
    br->err_jmp   = &ctx->err_jmp;
    br->jmp_armed = true;
    ctx->br       = br;
    ctx->global_bit_offset = 0;

    ParamSets *ps = calloc_check(1, sizeof(ParamSets), ctx);
    ctx->ps = ps;

    ctx->current_slice = slice_alloc(ctx);

    ctx->dpb = make_dpb(ctx);
    ctx->mvc = mvc_alloc(ctx);

    ctx->prf = calloc_check(1, sizeof(Profiler), ctx);
    profiler_init(ctx->prf);

    ctx->pool = calloc_check(1, sizeof(PicturePool), ctx);
    ctx->pic_pool_initialized = false;

    ctx->scratchMb = calloc_check(1, sizeof(Macroblock), ctx);
    ctx->currMb = calloc_check(1, sizeof(Macroblock), ctx);
    ctx->prevQPY = 0;

    ctx->next_nal_unit = calloc_check(1, sizeof(NalUnit), ctx);

    ctx->nal_br = calloc_check(1, sizeof(BitReader), ctx);



    ctx->levelScale4x4 = calloc_check(6, sizeof( int16_t[52][4][4] ), ctx);
    ctx->levelScale8x8 = calloc_check(2, sizeof( int16_t[52][8][8] ), ctx);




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
}




// yes this now does not to belong to nal.c anymore because a NALcoholic deleted that file
int dispatch_nal_unit(NalUnit *nal_unit, Undo264Context *ctx) {

    bitreader_init(ctx->br, nal_payload(nal_unit), nal_payload_size(nal_unit));

    /* MVC NAL units. Without all_views only the base view is decoded, which is what a decoder that does not know
     * about them has to do: they are ignored (they must NOT go through the slice path as base view slices) */
    if (nal_unit->type == NAL_PREFIX) {
        if (ctx->cli_options->all_views) mvc_on_prefix_nal(ctx, nal_unit);
        return 0;
    }
    if (nal_unit->type == NAL_CODED_SLICE_EXTENSION) {
        if (!ctx->cli_options->all_views || !mvc_select_ext_slice(ctx, nal_unit)) return 0;
    }

    switch (nal_unit->type) {
        case NAL_SEI: return 0;
        case NAL_SPS:
            decode_sps(ctx); ctx->global_bit_offset += bitreader_bits_consumed(ctx->br);
            int num_mbs = ctx->ps->sps->pic_height_in_map_units * ctx->ps->sps->pic_width_in_mbs;
            if (!ctx->pic_pool_initialized || num_mbs != ctx->num_mbs) {
                mvc_reset_views(ctx); // also makes the base view current
                if (ctx->dpb->initialized) {
                    dpb_flush(ctx->dpb);
                    dpb_free(ctx->dpb);
                    ctx->dpb = make_dpb(ctx);
                    mvc_set_base_dpb(ctx, ctx->dpb);
                }
                dpb_init(ctx->dpb, ctx->ps->sps);

                pic_pool_init(ctx->pool, ctx);
                ctx->pic_pool_initialized = true;
            }

            if (ctx->cli_options->dump_info) {
                write_sps_json(ctx->ps->sps, ctx);
            }

            return 0;
        case NAL_PPS: {
            decode_pps(ctx);
            ctx->global_bit_offset += bitreader_bits_consumed(ctx->br);

            if (ctx->cli_options->dump_info) {
                write_pps_json(ctx->ps->pps, ctx);
            }

            return 0;
        }


        case NAL_CODED_SLICE_OF_NON_IDR_PICTURE:
        case NAL_CODED_SLICE_OF_IDR_PICTURE:
        case NAL_CODED_SLICE_DATA_PARTITION_A:
        case NAL_CODED_SLICE_DATA_PARTITION_B:
        case NAL_CODED_SLICE_DATA_PARTITION_C:
        case NAL_CODED_SLICE_OF_AUX_CODED_PICTURE:
        case NAL_CODED_SLICE_EXTENSION: {

            profiler_start_frame(ctx->prf);



            read_curr_slice_header(nal_unit, ctx);
            SliceHeader *sh = ctx->curr_pic->sh;

            /* the info dump, and the viewer that reads it, only know about the base view: the dump is the same
             * whether the other views are decoded or not (see dec_idx). TODO MVC: the views in the info dump */
            if (ctx->cli_options->dump_info && ctx->dpb->view_idx == 0) {
                write_dpb_status_json(ctx->dpb, ctx->curr_pic->json_payload);
                write_slice_header_json(sh, ctx->curr_pic->json_payload);
            }


            if (sh->pps->cabac_flag) {
                decode_slice_cabac(sh, ctx);
            } else {
                decode_slice_cavlc(sh, ctx);
            }

            Slice *slice = ctx->current_slice;
            if (ctx->cli_options->deblock && sh->disable_deblocking_filter_idc != 1) {
                deblock_slice(ctx->curr_pic, sh, ctx);
            }


            #ifdef VERBOSE_LOG
                printf("done slice %lu %s(frame_num %d, pic %lu)\n\n",
                    ctx->prf->total_frames, slice->p_pic->sh->idr_pic_flag ? "(IDR) " : "", sh->frame_num, ctx->prf->total_frames);
            #endif
            if (ctx->prf->total_frames % 100 == 0 && ctx->prf->total_frames > 0) {
                printf("Progress: finished picture #%lu\n", ctx->prf->total_frames);
            }

            if (slice->num_mbs + (int)sh->first_mb == slice->p_pic->num_mbs ||
                slice->num_mbs + (int)sh->first_mb == slice->p_pic->num_mbs+1) { // end of picture

                store_picture(ctx->dpb, ctx->curr_pic);
                mvc_end_picture(ctx, ctx->curr_pic);
                profiler_end_frame(ctx->prf);
            }





            ctx->global_bit_offset += bitreader_bits_consumed(ctx->br);
            return 0;
        }

        case NAL_SUBSET_SPS:
            /* parsed and kept for the non-base views. It does not change the active SPS, and does not (re)initialize the DPB or the picture pool */
            decode_subset_sps(ctx);
            ctx->global_bit_offset += bitreader_bits_consumed(ctx->br);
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


int decoder_run(Undo264Context *ctx) {
    if (!ctx->initialized) return UNDO_ERR_INTERNAL;

    ctx->err.code = UNDO_OK;
    ctx->err.msg[0] = '\0';

    if (setjmp(ctx->err_jmp) == 0) {
        ctx->jmp_armed = 1;

        /* decode stream */
        bitreader_init(ctx->nal_br, ctx->data, ctx->data_size);

        if (ctx->cli_options->dump_info) {
            write_info_header_json(ctx);
        }

        https://www.youtube.com/watch?v=RrESvSRNpeo
        {
            memset(ctx->next_nal_unit, 0, sizeof(NalUnit));

            find_next_nal_unit(ctx->nal_br, ctx);
            if (ctx->next_nal_unit->data) {
                dispatch_nal_unit(ctx->next_nal_unit, ctx);

                free((uint8_t*)ctx->next_nal_unit->data);
                ctx->next_nal_unit->data = NULL;

                if (bitreader_bits_remaining(ctx->nal_br) > 8 && ctx->prf->total_frames <= (size_t)nb_frames_before_stop) {
                    goto https;
                }
            }
        }

        mvc_flush_all(ctx);
        fflush(ctx->out_file);


        ctx->jmp_armed = 0;
        return UNDO_OK;
    }

    // error path: we arrive here after longjmp
    ctx->jmp_armed = 0;
    ctx->failed = 1;
    mvc_flush_all(ctx);

    return ctx->err.code;
}

const char *decoder_error_msg(const Undo264Context *ctx) {
    return ctx->err.msg;
}

void decoder_free_metadata(Undo264Context *ctx) {
    free(ctx->mb_metadata);
    free(ctx->total_coeffs);
}

/* caller's job to make sure metadata gets free beforehand */
void decoder_alloc_metadata(Undo264Context *ctx) {

    ctx->num_mbs = (int32_t)ctx->ps->sps->pic_width_in_mbs * (int32_t)ctx->ps->sps->pic_height_in_map_units;

    ctx->mb_metadata = calloc_check(ctx->num_mbs, sizeof( MacroblockMetadata), ctx);
    ctx->total_coeffs = calloc_check(ctx->num_mbs, sizeof( uint8_t [24]), ctx);


    ctx->mb_metadata_initialized = true;
}

void decoder_free(Undo264Context *ctx) {
    /* the DPBs go first, they give the pictures they still hold back to the pool. mvc_free() frees the DPBs
     * of the non-base views and makes ctx->dpb the base view one again, whatever view was being decoded */
    mvc_free(ctx);
    dpb_free(ctx->dpb);

    decoder_free_metadata(ctx);
    pic_pool_free(ctx->pool);
    free_cabac_ctx(ctx->cabac);
    free_cavlc_ctx(ctx->cavlc);

    #ifdef UNIX
        if (ctx->data_is_mapped)
            munmap((void*)ctx->data, ctx->data_size);
    #endif

    #ifdef WIN32
        UnmapViewOfFile(ctx->lpBasePtr);
        CloseHandle(ctx->hMap);
        CloseHandle(ctx->hFile);
    #endif

    free(ctx->br);
    free(ctx->prf);
    free(ctx->dsp);


    ps_uninit(ctx->ps);
    free(ctx->ps);

    free(ctx->levelScale4x4);
    free(ctx->levelScale8x8);

    free(ctx->current_slice);

    free(ctx->currMb);
    free(ctx->scratchMb);

    if (ctx->next_nal_unit->data)
        free((uint8_t*)ctx->next_nal_unit->data);
    free(ctx->next_nal_unit);
    free(ctx->nal_br);


    if (ctx->cli_options->dump_frames && ctx->out_file)
        fclose(ctx->out_file);
    for (int i = 1; i < MAX_MVC_VIEWS; i++) {
        if (ctx->view_out_files[i]) fclose(ctx->view_out_files[i]);
    }

    free(ctx->cli_options);

    free(ctx);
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