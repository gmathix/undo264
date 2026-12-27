#include "style.h"

#include <string.h>

#include "imgui_c.h"


/* what does not depend on the theme */
#define COMMON \
    .grid             = 0xffffff, \
    .slices           = 0xff00ff, \
    .l0               = 0xeb3232, \
    .l1               = 0x3c78ff, \
    .direction        = 0x3ce65a, \
    .hovered          = 0x00e6ff, \
    .selected         = 0xffe100, \
    .outline          = 0x000000, \
    .highlight        = 0x00ffff, \
    .peek             = 0x00ffff, \
    .grid_alpha       = 0.35f, \
    .dim_alpha        = 0.7f, \
    .selected_alpha   = 0.14f, \
    .partition_alpha  = 0.12f, \
    .selected_partition_alpha = 0.45f, \
    .outline_alpha    = 0.8f, \
    \
    .font_path        = NULL, \
    .font_size        = 15, \
    .padding_x        = 9, \
    .padding_y        = 5, \
    .cell_padding_x   = 6, \
    .cell_padding_y   = 2, \
    .spacing_x        = 8, \
    .spacing_y        = 6, \
    .bar_padding_x    = 12, \
    .bar_padding_y    = 8, \
    .section_spacing  = 10, \
    .rounding         = 4, \
    .border_width     = 1, \
    .icon_size        = 12, \
    .timeline_height  = 4, \
    .timeline_grab_radius = 6, \
    .message_padding  = 16, \
    .speed_width      = 76, \
    .shift_width      = 160, \
    .log_width        = 120, \
    .left_dock_width  = 340, \
    .right_dock_width = 320, \
    .map_size         = 176, \
    .badge_padding    = 10, \
    .check_padding    = 2, \
    .dialog_width     = 480, \
    .dialog_height    = 560, \
    \
    .grid_width       = 1, \
    .slices_width     = 3, \
    .vector_width     = 1.5f, \
    .marker_width     = 2, \
    .partition_width  = 1, \
    .selected_vector_width   = 4, \
    .selected_vector_outline = 7, \
    .dot_size         = 10, \
    .head_visible     = 7

