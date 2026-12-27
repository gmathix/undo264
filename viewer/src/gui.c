#include "gui.h"

#include <math.h>
#include <stdio.h>

#include "gl.h"
#include "imgui_c.h"
#include "style.h"
#include "widgets.h"


/* in fullscreen, the controls go away when nothing has asked for them for this time, in seconds */
#define HIDE_DELAY 2.0

/* the status only tells that a frame is being decoded if it takes longer than this, in seconds */
#define WAIT_DELAY 0.2

static const double SPEEDS[]      = { 0.1, 0.25, 0.5, 1, 1.5, 2, 4 };
static const double FRAME_RATES[] = { 24000.0 / 1001, 24, 25, 30000.0 / 1001, 30, 50, 60000.0 / 1001, 60 };

static const char *const OUTPUT_NAMES[VIDEO_NUM_MODES] = {
    [VIDEO_BASE_VIEW]       = "Base view",
    [VIDEO_ROW_INTERLEAVED] = "Row-interleaved (3D screen)",
    [VIDEO_BLEND]           = "Blend of both views",
};

static SDL_Window *gui_window;
static float       gui_scale;
static double      controls_shown_at;
static double      ready_at;


/* ---------------------------------------------------------------------------------------------------------------
 * Setup
 * --------------------------------------------------------------------------------------------------------------- */

/* The size of a point in the coordinates of ImGui, which are those of the window. With some window systems they are pixels,
 * with others they are already scaled */
static float interface_scale(void) {
    const float display = SDL_GetWindowDisplayScale(gui_window);
    const float density = SDL_GetWindowPixelDensity(gui_window);
    return display > 0 && density > 0 ? display / density : 1;
}

bool gui_init(SDL_Window *window, SDL_GLContext context) {
    gui_window = window;
    igCreateContext(NULL);
    ImGuiIO *io = igGetIO_Nil();
    io->IniFilename = NULL;  // there is no layout to save yet
    gui_scale = interface_scale();
    style_apply(gui_scale);

    if (!ImGui_ImplSDL3_InitForOpenGL(window, context)) return SDL_SetError("could not start the GUI (SDL3)");
    if (!ImGui_ImplOpenGL3_Init("#version 330 core"))   return SDL_SetError("could not start the GUI (OpenGL 3)");
    return true;
}

void gui_shutdown(void) {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    igDestroyContext(NULL);
}

void gui_handle_event(const SDL_Event *event) {
    ImGui_ImplSDL3_ProcessEvent(event);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Text
 * --------------------------------------------------------------------------------------------------------------- */

static void format_fps(char *out, size_t size, double fps) {
    snprintf(out, size, fabs(fps - round(fps)) < 0.0005 ? "%.0f fps" : "%.3f fps", fps);
}

/* 1:02.345 */
static void format_time(char *out, size_t size, double seconds) {
    const long long ms = (long long)(seconds * 1000 + 0.5);
    snprintf(out, size, "%lld:%02lld.%03lld", ms / 60000, ms / 1000 % 60, ms % 1000);
}


/* ---------------------------------------------------------------------------------------------------------------
 * Controls
 * --------------------------------------------------------------------------------------------------------------- */

static void handle_shortcuts(App *app) {
    if (igGetIO_Nil()->WantTextInput) return;
    const int last = app->status.num_frames - 1;

    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_O)) app_open_dialog(app);
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_W)) app_close_file(app);
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_Q)) app_quit(app);
    if (igIsKeyPressed_Bool(ImGuiKey_F11, false))            app_toggle_fullscreen(app);
    if (igIsKeyPressed_Bool(ImGuiKey_V, false) || igIsKeyPressed_Bool(ImGuiKey_X, false)) {
        if (igIsKeyPressed_Bool(ImGuiKey_V, false)) app_next_output(app);
        else                                        app_toggle_swap_eyes(app);
        controls_shown_at = igGetTime();  // they tell what the output is now
    }
    if (igIsKeyPressed_Bool(ImGuiKey_Escape, false)) {
        app_dismiss_message(app);
        if (app->fullscreen) app_toggle_fullscreen(app);
    }

    if (igIsKeyPressed_Bool(ImGuiKey_Space, false)) app_toggle_play(app);
    for (int direction = -1; direction <= 1; direction += 2) {
        const ImGuiKey key = direction < 0 ? ImGuiKey_LeftArrow : ImGuiKey_RightArrow;
        if (!igIsKeyPressed_Bool(key, true)) continue;
        if (igGetIO_Nil()->KeyCtrl) {
            app_step_shift(app, direction);
            controls_shown_at = igGetTime();
        } else {
            app_step(app, direction, !igIsKeyPressed_Bool(key, false));
        }
    }
    if (igIsKeyPressed_Bool(ImGuiKey_Home, false)) app_seek(app, 0);
    if (igIsKeyPressed_Bool(ImGuiKey_End, false))  app_seek(app, last);
}

