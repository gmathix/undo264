#ifndef VIEWER_STREAM_H
#define VIEWER_STREAM_H

/* An Annex B file in memory, with the position of its access units and of its parameter sets.
 *
 * The decoder outputs one frame per access unit, and an IDR picture outputs everything that comes before it. The access
 * units are thus numbered like the frames, except that inside of a group that starts with an IDR picture, the former are
 * in decoding order and the latter in output order. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Stream {
    uint8_t *data;
    size_t size;

    size_t *aus;             // offset of the first NAL unit of each access unit
    int num_aus;

    int *syncs;              // access units the decoding can start from: the IDR pictures, and always the first one
    int num_syncs;

    size_t *param_sets;      // offsets of the SPS, PPS and subset SPS
    int num_param_sets;

    bool multiview;          // MVC: there are non-base views
} Stream ;

/* on failure, nothing has to be closed and error tells why */
bool stream_open(Stream *s, const char *path, char *error, size_t error_size);
void stream_close(Stream *s);

/* the last sync at or before an access unit */
int stream_sync_before(const Stream *s, int au);
/* the first sync after an access unit, num_aus if there is none */
int stream_sync_after(const Stream *s, int au);
/* the access unit a NAL unit belongs to */
int stream_au_at(const Stream *s, size_t offset);

#endif // VIEWER_STREAM_H
