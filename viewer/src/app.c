#include "app.h"

#include <stdio.h>
#include <string.h>


#define WINDOW_TITLE "undo264 viewer"

static const Undo264PictureRef NO_REFERENCE = { -1, -1 };


bool app_init(App *app, SDL_Window *window) {
    *app = (App) {
        .window = window, .status.speed = 1, .other_view_id = -1, .inspected_view_id = APP_BASE_VIEW, .return_to = -1, .peek = -1,
        .reference = NO_REFERENCE, .reference_number = -1, .viewport.fit = true, .overlays.lists = { true, true },
    };
    inspector_init(&app->inspector);

    char error[1024];
    app->video = video_output_create(error, sizeof(error));
    if (!app->video) return SDL_SetError("%s", error);

    app->open_event = SDL_RegisterEvents(1);
    return app->open_event != 0;
}

static void release_frame(App *app, const Frame **frame) {
    if (*frame) player_release_frame(app->player, *frame);
    *frame = NULL;
}

void app_close_file(App *app) {
    const unsigned kinds = app->inspector.kinds;
    inspector_init(&app->inspector);
    inspector_set_kinds(&app->inspector, kinds);
    app_close_reference(app);
    release_frame(app, &app->frame);
    player_close(&app->player);
    app->inspecting   = false;
    app->num_view_ids = 0;
    app->inspected_view_id = APP_BASE_VIEW;
    app->return_to    = -1;
    app->drawn_serial = 0;
    video_output_clear(app->video);
    SDL_free(app->path);
    app->path = NULL;
    app->file_name = NULL;
    app->scrubbing = false;
    app->status = (PlayerStatus) { .speed = 1 };
    app->shift = 0;
    app->other_view_id = -1;
    SDL_SetWindowTitle(app->window, WINDOW_TITLE);
}

