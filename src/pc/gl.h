/* gl.h - the OpenGL 3.3 functions the PC version uses, loaded at start through SDL
 * (Windows only hands out OpenGL 1.1 directly, everything newer has to be looked up). */
#ifndef PC_GL_H
#define PC_GL_H

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#endif
#include <SDL.h>
#include <SDL_opengl.h>
#ifdef _WIN32
/* names windows.h takes that the game uses for its own things */
#undef RGB
#undef PLANES
#undef near
#undef far
#undef ERROR
#undef TRANSPARENT
#undef OPAQUE
#undef DIFFERENCE
#endif

#ifndef APIENTRY
#define APIENTRY
#endif

/* the few names and numbers that older SDL_opengl.h files may not have */
#ifndef GL_ZERO_TO_ONE
#define GL_ZERO_TO_ONE 0x935F
#endif
#ifndef GL_DEPTH_COMPONENT32F
#define GL_DEPTH_COMPONENT32F 0x8CAC
#endif
typedef char GLchar_t;
typedef ptrdiff_t GLsizeiptr_t;
typedef ptrdiff_t GLintptr_t;

#define PC_GL_FUNCS(X) \
    X(void, glGenBuffers, (GLsizei n, GLuint *b)) \
    X(void, glDeleteBuffers, (GLsizei n, const GLuint *b)) \
    X(void, glBindBuffer, (GLenum t, GLuint b)) \
    X(void, glBufferData, (GLenum t, GLsizeiptr_t s, const void *d, GLenum u)) \
    X(void, glBufferSubData, (GLenum t, GLintptr_t o, GLsizeiptr_t s, const void *d)) \
    X(void, glGenVertexArrays, (GLsizei n, GLuint *a)) \
    X(void, glBindVertexArray, (GLuint a)) \
    X(void, glEnableVertexAttribArray, (GLuint i)) \
    X(void, glVertexAttribPointer, (GLuint i, GLint n, GLenum t, GLboolean norm, GLsizei stride, const void *p)) \
    X(GLuint, glCreateShader, (GLenum t)) \
    X(void, glShaderSource, (GLuint s, GLsizei n, const GLchar_t *const *src, const GLint *len)) \
    X(void, glCompileShader, (GLuint s)) \
    X(void, glGetShaderiv, (GLuint s, GLenum p, GLint *v)) \
    X(void, glGetShaderInfoLog, (GLuint s, GLsizei n, GLsizei *len, GLchar_t *log)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint p, GLuint s)) \
    X(void, glBindAttribLocation, (GLuint p, GLuint i, const GLchar_t *name)) \
    X(void, glLinkProgram, (GLuint p)) \
    X(void, glGetProgramiv, (GLuint p, GLenum q, GLint *v)) \
    X(void, glGetProgramInfoLog, (GLuint p, GLsizei n, GLsizei *len, GLchar_t *log)) \
    X(void, glUseProgram, (GLuint p)) \
    X(GLint, glGetUniformLocation, (GLuint p, const GLchar_t *name)) \
    X(void, glUniform1i, (GLint l, GLint v)) \
    X(void, glUniform1f, (GLint l, GLfloat v)) \
    X(void, glUniform2f, (GLint l, GLfloat a, GLfloat b)) \
    X(void, glUniform4f, (GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d)) \
    X(void, glActiveTexture, (GLenum t)) \
    X(void, glGenerateMipmap, (GLenum t)) \
    X(void, glGenFramebuffers, (GLsizei n, GLuint *f)) \
    X(void, glDeleteFramebuffers, (GLsizei n, const GLuint *f)) \
    X(void, glBindFramebuffer, (GLenum t, GLuint f)) \
    X(void, glFramebufferTexture2D, (GLenum t, GLenum a, GLenum tt, GLuint tex, GLint lvl)) \
    X(void, glFramebufferRenderbuffer, (GLenum t, GLenum a, GLenum rt, GLuint rb)) \
    X(GLenum, glCheckFramebufferStatus, (GLenum t)) \
    X(void, glGenRenderbuffers, (GLsizei n, GLuint *r)) \
    X(void, glDeleteRenderbuffers, (GLsizei n, const GLuint *r)) \
    X(void, glBindRenderbuffer, (GLenum t, GLuint r)) \
    X(void, glRenderbufferStorage, (GLenum t, GLenum f, GLsizei w, GLsizei h)) \
    X(void, glRenderbufferStorageMultisample, (GLenum t, GLsizei s, GLenum f, GLsizei w, GLsizei h)) \
    X(void, glBlitFramebuffer, (GLint a, GLint b, GLint c, GLint d, GLint e, GLint f, GLint g, GLint h, GLbitfield m, GLenum fl)) \
    X(void, glBlendFuncSeparate, (GLenum a, GLenum b, GLenum c, GLenum d))

