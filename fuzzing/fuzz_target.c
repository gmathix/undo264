//
// Created by gmathix on 10/21/26.
//


#include <stddef.h>
#include <stdint.h>

#include "undo264_internal.h"

extern int LLVMFuzzerTestOneInput(const uint8_t *Data, size_t Size) {
    Undo264Settings settings = {
        .all_views = true,
        .dump_info = false,
        .simd = UNDO264_SIMD_ALL,
        .deblock = true
    };
    Undo264Decoder *dec = undo264_alloc(&settings);

    const uint8_t *nal = undo264_find_start_code(Data, Data + Size);
    for (;;) {
        int ret = undo264_decode_nal(dec, nal, Data + Size, &nal);
        if (ret == UNDO264_END) undo264_flush(dec);
        else if (ret != UNDO264_OK && ret != UNDO264_AGAIN) break;

        Undo264FrameInfo info;
        while (undo264_get_next_frame_info(dec, &info) == UNDO264_OK) {
            for (int v = 0; v < info.num_views; v++) {
                Undo264Picture pic;
                undo264_get_frame(dec, &pic);
            }
        }
        if (ret == UNDO264_END) break;
    }

    undo264_free(&dec);

    return 0;  // Non-zero return values are reserved for future use.
}
