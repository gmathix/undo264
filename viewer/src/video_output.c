#include "video_output.h"

#include <stdio.h>
#include <stdlib.h>

#include "colour.h"
#include "gl.h"


#define MAX_VIEWS 2
#define NUM_TEXTURES (3 * MAX_VIEWS)

struct VideoOutput {
    GLuint program;
    GLuint vertex_array;           // empty, but OpenGL wants one
    GLuint textures[NUM_TEXTURES]; // Y, Cb, Cr of the base view, then of the other one
    int    widths[NUM_TEXTURES], heights[NUM_TEXTURES];

    GLint u_matrix, u_offset, u_chroma_shift, u_mode, u_swap_eyes, u_shift, u_framebuffer_height;

    int    num_views;              // 0: no picture, 1: only the base view, 2
    double aspect;                 // width / height on the screen
    ColourConversion conversion;
    float  chroma_shift[2];        // in texture coordinates
};


/* a rectangle that covers the viewport */
static const char *const VERTEX_SHADER =
    "#version 330 core\n"
    "out vec2 pos;\n"
    "void main() {\n"
    "    pos = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "    gl_Position = vec4(2.0*pos.x - 1.0, 1.0 - 2.0*pos.y, 0.0, 1.0);\n"
    "}\n";

_Static_assert(VIDEO_ROW_INTERLEAVED == 1 && VIDEO_BLEND == 2, "the fragment shader has these values");

static const char *const FRAGMENT_SHADER =
    "#version 330 core\n"
    "in vec2 pos;\n"
    "out vec4 colour;\n"
    "uniform sampler2D planes[6];\n"
    "uniform mat3 matrix;\n"
    "uniform vec3 offset;\n"
    "uniform vec2 chroma_shift;\n"
    "uniform int mode;\n"  /* VideoMode */
    "uniform int swap_eyes;\n"
    "uniform vec2 shift;\n"  /* of the base view and of the other one, to the right */
    "uniform int framebuffer_height;\n"
    "vec3 base_view() {\n"
    "    vec2 p = pos - vec2(shift.x, 0.0);\n"
    "    if (p.x < 0.0 || p.x > 1.0) return offset;\n"  /* black */
    "    return vec3(textureLod(planes[0], p, 0.0).r,\n"
    "                textureLod(planes[1], p + chroma_shift, 0.0).r,\n"
    "                textureLod(planes[2], p + chroma_shift, 0.0).r);\n"
    "}\n"
    "vec3 other_view() {\n"
    "    vec2 p = pos - vec2(shift.y, 0.0);\n"
    "    if (p.x < 0.0 || p.x > 1.0) return offset;\n"
    "    return vec3(textureLod(planes[3], p, 0.0).r,\n"
    "                textureLod(planes[4], p + chroma_shift, 0.0).r,\n"
    "                textureLod(planes[5], p + chroma_shift, 0.0).r);\n"
    "}\n"
    "void main() {\n"
    "    vec3 yuv;\n"
    "    if (mode == 1) {\n"
    "        int row = framebuffer_height - 1 - int(gl_FragCoord.y);\n"  /* from the top */
    "        yuv = ((row + swap_eyes) & 1) == 0 ? base_view() : other_view();\n"
    "    } else if (mode == 2) {\n"
    "        yuv = 0.5 * (base_view() + other_view());\n"
    "    } else {\n"
    "        yuv = base_view();\n"
    "    }\n"
    "    colour = vec4(matrix * (yuv - offset), 1.0);\n"
    "}\n";


static GLuint compile_shader(GLenum type, const char *source, char *error, size_t error_size) {
    const GLuint shader = gl.CreateShader(type);
    gl.ShaderSource(shader, 1, &source, NULL);
    gl.CompileShader(shader);

    GLint ok;
    gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) return shader;
    gl.GetShaderInfoLog(shader, (GLsizei)error_size, NULL, error);
    gl.DeleteShader(shader);
    return 0;
}

static GLuint link_program(char *error, size_t error_size) {
    const GLuint vertex   = compile_shader(GL_VERTEX_SHADER, VERTEX_SHADER, error, error_size);
    const GLuint fragment = vertex ? compile_shader(GL_FRAGMENT_SHADER, FRAGMENT_SHADER, error, error_size) : 0;
    GLuint program = 0;
    if (fragment) {
        program = gl.CreateProgram();
        gl.AttachShader(program, vertex);
        gl.AttachShader(program, fragment);
        gl.LinkProgram(program);

        GLint ok;
        gl.GetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) {
            gl.GetProgramInfoLog(program, (GLsizei)error_size, NULL, error);
            gl.DeleteProgram(program);
            program = 0;
        }
    }
    gl.DeleteShader(vertex);
    gl.DeleteShader(fragment);
    return program;
}


