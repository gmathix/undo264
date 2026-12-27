#include "app.h"

#include <stdio.h>
#include <string.h>


#define WINDOW_TITLE "undo264 viewer"


bool app_init(App *app, SDL_Window *window) {
    *app = (App) { .window = window, .status.speed = 1, .other_view_id = -1 };

    char error[1024];
    app->video = video_output_create(error, sizeof(error));
    if (!app->video) return SDL_SetError("%s", error);

    app->open_event = SDL_RegisterEvents(1);
    return app->open_event != 0;
}

static void forget_picture(App *app) {
    app->has_picture = false;
    video_output_clear(app->video);
}

void app_close_file(App *app) {
    player_close(&app->player);
    SDL_free(app->path);
    app->path = NULL;
    app->file_name = NULL;
    app->scrubbing = false;
    app->status = (PlayerStatus) { .speed = 1 };
    app->shift = 0;
    app->other_view_id = -1;
    forget_picture(app);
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
    if (repeated && app->shown_number != app->status.position) return;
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

void app_set_output(App *app, VideoMode output) {
    app->output = output;
    if (app->player) player_set_all_views(app->player, output != VIDEO_BASE_VIEW);
}

void app_next_output(App *app) {
    if (app->status.multiview) app_set_output(app, (app->output + 1) % VIDEO_NUM_MODES);
}

void app_toggle_swap_eyes(App *app) {
    app->swap_eyes = !app->swap_eyes;
}

int app_max_shift(const App *app) {
    return app->has_picture ? app->shown_info.width / 5 : 0;
}

void app_set_shift(App *app, int shift) {
    const int max = app_max_shift(app);
    app->shift = shift < -max ? -max : shift > max ? max : shift;
}

void app_step_shift(App *app, int direction) {
    if (app->shown_output == VIDEO_BASE_VIEW) return;
    const int step = app->shown_info.width / 320;
    app_set_shift(app, app->shift + direction * (step > 0 ? step : 1));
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
    if (!app->status.multiview) return;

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
static const Undo264Picture *choose_other_view(App *app, const Frame *frame) {
    const uint16_t *ids = frame->info.view_id;
    const Undo264Picture *other = NULL;
    for (int v = 1; v < frame->info.num_views; v++) {
        if (app->other_view_id < 0 || SDL_abs(ids[v] - ids[0]) < SDL_abs(app->other_view_id - ids[0])) {
            app->other_view_id = ids[v];
        }
    }
    for (int v = 1; v < frame->info.num_views; v++) {
        if (ids[v] == app->other_view_id) other = &frame->views[v];
    }
    return other;
}

void app_update(App *app, double elapsed) {
    choose_output(app);
    if (!app->player) return;

    player_update(app->player, app->scrubbing ? 0 : elapsed);
    player_get_status(app->player, &app->status);

    /* until the current frame is decoded, the last one stays */
    const Frame *frame = player_acquire_frame(app->player);
    if (!frame) return;
    if (!app->has_picture || app->shown_serial != frame->serial) {
        video_output_set_pictures(app->video, &frame->views[0], choose_other_view(app, frame), &frame->info.vui);
        app->has_picture  = true;
        app->shown_number = frame->number;
        app->shown_serial = frame->serial;
        app->shown_info   = frame->info;
    }
    player_release_frame(app->player, frame);
}

bool app_is_busy(const App *app) {
    return app->player && !app->status.failed && (app->status.playing || !app->status.ready);
}

void app_draw_video(App *app, VideoRect area, int framebuffer_height) {
    const VideoOptions options = { .mode = app->shown_output, .swap_eyes = app->swap_eyes, .shift = app->shift };
    video_output_draw(app->video, video_output_fit(app->video, area), framebuffer_height, &options);
}