static const Style THEMES[] = {
    {
        .name             = "Slate",
        .window           = 0x232830,
        .popup            = 0x2a303a,
        .title            = 0x1b1e24,
        .row              = 0x2a303a,
        .control          = 0x2f3641,
        .control_hovered  = 0x3b4452,
        .control_active   = 0x475264,
        .border           = 0x343b47,
        .text             = 0xe4e8ef,
        .text_dim         = 0x8b95a5,
        .accent           = 0x4c9aff,
        .accent_text      = 0x0b1220,
        .warning          = 0xf5b84c,
        .error            = 0xff6b6b,
        .viewport         = 0x14161a,
        .timeline         = 0x343b47,
        .timeline_decoded = 0x56627a,
        .intra            = 0xc2556a,
        .inter            = 0x3d7fd6,
        .skipped          = 0x6b7686,
        .badge_text       = 0xffffff,
        .map_background   = 0x14161a,
        .map_block        = 0x3a4250,
        .map_border       = 0x8b95a5,
        .map_selected     = 0xa08a20,
        .map_direction    = 0xff7a7a,
        .ref_cell         = 0x343b47,
        .ref_empty        = 0x1b1e24,
        .ref_used         = 0x4ade80,
        .ref_l0           = 0xb8434a,
        .ref_l1           = 0x3b6fd4,
        .ref_slot         = 0x8f8a3a,
        .ref_selected     = 0xe5b800,
        .ref_selected_text = 0x111111,
        COMMON,
    }, {
        .name             = "Midnight",
        .window           = 0x16182d,
        .popup            = 0x1e2140,
        .title            = 0x0f1020,
        .row              = 0x1e2140,
        .control          = 0x232750,
        .control_hovered  = 0x2c3060,
        .control_active   = 0x3a3f7a,
        .border           = 0x2c3060,
        .text             = 0xe6e6fa,
        .text_dim         = 0x8284b0,
        .accent           = 0x9d7cff,
        .accent_text      = 0x12082b,
        .warning          = 0xf5b84c,
        .error            = 0xff7a90,
        .viewport         = 0x080913,
        .timeline         = 0x2c3060,
        .timeline_decoded = 0x4b5190,
        .intra            = 0xc0507a,
        .inter            = 0x5a6ee0,
        .skipped          = 0x5f6490,
        .badge_text       = 0xffffff,
        .map_background   = 0x080913,
        .map_block        = 0x2a2e5a,
        .map_border       = 0x8284b0,
        .map_selected     = 0x9d8626,
        .map_direction    = 0xff8fa3,
        .ref_cell         = 0x2c3060,
        .ref_empty        = 0x0f1020,
        .ref_used         = 0x5eead4,
        .ref_l0           = 0xb8435f,
        .ref_l1           = 0x4a66e0,
        .ref_slot         = 0x8c7a3a,
        .ref_selected     = 0xe5b800,
        .ref_selected_text = 0x111111,
        COMMON,
    }, {
        .name             = "Daylight",
        .window           = 0xffffff,
        .popup            = 0xffffff,
        .title            = 0xeef0f4,
        .row              = 0xf3f5f8,
        .control          = 0xe6e9ef,
        .control_hovered  = 0xd9dee7,
        .control_active   = 0xc9d0dc,
        .border           = 0xcdd3dd,
        .text             = 0x1d2330,
        .text_dim         = 0x6a7587,
        .accent           = 0x2563eb,
        .accent_text      = 0xffffff,
        .warning          = 0xa86200,
        .error            = 0xc62828,
        .viewport         = 0xd9dde4,
        .timeline         = 0xcdd3dd,
        .timeline_decoded = 0x9aa6ba,
        .intra            = 0xc2556a,
        .inter            = 0x2f6fd0,
        .skipped          = 0x7a8596,
        .badge_text       = 0xffffff,
        .map_background   = 0xf3f5f8,
        .map_block        = 0xdfe4ec,
        .map_border       = 0x6a7587,
        .map_selected     = 0xf9d55c,
        .map_direction    = 0xd03a4a,
        .ref_cell         = 0xdfe4ec,
        .ref_empty        = 0xf3f5f8,
        .ref_used         = 0x15803d,
        .ref_l0           = 0xf2b0b4,
        .ref_l1           = 0xa9c6fa,
        .ref_slot         = 0xe8e0a0,
        .ref_selected     = 0xf5b700,
        .ref_selected_text = 0x111111,
        COMMON,
    },
};

Style style = { .name = NULL };


static float current_scale = 1;

float style_scaled(float size) {
    return size * current_scale;
}

int style_num_themes(void) {
    return (int)(sizeof(THEMES) / sizeof(THEMES[0]));
}

const char *style_theme_name(int theme) {
    return THEMES[theme].name;
}

bool style_set_theme(const char *name) {
    for (int i = 0; i < style_num_themes(); i++) {
        if (!strcmp(THEMES[i].name, name)) {
            style = THEMES[i];
            return true;
        }
    }
    return false;
}


static ImVec4_c rgba(Colour colour, float alpha) {
    return (ImVec4_c) {
        (float)(colour >> 16 & 0xff) / 255, (float)(colour >> 8 & 0xff) / 255, (float)(colour & 0xff) / 255, alpha,
    };
}

