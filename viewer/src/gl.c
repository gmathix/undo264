#include "gl.h"

#include <SDL3/SDL.h>

GLFunctions gl;

bool gl_load(void) {
    bool ok = true;
#define X(type, name) ok = (gl.name = (type)SDL_GL_GetProcAddress("gl" #name)) && ok;
    GL_FUNCTIONS(X)
#undef X
    return ok;
}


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

GLuint gl_link_program(const char *vertex_shader, const char *fragment_shader, char *error, size_t error_size) {
    const GLuint vertex   = compile_shader(GL_VERTEX_SHADER, vertex_shader, error, error_size);
    const GLuint fragment = vertex ? compile_shader(GL_FRAGMENT_SHADER, fragment_shader, error, error_size) : 0;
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