void app_shutdown(App *app) {
    app_close_file(app);
    video_output_destroy(&app->video);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Commands
 * --------------------------------------------------------------------------------------------------------------- */

static const char *name_of(const char *path) {
    const char *name = path;
    for (const char *c = path; *c; c++) {
        if (*c == '/' || *c == '\\') name = c + 1;
    }
    return name;
}

void app_open(App *app, const char *path) {
    char error[256];
    const PlayerOptions options = { .all_views = app->output != VIDEO_BASE_VIEW };
    Player *player = player_open(path, &options, error, sizeof(error));
    if (!player) {
        snprintf(app->message, sizeof(app->message), "%s\n%s", name_of(path), error);
        return;
    }
    char *copy = SDL_strdup(path);  // path can be the one of the file that gets closed
    app_close_file(app);
    app_dismiss_message(app);
    app->player    = player;
    app->path      = copy;
    app->file_name = copy ? name_of(copy) : "";
    player_get_status(player, &app->status);

    char title[512];
    snprintf(title, sizeof(title), "%s - " WINDOW_TITLE, app->file_name);
    SDL_SetWindowTitle(app->window, title);
}

static void on_file_chosen(void *opaque, const char *const *files, int filter) {
    (void)filter;
    const App *app = opaque;
    SDL_Event event;
    event.user = (SDL_UserEvent) { .type = app->open_event };  // not { .type }: it is a union, the rest would not be set
    if (!files)            event.user.data2 = SDL_strdup(SDL_GetError());
    else if (files[0])     event.user.data1 = SDL_strdup(files[0]);
    else                   return;  // cancelled
    SDL_PushEvent(&event);
}

void app_open_dialog(App *app) {
    static const SDL_DialogFileFilter filters[] = {
        { "H.264 streams", "264;h264;avc;jsv;jvt;26l;mvc;bit;bits" },
        { "All files", "*" },
    };
    SDL_ShowOpenFileDialog(on_file_chosen, app, app->window, filters, SDL_arraysize(filters), app->path, false);
}

void app_dismiss_message(App *app) {
    app->message[0] = '\0';
}

void app_toggle_play(App *app) {
    if (app->player) player_set_playing(app->player, !app->status.playing);
}

void app_step(App *app, int delta, bool repeated) {
    if (!app->player) return;
    /* a held key goes at the speed of the decoder */
    if (repeated && (!app->frame || app->frame->number != app->status.position)) return;
    player_step(app->player, delta);
}

void app_seek(App *app, int number) {
    if (app->player) player_seek(app->player, number, PLAYER_SEEK_EXACT);
    app->scrubbing = false;
}

void app_scrub(App *app, int number) {
    if (!app->player) return;
    player_seek(app->player, number, PLAYER_SEEK_FAST);
    app->scrubbing = true;
}

void app_set_speed(App *app, double speed) {
    if (app->player) player_set_speed(app->player, speed);
}

void app_set_fps(App *app, double fps) {
    if (app->player) player_set_fps(app->player, fps);
}

void app_toggle_fullscreen(App *app) {
    SDL_SetWindowFullscreen(app->window, !app->fullscreen);
}

static void update_views(App *app) {
    const bool inspected = app->inspector_open && app->inspected_view_id != APP_BASE_VIEW;
    if (app->player) player_set_all_views(app->player, app->output != VIDEO_BASE_VIEW || inspected);
}

void app_set_output(App *app, VideoMode output) {
    app->output = output;
    update_views(app);
}

void app_next_output(App *app) {
    if (app->status.multiview) app_set_output(app, (app->output + 1) % VIDEO_NUM_MODES);
}

void app_toggle_swap_eyes(App *app) {
    app->swap_eyes = !app->swap_eyes;
}

int app_max_shift(const App *app) {
    return app->frame ? app->frame->info.width / 5 : 0;
}

void app_set_shift(App *app, int shift) {
    const int max = app_max_shift(app);
    app->shift = shift < -max ? -max : shift > max ? max : shift;
}

void app_step_shift(App *app, int direction) {
    if (app->shown_output == VIDEO_BASE_VIEW || !app->frame) return;
    const int step = app->frame->info.width / 320;
    app_set_shift(app, app->shift + direction * (step > 0 ? step : 1));
}

void app_toggle_inspector(App *app) {
    app->inspector_open = !app->inspector_open;
    update_views(app);
}

void app_inspect_view(App *app, int view_id) {
    app->inspected_view_id = view_id;
    update_views(app);
}

void app_peek(App *app, int list) {
    if (list >= 0 && app->peek < 0 && app->player) player_set_playing(app->player, false);
    app->peek = list;
}

void app_open_reference(App *app, Undo264PictureRef reference) {
    app_close_reference(app);
    app->reference = reference;
}

void app_close_reference(App *app) {
    app->reference         = NO_REFERENCE;
    app->reference_number  = -1;
    app->reference_picture = NULL;
    app->reference_info    = NULL;
    release_frame(app, &app->reference_frame);
}

static void jump(App *app, int number) {
    player_set_playing(app->player, false);
    app_seek(app, number);
}

void app_jump_to_reference(App *app) {
    if (!app->player || app->reference_number < 0) return;
    if (app->return_to < 0) app->return_to = app->status.position;  // several jumps in a row: back to the first frame
    jump(app, app->reference_number);
}

void app_return(App *app) {
    if (!app->player || app->return_to < 0) return;
    jump(app, app->return_to);
    app->return_to = -1;
}

void app_quit(App *app) {
    app->quit = true;
}


/* ---------------------------------------------------------------------------------------------------------------
 * Main loop
 * --------------------------------------------------------------------------------------------------------------- */

void app_handle_event(App *app, const SDL_Event *event) {
    if (event->type == app->open_event) {
        if (event->user.data1) app_open(app, event->user.data1);
        if (event->user.data2) {
            snprintf(app->message, sizeof(app->message), "The file dialog failed\n%s", (const char *)event->user.data2);
        }
        SDL_free(event->user.data1);
        SDL_free(event->user.data2);
        return;
    }
    switch (event->type) {
        case SDL_EVENT_QUIT:                    app->quit = true;                 break;
        case SDL_EVENT_DROP_FILE:               app_open(app, event->drop.data);  break;
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: app->fullscreen = true;           break;
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: app->fullscreen = false;          break;
        default: break;
    }
}

/* does every row of the framebuffer have its own row of the screen? The size of a mode is not in pixels if the interface is
 * scaled, and is rounded */
static bool covers_screen(const App *app) {
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(app->window));
    int width, height;
    return app->fullscreen && mode && SDL_GetWindowSizeInPixels(app->window, &width, &height)
        && SDL_fabsf((float)mode->h * mode->pixel_density - (float)height) <= 1;
}

static void choose_output(App *app) {
    app->shown_output = VIDEO_BASE_VIEW;
    app->output_issue = NULL;
    if (!app->status.multiview || app->inspecting) return;

    if (app->output == VIDEO_ROW_INTERLEAVED && !app->fullscreen) {
        app->output_issue = "row-interleaved: only in fullscreen (F11)";
    } else if (app->output == VIDEO_ROW_INTERLEAVED && !covers_screen(app)) {
        app->output_issue = "row-interleaved: not possible, the window does not have the resolution of the screen";
    } else {
        app->shown_output = app->output;
    }
}

/* The view to show with the base one: the closest camera. The order of the views in the stream is the one of their
 * dependencies, the cameras can be in any other. view_id does not have to be the position of the camera, but it is in
 * practice. The choice must not depend on the views that are missing from one frame, so it is kept */
static void learn_views(App *app, const Undo264FrameInfo *info) {
    for (int v = 0; v < info->num_views; v++) {
        const int id = info->view_id[v], base = info->view_id[0];
        if (v > 0 && (app->other_view_id < 0 || SDL_abs(id - base) < SDL_abs(app->other_view_id - base))) app->other_view_id = id;

        int known = 0;
        while (known < app->num_view_ids && app->view_ids[known] != id) known++;
        if (known == app->num_view_ids && known < UNDO264_MAX_VIEWS) app->view_ids[app->num_view_ids++] = (uint16_t)id;
    }
    if (app->inspected_view_id == APP_OTHER_VIEW && app->other_view_id >= 0) app->inspected_view_id = app->other_view_id;
}

