#include "shapes.h"

#include "gl.h"


/* a box, or the line and the two sides of the head, each of them made of two triangles */
#define VERTICES_PER_QUAD 6
#define QUADS_PER_ARROW 3

static struct {
    GLuint program;
    GLint u_area, u_origin, u_scale, u_kind, u_width, u_log_length, u_head, u_colour;
} state;

_Static_assert(SHAPE_BOX == 0 && SHAPE_LINE == 1 && SHAPE_ARROW == 2, "the shaders have these values");

static const char *const VERTEX_SHADER =
    "#version 330 core\n"
    "layout(location = 0) in vec4 shape;\n"  /* Shape */
    "uniform vec2 area;\n"      /* in pixels, like everything that does not come from shape */
    "uniform vec2 origin;\n"    /* of the coded picture, from the top left corner of the area */
    "uniform vec2 scale;\n"
    "uniform int kind;\n"
    "uniform float width;\n"
    "uniform float log_length;\n"
    "uniform vec3 head;\n"      /* min, max, length of the shortest arrow that has one */
    "out vec2 pixel;\n"
    "flat out vec2 from;\n"
    "flat out vec2 to;\n"
    "const int CORNERS[6] = int[6](0, 1, 2, 2, 1, 3);\n"
    "const float KNEE = 8.0;\n"  /* the vectors that are shorter than this do not change much on the logarithmic scale */
    "void main() {\n"
    "    int  corner = CORNERS[gl_VertexID % 6];\n"
    "    vec2 side   = vec2(corner & 1, corner >> 1);\n"
    "    if (kind == 0) {\n"
    "        pixel = origin + scale * (shape.xy + side * shape.zw);\n"
    "        from = to = pixel;\n"
    "    } else {\n"
    "        vec2  vector = shape.zw;\n"
    "        float len    = length(vector);\n"
    "        if (kind == 2 && len > 0.0) {\n"
    "            float shown = mix(len, KNEE * log(1.0 + len / KNEE), log_length);\n"
    "            vector *= shown / len;\n"
    "            len = shown;\n"
    "        }\n"
    "        to = origin + scale * shape.xy;\n"
    "        int part = gl_VertexID / 6;\n"
    "        if (part == 0) {\n"
    "            from = to - scale * vector;\n"
    "        } else {\n"
    "            if (length(scale * vector) < head.z) {\n"
    "                gl_Position = vec4(2.0, 2.0, 2.0, 1.0);\n"  /* not visible */
    "                pixel = from = to;\n"
    "                return;\n"
    "            }\n"
    "            float angle = part == 1 ? 0.436 : -0.436;\n"  /* 25 degrees */
    "            vec2  back  = -vector / len * min(clamp(0.35 * len, head.x, head.y), 0.6 * len);\n"
    "            back = vec2(back.x * cos(angle) - back.y * sin(angle), back.x * sin(angle) + back.y * cos(angle));\n"
    "            from = to + scale * back;\n"
    "        }\n"
    "        vec2 along = to - from;\n"
    "        along = length(along) > 0.0001 ? normalize(along) : vec2(1.0, 0.0);\n"
    "        float radius = 0.5 * width + 1.0;\n"  /* one more pixel, for the edge to be smooth */
    "        pixel = mix(from - along * radius, to + along * radius, side.x)\n"
    "              + vec2(-along.y, along.x) * radius * (2.0 * side.y - 1.0);\n"
    "    }\n"
    "    vec2 position = 2.0 * pixel / area - 1.0;\n"
    "    gl_Position = vec4(position.x, -position.y, 0.0, 1.0);\n"
    "}\n";

static const char *const FRAGMENT_SHADER =
    "#version 330 core\n"
    "in vec2 pixel;\n"
    "flat in vec2 from;\n"
    "flat in vec2 to;\n"
    "uniform int kind;\n"
    "uniform float width;\n"
    "uniform vec4 colour;\n"
    "out vec4 result;\n"
    "void main() {\n"
    "    float coverage = 1.0;\n"
    "    if (kind != 0) {\n"
    "        vec2  along  = to - from;\n"
    "        float square = dot(along, along);\n"
    "        float t = square > 0.0 ? clamp(dot(pixel - from, along) / square, 0.0, 1.0) : 0.0;\n"
    "        coverage = clamp(0.5 * width + 0.5 - distance(pixel, from + t * along), 0.0, 1.0);\n"
    "    }\n"
    "    result = vec4(colour.rgb, colour.a * coverage);\n"
    "}\n";