static void speed_items(App *app) {
    for (size_t i = 0; i < SDL_arraysize(SPEEDS); i++) {
        char label[32];
        snprintf(label, sizeof(label), "%gx", SPEEDS[i]);
        if (igMenuItem_Bool(label, NULL, app->status.speed == SPEEDS[i], true)) app_set_speed(app, SPEEDS[i]);
    }
}

static void frame_rate_items(App *app) {
    char fps[32], label[64];
    if (app->status.stream_fps > 0) format_fps(fps, sizeof(fps), app->status.stream_fps);
    else                            snprintf(fps, sizeof(fps), "not given");
    snprintf(label, sizeof(label), "From the stream (%s)", fps);
    if (igMenuItem_Bool(label, NULL, app->status.fps_override == 0, true)) app_set_fps(app, 0);
    igSeparator();
    for (size_t i = 0; i < SDL_arraysize(FRAME_RATES); i++) {
        format_fps(label, sizeof(label), FRAME_RATES[i]);
        if (igMenuItem_Bool(label, NULL, app->status.fps_override == FRAME_RATES[i], true)) app_set_fps(app, FRAME_RATES[i]);
    }
}

static void output_items(App *app) {
    for (int i = 0; i < VIDEO_NUM_MODES; i++) {
        if (igMenuItem_Bool(OUTPUT_NAMES[i], NULL, app->output == (VideoMode)i, true)) app_set_output(app, i);
    }
    igSeparator();
    if (igMenuItem_Bool("Next output", "V", false, true))         app_next_output(app);
    if (igMenuItem_Bool("Swap eyes", "X", app->swap_eyes, true)) app_toggle_swap_eyes(app);

    int shift = app->shift;
    igBeginDisabled(app->shown_output == VIDEO_BASE_VIEW);
    igSetNextItemWidth(style_scaled(style.shift_width));
    if (igSliderInt("Shift between the views (Ctrl+Left / Right)", &shift, -app_max_shift(app), app_max_shift(app), "%d px",
                    ImGuiSliderFlags_AlwaysClamp)) {
        app_set_shift(app, shift);
    }
    igEndDisabled();
}

