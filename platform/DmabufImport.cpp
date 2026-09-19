#include "platform/DmabufImport.hpp"

#include <QByteArray>
#include <QDebug>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <drm_fourcc.h>

#include <QtGui/qopengl.h>

namespace bqs::platform {
namespace {

using CreateImageFn = EGLImageKHR (*)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint *);
using DestroyImageFn = EGLBoolean (*)(EGLDisplay, EGLImageKHR);
using ImageTargetTextureFn = void (*)(GLenum, void *);
using QueryFormatsFn = EGLBoolean (*)(EGLDisplay, EGLint, EGLint *, EGLint *);
using QueryModifiersFn = EGLBoolean (*)(EGLDisplay, EGLint, EGLint, EGLuint64KHR *, EGLBoolean *, EGLint *);
using QueryDisplayAttribFn = EGLBoolean (*)(EGLDisplay, EGLint, EGLAttrib *);
using QueryDeviceStringFn = const char *(*)(EGLDeviceEXT, EGLint);

struct Functions
{
    CreateImageFn createImage = nullptr;
    DestroyImageFn destroyImage = nullptr;
    ImageTargetTextureFn imageTargetTexture = nullptr;
    QueryFormatsFn queryFormats = nullptr;
    QueryModifiersFn queryModifiers = nullptr;
    QueryDisplayAttribFn queryDisplayAttrib = nullptr;
    QueryDeviceStringFn queryDeviceString = nullptr;
    bool dmabufImport = false;
    bool modifiers = false;
    bool resolved = false;
};

Functions &functions()
{
    static Functions resolved;
    if (resolved.resolved)
        return resolved;

    resolved.resolved = true;

    const EGLDisplay display = eglGetCurrentDisplay();
    if (display == EGL_NO_DISPLAY)
        return resolved;

    const char *extensions = eglQueryString(display, EGL_EXTENSIONS);
    if (!extensions)
        return resolved;

    const QByteArray available(extensions);
    resolved.dmabufImport = available.contains("EGL_EXT_image_dma_buf_import");
    resolved.modifiers = available.contains("EGL_EXT_image_dma_buf_import_modifiers");
    if (!resolved.dmabufImport)
        return resolved;

    const auto lookup = [](const char *name) { return eglGetProcAddress(name); };
    resolved.createImage = reinterpret_cast<CreateImageFn>(lookup("eglCreateImageKHR"));
    resolved.destroyImage = reinterpret_cast<DestroyImageFn>(lookup("eglDestroyImageKHR"));
    resolved.imageTargetTexture =
        reinterpret_cast<ImageTargetTextureFn>(lookup("glEGLImageTargetTexture2DOES"));
    resolved.queryFormats = reinterpret_cast<QueryFormatsFn>(lookup("eglQueryDmaBufFormatsEXT"));
    resolved.queryModifiers = reinterpret_cast<QueryModifiersFn>(lookup("eglQueryDmaBufModifiersEXT"));
    resolved.queryDisplayAttrib = reinterpret_cast<QueryDisplayAttribFn>(lookup("eglQueryDisplayAttribEXT"));
    resolved.queryDeviceString = reinterpret_cast<QueryDeviceStringFn>(lookup("eglQueryDeviceStringEXT"));

    if (!resolved.createImage || !resolved.destroyImage || !resolved.imageTargetTexture)
        resolved.dmabufImport = false;

    return resolved;
}

//! The formats offered when the platform cannot enumerate its own.
constexpr quint32 kFallbackFormats[] = { DRM_FORMAT_ARGB8888, DRM_FORMAT_XRGB8888, DRM_FORMAT_ABGR8888,
                                         DRM_FORMAT_XBGR8888 };

struct PlaneAttributes
{
    EGLint fd;
    EGLint offset;
    EGLint pitch;
    EGLint modifierLo;
    EGLint modifierHi;
};

constexpr PlaneAttributes kPlaneAttributes[4] = {
    { EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE0_PITCH_EXT,
      EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT },
    { EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT,
      EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT },
    { EGL_DMA_BUF_PLANE2_FD_EXT, EGL_DMA_BUF_PLANE2_OFFSET_EXT, EGL_DMA_BUF_PLANE2_PITCH_EXT,
      EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT },
    { EGL_DMA_BUF_PLANE3_FD_EXT, EGL_DMA_BUF_PLANE3_OFFSET_EXT, EGL_DMA_BUF_PLANE3_PITCH_EXT,
      EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT },
};

} // namespace

bool DmabufDescription::yInverted() const
{
    return flags & 0x1u; // ZWP_LINUX_BUFFER_PARAMS_V1_FLAGS_Y_INVERT
}

bool DmabufImporter::isSupported()
{
    return functions().dmabufImport;
}

