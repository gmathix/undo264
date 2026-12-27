#include "gui.h"

#include <math.h>
#include <stdio.h>

#include "gl.h"
#include "gui_help.h"
#include "gui_inspector.h"
#include "imgui_c.h"
#include "overlays.h"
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

static bool stream_open = true, macroblock_open = true;   // the docks of the inspector, when it is open
static bool controls_open, about_open;
static bool layout_reset;          // the docks go back to their first place
static bool selecting, panning;    // the mouse button was pressed over the video

/* files where the layout and the theme are kept. NULL if there is no place for them */
static char *layout_path, *theme_path;

/* what a notch of the wheel does */
#define ZOOM_PER_NOTCH 1.2
#define SCROLL_PER_NOTCH 60.0f   /* points */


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

static void load_settings(void) {
    char *folder = SDL_GetPrefPath("undo264", "viewer");
    if (folder) {
        SDL_asprintf(&layout_path, "%slayout.ini", folder);
        SDL_asprintf(&theme_path, "%stheme.txt", folder);
        SDL_free(folder);
    }
    char *theme = theme_path ? SDL_LoadFile(theme_path, NULL) : NULL;
    if (!theme || !style_set_theme(theme)) style_set_theme(style_theme_name(0));
    SDL_free(theme);
}

static void set_theme(const char *name) {
    style_set_theme(name);
    style_apply(gui_scale);
    if (theme_path) SDL_SaveFile(theme_path, name, SDL_strlen(name));  // too bad if it does not work
}

bool gui_init(SDL_Window *window, SDL_GLContext context) {
    char error[1024];
    gui_window = window;
    igCreateContext(NULL);
    ImGuiIO *io = igGetIO_Nil();
    load_settings();
    io->IniFilename  = layout_path;
    io->ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io->ConfigWindowsMoveFromTitleBarOnly = true;
    gui_scale = interface_scale();
    style_apply(gui_scale);

    if (!ImGui_ImplSDL3_InitForOpenGL(window, context)) return SDL_SetError("could not start the GUI (SDL3)");
    if (!ImGui_ImplOpenGL3_Init("#version 330 core"))   return SDL_SetError("could not start the GUI (OpenGL 3)");
    if (!overlays_init(error, sizeof(error)))           return SDL_SetError("%s", error);
    return true;
}

void gui_shutdown(void) {
    overlays_shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    igDestroyContext(NULL);  // saves the layout
    SDL_free(layout_path);
    SDL_free(theme_path);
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

/* in pixels of the framebuffer */
static double scroll_step(float notches) {
    return notches * style_scaled(SCROLL_PER_NOTCH) * igGetIO_Nil()->DisplayFramebufferScale.y;
}

static void inspector_shortcuts(App *app) {
    if (igIsKeyPressed_Bool(ImGuiKey_I, false)) app_toggle_inspector(app);
    if (!app->inspecting) return;
    if (igIsKeyPressed_Bool(ImGuiKey_G, false)) app->overlays.grid    = !app->overlays.grid;
    if (igIsKeyPressed_Bool(ImGuiKey_S, false)) app->overlays.slices  = !app->overlays.slices;
    if (igIsKeyPressed_Bool(ImGuiKey_M, false)) app->overlays.vectors = !app->overlays.vectors;
}

static void handle_shortcuts(App *app) {
    const ImGuiIO *io = igGetIO_Nil();
    const bool peeking = app->inspecting && io->KeyShift && !io->KeyCtrl;
    app_peek(app, peeking && igIsKeyDown_Nil(ImGuiKey_LeftArrow) ? 0 : peeking && igIsKeyDown_Nil(ImGuiKey_RightArrow) ? 1 : -1);

    if (io->WantTextInput) return;
    const int last = app->status.num_frames - 1;

    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_O)) app_open_dialog(app);
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_W)) app_close_file(app);
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_Q)) app_quit(app);
    if (igIsKeyPressed_Bool(ImGuiKey_F11, false))            app_toggle_fullscreen(app);
    if (igIsKeyPressed_Bool(ImGuiKey_F1, false))             controls_open = true;
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_1)) stream_open = !stream_open;
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_2)) macroblock_open = !macroblock_open;
    if (!io->KeyCtrl && !io->KeyShift && !io->KeyAlt) {
        inspector_shortcuts(app);
        if (igIsKeyPressed_Bool(ImGuiKey_F, false)) viewport_fit(&app->viewport);
        if (igIsKeyPressed_Bool(ImGuiKey_1, false)) viewport_actual_size(&app->viewport);
        if (igIsKeyPressed_Bool(ImGuiKey_UpArrow, true))   viewport_pan(&app->viewport, 0, scroll_step(1));
        if (igIsKeyPressed_Bool(ImGuiKey_DownArrow, true)) viewport_pan(&app->viewport, 0, scroll_step(-1));
    }
    if (igIsKeyPressed_Bool(ImGuiKey_V, false) || igIsKeyPressed_Bool(ImGuiKey_X, false)) {
        if (igIsKeyPressed_Bool(ImGuiKey_V, false)) app_next_output(app);
        else                                        app_toggle_swap_eyes(app);
        controls_shown_at = igGetTime();  // they tell what the output is now
    }
    if (igIsKeyPressed_Bool(ImGuiKey_Escape, false)) {
        if (igIsPopupOpen_Str("", ImGuiPopupFlags_AnyPopup)) igClosePopupToLevel(0, true);
        else if (app->message[0])                           app_dismiss_message(app);
        else if (app->fullscreen)                           app_toggle_fullscreen(app);
        else if (app->inspecting && app->inspector.mb >= 0) inspector_clear_selection(&app->inspector);
    }

    if (igIsKeyPressed_Bool(ImGuiKey_Space, false)) app_toggle_play(app);
    for (int direction = -1; direction <= 1; direction += 2) {
        const ImGuiKey key = direction < 0 ? ImGuiKey_LeftArrow : ImGuiKey_RightArrow;
        if (!igIsKeyPressed_Bool(key, true) || peeking) continue;
        if (io->KeyCtrl) {
            app_step_shift(app, direction);
            controls_shown_at = igGetTime();
        } else {
            app_step(app, direction, !igIsKeyPressed_Bool(key, false));
        }
    }
    if (igIsKeyPressed_Bool(ImGuiKey_Home, false)) app_seek(app, 0);
    if (igIsKeyPressed_Bool(ImGuiKey_End, false))  app_seek(app, last);
}

