#include "platform/BufferAge.hpp"

#include <QByteArray>
#include <QDebug>

#include <dlfcn.h>

namespace bqs::platform {
namespace {

// EGL and GLX constants, spelled out so that neither header is needed.
constexpr int kEglDraw = 0x3059;
constexpr int kEglBufferAge = 0x313D;
constexpr int kGlxBackBufferAge = 0x20F4;
constexpr int kGlxExtensions = 0x3;

using EglGetCurrentDisplayFn = void *(*)();
using EglGetCurrentSurfaceFn = void *(*)(int);
using EglQuerySurfaceFn = unsigned int (*)(void *, void *, int, int *);
using EglGetErrorFn = int (*)();

using GlxGetCurrentDisplayFn = void *(*)();
using GlxGetCurrentDrawableFn = unsigned long (*)();
using GlxQueryDrawableFn = void (*)(void *, unsigned long, int, unsigned int *);
using GlxQueryExtensionsStringFn = const char *(*)(void *, int);
using GlxGetClientStringFn = const char *(*)(void *, int);

/*!
 * Resolve a platform entry point.
 *
 * RTLD_DEFAULT alone is not enough: Qt loads libGL itself, and a library
 * dlopened without RTLD_GLOBAL is invisible to the default search, so the GLX
 * entry points would look absent on exactly the platform that has them. The
 * already-loaded libraries are therefore asked directly.
 */
template <typename T>
T resolve(const char *name)
{
    if (void *symbol = dlsym(RTLD_DEFAULT, name))
        return reinterpret_cast<T>(symbol);

    static const char *libraries[] = { "libGLX.so.0", "libGL.so.1", "libEGL.so.1" };
    for (const char *library : libraries) {
        // RTLD_NOLOAD: only look inside what the process already has open.
        if (void *handle = dlopen(library, RTLD_LAZY | RTLD_NOLOAD)) {
            void *symbol = dlsym(handle, name);
            dlclose(handle);
            if (symbol)
                return reinterpret_cast<T>(symbol);
        }
    }
    return nullptr;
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
    if (!getCurrentDisplay || !getCurrentDrawable || !queryDrawable)
        return 0;

    void *display = getCurrentDisplay();
    const unsigned long drawable = getCurrentDrawable();
    if (!display || drawable == 0)
        return 0;

    // Querying an unsupported attribute is allowed to raise an X error, which
    // would take the whole process down, so the extension is checked first.
    /*
     * GLX_EXT_buffer_age is implemented entirely on the client side, so it
     * appears in glXGetClientString() and never in the server's extension
     * string. Checking only the latter - the obvious thing to do - silently
     * turns damage-driven presentation off on every X11 host.
     */
    static const bool supported = [display] {
        const auto lists = [](const char *extensions) {
            return extensions && QByteArray(extensions).contains("GLX_EXT_buffer_age");
        };
        const auto queryServer = resolve<GlxQueryExtensionsStringFn>("glXQueryExtensionsString");
        const auto queryClient = resolve<GlxGetClientStringFn>("glXGetClientString");
        return (queryServer && lists(queryServer(display, 0)))
                || (queryClient && lists(queryClient(display, kGlxExtensions)));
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
