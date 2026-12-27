#include "stream.h"

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "undo264.h"


enum {
    NAL_SLICE      = 1,
    NAL_IDR_SLICE  = 5,
    NAL_SEI        = 6,
    NAL_SPS        = 7,
    NAL_PPS        = 8,
    NAL_AUD        = 9,
    NAL_PREFIX     = 14,
    NAL_SUBSET_SPS = 15,
    NAL_RESERVED18 = 18,
    NAL_SLICE_EXT  = 20,
};


/* makes room for one more item. The capacities are the powers of two, so it does not have to be stored */
static bool grow(void **items, int count, size_t item_size) {
    if (count & (count - 1)) return true;
    void *grown = SDL_realloc(*items, (count ? (size_t)count * 2 : 1) * item_size);
    if (grown) *items = grown;
    return grown != NULL;
}

/* NAL units that start a new access unit when they come after a slice (7.4.1.2.3) */
static bool opens_access_unit(int nal_type) {
    return (nal_type >= NAL_SEI && nal_type <= NAL_AUD) || (nal_type >= NAL_PREFIX && nal_type <= NAL_RESERVED18);
}

static bool index_stream(Stream *s) {
    const uint8_t *end = s->data + s->size;
    const uint8_t *opening = NULL;  // first NAL unit since the last slice

    for (const uint8_t *nal = undo264_find_start_code(s->data, end); nal < end; nal = undo264_find_start_code(nal, end)) {
        const int    type   = nal[0] & 0x1f;
        const size_t offset = nal - s->data;

        if (type == NAL_SPS || type == NAL_PPS || type == NAL_SUBSET_SPS) {
            if (!grow((void **)&s->param_sets, s->num_param_sets, sizeof(*s->param_sets))) return false;
            s->param_sets[s->num_param_sets++] = offset;
        }

        if (opens_access_unit(type)) {
            if (!opening) opening = nal;
            continue;
        }

        /* the first slice of a base view picture: first_mb_in_slice is 0, which is coded with a single bit set to 1 */
        if ((type == NAL_SLICE || type == NAL_IDR_SLICE) && nal + 1 < end && (nal[1] & 0x80)) {
            if (type == NAL_IDR_SLICE || s->num_aus == 0) {
                if (!grow((void **)&s->syncs, s->num_syncs, sizeof(*s->syncs))) return false;
                s->syncs[s->num_syncs++] = s->num_aus;
            }
            if (!grow((void **)&s->aus, s->num_aus, sizeof(*s->aus))) return false;
            s->aus[s->num_aus++] = opening ? (size_t)(opening - s->data) : offset;
        }
        opening = NULL;

        /* svc_extension_flag comes first: the other extension that uses these NAL units is not MVC */
        if (type == NAL_SLICE_EXT && nal + 1 < end && !(nal[1] & 0x80)) s->multiview = true;
    }
    return true;
}


bool stream_open(Stream *s, const char *path, char *error, size_t error_size) {
    *s = (Stream) { 0 };

    s->data = SDL_LoadFile(path, &s->size);
    if (!s->data) {
        snprintf(error, error_size, "%s", SDL_GetError());
        return false;
    }

    if (s->size >= 8 && !memcmp(s->data + 4, "ftyp", 4)) {
        snprintf(error, error_size, "mp4 files are not supported yet, only raw H.264 streams (Annex B)");
    } else if (!index_stream(s)) {
        snprintf(error, error_size, "out of memory");
    } else if (s->num_aus == 0) {
        snprintf(error, error_size, "there is no H.264 picture in this file");
    } else {
        return true;
    }
    stream_close(s);
    return false;
}

void stream_close(Stream *s) {
    SDL_free(s->data);
    SDL_free(s->aus);
    SDL_free(s->syncs);
    SDL_free(s->param_sets);
    *s = (Stream) { 0 };
}


/* number of syncs at or before an access unit */
static int count_syncs(const Stream *s, int au) {
    int low = 0, high = s->num_syncs;
    while (low < high) {
        const int mid = low + (high - low) / 2;
        if (s->syncs[mid] <= au) low = mid + 1;
        else                     high = mid;
    }
    return low;
}

int stream_sync_before(const Stream *s, int au) {
    const int n = count_syncs(s, au);
    return n > 0 ? s->syncs[n - 1] : 0;
}

int stream_sync_after(const Stream *s, int au) {
    const int n = count_syncs(s, au);
    return n < s->num_syncs ? s->syncs[n] : s->num_aus;
}

int stream_au_at(const Stream *s, size_t offset) {
    int low = 0, high = s->num_aus;
    while (low < high) {
        const int mid = low + (high - low) / 2;
        if (s->aus[mid] <= offset) low = mid + 1;
        else                       high = mid;
    }
    return low > 0 ? low - 1 : 0;
}