/* position of a view in a frame, -1 if it is missing */
static int find_view_id(const Frame *frame, int view_id) {
    for (int v = 0; v < frame->info.num_views; v++) {
        if (frame->info.view_id[v] == view_id) return v;
    }
    return -1;
}

/* the frame that has a picture and the position of the picture in it. NULL if it is not decoded. It has to be released */
static const Frame *acquire_reference(App *app, Undo264PictureRef ref, int *view) {
    const Frame *frame = player_acquire_frame_at(app->player, player_find_frame(app->player, ref));
    for (int v = 0; frame && v < frame->info.num_views; v++) {
        if (frame->views[v].view_idx == ref.view_idx) {
            *view = v;
            return frame;
        }
    }
    release_frame(app, &frame);
    return NULL;
}

/* the references that are about to be asked for, or are: they have to stay decoded, wherever they are in the stream */
static void update_references(App *app) {
    int frames[PLAYER_MAX_KEPT], count = 0;
    Motion m;
    for (int l = 0; l < 2 && !app->status.playing; l++) {
        if (inspector_motion(&app->inspector, l, &m)) frames[count++] = player_find_frame(app->player, m.ref);
    }
    if (app->reference.decode_idx >= 0) {
        app->reference_number = player_find_frame(app->player, app->reference);
        frames[count++] = app->reference_number;
        if (!app->reference_frame) {
            int view;
            app->reference_frame = acquire_reference(app, app->reference, &view);
            if (app->reference_frame) {
                app->reference_picture = &app->reference_frame->views[view];
                app->reference_info    = app->reference_frame->picture_info[view];
            }
        }
    }
    player_keep_frames(app->player, frames, count);
}

/* gives the pictures to the video output if it does not have them yet. view and other are positions in the frame */
static void show(App *app, const Frame *frame, int view, int other) {
    if (app->drawn_serial == frame->serial && app->drawn_view == view && app->drawn_other_view == other) return;
    video_output_set_pictures(app->video, &frame->views[view], other >= 0 ? &frame->views[other] : NULL, &frame->info.vui);
    app->drawn_serial     = frame->serial;
    app->drawn_view       = view;
    app->drawn_other_view = other;
}

/* shows the reference that is asked for. False if there is none */
static bool show_reference(App *app) {
    const Inspector *ins = &app->inspector;
    Motion m;
    if (app->peek < 0) return false;
    /* the first key also shows the only reference of a partition, when it is in list 1 */
    if (!inspector_motion(ins, app->peek, &m) && (app->peek == 1 || !inspector_motion(ins, 1, &m))) return false;

    int view;
    const Frame *frame = acquire_reference(app, m.ref, &view);
    if (!frame) return false;
    show(app, frame, view, -1);
    release_frame(app, &frame);

    const Partition *p = inspector_partition(ins);
    app->peeked_block = (Shape) {
        (float)(ins->selection.x * 16 + p->x) + (float)m.mv[0] / 4, (float)(ins->selection.y * 16 + p->y) + (float)m.mv[1] / 4,
        (float)p->width, (float)p->height,
    };
    return true;
}

void app_update(App *app, double elapsed) {
    app->inspecting = app->inspector_open && !app->fullscreen && app->frame;
    choose_output(app);
    if (!app->player) return;

    player_update(app->player, app->scrubbing ? 0 : elapsed);
    player_get_status(app->player, &app->status);

    /* until the current frame is decoded, the last one stays */
    const Frame *frame = player_acquire_frame(app->player), *last = app->frame;
    if (frame) {
        app->frame = frame;
        learn_views(app, &frame->info);
        const Undo264VUI *vui = &frame->info.vui;
        viewport_set_picture(&app->viewport, frame->info.width, frame->info.height, (double)vui->sar_width / vui->sar_height);
    }
    if (!app->frame) return;

    int view = app->inspecting ? find_view_id(app->frame, app->inspected_view_id) : 0;
    if (view < 0) view = 0;
    const Undo264Picture *picture = app->inspecting ? &app->frame->views[view] : NULL;
    if (app->inspector.picture != picture) {
        inspector_set_picture(&app->inspector, picture, picture ? app->frame->picture_info[view] : NULL);
    }
    if (frame) release_frame(app, &last);  // not before the inspector has the new one

    update_references(app);
    app->peeking = show_reference(app);
    if (!app->peeking) show(app, app->frame, view, app->inspecting ? -1 : find_view_id(app->frame, app->other_view_id));
}

bool app_is_busy(const App *app) {
    return app->player && !app->status.failed && (app->status.playing || !app->status.ready);
}

void app_draw_video(App *app, VideoRect area, int framebuffer_height) {
    viewport_set_area(&app->viewport, area);
    const VideoOptions options = {
        .mode = app->shown_output, .swap_eyes = app->swap_eyes, .shift = app->shift,
        .sharp = (app->inspecting || !app->viewport.fit) && viewport_scale(&app->viewport) > 1,
    };
    video_output_draw(app->video, area, viewport_rect(&app->viewport), framebuffer_height, &options);
}
