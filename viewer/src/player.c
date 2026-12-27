#include "player.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "stream.h"


/* frames decoded ahead of the position. The output of the decoder is bursty: nothing comes out while the DPB fills again
 * after an IDR picture, up to 16 frames */
#define FRAMES_AHEAD 24

/* below this number of frames ahead, the playback slows down in proportion. With a decoder that is too slow, it settles
 * at the speed of the decoder instead of stopping at each IDR picture */
#define FRAMES_LOW 12

#define DEFAULT_CACHE_SIZE ((size_t)512 << 20)
#define MIN_CACHED_FRAMES (2*FRAMES_AHEAD + 4)
#define MAX_CACHED_FRAMES 1024
#define MAX_POOLED_FRAMES 4

/* PLAYER_SEEK_FAST goes to the frame itself if it takes decoding at most this number of frames */
#define FAST_SEEK_FRAMES 16

/* when the stream does not have a frame rate, or a nonsensical one. FFmpeg has the same default */
#define DEFAULT_FPS 25.0
#define MIN_FPS 1.0
#define MAX_FPS 300.0

/* a longer time between two updates (the window was being moved ...) does not make the playback jump */
#define MAX_ELAPSED 0.25

#define SHOWN_FPS_PERIOD 0.5


struct Player {
    Stream stream;
    size_t cache_size;

    /* only used by the decoding thread */
    Undo264Decoder *dec;
    bool dec_all_views;            // what it was opened for. all_views is what is wanted
    const uint8_t *nal;            // next NAL unit to decode
    bool draining;                 // no more NAL unit to decode before the next seek, only frames to fetch
    int  run_end;                  // when draining: the frames up to this one will not come out

    /* shared, under the mutex */
    SDL_Thread    *thread;
    SDL_Mutex     *mutex;
    SDL_Condition *wake;           // there may be something to decode
    bool quit;

    bool all_views;
    unsigned serial;               // of the last frame

    int  position;
    bool decoding;                 // the decoder is somewhere in the stream, and next is where. Written by its thread
    int  next;                     // number of the next frame it gives

    Frame **frames;                // the cache, by frame number. NULL for the frames that are not in it
    bool   *absent;                // frames that can not be decoded
    Frame  *cached[MAX_CACHED_FRAMES + 1];  // the same ones, in no particular order
    int     num_cached;
    Frame  *pool[MAX_POOLED_FRAMES];        // unused, to not allocate megabytes for every frame
    int     num_pooled;

    bool   playing;
    double speed;
    double phase;                  // time since the position moved, in frames
    double stream_fps, fps_override;
    double shown_time, shown_fps;
    int    shown_frames;
    char   error[256];
};


/* ---------------------------------------------------------------------------------------------------------------
 * Frames
 * --------------------------------------------------------------------------------------------------------------- */

static void free_frame(Frame *f) {
    if (!f) return;
    free(f->samples);
    free(f);
}

static void unref_frame(Player *p, Frame *f) {
    if (--f->refs > 0) return;
    if (p->num_pooled < MAX_POOLED_FRAMES) p->pool[p->num_pooled++] = f;
    else                                   free_frame(f);
}

/* a frame with room for size bytes of samples, that belongs to the caller. NULL if out of memory */
static Frame *alloc_frame(Player *p, size_t size) {
    SDL_LockMutex(p->mutex);
    Frame *f = p->num_pooled > 0 ? p->pool[--p->num_pooled] : NULL;
    SDL_UnlockMutex(p->mutex);

    if (!f && !(f = calloc(1, sizeof(*f)))) return NULL;
    if (f->size != size) {
        free(f->samples);
        f->samples = malloc(size);
        f->size    = size;
    }
    if (!f->samples) {
        free_frame(f);
        return NULL;
    }
    f->refs = 1;
    return f;
}

static size_t picture_size(const Undo264Picture *pic) {
    return (size_t)pic->width_y * pic->height_y + 2 * (size_t)pic->width_c * pic->height_c;
}