static void menu_bar(App *app) {
    if (!igBeginMainMenuBar()) return;
    const bool has_file = app->path != NULL;

    if (igBeginMenu("File", true)) {
        if (igMenuItem_Bool("Open...", "Ctrl+O", false, true))   app_open_dialog(app);
        if (igMenuItem_Bool("Close", "Ctrl+W", false, has_file)) app_close_file(app);
        igSeparator();
        if (igMenuItem_Bool("Quit", "Ctrl+Q", false, true))      app_quit(app);
        igEndMenu();
    }
    if (igBeginMenu("Playback", has_file)) {
        if (igMenuItem_Bool(app->status.playing ? "Pause" : "Play", "Space", false, true)) app_toggle_play(app);
        if (igMenuItem_Bool("Previous frame", "Left", false, true)) app_step(app, -1, false);
        if (igMenuItem_Bool("Next frame", "Right", false, true))    app_step(app, 1, false);
        if (igMenuItem_Bool("First frame", "Home", false, true))    app_seek(app, 0);
        if (igMenuItem_Bool("Last frame", "End", false, true))      app_seek(app, app->status.num_frames - 1);
        igSeparator();
        if (igBeginMenu("Speed", true)) {
            speed_items(app);
            igEndMenu();
        }
        if (igBeginMenu("Frame rate", true)) {
            frame_rate_items(app);
            igEndMenu();
        }
        igEndMenu();
    }
    if (igBeginMenu("View", true)) {
        if (igMenuItem_Bool("Fullscreen", "F11", app->fullscreen, true)) app_toggle_fullscreen(app);
        if (igBeginMenu("MVC output", app->status.multiview)) {
            output_items(app);
            igEndMenu();
        }
        igEndMenu();
    }
    igEndMainMenuBar();
}


static void timeline_row(App *app) {
    const PlayerStatus *s = &app->status;
    static int dragged;  // while scrubbing, the player can be at another frame (see app_scrub())
    int position = app->scrubbing ? dragged : s->position;

    char now[32], end[32], text[128];
    format_time(now, sizeof(now), position / s->fps);
    format_time(end, sizeof(end), s->num_frames / s->fps);
    snprintf(text, sizeof(text), "%d / %d   %s / %s", position, s->num_frames - 1, now, end);

    const float spacing = igGetStyle()->ItemSpacing.x;
    const float width   = igGetContentRegionAvail().x - igCalcTextSize(text, NULL, false, -1).x - spacing;
    switch (widget_timeline("timeline", width, &position, s->num_frames - 1, s->position, s->buffered)) {
        case TIMELINE_DRAGGED:
            if (!app->scrubbing || position != dragged) app_scrub(app, position);
            dragged = position;
            break;
        case TIMELINE_RELEASED:
            app_seek(app, position);
            break;
        case TIMELINE_NONE:
            break;
    }
    igSameLine(0, spacing);
    widget_text(text, style.text);
}

static void status_text(const App *app) {
    const PlayerStatus *s = &app->status;
    char text[512], fps[32];

    if (s->ready || s->failed || app->scrubbing || !app->path) ready_at = igGetTime();
    if (igGetTime() - ready_at > WAIT_DELAY) {
        snprintf(text, sizeof(text), "decoding: frame %d of %d", s->decoding, s->position);
        widget_text(text, style.text);
        return;
    }
    if (app->has_picture) {
        const Undo264FrameInfo *info = &app->shown_info;
        format_fps(fps, sizeof(fps), s->fps);
        int len = snprintf(text, sizeof(text), "%dx%d   %s", info->width, info->height, fps);
        if (s->playing && s->shown_fps > 0) {
            snprintf(text + len, sizeof(text) - len, "   real speed: %.2fx", s->shown_fps / s->fps);
        }
        widget_text(text, style.text_dim);
        if (s->multiview) {
            igSameLine(0, -1);
            if (app->output_issue) widget_text(app->output_issue, style.warning);
            else {
                int len = snprintf(text, sizeof(text), "MVC: %s%s", OUTPUT_NAMES[app->shown_output],
                                   app->swap_eyes && app->shown_output == VIDEO_ROW_INTERLEAVED ? ", eyes swapped" : "");
                if (app->shown_output != VIDEO_BASE_VIEW) snprintf(text + len, sizeof(text) - len, ", shift %d px", app->shift);
                widget_text(text, style.text);
            }
        }
        if (s->error[0]) igSameLine(0, -1);
    }
    if (s->error[0] && !s->failed) widget_text(s->error, style.error);
}

