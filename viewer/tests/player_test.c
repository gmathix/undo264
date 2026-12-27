/*
 * Test of the player and of the colour conversion, without a window: whatever the way to a frame (playing, stepping,
 * seeking), it must be the one that a plain decoding of the stream gives, with the same picture info.
 *
 * player_test                 on small streams: copies of the one of picture_info_test, and of a MVC one
 * player_test <file> [views]  on a file, with all its views if there is a second argument
 *
 * Exit code is the number of failed checks.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "undo264.h"
#include "colour.h"
#include "player.h"
#include "picture_info_stream.h"
#include "mvc_stream.h"

#define COPIES 10
#define COPY_FRAMES 12
#define TIMEOUT_MS 120000

static int failures;

#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        failures++; \
        printf("%s:%d: %s: ", __FILE__, __LINE__, #cond); \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } \
} while (0)


/* ---------------------------------------------------------------------------------------------------------------
 * Reference
 * --------------------------------------------------------------------------------------------------------------- */

typedef struct Reference {
    uint64_t *hashes;
    int count;
} Reference ;

static uint64_t hash_picture(uint64_t h, const Undo264Picture *pic) {
    for (int c = 0; c < 3; c++) {
        const int stride = c ? pic->stride_c : pic->stride_y;
        const int width  = c ? pic->width_c  : pic->width_y;
        const int height = c ? pic->height_c : pic->height_y;
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) h = (h ^ pic->planes[c][(ptrdiff_t)y * stride + x]) * 0x100000001b3u;
        }
    }
    return h;
}

static uint64_t hash_bytes(uint64_t h, const void *data, size_t size) {
    for (size_t i = 0; i < size; i++) h = (h ^ ((const uint8_t *)data)[i]) * 0x100000001b3u;
    return h;
}

/* all that has a defined value, decode_idx included: they count from the start of the stream in both cases */
static uint64_t hash_info(uint64_t h, const Undo264Picture *pic, const Undo264PictureInfo *info) {
    if (!info) return 0;
    const int mbs = info->width_mbs * info->height_mbs;
    h = hash_bytes(h, &pic->decode_idx, sizeof(pic->decode_idx));
    h = hash_bytes(h, &info->nal_ref_idc, sizeof(info->nal_ref_idc));
    if (info->num_slices == 0 || !info->slices[0].idr) h = hash_bytes(h, info->dpb, info->dpb_size * sizeof(info->dpb[0]));
    for (int i = 0; i < info->num_sps; i++) h = hash_bytes(h, &info->sps[i].sps_id, sizeof(int));
    for (int i = 0; i < info->num_pps; i++) h = hash_bytes(h, &info->pps[i].pic_init_qp, sizeof(int));
    for (int i = 0; i < info->num_slices; i++) {
        const Undo264SliceInfo *s = &info->slices[i];
        h = hash_bytes(h, &s->first_mb, sizeof(s->first_mb));
        h = hash_bytes(h, &s->qp, sizeof(s->qp));
        h = hash_bytes(h, s->ref_list, sizeof(s->ref_list));
    }
    h = hash_bytes(h, info->mb_type, mbs);
    for (int mb = 0; mb < mbs; mb++) {
        if (info->mb_type[mb] == UNDO264_MB_NONE) continue;
        h = hash_bytes(h, &info->slice_idx[mb], sizeof(info->slice_idx[mb]));
        h = hash_bytes(h, info->sub_mb_type[mb], sizeof(info->sub_mb_type[mb]));
        h = hash_bytes(h, &info->qp[mb], 1);
        h = hash_bytes(h, &info->cbp[mb], 1);
        h = hash_bytes(h, &info->transform_8x8[mb], 1);
        h = hash_bytes(h, info->intra_modes[mb], sizeof(info->intra_modes[mb]));
        h = hash_bytes(h, &info->intra_chroma_mode[mb], 1);
        h = hash_bytes(h, info->pred_lists[mb], sizeof(info->pred_lists[mb]));
        h = hash_bytes(h, info->ref_idx[mb], sizeof(info->ref_idx[mb]));
        for (int i = 0; i < 32; i++) {
            const int list = i >> 4, blk = i & 15;
            if (info->pred_lists[mb][(blk >> 3) * 2 + (blk >> 1 & 1)] >> list & 1) h = hash_bytes(h, info->mv[mb][list][blk], 4);
        }
    }
    return h;
}

static uint64_t hash_view(uint64_t h, const Undo264Picture *pic, const Undo264PictureInfo *info) {
    return hash_info(hash_picture(h, pic), pic, info);
}