/* copies the samples to dst without padding, and makes the picture point to them. Returns the end of the copy */
static uint8_t *move_picture(Undo264Picture *pic, uint8_t *dst) {
    for (int c = 0; c < 3; c++) {
        const uint8_t *src = pic->planes[c];
        const int stride   = c == 0 ? pic->stride_y : pic->stride_c;
        const int width    = c == 0 ? pic->width_y  : pic->width_c;
        const int height   = c == 0 ? pic->height_y : pic->height_c;

        pic->planes[c] = dst;
        for (int y = 0; y < height; y++, dst += width) {
            memcpy(dst, src + (ptrdiff_t)y * stride, width);
        }
    }
    pic->stride_y = pic->width_y;
    pic->stride_c = pic->width_c;
    return dst;
}


/* ---------------------------------------------------------------------------------------------------------------
 * Cache. The mutex is locked
 * --------------------------------------------------------------------------------------------------------------- */

static int cache_capacity(const Player *p, size_t frame_size) {
    const size_t frames = p->cache_size / frame_size;
    return frames < MIN_CACHED_FRAMES ? MIN_CACHED_FRAMES : frames > MAX_CACHED_FRAMES ? MAX_CACHED_FRAMES : (int)frames;
}

/* i is an index in p->cached */
static void cache_evict(Player *p, int i) {
    Frame *evicted = p->cached[i];
    p->cached[i] = p->cached[--p->num_cached];
    p->frames[evicted->number] = NULL;
    unref_frame(p, evicted);
}

/* takes over the reference of the caller */
static void cache_insert(Player *p, Frame *frame) {
    p->frames[frame->number] = frame;
    p->cached[p->num_cached++] = frame;

    /* The furthest frames from the position go first. The ones that are about to be shown never do, as the capacity is
     * more than twice their number */
    const int capacity = cache_capacity(p, frame->size);
    while (p->num_cached > capacity) {
        int furthest = 0;
        for (int i = 1; i < p->num_cached; i++) {
            if (abs(p->cached[i]->number - p->position) > abs(p->cached[furthest]->number - p->position)) furthest = i;
        }
        cache_evict(p, furthest);
    }
}

/* the closest frame after a given one (direction = 1) or before it (-1) that is not known to be absent, -1 if there is none */
static int next_present(const Player *p, int number, int direction) {
    for (int n = number + direction; n >= 0 && n < p->stream.num_aus; n += direction) {
        if (!p->absent[n]) return n;
    }
    return -1;
}

static void set_position(Player *p, int number) {
    if (p->absent[number]) {
        int n = next_present(p, number, 1);
        if (n < 0) n = next_present(p, number, -1);
        if (n >= 0) number = n;
    }
    p->position = number;
    SDL_SignalCondition(p->wake);
}

