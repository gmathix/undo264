#include "video_output.h"

#include <stdio.h>
#include <stdlib.h>

#include "colour.h"
#include "gl.h"


struct VideoOutput {
    GLuint program;
    GLuint vertex_array;           // empty, but OpenGL wants one
    GLuint textures[3];            // Y, Cb, Cr
    int    widths[3], heights[3];  // of the textures

    GLint u_matrix, u_offset, u_chroma_shift;

    bool   has_picture;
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

static const char *const FRAGMENT_SHADER =
    "#version 330 core\n"
    "in vec2 pos;\n"
    "out vec4 colour;\n"
    "uniform sampler2D planes[3];\n"
    "uniform mat3 matrix;\n"
    "uniform vec3 offset;\n"
    "uniform vec2 chroma_shift;\n"
    "void main() {\n"
    "    vec3 yuv = vec3(texture(planes[0], pos).r,\n"
    "                    texture(planes[1], pos + chroma_shift).r,\n"
    "                    texture(planes[2], pos + chroma_shift).r);\n"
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
    gl.UseProgram(vo->program);
    for (int c = 0; c < 3; c++) {
        const char name[] = { 'p', 'l', 'a', 'n', 'e', 's', '[', (char)('0' + c), ']', '\0' };
        gl.Uniform1i(gl.GetUniformLocation(vo->program, name), c);
    }
    gl.UseProgram(0);

    gl.GenVertexArrays(1, &vo->vertex_array);
    glGenTextures(3, vo->textures);
    for (int c = 0; c < 3; c++) {
        glBindTexture(GL_TEXTURE_2D, vo->textures[c]);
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
    glDeleteTextures(3, (*vo)->textures);
    gl.DeleteVertexArrays(1, &(*vo)->vertex_array);
    gl.DeleteProgram((*vo)->program);
    free(*vo);
    *vo = NULL;
}


void video_output_set_picture(VideoOutput *vo, const Undo264Picture *pic, const Undo264VUI *vui) {
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int c = 0; c < 3; c++) {
        const int width  = c == 0 ? pic->width_y  : pic->width_c;
        const int height = c == 0 ? pic->height_y : pic->height_c;

        glBindTexture(GL_TEXTURE_2D, vo->textures[c]);
        if (width != vo->widths[c] || height != vo->heights[c]) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
            vo->widths[c]  = width;
            vo->heights[c] = height;
        }
        glPixelStorei(GL_UNPACK_ROW_LENGTH, c == 0 ? pic->stride_y : pic->stride_c);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RED, GL_UNSIGNED_BYTE, pic->planes[c]);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);

    colour_get_conversion(vui, pic->width_y, pic->height_y, &vo->conversion);
    colour_get_chroma_shift(vui, vo->chroma_shift);
    vo->chroma_shift[0] /= (float)pic->width_c;
    vo->chroma_shift[1] /= (float)pic->height_c;
    vo->aspect = (double)pic->width_y * vui->sar_width / ((double)pic->height_y * vui->sar_height);
    vo->has_picture = true;
}

void video_output_clear(VideoOutput *vo) {
    vo->has_picture = false;
}

VideoRect video_output_fit(const VideoOutput *vo, VideoRect area) {
    if (!vo->has_picture || area.width <= 0 || area.height <= 0) return area;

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

void video_output_draw(VideoOutput *vo, VideoRect rect, int framebuffer_height) {
    if (!vo->has_picture || rect.width <= 0 || rect.height <= 0) return;

    glViewport(rect.x, framebuffer_height - rect.y - rect.height, rect.width, rect.height);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    gl.UseProgram(vo->program);
    gl.UniformMatrix3fv(vo->u_matrix, 1, GL_TRUE, &vo->conversion.matrix[0][0]);
    gl.Uniform3fv(vo->u_offset, 1, vo->conversion.offset);
    gl.Uniform2f(vo->u_chroma_shift, vo->chroma_shift[0], vo->chroma_shift[1]);
    for (int c = 0; c < 3; c++) {
        gl.ActiveTexture(GL_TEXTURE0 + c);
        glBindTexture(GL_TEXTURE_2D, vo->textures[c]);
    }
    gl.BindVertexArray(vo->vertex_array);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    gl.BindVertexArray(0);
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl.UseProgram(0);
}