static uint64_t hash_frame(const Frame *f) {
    uint64_t h = 0xcbf29ce484222325u;
    for (int v = 0; v < f->info.num_views; v++) h = hash_view(h, &f->views[v], f->picture_info[v]);
    return h;
}

static Reference decode_all(const uint8_t *data, size_t size, bool all_views) {
    Reference ref = { 0 };
    Undo264Settings settings;
    undo264_default_settings(&settings);
    settings.all_views = all_views;
    settings.dump_info = true;
    Undo264Decoder *dec = undo264_alloc(&settings);

    const uint8_t *end = data + size, *nal = undo264_find_start_code(data, end);
    int ret;
    do {
        ret = undo264_decode_nal(dec, nal, end, &nal);
        if (ret != UNDO264_OK && ret != UNDO264_AGAIN) undo264_flush(dec);
        Undo264FrameInfo info;
        while (undo264_get_next_frame_info(dec, &info) == UNDO264_OK) {
            uint64_t h = 0xcbf29ce484222325u;
            for (int v = 0; v < info.num_views; v++) {
                Undo264Picture pic;
                undo264_get_frame(dec, &pic);
                h = hash_view(h, &pic, undo264_get_picture_info(dec));
            }
            ref.hashes = realloc(ref.hashes, (ref.count + 1) * sizeof(*ref.hashes));
            ref.hashes[ref.count++] = h;
        }
    } while (ret == UNDO264_OK || ret == UNDO264_AGAIN);
    undo264_free(&dec);
    return ref;
}


/* ---------------------------------------------------------------------------------------------------------------
 * Player
 * --------------------------------------------------------------------------------------------------------------- */

/* waits for the current frame, or for everything the player decodes ahead */
static PlayerStatus wait_player(Player *p, int buffered) {
    PlayerStatus s;
    const Uint64 start = SDL_GetTicks();
    for (;;) {
        player_get_status(p, &s);
        if (s.ready && (s.buffered - s.position >= buffered || s.buffered == s.num_frames - 1)) return s;
        if (SDL_GetTicks() - start > TIMEOUT_MS) {
            CHECK(false, "timeout at frame %d, decoding %d", s.position, s.decoding);
            exit(failures);
        }
        SDL_DelayNS(100000);
    }
}

/* the player must be at this frame */
static void check_frame(Player *p, const Reference *ref, int number, const char *what) {
    wait_player(p, 0);
    const Frame *f = player_acquire_frame(p);
    CHECK(f && f->number == number, "%s: frame %d instead of %d", what, f ? f->number : -1, number);
    if (f && f->number < ref->count) CHECK(hash_frame(f) == ref->hashes[f->number], "%s: wrong samples in frame %d", what, f->number);
    player_release_frame(p, f);
}

static void test_play(Player *p, const Reference *ref) {
    player_seek(p, 0, PLAYER_SEEK_EXACT);
    player_set_playing(p, true);
    int number = 0;
    PlayerStatus s;
    for (;;) {
        s = wait_player(p, 12);
        if (!s.playing) break;
        /* a frame at a time: nothing is skipped */
        CHECK(s.position == number || s.position == number + 1, "went from frame %d to %d", number, s.position);
        if (s.position != number || number == 0) check_frame(p, ref, s.position, "play");
        number = s.position;
        player_update(p, 0.5 / s.fps);
    }
    CHECK(number == s.num_frames - 1, "stopped at frame %d of %d", number, s.num_frames);

    /* it starts again */
    player_set_playing(p, true);
    s = wait_player(p, 0);
    CHECK(s.playing && s.position == 0, "at frame %d", s.position);
    player_set_playing(p, false);
}

static void test_clock(Player *p) {
    player_seek(p, 0, PLAYER_SEEK_EXACT);
    PlayerStatus s = wait_player(p, 20);
    if (s.num_frames < 40) return;
    player_set_fps(p, 30);
    player_set_playing(p, true);

    /* 60 Hz screen: each frame stays for two refreshes */
    for (int i = 1; i <= 10; i++) {
        wait_player(p, 20);
        player_update(p, 1.0 / 60);
        player_get_status(p, &s);
        CHECK(s.position == i / 2, "frame %d after %d refreshes", s.position, i);
    }
    player_set_speed(p, 2);
    for (int i = 1; i <= 10; i++) {
        wait_player(p, 20);
        player_update(p, 1.0 / 60);
        player_get_status(p, &s);
        CHECK(s.position == 5 + i, "frame %d after %d refreshes at double speed", s.position, i);
    }
    player_set_speed(p, 1);
    player_set_fps(p, 0);
    player_set_playing(p, false);
    player_update(p, 1);
    player_get_status(p, &s);
    CHECK(s.position == 15, "the position moved during the pause");
}