static void apply_colours(ImVec4_c *c) {
    c[ImGuiCol_Text]              = rgba(style.text, 1);
    c[ImGuiCol_TextDisabled]      = rgba(style.text_dim, 1);
    c[ImGuiCol_WindowBg]          = rgba(style.window, 1);
    c[ImGuiCol_ChildBg]           = rgba(style.window, 0);
    c[ImGuiCol_MenuBarBg]         = rgba(style.window, 1);
    c[ImGuiCol_PopupBg]           = rgba(style.popup, 1);
    c[ImGuiCol_Border]            = rgba(style.border, 1);
    c[ImGuiCol_Separator]         = rgba(style.border, 1);
    c[ImGuiCol_SeparatorHovered]  = rgba(style.accent, 0.7f);
    c[ImGuiCol_SeparatorActive]   = rgba(style.accent, 1);
    c[ImGuiCol_FrameBg]           = rgba(style.control, 1);
    c[ImGuiCol_FrameBgHovered]    = rgba(style.control_hovered, 1);
    c[ImGuiCol_FrameBgActive]     = rgba(style.control_active, 1);
    c[ImGuiCol_Button]            = rgba(style.control, 1);
    c[ImGuiCol_ButtonHovered]     = rgba(style.control_hovered, 1);
    c[ImGuiCol_ButtonActive]      = rgba(style.control_active, 1);
    c[ImGuiCol_Header]            = rgba(style.accent, 0.35f);   // selected items
    c[ImGuiCol_HeaderHovered]     = rgba(style.control_hovered, 1);
    c[ImGuiCol_HeaderActive]      = rgba(style.control_active, 1);
    c[ImGuiCol_CheckMark]         = rgba(style.accent, 1);
    c[ImGuiCol_SliderGrab]        = rgba(style.accent, 1);
    c[ImGuiCol_SliderGrabActive]  = rgba(style.accent, 1);
    c[ImGuiCol_ScrollbarBg]       = rgba(style.window, 0);
    c[ImGuiCol_ScrollbarGrab]     = rgba(style.control_hovered, 1);
    c[ImGuiCol_ScrollbarGrabHovered] = rgba(style.control_active, 1);
    c[ImGuiCol_ScrollbarGrabActive]  = rgba(style.text_dim, 1);
    c[ImGuiCol_ResizeGrip]        = rgba(style.control_hovered, 1);
    c[ImGuiCol_ResizeGripHovered] = rgba(style.accent, 0.7f);
    c[ImGuiCol_ResizeGripActive]  = rgba(style.accent, 1);
    c[ImGuiCol_TitleBg]           = rgba(style.title, 1);
    c[ImGuiCol_TitleBgActive]     = rgba(style.title, 1);
    c[ImGuiCol_TitleBgCollapsed]  = rgba(style.title, 1);
    c[ImGuiCol_Tab]               = rgba(style.title, 1);
    c[ImGuiCol_TabHovered]        = rgba(style.control_hovered, 1);
    c[ImGuiCol_TabSelected]       = rgba(style.window, 1);
    c[ImGuiCol_TabSelectedOverline] = rgba(style.accent, 1);
    c[ImGuiCol_TabDimmed]         = rgba(style.title, 1);
    c[ImGuiCol_TabDimmedSelected] = rgba(style.window, 1);
    c[ImGuiCol_TabDimmedSelectedOverline] = rgba(style.border, 1);
    c[ImGuiCol_DockingPreview]    = rgba(style.accent, 0.5f);
    c[ImGuiCol_DockingEmptyBg]    = rgba(style.viewport, 1);
    c[ImGuiCol_TableHeaderBg]     = rgba(style.title, 1);
    c[ImGuiCol_TableBorderStrong] = rgba(style.border, 1);
    c[ImGuiCol_TableBorderLight]  = rgba(style.border, 1);
    c[ImGuiCol_TableRowBg]        = rgba(style.window, 0);
    c[ImGuiCol_TableRowBgAlt]     = rgba(style.row, 1);
    c[ImGuiCol_TreeLines]         = rgba(style.border, 1);
}

void style_apply(float scale) {
    current_scale = scale;

    ImGuiStyle *s = igGetStyle();
    igStyleColorsDark(s);
    apply_colours(s->Colors);

    s->WindowPadding    = (ImVec2_c) { style.bar_padding_x * scale, style.bar_padding_y * scale };
    s->FramePadding     = (ImVec2_c) { style.padding_x * scale, style.padding_y * scale };
    s->CellPadding      = (ImVec2_c) { style.cell_padding_x * scale, style.cell_padding_y * scale };
    s->ItemSpacing      = (ImVec2_c) { style.spacing_x * scale, style.spacing_y * scale };
    s->ItemInnerSpacing = s->ItemSpacing;
    s->FrameRounding    = style.rounding * scale;
    s->PopupRounding    = style.rounding * scale;
    s->GrabRounding     = style.rounding * scale;
    s->WindowRounding   = 0;
    s->WindowBorderSize = 0;
    s->PopupBorderSize  = style.border_width;

    ImFontAtlas *fonts = igGetIO_Nil()->Fonts;
    if (fonts->Fonts.Size == 0) {
        if (!style.font_path || !ImFontAtlas_AddFontFromFileTTF(fonts, style.font_path, 0, NULL, NULL)) {
            ImFontAtlas_AddFontDefaultVector(fonts, NULL);
        }
    }
    s->FontSizeBase = style.font_size;
    s->FontScaleDpi = scale;
}
