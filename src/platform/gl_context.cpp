#include "mgui/platform/gl_context.hpp"

#include <type_traits>

namespace mgui::platform {

namespace {

// WGL extension constants (not declared by the SDK headers).
constexpr int WGL_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
constexpr int WGL_CONTEXT_MINOR_VERSION_ARB = 0x2092;
constexpr int WGL_CONTEXT_PROFILE_MASK_ARB = 0x9126;
constexpr int WGL_CONTEXT_CORE_PROFILE_BIT_ARB = 0x00000001;

using PFNWGLCREATECONTEXTATTRIBSARBPROC = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
using PFNWGLSWAPINTERVALEXTPROC = int(WINAPI*)(int);

} // namespace

bool GlContext::create(HWND hwnd, int /*msaa_samples*/) {
    // NOTE: MSAA is deliberately not requested. Sample counts are pixel
    // format attributes (they must go through wglChoosePixelFormatARB; the
    // legacy PIXELFORMATDESCRIPTOR has no sample fields, and passing them to
    // wglCreateContextAttribsARB makes drivers reject the context). A 2D GUI
    // gets its antialiasing from SDF shader coverage and texture alpha, so
    // framebuffer MSAA adds cost without visible benefit.
    HDC dc = GetDC(hwnd);
    if (!dc) return false;

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.cDepthBits = 0;
    pfd.iLayerType = PFD_MAIN_PLANE;

    int format = ChoosePixelFormat(dc, &pfd);
    if (format == 0 || !SetPixelFormat(dc, format, &pfd)) {
        ReleaseDC(hwnd, dc);
        return false;
    }

    // Bootstrap a legacy context so wglGetProcAddress can hand us the
    // extension entry points.
    HGLRC legacy = wglCreateContext(dc);
    if (!legacy) {
        ReleaseDC(hwnd, dc);
        return false;
    }
    wglMakeCurrent(dc, legacy);

    auto create_attribs = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(
        wglGetProcAddress("wglCreateContextAttribsARB"));
    if (!create_attribs) {
        wglMakeCurrent(dc, nullptr);
        wglDeleteContext(legacy);
        ReleaseDC(hwnd, dc);
        return false;
    }

    const int attribs[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
        WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        0,
    };

    HGLRC rc = create_attribs(dc, nullptr, attribs);
    wglMakeCurrent(dc, nullptr);
    wglDeleteContext(legacy);
    if (!rc) {
        ReleaseDC(hwnd, dc);
        return false;
    }

    dc_ = dc;
    rc_ = rc;

    wglMakeCurrent(dc_, rc_);
    if (!load_function_pointers()) {
        destroy();
        return false;
    }

    swap_interval_ = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(
        wglGetProcAddress("wglSwapIntervalEXT"));
    vsync_ext_ = swap_interval_ != nullptr;

    return true;
}

void GlContext::destroy() {
    if (rc_) {
        if (wglGetCurrentContext() == rc_) {
            wglMakeCurrent(nullptr, nullptr);
        }
        wglDeleteContext(rc_);
        rc_ = nullptr;
    }
    if (dc_) {
        // The DC belongs to the window; nothing to release here.
        dc_ = nullptr;
    }
    gl_ = GlFunctions{};
}

void GlContext::make_current() {
    if (dc_ && rc_) {
        wglMakeCurrent(dc_, rc_);
    }
}

void GlContext::release() {
    if (rc_ && wglGetCurrentContext() == rc_) {
        wglMakeCurrent(nullptr, nullptr);
    }
}

void GlContext::swap_buffers() {
    if (dc_) {
        SwapBuffers(dc_);
    }
}

void GlContext::set_vsync(bool on) {
    if (vsync_ext_ && swap_interval_) {
        swap_interval_(on ? 1 : 0);
    }
}

bool GlContext::load_function_pointers() {
#define MGUI_LOAD_GL(name)                                                          \
    gl_.name = reinterpret_cast<decltype(gl_.name)>(                                \
        reinterpret_cast<void (*)()>(wglGetProcAddress(#name)));                     \
    if (!gl_.name) return false;

    MGUI_LOAD_GL(glCreateShader)
    MGUI_LOAD_GL(glDeleteShader)
    MGUI_LOAD_GL(glShaderSource)
    MGUI_LOAD_GL(glCompileShader)
    MGUI_LOAD_GL(glGetShaderiv)
    MGUI_LOAD_GL(glGetShaderInfoLog)
    MGUI_LOAD_GL(glCreateProgram)
    MGUI_LOAD_GL(glDeleteProgram)
    MGUI_LOAD_GL(glAttachShader)
    MGUI_LOAD_GL(glLinkProgram)
    MGUI_LOAD_GL(glGetProgramiv)
    MGUI_LOAD_GL(glGetProgramInfoLog)
    MGUI_LOAD_GL(glUseProgram)
    MGUI_LOAD_GL(glGetUniformLocation)
    MGUI_LOAD_GL(glBindAttribLocation)
    MGUI_LOAD_GL(glUniform1i)
    MGUI_LOAD_GL(glUniform1f)
    MGUI_LOAD_GL(glUniform2f)
    MGUI_LOAD_GL(glUniform4f)

    MGUI_LOAD_GL(glGenBuffers)
    MGUI_LOAD_GL(glDeleteBuffers)
    MGUI_LOAD_GL(glBindBuffer)
    MGUI_LOAD_GL(glBufferData)
    MGUI_LOAD_GL(glGenVertexArrays)
    MGUI_LOAD_GL(glDeleteVertexArrays)
    MGUI_LOAD_GL(glBindVertexArray)
    MGUI_LOAD_GL(glVertexAttribPointer)
    MGUI_LOAD_GL(glEnableVertexAttribArray)
    MGUI_LOAD_GL(glDrawElements)

    MGUI_LOAD_GL(glGenTextures)
    MGUI_LOAD_GL(glDeleteTextures)
    MGUI_LOAD_GL(glBindTexture)
    MGUI_LOAD_GL(glTexImage2D)
    MGUI_LOAD_GL(glTexSubImage2D)
    MGUI_LOAD_GL(glTexParameteri)

    MGUI_LOAD_GL(glEnable)
    MGUI_LOAD_GL(glDisable)
    MGUI_LOAD_GL(glBlendFunc)
    MGUI_LOAD_GL(glViewport)
    MGUI_LOAD_GL(glScissor)
    MGUI_LOAD_GL(glClearColor)
    MGUI_LOAD_GL(glClear)

#undef MGUI_LOAD_GL
    return true;
}

} // namespace mgui::platform