/* what the mouse does over the video */
static void handle_mouse(App *app) {
    const ImGuiIO *io = igGetIO_Nil();
    const ImVec2_c density = io->DisplayFramebufferScale;
    const float pixel_x = (io->MousePos.x - igGetMainViewport()->Pos.x) * density.x;
    const float pixel_y = (io->MousePos.y - igGetMainViewport()->Pos.y) * density.y;
    const VideoRect area = app->viewport.area;
    const bool over = !io->WantCaptureMouse && pixel_x >= (float)area.x && pixel_x < (float)(area.x + area.width)
                                            && pixel_y >= (float)area.y && pixel_y < (float)(area.y + area.height);

    if (over && io->MouseWheel != 0 && io->KeyCtrl) {
        viewport_zoom(&app->viewport, pow(ZOOM_PER_NOTCH, io->MouseWheel), pixel_x, pixel_y);
    } else if (over && (io->MouseWheel != 0 || io->MouseWheelH != 0)) {
        /* ImGui already turns the wheel sideways when Shift is down */
        viewport_pan(&app->viewport, scroll_step(io->MouseWheelH), scroll_step(io->MouseWheel));
    }

    if (igIsMouseClicked_Bool(ImGuiMouseButton_Middle, false)) panning = over;
    if (!igIsMouseDown_Nil(ImGuiMouseButton_Middle))           panning = false;
    if (panning) {
        viewport_pan(&app->viewport, io->MouseDelta.x * density.x, io->MouseDelta.y * density.y);
        igSetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }

    Inspector *ins = &app->inspector;
    if (!app->inspecting || app->peeking) return;
    double x, y;
    viewport_to_picture(&app->viewport, pixel_x, pixel_y, &x, &y);
    x += ins->crop_left;
    y += ins->crop_top;

    if (over || selecting) inspector_hover(ins, x, y);
    else                   ins->hovered_mb = -1;
    if (over && igIsMouseClicked_Bool(ImGuiMouseButton_Left, false)) {
        selecting = true;
        inspector_press(ins, x, y);
    } else if (selecting && igIsMouseDown_Nil(ImGuiMouseButton_Left)) {
        inspector_drag(ins, x, y);
    } else if (selecting) {
        selecting = false;
        inspector_release(ins, x, y);
    }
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
        igSeparator();
        if (igMenuItem_Bool("Fit to the window", "F", app->viewport.fit, app->frame)) viewport_fit(&app->viewport);
        if (igMenuItem_Bool("Actual size", "1", false, app->frame))                   viewport_actual_size(&app->viewport);
        igSeparator();
        if (igBeginMenu("Theme", true)) {
            for (int i = 0; i < style_num_themes(); i++) {
                const char *name = style_theme_name(i);
                if (igMenuItem_Bool(name, NULL, !SDL_strcmp(name, style.name), true)) set_theme(name);
            }
            igEndMenu();
        }
        igEndMenu();
    }
    if (igBeginMenu("Inspector", true)) {
        const bool open = app->inspector_open;
        if (igMenuItem_Bool("Open", "I", open, true)) app_toggle_inspector(app);
        igSeparator();
        igMenuItem_BoolPtr("Macroblock grid", "G", &app->overlays.grid, open);
        igMenuItem_BoolPtr("Slice boundaries", "S", &app->overlays.slices, open);
        igMenuItem_BoolPtr("Motion vectors", "M", &app->overlays.vectors, open);
        igSeparator();
        igMenuItem_BoolPtr(STREAM_WINDOW, "Ctrl+1", &stream_open, open);
        igMenuItem_BoolPtr(MACROBLOCK_WINDOW, "Ctrl+2", &macroblock_open, open);
        if (igMenuItem_Bool("Reset the layout", NULL, false, open)) layout_reset = stream_open = macroblock_open = true;
        igEndMenu();
    }
    if (igBeginMenu("Help", true)) {
        if (igMenuItem_Bool("Controls", "F1", false, true)) controls_open = true;
        if (igMenuItem_Bool("About", NULL, false, true))    about_open = true;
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

static void inspector_status(const App *app) {
    const Inspector *ins = &app->inspector;
    char text[128] = "";
    if (app->peek >= 0) {
        Motion m;
        if (app->peeking) snprintf(text, sizeof(text), "reference picture");
        else snprintf(text, sizeof(text), "%s", inspector_motion(ins, app->peek, &m) ? "the reference is not decoded yet"
                                                                                     : "no reference: select an inter block that uses this list");
    } else if (ins->hovered_mb >= 0) {
        const int width = ins->info->width_mbs;
        snprintf(text, sizeof(text), "MB (%d, %d)  #%d", ins->hovered_mb % width, ins->hovered_mb / width, ins->hovered_mb);
    }
    igSameLine(0, 3 * igGetStyle()->ItemSpacing.x);
    widget_text(text, app->peek >= 0 && !app->peeking ? style.warning : style.text);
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
    if (app->frame) {
        const Undo264FrameInfo *info = &app->frame->info;
        format_fps(fps, sizeof(fps), s->fps);
        int len = snprintf(text, sizeof(text), "%dx%d   %s", info->width, info->height, fps);
        if (s->playing && s->shown_fps > 0) {
            snprintf(text + len, sizeof(text) - len, "   real speed: %.2fx", s->shown_fps / s->fps);
        }
        widget_text(text, style.text_dim);
        if (s->multiview) {
            igSameLine(0, -1);
            if (app->inspecting) {
                snprintf(text, sizeof(text), "MVC: view %d only, for the inspector", app->inspector.picture ? app->inspector.picture->view_id : 0);
                widget_text(text, style.text);
            } else if (app->output_issue) widget_text(app->output_issue, style.warning);
            else {
                int len = snprintf(text, sizeof(text), "MVC: %s%s", OUTPUT_NAMES[app->shown_output],
                                   app->swap_eyes && app->shown_output == VIDEO_ROW_INTERLEAVED ? ", eyes swapped" : "");
                if (app->shown_output != VIDEO_BASE_VIEW) snprintf(text + len, sizeof(text) - len, ", shift %d px", app->shift);
                widget_text(text, style.text);
            }
        }
        if (app->inspecting) inspector_status(app);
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

    char label[64];
    snprintf(label, sizeof(label), "%gx", app->status.speed);
    igSetNextItemWidth(style_scaled(style.speed_width));
    if (igBeginCombo("##speed", label, 0)) {
        speed_items(app);
        igEndCombo();
    }
    igSetItemTooltip("Speed");
    igSameLine(0, -1);
    if (app->return_to >= 0) {
        snprintf(label, sizeof(label), "Return to %d###return", app->return_to);
        if (igButton(label, (ImVec2_c) { 0, 0 })) app_return(app);
        igSetItemTooltip("The frame you left to see a reference");
        igSameLine(0, -1);
    }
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

static void overlay_bar(App *app) {
    const ImGuiStyle *s = igGetStyle();
    const float height  = igGetFrameHeight() + 2 * s->WindowPadding.y;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings;
    if (igBeginViewportSideBar("##overlays", igGetMainViewport(), ImGuiDir_Up, height, flags)) {
        OverlayOptions *o = &app->overlays;
        if (widget_toggle("Fit", "The whole picture (F)", app->viewport.fit)) viewport_fit(&app->viewport);
        igSameLine(0, -1);
        if (widget_toggle("1:1", "Actual size (1)", !app->viewport.fit && app->viewport.scale == 1)) viewport_actual_size(&app->viewport);
        igSameLine(0, 3 * s->ItemSpacing.x);
        if (widget_toggle("Grid", "Macroblock grid (G)", o->grid)) o->grid = !o->grid;
        igSameLine(0, -1);
        if (widget_toggle("Slices", "Slice boundaries (S)", o->slices)) o->slices = !o->slices;
        igSameLine(0, 3 * s->ItemSpacing.x);
        if (widget_toggle("Motion vectors", "Of the whole frame (M). The selection always shows its own", o->vectors)) o->vectors = !o->vectors;
        for (int l = 0; l < 2; l++) {
            igSameLine(0, -1);
            if (widget_toggle(l ? "L1" : "L0", l ? "Vectors to the pictures of list 1" : "Vectors to the pictures of list 0", o->lists[l])) {
                o->lists[l] = !o->lists[l];
            }
        }
        igSameLine(0, -1);
        widget_text("Length: linear", style.text_dim);
        igSameLine(0, -1);
        igSetNextItemWidth(style_scaled(style.log_width));
        igSliderFloat("##log", &o->log_length, 0, 1, "", ImGuiSliderFlags_AlwaysClamp);
        igSetItemTooltip("Shortens the longest vectors");
        igSameLine(0, -1);
        widget_text("log", style.text_dim);
    }
    igEnd();
}

/* the docks around the video. Returns the area that they leave */
static void dock_space(const App *app, ImVec2_c *pos, ImVec2_c *size) {
    const ImGuiID id = igGetID_Str("docks");
    if (layout_reset || !igDockBuilderGetNode(id)) {
        const ImVec2_c room = igGetMainViewport()->WorkSize;
        const float left  = style_scaled(style.left_dock_width) / room.x;
        const float right = style_scaled(style.right_dock_width) / room.x;
        ImGuiID left_id, right_id, middle_id = id;
        igDockBuilderRemoveNode(id);
        igDockBuilderAddNode(id, ImGuiDockNodeFlags_DockSpace);
        igDockBuilderSetNodeSize(id, room);
        igDockBuilderSplitNode(middle_id, ImGuiDir_Left, left < 0.4f ? left : 0.4f, &left_id, &middle_id);
        igDockBuilderSplitNode(middle_id, ImGuiDir_Right, right / (1 - left) < 0.5f ? right / (1 - left) : 0.5f, &right_id, &middle_id);
        igDockBuilderDockWindow(STREAM_WINDOW, left_id);
        igDockBuilderDockWindow(MACROBLOCK_WINDOW, right_id);
        igDockBuilderFinish(id);
        layout_reset = false;
    }

    /* when the inspector is closed, the docks keep their place without being shown */
    igDockSpaceOverViewport(id, igGetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode | ImGuiDockNodeFlags_NoDockingOverCentralNode
                                | (app->inspecting ? 0 : ImGuiDockNodeFlags_KeepAliveOnly), NULL);
    const ImGuiDockNode *middle = igDockBuilderGetCentralNode(id);
    if (app->inspecting && middle) {
        *pos  = middle->Pos;
        *size = middle->Size;
    }
}

static void inspector_windows(App *app) {
    if (stream_open)     gui_stream_window(app, &stream_open);
    if (macroblock_open) gui_macroblock_window(app, &macroblock_open);
    gui_reference_window(app);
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
    handle_mouse(app);
    const bool visible = igGetTime() - controls_shown_at < HIDE_DELAY;

    const ImGuiViewport *viewport = igGetMainViewport();
    ImVec2_c pos = viewport->Pos, size = viewport->Size;
    if (visible) {
        menu_bar(app);
        transport_bar(app);
        if (app->inspecting) overlay_bar(app);
    } else {
        igSetMouseCursor(ImGuiMouseCursor_None);
    }
    if (!app->fullscreen) {
        /* the bars take their room from the next frame on, which is not visible. In fullscreen they go over the video, for it
         * to not move when they appear */
        pos  = viewport->WorkPos;
        size = viewport->WorkSize;
    }
    dock_space(app, &pos, &size);
    if (app->inspecting) inspector_windows(app);
    if (controls_open)   gui_controls_window(&controls_open);
    if (about_open)      gui_about_window(&about_open);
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

void gui_draw(const App *app, int framebuffer_height) {
    const ImVec2_c density = igGetIO_Nil()->DisplayFramebufferScale;
    overlays_draw(app, framebuffer_height, density.y);
    ImGui_ImplOpenGL3_RenderDrawData(igGetDrawData());
}