static void mark_absent(Player *p, int first, int end) {
    for (int n = first; n < end; n++) {
        if (!p->frames[n]) p->absent[n] = true;
    }
    set_position(p, p->position);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Decoding thread
 * --------------------------------------------------------------------------------------------------------------- */

/* the frame the decoder has to go to, -1 if there is nothing to do. The mutex is locked */
static int decoding_goal(const Player *p) {
    int n = p->position;
    for (int ahead = 0; n < p->stream.num_aus && ahead <= FRAMES_AHEAD; n++) {
        if (p->absent[n]) continue;
        if (!p->frames[n]) return n;
        ahead++;
    }
    /* They are all there. When some of them were already in the cache, the decoder can be behind: it has to catch up
     * before the end of the cached ones */
    return n < p->stream.num_aus && p->decoding && p->next < n ? n : -1;
}

/* can the decoder get to a frame by going on? If not, or if there is a sync on the way, it has to jump. The mutex is
 * locked */
static bool can_decode_on(const Player *p, int goal) {
    const int sync = stream_sync_before(&p->stream, goal);
    if (p->all_views && !p->dec_all_views) return false;
    if (!p->all_views && p->dec_all_views && p->next == sync) return false;  // the time to change without losing anything
    return p->decoding && p->next <= goal && p->stream.aus[sync] <= (size_t)(p->nal - p->stream.data);
}

static Undo264Decoder *open_decoder(bool all_views) {
    Undo264Settings settings;
    undo264_default_settings(&settings);
    settings.all_views = all_views;
    return undo264_alloc(&settings);
}

/* the views to decode are chosen when a decoder is opened */
static void change_views(Player *p, bool all_views) {
    Undo264Decoder *dec = open_decoder(all_views);
    if (dec) {
        undo264_free(&p->dec);
        p->dec = dec;
    }
    SDL_LockMutex(p->mutex);
    if (dec) {
        p->dec_all_views = all_views;
    } else {
        p->all_views = p->dec_all_views;
        snprintf(p->error, sizeof(p->error), "out of memory");
    }
    SDL_UnlockMutex(p->mutex);
}

static void jump_to_sync(Player *p, int sync, bool all_views) {
    const uint8_t *end = p->stream.data + p->stream.size;
    if (all_views != p->dec_all_views) change_views(p, all_views);
    undo264_reset(p->dec);

    /* The parameter sets the decoder knows can be missing, or come from later in the stream: send all those that precede.
     * An error is not one yet, as it may be in a parameter set that is not used */
    for (int i = 0; i < p->stream.num_param_sets && p->stream.param_sets[i] < p->stream.aus[sync]; i++) {
        const uint8_t *next;
        const int ret = undo264_decode_nal(p->dec, p->stream.data + p->stream.param_sets[i], end, &next);
        if (ret != UNDO264_OK) undo264_reset(p->dec);
    }

    p->nal = p->stream.data + p->stream.aus[sync];
    p->draining = false;

    SDL_LockMutex(p->mutex);
    p->decoding = true;
    p->next = sync;
    SDL_UnlockMutex(p->mutex);
}

/* gets the frame that the decoder has ready, and puts it in the cache if it is close enough to the position */
static void take_frame(Player *p, const Undo264FrameInfo *info) {
    const int number = p->next;
    Undo264Picture views[UNDO264_MAX_VIEWS];
    size_t size = 0;
    for (int v = 0; v < info->num_views; v++) {
        undo264_get_frame(p->dec, &views[v]);
        size += picture_size(&views[v]);
    }

    SDL_LockMutex(p->mutex);
    const bool wanted = number < p->stream.num_aus && !p->frames[number]
                     && p->position - number < cache_capacity(p, size) - FRAMES_AHEAD - 1;
    SDL_UnlockMutex(p->mutex);

    Frame *frame = wanted ? alloc_frame(p, size) : NULL;
    if (frame) {
        frame->number = number;
        frame->info   = *info;
        frame->all_views = p->dec_all_views;
        uint8_t *dst  = frame->samples;
        for (int v = 0; v < info->num_views; v++) {
            frame->views[v] = views[v];
            dst = move_picture(&frame->views[v], dst);
        }
    }

    SDL_LockMutex(p->mutex);
    p->next++;
    if (p->all_views && !p->dec_all_views) {
        if (frame) unref_frame(p, frame);  // it has just become useless
    } else if (frame) {
        frame->serial = ++p->serial;
        p->absent[number] = false;
        cache_insert(p, frame);
    } else if (wanted) {
        snprintf(p->error, sizeof(p->error), "frame %d: out of memory", number);
        mark_absent(p, number, number + 1);
    }
    SDL_UnlockMutex(p->mutex);
}

/* fetches one frame or decodes one NAL unit, so that a seek does not have to wait for more than that */
static void decode_step(Player *p) {
    Undo264FrameInfo info;
    if (undo264_get_next_frame_info(p->dec, &info) == UNDO264_OK) {
        take_frame(p, &info);
        return;
    }

    if (p->draining) {
        SDL_LockMutex(p->mutex);
        /* the frames that are lost with all the views may not be without them, and the other way round */
        if (p->all_views == p->dec_all_views) mark_absent(p, p->next, p->run_end);
        p->decoding = false;
        SDL_UnlockMutex(p->mutex);
        return;
    }

    const uint8_t *nal = p->nal;
    const int ret = undo264_decode_nal(p->dec, nal, p->stream.data + p->stream.size, &p->nal);
    if (ret == UNDO264_OK || ret == UNDO264_AGAIN) return;

    /* the end of the stream, or an error: nothing more can be decoded before the next sync. The pictures that were decoded
     * before it are still good */
    p->run_end = p->stream.num_aus;
    if (ret != UNDO264_END) {
        const int au = stream_au_at(&p->stream, nal - p->stream.data);
        p->run_end = stream_sync_after(&p->stream, au);

        SDL_LockMutex(p->mutex);
        if (p->all_views == p->dec_all_views) {
            snprintf(p->error, sizeof(p->error), "access unit %d: %s", au, undo264_error_message(p->dec));
        }
        SDL_UnlockMutex(p->mutex);
    }
    undo264_flush(p->dec);
    p->draining = true;
}

static int decoding_thread(void *arg) {
    Player *p = arg;

    SDL_LockMutex(p->mutex);
    while (!p->quit) {
        const int goal = decoding_goal(p);
        if (goal < 0) {
            SDL_WaitCondition(p->wake, p->mutex);
            continue;
        }
        const bool decode_on = can_decode_on(p, goal);
        const bool all_views = p->all_views;
        SDL_UnlockMutex(p->mutex);

        if (decode_on) decode_step(p);
        else           jump_to_sync(p, stream_sync_before(&p->stream, goal), all_views);

        SDL_LockMutex(p->mutex);
    }
    SDL_UnlockMutex(p->mutex);
    return 0;
}


/* ---------------------------------------------------------------------------------------------------------------
 * Opening
 * --------------------------------------------------------------------------------------------------------------- */

Player *player_open(const char *path, const PlayerOptions *options, char *error, size_t error_size) {
    Player *p = calloc(1, sizeof(*p));
    if (!p) {
        snprintf(error, error_size, "out of memory");
        return NULL;
    }
    if (!stream_open(&p->stream, path, error, error_size)) {
        free(p);
        return NULL;
    }

    p->cache_size = options && options->cache_size ? options->cache_size : DEFAULT_CACHE_SIZE;
    p->speed  = 1;
    p->all_views = p->dec_all_views = options && options->all_views;
    p->dec    = open_decoder(p->all_views);
    p->frames = calloc(p->stream.num_aus, sizeof(*p->frames));
    p->absent = calloc(p->stream.num_aus, sizeof(*p->absent));
    p->mutex  = SDL_CreateMutex();
    p->wake   = SDL_CreateCondition();
    if (p->dec && p->frames && p->absent && p->mutex && p->wake) {
        p->thread = SDL_CreateThread(decoding_thread, "decoder", p);
    }
    if (!p->thread) {
        snprintf(error, error_size, "could not start the decoder");
        player_close(&p);
    }
    return p;
}

void player_close(Player **player) {
    Player *p = *player;
    if (!p) return;
    *player = NULL;

    if (p->thread) {
        SDL_LockMutex(p->mutex);
        p->quit = true;
        SDL_SignalCondition(p->wake);
        SDL_UnlockMutex(p->mutex);
        SDL_WaitThread(p->thread, NULL);
    }
    for (int i = 0; i < p->num_cached; i++) free_frame(p->cached[i]);
    for (int i = 0; i < p->num_pooled; i++) free_frame(p->pool[i]);
    undo264_free(&p->dec);
    SDL_DestroyCondition(p->wake);
    SDL_DestroyMutex(p->mutex);
    stream_close(&p->stream);
    free(p->frames);
    free(p->absent);
    free(p);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Position and clock
 * --------------------------------------------------------------------------------------------------------------- */

static void restart_clock(Player *p) {
    p->phase = 0;
    p->shown_time = p->shown_fps = 0;
    p->shown_frames = 0;
}

void player_set_playing(Player *p, bool playing) {
    SDL_LockMutex(p->mutex);
    if (playing && next_present(p, p->position, 1) < 0) set_position(p, 0);
    p->playing = playing;
    restart_clock(p);
    SDL_UnlockMutex(p->mutex);
}

void player_seek(Player *p, int number, PlayerSeek mode) {
    SDL_LockMutex(p->mutex);
    if (number >= p->stream.num_aus) number = p->stream.num_aus - 1;
    if (number < 0) number = 0;
    if (mode == PLAYER_SEEK_FAST && !p->frames[number]) {
        const int sync = stream_sync_before(&p->stream, number);
        if (number - sync > FAST_SEEK_FRAMES) number = sync;
    }
    set_position(p, number);
    restart_clock(p);
    SDL_UnlockMutex(p->mutex);
}

void player_step(Player *p, int delta) {
    SDL_LockMutex(p->mutex);
    const int direction = delta < 0 ? -1 : 1;
    int number = p->position;
    for (int i = 0; i < abs(delta); i++) {
        const int n = next_present(p, number, direction);
        if (n < 0) break;
        number = n;
    }
    p->playing = false;
    set_position(p, number);
    restart_clock(p);
    SDL_UnlockMutex(p->mutex);
}

void player_set_speed(Player *p, double speed) {
    SDL_LockMutex(p->mutex);
    p->speed = speed;
    restart_clock(p);
    SDL_UnlockMutex(p->mutex);
}

void player_set_fps(Player *p, double fps) {
    SDL_LockMutex(p->mutex);
    p->fps_override = fps;
    restart_clock(p);
    SDL_UnlockMutex(p->mutex);
}

void player_set_all_views(Player *p, bool all_views) {
    SDL_LockMutex(p->mutex);
    if (p->stream.multiview && all_views != p->all_views) {
        p->all_views = all_views;
        if (all_views) {
            for (int i = p->num_cached - 1; i >= 0; i--) {
                if (!p->cached[i]->all_views) cache_evict(p, i);
            }
        }
        memset(p->absent, 0, p->stream.num_aus * sizeof(*p->absent));
        p->error[0] = '\0';
        restart_clock(p);
        SDL_SignalCondition(p->wake);
    }
    SDL_UnlockMutex(p->mutex);
}


static double current_fps(const Player *p) {
    return p->fps_override > 0 ? p->fps_override : p->stream_fps > 0 ? p->stream_fps : DEFAULT_FPS;
}

/* 1, or less when there are not enough decoded frames ahead */
static double slowdown(const Player *p) {
    int ahead = 0;
    for (int n = p->position + 1; n < p->stream.num_aus && ahead < FRAMES_LOW; n++) {
        if (p->frames[n])       ahead++;
        else if (!p->absent[n]) return (double)ahead / FRAMES_LOW;
    }
    return 1;
}

static void advance(Player *p, double elapsed) {
    p->phase += elapsed * current_fps(p) * p->speed * slowdown(p);
    p->shown_time += elapsed;

    /* the margin is for the sums that should be 1, such as two refreshes of a 60 Hz screen at 30 fps */
    while (p->phase >= 1 - 1e-6) {
        const int n = next_present(p, p->position, 1);
        if (n < 0) {
            p->playing = false;
            break;
        }
        if (!p->frames[n]) {
            p->phase = 1; // late: it is shown as soon as it is there
            break;
        }
        set_position(p, n);
        p->phase -= 1;
        p->shown_frames++;
    }

    if (p->shown_time >= SHOWN_FPS_PERIOD) {
        p->shown_fps    = p->shown_frames / p->shown_time;
        p->shown_time   = 0;
        p->shown_frames = 0;
    }
}

void player_update(Player *p, double elapsed) {
    SDL_LockMutex(p->mutex);
    const Frame *current = p->frames[p->position];
    if (current) {
        const Undo264VUI *vui = &current->info.vui;
        const double fps = (double)vui->fps_num / (double)vui->fps_den;
        p->stream_fps = fps >= MIN_FPS && fps <= MAX_FPS ? fps : 0;
        if (p->playing) advance(p, elapsed < MAX_ELAPSED ? elapsed : MAX_ELAPSED);
    }
    SDL_UnlockMutex(p->mutex);
}


void player_get_status(Player *p, PlayerStatus *status) {
    SDL_LockMutex(p->mutex);
    *status = (PlayerStatus) {
        .position     = p->position,
        .num_frames   = p->stream.num_aus,
        .multiview    = p->stream.multiview,
        .ready        = p->frames[p->position] != NULL,
        .failed       = p->absent[p->position],  // the position only stays on an absent frame if there is no other
        .decoding     = p->next,
        .buffered     = p->position,
        .playing      = p->playing,
        .speed        = p->speed,
        .fps          = current_fps(p),
        .stream_fps   = p->stream_fps,
        .fps_override = p->fps_override,
        .shown_fps    = p->shown_fps,
    };
    while (status->buffered + 1 < p->stream.num_aus
           && (p->frames[status->buffered + 1] || p->absent[status->buffered + 1])) {
        status->buffered++;
    }
    memcpy(status->error, p->error, sizeof(p->error));
    SDL_UnlockMutex(p->mutex);
}

const Frame *player_acquire_frame(Player *p) {
    SDL_LockMutex(p->mutex);
    Frame *frame = p->frames[p->position];
    if (frame) frame->refs++;
    SDL_UnlockMutex(p->mutex);
    return frame;
}

void player_release_frame(Player *p, const Frame *frame) {
    if (!frame) return;
    SDL_LockMutex(p->mutex);
    unref_frame(p, (Frame *)frame);
    SDL_UnlockMutex(p->mutex);
}
