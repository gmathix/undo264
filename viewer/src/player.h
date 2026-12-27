#ifndef VIEWER_PLAYER_H
#define VIEWER_PLAYER_H

/* Plays a file with undo264: decoding thread, cache of decoded frames, position and clock. It knows nothing about the
 * window nor about how the frames are drawn.
 *
 * The only thing that is asked to the player is a position. The decoding thread looks at it, and does what it takes to
 * have this frame and the next ones in the cache: decode on, or start again from an IDR picture. Playing, stepping and
 * seeking only move the position.
 *
 * Every function is called from the same thread, the one of the window. None of them waits for the decoder. */

#include <stdbool.h>
#include <stddef.h>

#include "undo264.h"

typedef struct Player Player;

typedef struct PlayerOptions {
    bool all_views;          // MVC: decode the non-base views too, see player_set_all_views()
    size_t cache_size;       // memory for the decoded frames in bytes, 0 for the default (512 MB)
} PlayerOptions ;

/* a decoded frame. The planes are copies: it does not depend on the decoder */
typedef struct Frame {
    /* position in the stream, in output order, from 0. In a damaged stream, the frames that come after a lost one and
     * before the next IDR picture can have a number that is too low */
    int number;
    Undo264FrameInfo info;                     // its output_idx counts from the last seek, use number
    Undo264Picture   views[UNDO264_MAX_VIEWS]; // info.num_views of them, base view first
    const Undo264PictureInfo *picture_info[UNDO264_MAX_VIEWS];  // of each view, how it was coded

    /* Every decode_idx, of the views and of the references in their picture_info, counts from the start of the stream.
     * player_find_frame() gives the frame it belongs to. The DPB of the IDR pictures is empty */

    unsigned serial;                           // different for every frame a player decodes, even with the same number

    /* for player.c */
    bool     all_views;                        // it has every view that the stream has for it
    int      refs;
    size_t   size, capacity;
    uint8_t *data;                             // the picture_info, then the samples
} Frame ;

typedef struct PlayerStatus {
    int    position;         // number of the current frame
    int    num_frames;
    bool   multiview;        // the stream has non-base views
    bool   ready;            // the current frame is decoded
    bool   failed;           // no frame at all can be decoded, error tells why
    int    decoding;         // when it is not ready: the frame the decoder is at
    int    buffered;         // every frame from the current one to this one is decoded
    bool   playing;
    double speed;            // that was asked for: 1 is the normal one
    double fps;              // frame rate at speed 1
    double stream_fps;       // the one the stream gives, 0 if it does not
    double fps_override;     // 0 if there is none
    double shown_fps;        // frames that were really played per second, 0 if it is not known yet
    char   error[256];       // last decoding error, "" if there was none
} PlayerStatus ;

typedef enum PlayerSeek {
    PLAYER_SEEK_EXACT,
    PLAYER_SEEK_FAST,        // while a slider moves: an IDR picture if the frame itself would take too long to decode
} PlayerSeek ;


/* options can be NULL. Returns NULL if the file can not be played, and error tells why */
Player *player_open(const char *path, const PlayerOptions *options, char *error, size_t error_size);

/* the frames must have been released. *player can be NULL and is set to NULL */
void player_close(Player **player);

void player_set_playing(Player *p, bool playing);   // from the start again if the last frame is shown
void player_seek(Player *p, int number, PlayerSeek mode);
void player_step(Player *p, int delta);             // pauses, and moves by delta frames
void player_set_speed(Player *p, double speed);
void player_set_fps(Player *p, double fps);         // instead of the frame rate of the stream. 0 to go back to it

/* MVC: whether the frames have all their views, or only the base one, which is twice as fast to decode or more.
 * When it is turned on, the frames have to be decoded again: the current one stops being ready. When it is turned off,
 * frames can go on having all their views for some time */
void player_set_all_views(Player *p, bool all_views);

/* the number of the frame that has a given picture, -1 if it did not come out of the decoder yet. The pictures that a frame is
 * predicted from are decoded before it, but some of them come out after it */
int player_find_frame(Player *p, Undo264PictureRef picture);

/* frames to have in the cache besides those around the position, at most PLAYER_MAX_KEPT of them, instead of the ones of the last
 * call. They are decoded if they have to, after the ones that are about to be shown */
enum { PLAYER_MAX_KEPT = 4 };
void player_keep_frames(Player *p, const int *numbers, int count);

/* moves the position when it is playing. elapsed is the time since the last call, in seconds */
void player_update(Player *p, double elapsed);

void player_get_status(Player *p, PlayerStatus *status);

/* the current frame, NULL if it is not decoded yet. Its content does not change, and it must be released */
const Frame *player_acquire_frame(Player *p);
const Frame *player_acquire_frame_at(Player *p, int number);  // any other one
void player_release_frame(Player *p, const Frame *frame);

#endif // VIEWER_PLAYER_H
