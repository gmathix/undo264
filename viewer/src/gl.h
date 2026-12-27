#ifndef VIEWER_GL_H
#define VIEWER_GL_H

/* OpenGL 3.3. The functions of OpenGL 1.1 are linked, the others are looked up by gl_load() */

#include <stdbool.h>

#define GL_GLEXT_PROTOTYPES 0
#include <SDL3/SDL_opengl.h>

#define GL_FUNCTIONS(X) \
    X(PFNGLACTIVETEXTUREPROC,           ActiveTexture) \
    X(PFNGLATTACHSHADERPROC,            AttachShader) \
    X(PFNGLBINDVERTEXARRAYPROC,         BindVertexArray) \
    X(PFNGLCOMPILESHADERPROC,           CompileShader) \
    X(PFNGLCREATEPROGRAMPROC,           CreateProgram) \
    X(PFNGLCREATESHADERPROC,            CreateShader) \
    X(PFNGLDELETEPROGRAMPROC,           DeleteProgram) \
    X(PFNGLDELETESHADERPROC,            DeleteShader) \
    X(PFNGLDELETEVERTEXARRAYSPROC,      DeleteVertexArrays) \
    X(PFNGLGENVERTEXARRAYSPROC,         GenVertexArrays) \
    X(PFNGLGETPROGRAMINFOLOGPROC,       GetProgramInfoLog) \
    X(PFNGLGETPROGRAMIVPROC,            GetProgramiv) \
    X(PFNGLGETSHADERINFOLOGPROC,        GetShaderInfoLog) \
    X(PFNGLGETSHADERIVPROC,             GetShaderiv) \
    X(PFNGLGETUNIFORMLOCATIONPROC,      GetUniformLocation) \
    X(PFNGLLINKPROGRAMPROC,             LinkProgram) \
    X(PFNGLSHADERSOURCEPROC,            ShaderSource) \
    X(PFNGLUNIFORM1IPROC,               Uniform1i) \
    X(PFNGLUNIFORM2FPROC,               Uniform2f) \
    X(PFNGLUNIFORM3FVPROC,              Uniform3fv) \
    X(PFNGLUNIFORMMATRIX3FVPROC,        UniformMatrix3fv) \
    X(PFNGLUSEPROGRAMPROC,              UseProgram)

typedef struct GLFunctions {
#define X(type, name) type name;
    GL_FUNCTIONS(X)
#undef X
} GLFunctions ;

/* gl.UseProgram() is glUseProgram(), and so on */
extern GLFunctions gl;

/* a context must be current. False if a function is missing */
bool gl_load(void);

#endif // VIEWER_GL_H