static void test_seek(Player *p, const Reference *ref, int seeks) {
    for (int i = 0; i < seeks; i++) {
        int number = rand() % ref->count;
        player_seek(p, number, PLAYER_SEEK_EXACT);
        if (i % 3 == 1) player_seek(p, number = rand() % ref->count, PLAYER_SEEK_EXACT);  // while it is decoding
        if (i % 3 == 2) SDL_Delay(rand() % 5);
        if (i % 7 == 0) player_seek(p, number = rand() % ref->count, PLAYER_SEEK_EXACT);
        check_frame(p, ref, number, "seek");

        const int delta = rand() % 7 - 3, to = number + delta;
        if (to < 0 || to >= ref->count) continue;
        player_step(p, delta);
        check_frame(p, ref, to, "seek and step");
    }

    player_seek(p, ref->count + 100, PLAYER_SEEK_EXACT);
    check_frame(p, ref, ref->count - 1, "seek after the end");
    player_seek(p, -5, PLAYER_SEEK_EXACT);
    check_frame(p, ref, 0, "seek before the start");
}

/* the pictures that a frame is predicted from: finds the frames they are in, and gets them without moving */
static void test_references(Player *p, const Reference *ref, int seeks) {
    for (int i = 0; i < seeks; i++) {
        const int number = rand() % ref->count;
        player_seek(p, number, PLAYER_SEEK_EXACT);
        wait_player(p, 24);  // some of the references come out after the frame
        const Frame *f = player_acquire_frame(p);
        if (!f) {
            CHECK(false, "no frame %d", number);
            continue;
        }

        const int v = rand() % f->info.num_views;
        const Undo264PictureInfo *info = f->picture_info[v];
        CHECK(player_find_frame(p, (Undo264PictureRef) { (int)f->views[v].decode_idx, f->views[v].view_idx }) == number,
              "a picture of frame %d is said to be in another one", number);
        const Undo264SliceInfo *slice = &info->slices[rand() % info->num_slices];
        const int list = rand() % 2;
        for (int r = 0; r < slice->num_ref_idx_active[list]; r++) {
            const Undo264PictureRef picture = slice->ref_list[list][r];
            if (picture.decode_idx < 0) continue;
            const int n = player_find_frame(p, picture);
            CHECK(n >= 0 && n < ref->count, "picture %d of view %d is not found", picture.decode_idx, picture.view_idx);
            if (n < 0) continue;

            const int kept[2] = { rand() % ref->count, n };  // another one, that can be anywhere
            player_keep_frames(p, kept, 2);
            for (int k = 0; k < 2; k++) {
                const Frame *g;
                const Uint64 start = SDL_GetTicks();
                while (!(g = player_acquire_frame_at(p, kept[k])) && SDL_GetTicks() - start < TIMEOUT_MS) SDL_DelayNS(100000);
                CHECK(g && g->number == kept[k] && hash_frame(g) == ref->hashes[kept[k]], "wrong frame %d", kept[k]);
                bool found = k == 0;
                for (int w = 0; g && w < g->info.num_views; w++) {
                    if (g->views[w].view_idx == picture.view_idx && g->views[w].decode_idx == picture.decode_idx) found = true;
                }
                CHECK(found, "picture %d of view %d is not in frame %d", picture.decode_idx, picture.view_idx, n);
                player_release_frame(p, g);
            }
        }
        PlayerStatus s;
        player_get_status(p, &s);
        CHECK(s.position == number && s.ready, "moved to frame %d", s.position);
        player_release_frame(p, f);
    }
    player_keep_frames(p, NULL, 0);
    CHECK(player_find_frame(p, (Undo264PictureRef) { -1, -1 }) == -1, "found no picture");
    CHECK(!player_acquire_frame_at(p, -1) && !player_acquire_frame_at(p, ref->count), "got a frame that does not exist");
}

static void test_step(Player *p, const Reference *ref, int from, int steps) {
    player_seek(p, from, PLAYER_SEEK_EXACT);
    int number = from;
    for (int i = 0; i < steps && number > 0; i++) {
        player_step(p, -1);
        check_frame(p, ref, --number, "step back");
    }
    for (; number < from; ) {
        player_step(p, 1);
        check_frame(p, ref, ++number, "step");
    }
}