bool shapes_init(char *error, size_t error_size) {
    state.program = gl_link_program(VERTEX_SHADER, FRAGMENT_SHADER, error, error_size);
    if (!state.program) return false;
    state.u_area       = gl.GetUniformLocation(state.program, "area");
    state.u_origin     = gl.GetUniformLocation(state.program, "origin");
    state.u_scale      = gl.GetUniformLocation(state.program, "scale");
    state.u_kind       = gl.GetUniformLocation(state.program, "kind");
    state.u_width      = gl.GetUniformLocation(state.program, "width");
    state.u_log_length = gl.GetUniformLocation(state.program, "log_length");
    state.u_head       = gl.GetUniformLocation(state.program, "head");
    state.u_colour     = gl.GetUniformLocation(state.program, "colour");
    return true;
}

void shapes_shutdown(void) {
    gl.DeleteProgram(state.program);
    state.program = 0;
}


void shape_buffer_set(ShapeBuffer *b, const ShapeArray *shapes) {
    b->count = shapes->count;
    if (b->count == 0) return;
    if (!b->buffer) {
        gl.GenBuffers(1, &b->buffer);
        gl.GenVertexArrays(1, &b->vertex_array);
        gl.BindVertexArray(b->vertex_array);
        gl.BindBuffer(GL_ARRAY_BUFFER, b->buffer);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Shape), NULL);
        gl.VertexAttribDivisor(0, 1);  // one per shape, and not per vertex
        gl.BindVertexArray(0);
    }
    gl.BindBuffer(GL_ARRAY_BUFFER, b->buffer);
    gl.BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)b->count * (GLsizeiptr)sizeof(Shape), shapes->items, GL_DYNAMIC_DRAW);
    gl.BindBuffer(GL_ARRAY_BUFFER, 0);
}

void shape_buffer_free(ShapeBuffer *b) {
    if (b->buffer) {
        gl.DeleteBuffers(1, &b->buffer);
        gl.DeleteVertexArrays(1, &b->vertex_array);
    }
    *b = (ShapeBuffer) { 0 };
}


void shapes_begin(const ShapeTransform *t) {
    const float scale_x = (float)t->picture.width / (float)t->width, scale_y = (float)t->picture.height / (float)t->height;

    /* the part of the picture that is in the area */
    int left   = t->picture.x - t->area.x, right  = left + t->picture.width;
    int top    = t->picture.y - t->area.y, bottom = top + t->picture.height;
    gl.UseProgram(state.program);
    gl.Uniform2f(state.u_area, (float)t->area.width, (float)t->area.height);
    gl.Uniform2f(state.u_origin, (float)left - (float)t->crop_left * scale_x, (float)top - (float)t->crop_top * scale_y);
    gl.Uniform2f(state.u_scale, scale_x, scale_y);

    if (left < 0) left = 0;
    if (top  < 0) top  = 0;
    if (right  > t->area.width)  right  = t->area.width;
    if (bottom > t->area.height) bottom = t->area.height;
    if (right  < left) right  = left;
    if (bottom < top)  bottom = top;
    glViewport(t->area.x, t->framebuffer_height - t->area.y - t->area.height, t->area.width, t->area.height);
    glScissor(t->area.x + left, t->framebuffer_height - t->area.y - bottom, right - left, bottom - top);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void shapes_draw(const ShapeBuffer *b, const ShapeOptions *o) {
    if (b->count == 0) return;
    gl.Uniform1i(state.u_kind, (GLint)o->kind);
    gl.Uniform1f(state.u_width, o->width);
    gl.Uniform1f(state.u_log_length, o->log_length);
    gl.Uniform3f(state.u_head, o->head_min, o->head_max, o->head_visible);
    gl.Uniform4f(state.u_colour, o->colour[0], o->colour[1], o->colour[2], o->colour[3]);
    gl.BindVertexArray(b->vertex_array);
    gl.DrawArraysInstanced(GL_TRIANGLES, 0, o->kind == SHAPE_ARROW ? QUADS_PER_ARROW * VERTICES_PER_QUAD : VERTICES_PER_QUAD, b->count);
}

void shapes_end(void) {
    gl.BindVertexArray(0);
    gl.UseProgram(0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
}