VideoOutput *video_output_create(char *error, size_t error_size) {
    if (!gl_load()) {
        snprintf(error, error_size, "OpenGL 3.3 is not supported");
        return NULL;
    }
    VideoOutput *vo = calloc(1, sizeof(*vo));
    if (!vo) {
        snprintf(error, error_size, "out of memory");
        return NULL;
    }
    if (!(vo->program = link_program(error, error_size))) {
        free(vo);
        return NULL;
    }

    vo->u_matrix       = gl.GetUniformLocation(vo->program, "matrix");
    vo->u_offset       = gl.GetUniformLocation(vo->program, "offset");
    vo->u_chroma_shift = gl.GetUniformLocation(vo->program, "chroma_shift");
    vo->u_mode         = gl.GetUniformLocation(vo->program, "mode");
    vo->u_swap_eyes    = gl.GetUniformLocation(vo->program, "swap_eyes");
    vo->u_shift        = gl.GetUniformLocation(vo->program, "shift");
    vo->u_framebuffer_height = gl.GetUniformLocation(vo->program, "framebuffer_height");
    gl.UseProgram(vo->program);
    for (int i = 0; i < NUM_TEXTURES; i++) {
        char name[32];
        snprintf(name, sizeof(name), "planes[%d]", i);
        gl.Uniform1i(gl.GetUniformLocation(vo->program, name), i);
    }
    gl.UseProgram(0);

    gl.GenVertexArrays(1, &vo->vertex_array);
    glGenTextures(NUM_TEXTURES, vo->textures);
    for (int i = 0; i < NUM_TEXTURES; i++) {
        glBindTexture(GL_TEXTURE_2D, vo->textures[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return vo;
}

void video_output_destroy(VideoOutput **vo) {
    if (!*vo) return;
    glDeleteTextures(NUM_TEXTURES, (*vo)->textures);
    gl.DeleteVertexArrays(1, &(*vo)->vertex_array);
    gl.DeleteProgram((*vo)->program);
    free(*vo);
    *vo = NULL;
}


/* view is the position of the picture in the pair */
static void upload_picture(VideoOutput *vo, int view, const Undo264Picture *pic) {
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int c = 0; c < 3; c++) {
        const int i      = 3 * view + c;
        const int width  = c == 0 ? pic->width_y  : pic->width_c;
        const int height = c == 0 ? pic->height_y : pic->height_c;

        glBindTexture(GL_TEXTURE_2D, vo->textures[i]);
        if (width != vo->widths[i] || height != vo->heights[i]) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
            vo->widths[i]  = width;
            vo->heights[i] = height;
        }
        glPixelStorei(GL_UNPACK_ROW_LENGTH, c == 0 ? pic->stride_y : pic->stride_c);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RED, GL_UNSIGNED_BYTE, pic->planes[c]);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void video_output_set_pictures(VideoOutput *vo, const Undo264Picture *base, const Undo264Picture *other, const Undo264VUI *vui) {
    vo->num_views = other ? 2 : 1;
    upload_picture(vo, 0, base);
    if (other) upload_picture(vo, 1, other);

    /* every view has the same size */
    const Undo264Picture *pic = base;
    colour_get_conversion(vui, pic->width_y, pic->height_y, &vo->conversion);
    colour_get_chroma_shift(vui, vo->chroma_shift);
    vo->chroma_shift[0] /= (float)pic->width_c;
    vo->chroma_shift[1] /= (float)pic->height_c;
    vo->aspect = (double)pic->width_y * vui->sar_width / ((double)pic->height_y * vui->sar_height);
}

void video_output_clear(VideoOutput *vo) {
    vo->num_views = 0;
}

VideoRect video_output_fit(const VideoOutput *vo, VideoRect area) {
    if (vo->num_views == 0 || area.width <= 0 || area.height <= 0) return area;

    int width  = area.width;
    int height = (int)(width / vo->aspect + 0.5);
    if (height > area.height) {
        height = area.height;
        width  = (int)(height * vo->aspect + 0.5);
    }
    if (width  < 1) width  = 1;
    if (height < 1) height = 1;
    return (VideoRect) { area.x + (area.width - width) / 2, area.y + (area.height - height) / 2, width, height };
}

void video_output_draw(VideoOutput *vo, VideoRect rect, int framebuffer_height, const VideoOptions *options) {
    if (vo->num_views == 0 || rect.width <= 0 || rect.height <= 0) return;

    glViewport(rect.x, framebuffer_height - rect.y - rect.height, rect.width, rect.height);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    gl.UseProgram(vo->program);
    gl.UniformMatrix3fv(vo->u_matrix, 1, GL_TRUE, &vo->conversion.matrix[0][0]);
    gl.Uniform3fv(vo->u_offset, 1, vo->conversion.offset);
    gl.Uniform2f(vo->u_chroma_shift, vo->chroma_shift[0], vo->chroma_shift[1]);
    /* whole samples, to not blur the picture. The two halves are the same view when the other one is missing */
    const int   shift = options->mode != VIDEO_BASE_VIEW && vo->num_views == 2 ? options->shift : 0;
    const float width = (float)vo->widths[0];
    gl.Uniform2f(vo->u_shift, (float)-(shift / 2) / width, (float)(shift - shift / 2) / width);
    gl.Uniform1i(vo->u_mode, (GLint)options->mode);
    gl.Uniform1i(vo->u_swap_eyes, options->swap_eyes);
    gl.Uniform1i(vo->u_framebuffer_height, framebuffer_height);
    for (int i = 0; i < NUM_TEXTURES; i++) {
        gl.ActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, vo->textures[i < 3 * vo->num_views ? i : i - 3]);
    }
    gl.BindVertexArray(vo->vertex_array);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    gl.BindVertexArray(0);
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl.UseProgram(0);
}
