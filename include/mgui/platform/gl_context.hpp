// OpenGL 3.3 core context for a Win32 window, with a minimal self-contained
// function-pointer loader (no external GL loader dependency).
//
// The context is created on the calling thread (typically the UI thread, so
// the window's DC is available) but may be made current on any single thread
// at a time -- MGUI keeps it current on the render thread only.
#pragma once

#include <windows.h>
#include <GL/gl.h>

#include <cstddef>

namespace mgui::platform {

// Pointer-sized signed type for buffer sizes (GLintptr on 64-bit Windows).
using glptr = std::ptrdiff_t;

// Function pointers for the GL 3.3 core subset MGUI uses. All are loaded via
// wglGetProcAddress at create() time.
struct GlFunctions {
    // Shader / program
    GLuint (*glCreateShader)(GLenum) = nullptr;
    void (*glDeleteShader)(GLuint) = nullptr;
    void (*glShaderSource)(GLuint, GLsizei, const char* const*, const GLint*) = nullptr;
    void (*glCompileShader)(GLuint) = nullptr;
    void (*glGetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*glGetShaderInfoLog)(GLuint, GLsizei, GLsizei*, char*) = nullptr;
    GLuint (*glCreateProgram)() = nullptr;
    void (*glDeleteProgram)(GLuint) = nullptr;
    void (*glAttachShader)(GLuint, GLuint) = nullptr;
    void (*glLinkProgram)(GLuint) = nullptr;
    void (*glGetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*glGetProgramInfoLog)(GLuint, GLsizei, GLsizei*, char*) = nullptr;
    void (*glUseProgram)(GLuint) = nullptr;
    GLint (*glGetUniformLocation)(GLuint, const char*) = nullptr;
    void (*glBindAttribLocation)(GLuint, GLuint, const char*) = nullptr;
    void (*glUniform1i)(GLint, GLint) = nullptr;
    void (*glUniform1f)(GLint, GLfloat) = nullptr;
    void (*glUniform2f)(GLint, GLfloat, GLfloat) = nullptr;
    void (*glUniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;

    // Buffers / VAOs
    void (*glGenBuffers)(GLsizei, GLuint*) = nullptr;
    void (*glDeleteBuffers)(GLsizei, const GLuint*) = nullptr;
    void (*glBindBuffer)(GLenum, GLuint) = nullptr;
    void (*glBufferData)(GLenum, glptr, const void*, GLenum) = nullptr;
    void (*glGenVertexArrays)(GLsizei, GLuint*) = nullptr;
    void (*glDeleteVertexArrays)(GLsizei, const GLuint*) = nullptr;
    void (*glBindVertexArray)(GLuint) = nullptr;
    void (*glVertexAttribPointer)(GLuint, GLint, GLenum, unsigned char, GLsizei, const void*) = nullptr;
    void (*glEnableVertexAttribArray)(GLuint) = nullptr;
    void (*glDrawElements)(GLenum, GLsizei, GLenum, const void*) = nullptr;

    // Textures
    void (*glGenTextures)(GLsizei, GLuint*) = nullptr;
    void (*glDeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (*glBindTexture)(GLenum, GLuint) = nullptr;
    void (*glTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) = nullptr;
    void (*glTexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*) = nullptr;
    void (*glTexParameteri)(GLenum, GLenum, GLint) = nullptr;

    // State
    void (*glEnable)(GLenum) = nullptr;
    void (*glDisable)(GLenum) = nullptr;
    void (*glBlendFunc)(GLenum, GLenum) = nullptr;
    void (*glViewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (*glScissor)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (*glClearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void (*glClear)(GLbitfield) = nullptr;
};

class GlContext {
public:
    GlContext() = default;
    ~GlContext() { destroy(); }

    GlContext(const GlContext&) = delete;
    GlContext& operator=(const GlContext&) = delete;

    // Creates the pixel format + OpenGL 3.3 core context for `hwnd`.
    // msaa_samples is accepted for API stability but currently ignored:
    // framebuffer MSAA is not requested (2D GUI edges are antialiased in
    // the SDF shader instead).
    bool create(HWND hwnd, int msaa_samples = 0);
    void destroy();

    void make_current();
    // Unbinds the context from the calling thread. Required before another
    // thread can make it current (a GL context may be current on only one
    // thread at a time).
    void release();
    void swap_buffers();
    void set_vsync(bool on); // requires wglSwapIntervalEXT; no-op otherwise

    bool is_valid() const { return rc_ != nullptr; }
    const GlFunctions& gl() const { return gl_; }

private:
    bool load_function_pointers();

    HDC dc_ = nullptr;
    HGLRC rc_ = nullptr;
    GlFunctions gl_;
    bool vsync_ext_ = false;
    int (*swap_interval_)(int) = nullptr;
};

} // namespace mgui::platform