QList<DmabufFormat> DmabufImporter::supportedFormats()
{
    QList<DmabufFormat> result;
    const Functions &egl = functions();
    if (!egl.dmabufImport)
        return result;

    const EGLDisplay display = eglGetCurrentDisplay();

    QList<quint32> formats;
    EGLint formatCount = 0;
    if (egl.queryFormats && egl.queryFormats(display, 0, nullptr, &formatCount) && formatCount > 0) {
        QList<EGLint> raw(formatCount);
        if (egl.queryFormats(display, formatCount, raw.data(), &formatCount)) {
            for (EGLint format : raw)
                formats.append(static_cast<quint32>(format));
        }
    }
    if (formats.isEmpty()) {
        for (quint32 format : kFallbackFormats)
            formats.append(format);
    }

    for (quint32 format : formats) {
        EGLint modifierCount = 0;
        if (egl.modifiers && egl.queryModifiers
            && egl.queryModifiers(display, static_cast<EGLint>(format), 0, nullptr, nullptr, &modifierCount)
            && modifierCount > 0) {
            QList<EGLuint64KHR> modifiers(modifierCount);
            QList<EGLBoolean> external(modifierCount);
            if (egl.queryModifiers(display, static_cast<EGLint>(format), modifierCount, modifiers.data(),
                                   external.data(), &modifierCount)) {
                for (int index = 0; index < modifierCount; ++index) {
                    // An external-only modifier needs a sampler B.QS's
                    // fixed-function pipeline does not have.
                    if (external.at(index))
                        continue;
                    result.append({ format, modifiers.at(index) });
                }
                continue;
            }
        }
        result.append({ format, DRM_FORMAT_MOD_INVALID });
    }

    return result;
}

void *DmabufImporter::createTexture(const DmabufDescription &description, unsigned int textureId,
                                    unsigned int target)
{
    const Functions &egl = functions();
    if (!egl.dmabufImport || description.planeCount <= 0 || description.size.isEmpty())
        return nullptr;

    QList<EGLint> attributes{ EGL_WIDTH,
                              description.size.width(),
                              EGL_HEIGHT,
                              description.size.height(),
                              EGL_LINUX_DRM_FOURCC_EXT,
                              static_cast<EGLint>(description.format) };

    for (int plane = 0; plane < description.planeCount && plane < 4; ++plane) {
        const PlaneAttributes &names = kPlaneAttributes[plane];
        attributes << names.fd << description.planes[plane].fd << names.offset
                   << static_cast<EGLint>(description.planes[plane].offset) << names.pitch
                   << static_cast<EGLint>(description.planes[plane].stride);
        if (description.modifierSet && egl.modifiers && description.modifier != DRM_FORMAT_MOD_INVALID) {
            attributes << names.modifierLo << static_cast<EGLint>(description.modifier & 0xFFFFFFFFu)
                       << names.modifierHi << static_cast<EGLint>(description.modifier >> 32);
        }
    }
    attributes << EGL_NONE;

    const EGLDisplay display = eglGetCurrentDisplay();
    EGLImageKHR image = egl.createImage(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr,
                                        attributes.constData());
    if (image == EGL_NO_IMAGE_KHR) {
        qWarning() << "B.QS could not import a dma-buf of format" << Qt::hex << description.format
                   << "modifier" << description.modifier;
        return nullptr;
    }

    glBindTexture(target, textureId);
    while (glGetError() != GL_NO_ERROR) { }
    egl.imageTargetTexture(target, image);
    /*
     * An unchecked bind here is indistinguishable from a working one until you
     * look at the screen: the texture keeps whatever it had, and a texture that
     * was never defined samples as solid WHITE rather than failing.
     */
    if (const GLenum error = glGetError(); error != GL_NO_ERROR) {
        qWarning() << "B.QS could not bind an imported dma-buf to a texture: GL error" << Qt::hex
                   << error << "-- the surface would sample as solid white";
        egl.destroyImage(display, image);
        return nullptr;
    }
    return image;
}

QByteArray DmabufImporter::drmRenderNode()
{
    const Functions &egl = functions();
    if (!egl.queryDisplayAttrib || !egl.queryDeviceString)
        return {};

    EGLAttrib device = 0;
    if (!egl.queryDisplayAttrib(eglGetCurrentDisplay(), EGL_DEVICE_EXT, &device))
        return {};

    const auto handle = reinterpret_cast<EGLDeviceEXT>(device);
    // A render node is preferred: it needs no authentication, so a client can
    // open it without help from the compositor.
    if (const char *node = egl.queryDeviceString(handle, EGL_DRM_RENDER_NODE_FILE_EXT))
        return QByteArray(node);
    if (const char *node = egl.queryDeviceString(handle, EGL_DRM_DEVICE_FILE_EXT))
        return QByteArray(node);
    return {};
}

void DmabufImporter::destroyImage(void *image)
{
    const Functions &egl = functions();
    if (!image || !egl.destroyImage)
        return;

    egl.destroyImage(eglGetCurrentDisplay(), image);
}

} // namespace bqs::platform
