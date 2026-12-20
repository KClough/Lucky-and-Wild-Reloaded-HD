/* Minimal OpenGL 3.3 core loader (functions fetched at runtime). */
#ifndef LW_GL_API_H
#define LW_GL_API_H
#include <stddef.h>
#include <stdint.h>
#ifdef _WIN32
#define LWGL_APIENTRY __stdcall
#else
#define LWGL_APIENTRY
#endif
typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef unsigned char GLboolean, GLubyte;
typedef float GLfloat;
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;

#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_RED_INTEGER 0x8D94
#define GL_RG_INTEGER 0x8228
#define GL_RGBA_INTEGER 0x8D99
#define GL_R8UI 0x8232
#define GL_R16UI 0x8234
#define GL_RG32I 0x823B
#define GL_RGBA32I 0x8D82
#define GL_RGBA8 0x8058
#define GL_R8 0x8229
#define GL_RED 0x1903
#define GL_RGBA 0x1908
#define GL_BGRA 0x80E1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_SHORT 0x1403
#define GL_INT 0x1404
#define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FRAMEBUFFER 0x8D40
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_TRIANGLE_STRIP 0x0005
#define GL_BLEND 0x0BE2
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_SCISSOR_TEST 0x0C11
#define GL_VERSION 0x1F02
#define GL_RENDERER 0x1F01
#define GL_NO_ERROR 0

#define LWGL_FUNCS(X) \
 X(void, glGenTextures, (GLsizei n, GLuint *t)) \
 X(void, glDeleteTextures, (GLsizei n, const GLuint *t)) \
 X(void, glBindTexture, (GLenum target, GLuint t)) \
 X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
 X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
 X(void, glTexParameteri, (GLenum, GLenum, GLint)) \
 X(void, glActiveTexture, (GLenum)) \
 X(void, glPixelStorei, (GLenum, GLint)) \
 X(GLuint, glCreateShader, (GLenum)) \
 X(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *)) \
 X(void, glCompileShader, (GLuint)) \
 X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
 X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
 X(GLuint, glCreateProgram, (void)) \
 X(void, glAttachShader, (GLuint, GLuint)) \
 X(void, glLinkProgram, (GLuint)) \
 X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
 X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
 X(void, glUseProgram, (GLuint)) \
 X(GLint, glGetUniformLocation, (GLuint, const GLchar *)) \
 X(void, glUniform1i, (GLint, GLint)) \
 X(void, glUniform1f, (GLint, GLfloat)) \
 X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
 X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) \
 X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
 X(void, glDeleteFramebuffers, (GLsizei, const GLuint *)) \
 X(void, glBindFramebuffer, (GLenum, GLuint)) \
 X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
 X(GLenum, glCheckFramebufferStatus, (GLenum)) \
 X(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) \
 X(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) \
 X(void, glClear, (GLbitfield)) \
 X(void, glGenVertexArrays, (GLsizei, GLuint *)) \
 X(void, glBindVertexArray, (GLuint)) \
 X(void, glDrawArrays, (GLenum, GLint, GLsizei)) \
 X(void, glEnable, (GLenum)) \
 X(void, glDisable, (GLenum)) \
 X(void, glBlendFunc, (GLenum, GLenum)) \
 X(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *)) \
 X(void, glFinish, (void)) \
 X(GLenum, glGetError, (void)) \
 X(const GLubyte *, glGetString, (GLenum))

#define LWGL_DECL(ret, name, args) typedef ret (LWGL_APIENTRY *PFN_##name) args; extern PFN_##name lw_##name;
LWGL_FUNCS(LWGL_DECL)
#undef LWGL_DECL

#ifndef LWGL_NO_MACROS
#define LWGL_ALIAS(ret, name, args)
#define glGenTextures lw_glGenTextures
#define glDeleteTextures lw_glDeleteTextures
#define glBindTexture lw_glBindTexture
#define glTexImage2D lw_glTexImage2D
#define glTexSubImage2D lw_glTexSubImage2D
#define glTexParameteri lw_glTexParameteri
#define glActiveTexture lw_glActiveTexture
#define glPixelStorei lw_glPixelStorei
#define glCreateShader lw_glCreateShader
#define glShaderSource lw_glShaderSource
#define glCompileShader lw_glCompileShader
#define glGetShaderiv lw_glGetShaderiv
#define glGetShaderInfoLog lw_glGetShaderInfoLog
#define glCreateProgram lw_glCreateProgram
#define glAttachShader lw_glAttachShader
#define glLinkProgram lw_glLinkProgram
#define glGetProgramiv lw_glGetProgramiv
#define glGetProgramInfoLog lw_glGetProgramInfoLog
#define glUseProgram lw_glUseProgram
#define glGetUniformLocation lw_glGetUniformLocation
#define glUniform1i lw_glUniform1i
#define glUniform1f lw_glUniform1f
#define glUniform2f lw_glUniform2f
#define glUniform4f lw_glUniform4f
#define glGenFramebuffers lw_glGenFramebuffers
#define glDeleteFramebuffers lw_glDeleteFramebuffers
#define glBindFramebuffer lw_glBindFramebuffer
#define glFramebufferTexture2D lw_glFramebufferTexture2D
#define glCheckFramebufferStatus lw_glCheckFramebufferStatus
#define glViewport lw_glViewport
#define glClearColor lw_glClearColor
#define glClear lw_glClear
#define glGenVertexArrays lw_glGenVertexArrays
#define glBindVertexArray lw_glBindVertexArray
#define glDrawArrays lw_glDrawArrays
#define glEnable lw_glEnable
#define glDisable lw_glDisable
#define glBlendFunc lw_glBlendFunc
#define glReadPixels lw_glReadPixels
#define glFinish lw_glFinish
#define glGetError lw_glGetError
#define glGetString lw_glGetString
#endif

/* returns 0 if any function is missing */
int lwgl_load(void *(*getproc)(const char *name));

#endif