static void test_stream(const char *path, const Reference *ref, bool all_views, size_t cache_size, int seeks) {
    char error[256];
    const PlayerOptions options = { .all_views = all_views, .cache_size = cache_size };
    Player *p = player_open(path, &options, error, sizeof(error));
    CHECK(p, "%s: %s", path, error);
    if (!p) return;

    PlayerStatus s = wait_player(p, 0);
    CHECK(s.num_frames == ref->count, "%d frames instead of %d", s.num_frames, ref->count);
    if (s.num_frames != ref->count) {
        player_close(&p);
        return;
    }
    check_frame(p, ref, 0, "open");
    test_play(p, ref);
    test_clock(p);
    test_seek(p, ref, seeks);
    test_references(p, ref, seeks < 20 ? seeks : 20);
    test_step(p, ref, ref->count - 1, 200);

    player_get_status(p, &s);
    CHECK(!s.error[0], "%s", s.error);
    player_close(&p);
    CHECK(!p, "not closed");
}


/* ---------------------------------------------------------------------------------------------------------------
 * Views
 * --------------------------------------------------------------------------------------------------------------- */

/* the current frame, with all its views or at least the base one. Returns the number of views */
static int check_views(Player *p, const Reference *base, const Reference *all, bool all_views, int number, const char *what) {
    const PlayerStatus s = wait_player(p, 0);
    CHECK(s.position == number, "%s: at frame %d instead of %d", what, s.position, number);
    const Frame *f = player_acquire_frame(p);
    if (!f) {
        CHECK(false, "%s: no frame", what);
        return 0;
    }
    CHECK(hash_view(0xcbf29ce484222325u, &f->views[0], f->picture_info[0]) == base->hashes[f->number], "%s: wrong base view in frame %d", what, f->number);
    if (all_views) CHECK(hash_frame(f) == all->hashes[f->number], "%s: wrong views in frame %d", what, f->number);
    const int num_views = f->info.num_views;
    player_release_frame(p, f);
    return num_views;
}