#define PC_GL_DECL(ret, name, args) typedef ret(APIENTRY *pfn_##name) args; extern pfn_##name p_##name;
PC_GL_FUNCS(PC_GL_DECL)
#undef PC_GL_DECL

/* glClipControl is only in OpenGL 4.5 (or the ARB_clip_control extension): NULL when missing */
typedef void(APIENTRY *pfn_glClipControl)(GLenum origin, GLenum depth);
extern pfn_glClipControl p_glClipControl;

int pc_gl_load(void);   /* 1 if every function above was found */

#define glGenBuffers p_glGenBuffers
#define glDeleteBuffers p_glDeleteBuffers
#define glBindBuffer p_glBindBuffer
#define glBufferData p_glBufferData
#define glBufferSubData p_glBufferSubData
#define glGenVertexArrays p_glGenVertexArrays
#define glBindVertexArray p_glBindVertexArray
#define glEnableVertexAttribArray p_glEnableVertexAttribArray
#define glVertexAttribPointer p_glVertexAttribPointer
#define glCreateShader p_glCreateShader
#define glShaderSource p_glShaderSource
#define glCompileShader p_glCompileShader
#define glGetShaderiv p_glGetShaderiv
#define glGetShaderInfoLog p_glGetShaderInfoLog
#define glCreateProgram p_glCreateProgram
#define glAttachShader p_glAttachShader
#define glBindAttribLocation p_glBindAttribLocation
#define glLinkProgram p_glLinkProgram
#define glGetProgramiv p_glGetProgramiv
#define glGetProgramInfoLog p_glGetProgramInfoLog
#define glUseProgram p_glUseProgram
#define glGetUniformLocation p_glGetUniformLocation
#define glUniform1i p_glUniform1i
#define glUniform1f p_glUniform1f
#define glUniform2f p_glUniform2f
#define glUniform4f p_glUniform4f
#define glActiveTexture p_glActiveTexture
#define glGenerateMipmap p_glGenerateMipmap
#define glGenFramebuffers p_glGenFramebuffers
#define glDeleteFramebuffers p_glDeleteFramebuffers
#define glBindFramebuffer p_glBindFramebuffer
#define glFramebufferTexture2D p_glFramebufferTexture2D
#define glFramebufferRenderbuffer p_glFramebufferRenderbuffer
#define glCheckFramebufferStatus p_glCheckFramebufferStatus
#define glGenRenderbuffers p_glGenRenderbuffers
#define glDeleteRenderbuffers p_glDeleteRenderbuffers
#define glBindRenderbuffer p_glBindRenderbuffer
#define glRenderbufferStorage p_glRenderbufferStorage
#define glRenderbufferStorageMultisample p_glRenderbufferStorageMultisample
#define glBlitFramebuffer p_glBlitFramebuffer
#define glBlendFuncSeparate p_glBlendFuncSeparate

/* shared helpers (r3d_gl.c) */
GLuint pc_gl_program(const char *vsh, const char *fsh, const char *const *attribs, int nattr);

#endif
