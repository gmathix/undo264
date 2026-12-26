//
// Created by gmathix on 3/17/26.
//

#ifndef H264_ANNEXB_H
#define H264_ANNEXB_H


#include "util/bitreader.h"

struct Undo264Context;
int     count_nals     (const uint8_t *buf, size_t size);
void    fill_nal_units (const uint8_t *buf, size_t size, NalUnit *p_nalArray, int maxNals, struct Undo264Context *ctx);
uint8_t *nal_to_rbsp   (const uint8_t *buf, size_t size, size_t *p_rbspSize, struct Undo264Context *ctx);
void    process_curr_nal_payload(BitReader *br, struct Undo264Context *ctx);

#define NAL_HEADER_EXT_SIZE 3

void nal_parse_header_extension(NalUnit *nal);

#endif //H264_ANNEXB_H