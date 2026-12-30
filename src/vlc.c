//
// Created by gmathix on 4/1/26.
//


#include "vlc.h"

#include "undo264_internal.h"



#define MAX_FIRST_BITS 8


void init_multi_vlc(MultiVLC *mv, int num, Undo264Context *ctx) {
    mv->tables = calloc_check(num, sizeof(VLCTable), ctx);
    mv->num_tables = num;
}


static void fill_entries(VLCEntry *table, int bits, int code, int length, int symbol) {
    int shift = bits - length;
    for (int i = code << shift; i < (code + 1) << shift; i++) {
        table[i] = (VLCEntry) {
            .symbol = (uint8_t)symbol,
            .length = (uint8_t)length
        };
    }
}

void build_vlc(VLCTable *vlc, const uint16_t *lengths, const uint16_t *codes, int size, Undo264Context *ctx) {
    vlc->max_bits = 0;
    for (int sym = 0; sym < size; sym++) {
        if (lengths[sym] > vlc->max_bits) vlc->max_bits = lengths[sym];
    }
    vlc->first_bits = vlc->max_bits < MAX_FIRST_BITS ? vlc->max_bits : MAX_FIRST_BITS;
    vlc->first = calloc_check(1u << vlc->first_bits, sizeof(VLCEntry), ctx);

    int second_size = 0;
    for (int sym = 0; sym < size; sym++) {
        if (lengths[sym] <= vlc->first_bits) continue;
        int prefix = codes[sym] >> (lengths[sym] - vlc->first_bits);
        int end    = (prefix + 1) << (vlc->max_bits - vlc->first_bits);
        if (end > second_size) second_size = end;
        vlc->first[prefix].length = (uint8_t)lengths[sym]; // more than first_bits: go to the second table
    }
    if (second_size > 0) vlc->second = calloc_check(second_size, sizeof(VLCEntry), ctx);

    for (int sym = 0; sym < size; sym++) {
        if (lengths[sym] == 0) continue;
        if (lengths[sym] <= vlc->first_bits) fill_entries(vlc->first,  vlc->first_bits, codes[sym], lengths[sym], sym);
        else                                 fill_entries(vlc->second, vlc->max_bits,   codes[sym], lengths[sym], sym);
    }
}


void free_multi_vlc(MultiVLC *mv) {
    for (int i = 0; i < mv->num_tables; i++) {
        free(mv->tables[i].first);
        free(mv->tables[i].second);
    }
    free(mv->tables);
}