static void button_row(App *app) {
    bool held;
    if (widget_icon_button("back", ICON_STEP_BACK, "Previous frame (Left)", true, &held)) app_step(app, -1, held);
    igSameLine(0, -1);
    if (widget_icon_button("play", app->status.playing ? ICON_PAUSE : ICON_PLAY,
                           app->status.playing ? "Pause (Space)" : "Play (Space)", false, NULL)) {
        app_toggle_play(app);
    }
    igSameLine(0, -1);
    if (widget_icon_button("forward", ICON_STEP_FORWARD, "Next frame (Right)", true, &held)) app_step(app, 1, held);
    igSameLine(0, -1);

    char label[32];
    snprintf(label, sizeof(label), "%gx", app->status.speed);
    igSetNextItemWidth(style_scaled(style.speed_width));
    if (igBeginCombo("##speed", label, 0)) {
        speed_items(app);
        igEndCombo();
    }
    igSetItemTooltip("Speed");
    igSameLine(0, -1);
    status_text(app);
}

static void transport_bar(App *app) {
    const ImGuiStyle *s = igGetStyle();
    const float height  = 2 * igGetFrameHeight() + s->ItemSpacing.y + 2 * s->WindowPadding.y;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings;
    if (igBeginViewportSideBar("##transport", igGetMainViewport(), ImGuiDir_Down, height, flags)) {
        igBeginDisabled(!app->path);
        if (app->path) timeline_row(app);
        else           igDummy((ImVec2_c) { 0, igGetFrameHeight() });
        button_row(app);
        igEndDisabled();
    }
    igEnd();
}

/* what is written over the video */
static void messages(const App *app, ImVec2_c pos, ImVec2_c size) {
    if (app->message[0]) {
        widget_message(pos.x, pos.y, size.x, size.y, "This file can not be played", style.error, app->message);
    } else if (app->status.failed) {
        widget_message(pos.x, pos.y, size.x, size.y, "This stream can not be decoded", style.error, app->status.error);
    } else if (!app->path) {
        widget_message(pos.x, pos.y, size.x, size.y, "No file", style.text, "Drop a .264 file here, or open one with Ctrl+O");
    }
}


VideoRect gui_update(App *app) {
    const float scale = interface_scale();
    if (scale != gui_scale) style_apply(gui_scale = scale);

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    igNewFrame();
    const ImGuiIO *io = igGetIO_Nil();

    if (io->MouseDelta.x != 0 || io->MouseDelta.y != 0 || igIsAnyItemActive() || !app->fullscreen
        || igIsPopupOpen_Str("", ImGuiPopupFlags_AnyPopup)) {
        controls_shown_at = igGetTime();
    }
    handle_shortcuts(app);
    const bool visible = igGetTime() - controls_shown_at < HIDE_DELAY;

    const ImGuiViewport *viewport = igGetMainViewport();
    ImVec2_c pos = viewport->Pos, size = viewport->Size;
    if (visible) {
        menu_bar(app);
        transport_bar(app);
    } else {
        igSetMouseCursor(ImGuiMouseCursor_None);
    }
    if (!app->fullscreen) {
        /* the bars take their room from the next frame on, which is not visible. In fullscreen they go over the video, for it
         * to not move when they appear */
        pos  = viewport->WorkPos;
        size = viewport->WorkSize;
    }
    messages(app, pos, size);
    igRender();

    const ImVec2_c density = io->DisplayFramebufferScale;
    return (VideoRect) {
        (int)((pos.x - viewport->Pos.x) * density.x + 0.5f), (int)((pos.y - viewport->Pos.y) * density.y + 0.5f),
        (int)(size.x * density.x + 0.5f), (int)(size.y * density.y + 0.5f),
    };
}

void gui_clear(void) {
    glClearColor((float)(style.viewport >> 16 & 0xff) / 255, (float)(style.viewport >> 8 & 0xff) / 255,
                 (float)(style.viewport & 0xff) / 255, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}

void gui_draw(void) {
    ImGui_ImplOpenGL3_RenderDrawData(igGetDrawData());
}
