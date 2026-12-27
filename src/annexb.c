//
// Created by gmathix on 3/17/26.
//


#include "annexb.h"

#include "undo264_internal.h"
#include "global.h"
#include "util/expgolomb.h"


#include "util/formulas.h"



const char *nal_type_to_string(int type) {
    switch (type) {
        case NAL_CODED_SLICE_OF_NON_IDR_PICTURE:   return "non-IDR slice";
        case NAL_CODED_SLICE_DATA_PARTITION_A:     return "slice data partition A";
        case NAL_CODED_SLICE_DATA_PARTITION_B:     return "slice data partition B";
        case NAL_CODED_SLICE_DATA_PARTITION_C:     return "slice data partition C";
        case NAL_CODED_SLICE_OF_IDR_PICTURE:       return "IDR slice";
        case NAL_SEI:                              return "SEI";
        case NAL_SPS:                              return "SPS";
        case NAL_PPS:                              return "PPS";
        case NAL_AUD:                              return "access unit delimiter";
        case NAL_EOSEQ:                            return "end of sequence";
        case NAL_EOSTREAM:                         return "end of stream";
        case NAL_FILLER_DATA:                      return "filler data";
        case NAL_SPS_EXTENSION:                    return "SPS extension";
        case NAL_PREFIX:                           return "prefix";
        case NAL_SUBSET_SPS:                       return "subset SPS";
        case NAL_CODED_SLICE_OF_AUX_CODED_PICTURE: return "auxiliary slice";
        case NAL_CODED_SLICE_EXTENSION:            return "coded slice extension";
        default:                                   return "reserved or unspecified";
    }
}


/* Parses the NAL unit header extension, if the NAL unit type has one.
 * Must be called once nal->data/size/type are set, data being the RBSP (emulation prevention bytes
 * already removed, which matters: the extension bytes are subject to emulation prevention like the rest).
 *
 * Types 14 (prefix NAL unit) and 20 (coded slice extension) carry a 1-bit svc_extension_flag followed by
 * either nal_unit_header_svc_extension() (flag = 1, SVC, not supported) or nal_unit_header_mvc_extension()
 * (flag = 0), each 3 bytes long:
 *
 *   svc_extension_flag  u(1)
 *   non_idr_flag        u(1)
 *   priority_id         u(6)
 *   view_id             u(10)
 *   temporal_id         u(3)
 *   anchor_pic_flag     u(1)
 *   inter_view_flag     u(1)
 *   reserved_one_bit    u(1)
 *
 * Type 21 (3D-AVC / MVCD) has its own extension and is out of scope, so it is treated as an unknown NAL unit.
 */
void nal_parse_header_extension(NalUnit *nal) {
    nal->ext_size = 0;
    nal->svc_extension_flag = false;
    nal->mvc = (NalMvcExt) {0};

    if (nal->type != NAL_PREFIX && nal->type != NAL_CODED_SLICE_EXTENSION)
        return;

    if (nal->data == NULL || nal->size < NAL_HEADER_EXT_SIZE) {
        nal->ext_size = (uint8_t) (nal->data ? nal->size : 0);
        return;
    }
    nal->ext_size = NAL_HEADER_EXT_SIZE;

    const uint8_t *b = nal->data;
    BitReader br;
    bitreader_init(&br, b, NAL_HEADER_EXT_SIZE);

    nal->svc_extension_flag = bitreader_read_bits(&br, 1) & 1;
    if (nal->svc_extension_flag == 1)
        return; // nal_unit_header_svc_extension(), layout is different, mvc stays invalid

    nal->mvc.non_idr_flag    = read_u(&br, 1);
    nal->mvc.priority_id     = read_u(&br, 6);
    nal->mvc.view_id         = read_u(&br, 10);
    nal->mvc.temporal_id     = read_u(&br, 3);
    nal->mvc.anchor_pic_flag = read_u(&br, 1);
    nal->mvc.inter_view_flag = read_u(&br, 1);
    nal->mvc.valid           = true;
}



/* count start codes to find number of nal units */
int count_nals(const uint8_t *buf, size_t size) {
    int count = 0;

    for (size_t i = 0; i + 3 < size; i++) {
        // 00 00 01
        if (buf[i] == 0 && buf[i+1] == 0 && buf[i+2] == 1) {
            count++;
        }

        // 00 00 00 01
        else if (buf[i] == 0 && buf[i+1] == 0 && buf[i+2] == 0 && buf[i+3] == 1){
            count++;
            i += 2;
        }
    }

    return count;
}


/*
 * Finds the end of the NAL unit starting at the position the BitReader is at,
 * supposedly the start of the NAL header byte.
 * Then, converts it to RBSP NAL data and fills the NAL header information.
 */
void process_curr_nal_payload(BitReader *br, Undo264Context *ctx) {
    NalUnit *nal = ctx->next_nal_unit;

    size_t size = 0;
    while ((br->byte_pos + (br->cache_pos >> 3)) <  br->size && // reach end of buffer
          ((br->byte_pos + (br->cache_pos >> 3)) + 3 >= br->size || bitreader_peek_bits(br,24) != 1) && // find next 00 00 01 start code
          ((br->byte_pos + (br->cache_pos >> 3)) + 4 >= br->size || bitreader_peek_bits(br,32) != 1)) { // find next 00 00 00 01 start code
        size++;
        bitreader_skip_bits(br, 8);
    }
    if (br->byte_pos + (br->cache_pos >> 3) < br->size)
        nal->next_start_code = br->data + size;
    else
        nal->next_start_code = NULL;


    bitreader_rewind(br, size * 8);

    uint8_t header = bitreader_peek_bits(br, 8);
    size_t rbsp_size = 0;
    nal->data = nal_to_rbsp(
        br->data + (br->byte_pos + (br->cache_pos >> 3)) + 1, // remove header byte from payload
        size ? size-1 : 0, &rbsp_size, ctx); // size is 0 between two start codes in a row

    nal->size = rbsp_size;
    nal->ref_idc = (header >> 5) & 0x03;
    nal->type = header & 0x1F;
    nal_parse_header_extension(nal);

    // bitreader_skip_bits(br, _min((br->size - br->byte_pos) * 8, size * 8));
    br->byte_pos += size + (br->cache_pos >> 3);
    br->cache_pos = 0;
    bitreader_refill(br);
}

uint8_t *nal_to_rbsp(const uint8_t *buf, size_t size, size_t *rbsp_size, Undo264Context *ctx) {
    if (size > ctx->nal_payload_size) {
        free(ctx->nal_payload);
        ctx->nal_payload = calloc_check(size, sizeof(uint8_t), ctx);
        ctx->nal_payload_size = size;
    }
    uint8_t *rbsp = ctx->nal_payload;
    size_t j = 0;

    for (size_t i = 0; i < size; i++) {
        if (i+2 < size && buf[i] == 0x00 && buf[i+1] == 0x00 && buf[i+2] == 0x03) { // skip emulation prevention byte
            rbsp[j++] = 0x00;
            rbsp[j++] = 0x00;
            i += 2;
            continue;
        }

        rbsp[j] = buf[i];
        j++;
    }
    *rbsp_size = j;



    return rbsp;
}