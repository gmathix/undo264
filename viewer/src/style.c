#include "style.h"

#include "imgui_c.h"


const Style style = {
    .window           = 0x232830,
    .popup            = 0x2a303a,
    .control          = 0x2f3641,
    .control_hovered  = 0x3b4452,
    .control_active   = 0x475264,
    .border           = 0x343b47,
    .text             = 0xe4e8ef,
    .text_dim         = 0x8b95a5,
    .accent           = 0x4c9aff,
    .warning          = 0xf5b84c,
    .error            = 0xff6b6b,
    .viewport         = 0x14161a,
    .timeline         = 0x343b47,
    .timeline_decoded = 0x56627a,

    .font_path        = NULL,
    .font_size        = 15,
    .padding_x        = 9,
    .padding_y        = 5,
    .spacing_x        = 8,
    .spacing_y        = 6,
    .bar_padding_x    = 12,
    .bar_padding_y    = 8,
    .rounding         = 4,
    .border_width     = 1,
    .icon_size        = 12,
    .timeline_height  = 4,
    .timeline_grab_radius = 6,
    .message_padding  = 16,
    .speed_width      = 76,
    .shift_width      = 160,
};


static float current_scale = 1;

float style_scaled(float size) {
    return size * current_scale;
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
    c[ImGuiCol_MenuBarBg]         = rgba(style.window, 1);
    c[ImGuiCol_PopupBg]           = rgba(style.popup, 1);
    c[ImGuiCol_Border]            = rgba(style.border, 1);
    c[ImGuiCol_Separator]         = rgba(style.border, 1);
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
}

void style_apply(float scale) {
    current_scale = scale;

    ImGuiStyle *s = igGetStyle();
    igStyleColorsDark(s);
    apply_colours(s->Colors);

    s->WindowPadding    = (ImVec2_c) { style.bar_padding_x * scale, style.bar_padding_y * scale };
    s->FramePadding     = (ImVec2_c) { style.padding_x * scale, style.padding_y * scale };
    s->ItemSpacing      = (ImVec2_c) { style.spacing_x * scale, style.spacing_y * scale };
    s->ItemInnerSpacing = s->ItemSpacing;
    s->FrameRounding    = style.rounding * scale;
    s->PopupRounding    = style.rounding * scale;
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
