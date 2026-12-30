//
// Created by gmathix on 4/1/26.
//

#ifndef H264_VLC_H
#define H264_VLC_H



#include "global.h"
#include "util/bitreader.h"


typedef struct VLCEntry {
    uint8_t symbol;
    uint8_t length;
} VLCEntry ;

/* two lookup tables so that the common codes stay in a few cache lines.
 * the first one is read with the first 8 bits of the code at most.
 * the second one is for the longer codes: they start with zeros, which makes them small enough numbers to be
 * the index themselves */
typedef struct VLCTable {
    int       first_bits; // index of 'first'
    int       max_bits;   // index of 'second', and length of the longest code
    VLCEntry *first;
    VLCEntry *second;     // NULL if no code is longer than first_bits
} VLCTable ;


typedef struct MultiVLC {
    VLCTable *tables;
    int num_tables;
} MultiVLC;


struct Undo264Context;


void init_multi_vlc(MultiVLC *mv, int num, struct Undo264Context *ctx);
void build_vlc(VLCTable *vlc, const uint16_t *lengths, const uint16_t *codes, int size, struct Undo264Context *ctx);
void free_multi_vlc(MultiVLC *mv);


static always_inline int read_vlc(const VLCTable *vlc, BitReader *br) {
    const uint32_t bits = bitreader_next32(br);

    VLCEntry e = vlc->first[bits >> (32 - vlc->first_bits)];
    if (e.length > vlc->first_bits) e = vlc->second[bits >> (32 - vlc->max_bits)];
    bitreader_skip_bits(br, e.length);
    return e.symbol;
}



#endif //H264_VLC_H