/* turns the non-base views on and off */
static void test_views(const char *path, const Reference *base, const Reference *all) {
    char error[256];
    Player *p = player_open(path, NULL, error, sizeof(error));
    CHECK(p, "%s: %s", path, error);
    if (!p) return;
    PlayerStatus s = wait_player(p, 0);
    CHECK(s.multiview, "the views are not detected");
    CHECK(base->count == all->count && s.num_frames == base->count, "%d, %d and %d frames", base->count, all->count, s.num_frames);
    if (base->count != all->count || s.num_frames != base->count) {
        player_close(&p);
        return;
    }

    int number = base->count / 2;
    player_seek(p, number, PLAYER_SEEK_EXACT);
    CHECK(check_views(p, base, all, false, number, "base view") == 1, "there are other views");
    player_set_all_views(p, true);
    CHECK(check_views(p, base, all, true, number, "views on") > 1, "the other views are missing");

    /* playing on without the other views: they stop being decoded after some time if there is another IDR picture */
    player_set_all_views(p, false);
    int views = 0;
    for (int n = number; n < base->count; n++) {
        views = check_views(p, base, all, false, n, "views off");
        if (n < base->count - 1) player_step(p, 1);
    }
    if (base->count == COPIES * MVC_STREAM_FRAMES) CHECK(views == 1, "the other views are still decoded");

    /* at any time, even while it is decoding */
    bool on = false;
    for (int i = 0; i < 100; i++) {
        if (rand() % 2) player_seek(p, number = rand() % base->count, PLAYER_SEEK_EXACT);
        else            number = s.position;
        if (rand() % 2) player_set_all_views(p, on = !on);
        if (rand() % 3 == 0) player_set_all_views(p, on = !on);
        player_seek(p, number, PLAYER_SEEK_EXACT);
        if (rand() % 3 == 0) continue;
        check_views(p, base, all, on, number, "random switch");
        player_get_status(p, &s);
    }
    player_get_status(p, &s);
    CHECK(!s.error[0], "%s", s.error);
    player_close(&p);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Small streams
 * --------------------------------------------------------------------------------------------------------------- */

static void write_file(const char *path, const uint8_t *data, size_t size) {
    CHECK(SDL_SaveFile(path, data, size), "%s", SDL_GetError());
}

/* writes a file with COPIES times a stream, and returns its content */
static uint8_t *make_copies(const char *path, const uint8_t *one, size_t one_size, size_t *size) {
    *size = COPIES * one_size;
    uint8_t *data = malloc(*size);
    for (int i = 0; i < COPIES; i++) memcpy(data + i * one_size, one, one_size);
    write_file(path, data, *size);
    return data;
}

/* an error in the middle of a copy: the frames after it are skipped up to the next copy */
static void test_damaged(const char *path, uint8_t *data, size_t size, Reference *ref) {
    const uint8_t *end = data + size;
    int slices = 0;
    for (const uint8_t *nal = undo264_find_start_code(data, end); nal < end; nal = undo264_find_start_code(nal, end)) {
        const int type = nal[0] & 0x1f;
        if ((type != 1 && type != 5) || nal[1] & 0x80) continue;
        /* the second slice of a picture (they have two): its first macroblock becomes one that does not exist */
        if (slices++ == 2 * COPY_FRAMES + 6) {
            data[nal - data + 1] = data[nal - data + 2] = 1;
            break;
        }
    }
    write_file(path, data, size);

    char error[256];
    Player *p = player_open(path, NULL, error, sizeof(error));
    CHECK(p, "%s", error);
    if (!p) return;

    const int damaged = 2 * COPY_FRAMES, next = 3 * COPY_FRAMES;

    /* the damaged picture is the B frame 29, and was decoded after the P frame 30: the latter comes out in its place, and the
     * next ones are lost */
    ref->hashes[damaged + 5] = ref->hashes[damaged + 6];
    player_seek(p, next - 1, PLAYER_SEEK_EXACT);
    check_frame(p, ref, next, "seek to a frame that is lost");
    PlayerStatus s;
    player_get_status(p, &s);
    CHECK(s.error[0], "the error is not reported");

    player_step(p, -1);
    s = wait_player(p, 0);
    CHECK(s.position >= damaged && s.position < next - 1, "stepped back to frame %d", s.position);
    check_frame(p, ref, s.position, "step back over the lost frames");
    player_step(p, 1);
    check_frame(p, ref, next, "step over the lost frames");

    /* playing goes on after them */
    player_seek(p, damaged - 1, PLAYER_SEEK_EXACT);
    player_set_playing(p, true);
    do {
        s = wait_player(p, 12);
        check_frame(p, ref, s.position, "play over the lost frames");
        player_update(p, 1 / s.fps);
    } while (s.playing);
    CHECK(s.position == s.num_frames - 1, "stopped at frame %d", s.position);
    player_close(&p);
}

static void test_bad_files(const char *path) {
    char error[256];
    Player *p = player_open("/this/file/does/not/exist", NULL, error, sizeof(error));
    CHECK(!p && error[0], "opened a file that does not exist");

    static const uint8_t junk[64] = { 1, 2, 3 }, mp4[] = "\0\0\0\x18""ftypmp42\0\0\0\0";
    write_file(path, junk, sizeof(junk));
    CHECK(!player_open(path, NULL, error, sizeof(error)), "opened junk");
    write_file(path, mp4, sizeof(mp4));
    CHECK(!player_open(path, NULL, error, sizeof(error)) && strstr(error, "mp4"), "%s", error);

    /* pictures, but nothing that can be decoded: slices without parameter sets */
    static const uint8_t slices[] = { 0, 0, 1, 0x65, 0x88, 0x84, 0, 0, 1, 0x65, 0x88, 0x84 };
    write_file(path, slices, sizeof(slices));
    p = player_open(path, NULL, error, sizeof(error));
    CHECK(p, "%s", error);
    if (!p) return;
    PlayerStatus s;
    for (int i = 0; i < 1000; i++) {
        player_get_status(p, &s);
        if (s.error[0]) break;
        SDL_Delay(1);
    }
    CHECK(s.error[0] && !s.ready, "no error");
    for (int i = 0; i < 1000 && !s.failed; i++) {
        SDL_Delay(1);
        player_get_status(p, &s);
    }
    CHECK(s.failed, "not reported as failed");
    player_set_playing(p, true);
    player_step(p, 1);
    player_step(p, -1);
    player_update(p, 1);
    player_close(&p);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Colours
 * --------------------------------------------------------------------------------------------------------------- */

static void check_colour(const Undo264VUI *vui, int height, const int yuv[3], const int rgb[3], const char *what) {
    ColourConversion c;
    colour_get_conversion(vui, height * 16 / 9, height, &c);
    for (int i = 0; i < 3; i++) {
        float v = 0;
        for (int j = 0; j < 3; j++) v += c.matrix[i][j] * ((float)yuv[j] / 255 - c.offset[j]);
        const long value = lroundf(v * 255);
        CHECK(labs((value < 0 ? 0 : value > 255 ? 255 : value) - rgb[i]) <= 1, "%s: component %d is %ld instead of %d", what, i, value, rgb[i]);
    }
}

static void test_colours(void) {
    enum { BT709 = 1, UNSPECIFIED = 2, BT601 = 6 };
    Undo264VUI vui = { .matrix_coefficients = UNSPECIFIED };
    check_colour(&vui, 1080, (int[]) { 16, 128, 128 },  (int[]) { 0, 0, 0 },       "limited range black");
    check_colour(&vui, 1080, (int[]) { 235, 128, 128 }, (int[]) { 255, 255, 255 }, "limited range white");
    /* red, green and blue of the 100% colour bars (BT.709 and BT.601) */
    check_colour(&vui, 1080, (int[]) { 63, 102, 240 },  (int[]) { 255, 0, 0 },     "HD red");
    check_colour(&vui, 1080, (int[]) { 173, 42, 26 },   (int[]) { 0, 255, 0 },     "HD green");
    check_colour(&vui, 1080, (int[]) { 32, 240, 118 },  (int[]) { 0, 0, 255 },     "HD blue");
    check_colour(&vui, 480,  (int[]) { 81, 90, 240 },   (int[]) { 255, 0, 0 },     "SD red");
    vui.matrix_coefficients = BT601;
    check_colour(&vui, 1080, (int[]) { 145, 54, 34 },   (int[]) { 0, 255, 0 },     "BT.601 green in HD");
    vui.matrix_coefficients = BT709;
    check_colour(&vui, 480,  (int[]) { 63, 102, 240 },  (int[]) { 255, 0, 0 },     "BT.709 red in SD");

    vui.full_range = true;
    check_colour(&vui, 1080, (int[]) { 0, 128, 128 },   (int[]) { 0, 0, 0 },       "full range black");
    check_colour(&vui, 1080, (int[]) { 255, 128, 128 }, (int[]) { 255, 255, 255 }, "full range white");
    check_colour(&vui, 1080, (int[]) { 54, 99, 255 },   (int[]) { 255, 0, 0 },     "full range red");

    float shift[2];
    colour_get_chroma_shift(&vui, shift);
    CHECK(shift[0] == 0.25f && shift[1] == 0, "%g %g", shift[0], shift[1]);
    vui.chroma_sample_loc_type = 1;
    colour_get_chroma_shift(&vui, shift);
    CHECK(shift[0] == 0 && shift[1] == 0, "%g %g", shift[0], shift[1]);
}


int main(int argc, char *argv[]) {
    srand(1);
    if (argc > 1) {
        size_t size;
        uint8_t *data = SDL_LoadFile(argv[1], &size);
        if (!data) return 1;
        Reference ref = decode_all(data, size, argc > 2);
        test_stream(argv[1], &ref, argc > 2, 0, 20);
        if (argc > 2) {
            Reference base = decode_all(data, size, false);
            test_views(argv[1], &base, &ref);
            free(base.hashes);
        }
        printf("%s: %d frames, %d failed checks\n", argv[1], ref.count, failures);
        free(ref.hashes);
        SDL_free(data);
        return failures;
    }

    char path[64];
    snprintf(path, sizeof(path), "player_test_%llu.264", (unsigned long long)SDL_GetPerformanceCounter());

    size_t size;
    uint8_t *data = make_copies(path, mvc_stream, sizeof(mvc_stream), &size);
    Reference views = decode_all(data, size, true), base = decode_all(data, size, false);
    CHECK(base.count == COPIES * MVC_STREAM_FRAMES, "%d frames", base.count);
    test_stream(path, &views, true, 0, 50);
    test_views(path, &base, &views);
    free(views.hashes);
    free(base.hashes);
    free(data);

    data = make_copies(path, stream, sizeof(stream), &size);
    Reference ref = decode_all(data, size, false);
    CHECK(ref.count == COPIES * COPY_FRAMES, "%d frames", ref.count);

    test_stream(path, &ref, false, 0, 200);
    test_stream(path, &ref, false, 1, 200);  // the smallest cache
    test_damaged(path, data, size, &ref);
    test_bad_files(path);
    test_colours();

    SDL_RemovePath(path);
    free(data);
    free(ref.hashes);
    printf("player_test: %d failed checks\n", failures);
    return failures;
}
