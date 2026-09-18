#include "platform/BufferAge.hpp"

#include <QByteArray>

#include <dlfcn.h>

namespace bqs::platform {
namespace {

// EGL and GLX constants, spelled out so that neither header is needed.
constexpr int kEglDraw = 0x3059;
constexpr int kEglBufferAge = 0x313D;
constexpr int kGlxBackBufferAge = 0x20F4;

using EglGetCurrentDisplayFn = void *(*)();
using EglGetCurrentSurfaceFn = void *(*)(int);
using EglQuerySurfaceFn = unsigned int (*)(void *, void *, int, int *);
using EglGetErrorFn = int (*)();

using GlxGetCurrentDisplayFn = void *(*)();
using GlxGetCurrentDrawableFn = unsigned long (*)();
using GlxQueryDrawableFn = void (*)(void *, unsigned long, int, unsigned int *);
using GlxQueryExtensionsStringFn = const char *(*)(void *, int);

template <typename T>
T resolve(const char *name)
{
    return reinterpret_cast<T>(dlsym(RTLD_DEFAULT, name));
}

int queryEglBufferAge()
{
    static const auto getCurrentDisplay = resolve<EglGetCurrentDisplayFn>("eglGetCurrentDisplay");
    static const auto getCurrentSurface = resolve<EglGetCurrentSurfaceFn>("eglGetCurrentSurface");
    static const auto querySurface = resolve<EglQuerySurfaceFn>("eglQuerySurface");
    static const auto getError = resolve<EglGetErrorFn>("eglGetError");
    if (!getCurrentDisplay || !getCurrentSurface || !querySurface)
        return 0;

    void *display = getCurrentDisplay();
    void *surface = getCurrentSurface(kEglDraw);
    if (!display || !surface)
        return 0;

    int age = 0;
    if (!querySurface(display, surface, kEglBufferAge, &age)) {
        // Without the extension this is a bad attribute; clear the sticky error
        // so that Qt's own EGL calls are not confused by it.
        if (getError)
            getError();
        return 0;
    }
    return age;
}

int queryGlxBufferAge()
{
    static const auto getCurrentDisplay = resolve<GlxGetCurrentDisplayFn>("glXGetCurrentDisplay");
    static const auto getCurrentDrawable = resolve<GlxGetCurrentDrawableFn>("glXGetCurrentDrawable");
    static const auto queryDrawable = resolve<GlxQueryDrawableFn>("glXQueryDrawable");
    static const auto queryExtensionsString =
        resolve<GlxQueryExtensionsStringFn>("glXQueryExtensionsString");
    if (!getCurrentDisplay || !getCurrentDrawable || !queryDrawable || !queryExtensionsString)
        return 0;

    void *display = getCurrentDisplay();
    const unsigned long drawable = getCurrentDrawable();
    if (!display || drawable == 0)
        return 0;

    // Querying an unsupported attribute is allowed to raise an X error, which
    // would take the whole process down, so the extension is checked first.
    static const bool supported = [display] {
        const char *extensions = resolve<GlxQueryExtensionsStringFn>("glXQueryExtensionsString")(display, 0);
        return extensions && QByteArray(extensions).contains("GLX_EXT_buffer_age");
    }();
    if (!supported)
        return 0;

    unsigned int age = 0;
    queryDrawable(display, drawable, kGlxBackBufferAge, &age);
    return static_cast<int>(age);
}

} // namespace

int queryBufferAge()
{
    if (const int age = queryEglBufferAge())
        return age;
    return queryGlxBufferAge();
}

} // namespace bqs::platform
