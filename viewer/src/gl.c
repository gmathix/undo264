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
