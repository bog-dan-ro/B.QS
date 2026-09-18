#include "compositor/LinuxDmabuf.hpp"

#include <QDebug>
#include <QWaylandCompositor>

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace bqs {
namespace {

/*!
 * Version 4: the feedback interface, which is how a client learns which DRM
 * device to allocate on. Older bindings still get format and modifier events.
 */
constexpr int kProtocolVersion = 4;
constexpr int kFeedbackVersion = 4;

//! One entry of the format table a version 4 client mmaps.
struct FormatTableEntry
{
    quint32 format;
    quint32 padding;
    quint64 modifier;
};

/*!
 * The per-client feedback object. B.QS has one output on one GPU, so every
 * client is told the same thing: this device, all of these formats.
 */
class DmabufFeedback : public QtWaylandServer::zwp_linux_dmabuf_feedback_v1
{
public:
    DmabufFeedback(struct ::wl_client *client, uint32_t id, int version, const QByteArray &mainDevice,
                   int formatTableFd, int formatTableSize, int formatCount)
        : QtWaylandServer::zwp_linux_dmabuf_feedback_v1(client, id, version)
    {
        send_format_table(formatTableFd, formatTableSize);
        send_main_device(mainDevice);

        // A single tranche: every format, on the same device, no restrictions.
        QByteArray indices;
        indices.resize(formatCount * int(sizeof(quint16)));
        auto *entries = reinterpret_cast<quint16 *>(indices.data());
        for (int index = 0; index < formatCount; ++index)
            entries[index] = quint16(index);

        send_tranche_target_device(mainDevice);
        send_tranche_formats(indices);
        send_tranche_flags(0);
        send_tranche_done();
        send_done();
    }

protected:
    void zwp_linux_dmabuf_feedback_v1_destroy_resource(Resource *) override { delete this; }

    void zwp_linux_dmabuf_feedback_v1_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }
};

void closeDescription(platform::DmabufDescription *description)
{
    if (!description)
        return;

    for (int plane = 0; plane < 4; ++plane) {
        if (description->planes[plane].fd >= 0)
            ::close(description->planes[plane].fd);
    }
    delete description;
}

void bufferDestroy(struct ::wl_client *, struct ::wl_resource *resource)
{
    wl_resource_destroy(resource);
}

//! The wl_buffer implementation that marks a buffer as one of ours.
constexpr struct wl_buffer_interface kBufferInterface = { bufferDestroy };

void bufferResourceDestroyed(struct ::wl_resource *resource)
{
    closeDescription(static_cast<platform::DmabufDescription *>(wl_resource_get_user_data(resource)));
}

/*!
 * One \c zwp_linux_buffer_params_v1: the planes a client adds before asking for
 * a buffer. The object is single use, as the protocol requires.
 */
class DmabufParams : public QtWaylandServer::zwp_linux_buffer_params_v1
{
public:
    DmabufParams(struct ::wl_client *client, uint32_t id, int version)
        : QtWaylandServer::zwp_linux_buffer_params_v1(client, id, version)
    {
        for (platform::DmabufPlane &plane : m_description.planes)
            plane.fd = -1;
    }

protected:
    void zwp_linux_buffer_params_v1_destroy_resource(Resource *) override { delete this; }

    void zwp_linux_buffer_params_v1_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }

    void zwp_linux_buffer_params_v1_add(Resource *resource, int32_t fd, uint32_t plane_idx, uint32_t offset,
                                        uint32_t stride, uint32_t modifier_hi, uint32_t modifier_lo) override
    {
        if (m_used) {
            wl_resource_post_error(resource->handle, error_already_used, "params object already used");
            ::close(fd);
            return;
        }
        if (plane_idx >= 4) {
            wl_resource_post_error(resource->handle, error_plane_idx, "plane index %u out of range",
                                   plane_idx);
            ::close(fd);
            return;
        }
        if (m_description.planes[plane_idx].fd >= 0) {
            wl_resource_post_error(resource->handle, error_plane_set, "plane %u already set", plane_idx);
            ::close(fd);
            return;
        }

        m_description.planes[plane_idx] = { fd, offset, stride };
        m_description.modifier = (quint64(modifier_hi) << 32) | modifier_lo;
        m_description.modifierSet = true;
        m_description.planeCount = qMax(m_description.planeCount, int(plane_idx) + 1);
    }

    void zwp_linux_buffer_params_v1_create(Resource *resource, int32_t width, int32_t height,
                                           uint32_t format, uint32_t flags) override
    {
        struct ::wl_resource *buffer = createBuffer(resource, 0, width, height, format, flags);
        if (buffer)
            send_created(resource->handle, buffer);
        else
            send_failed(resource->handle);
    }

    void zwp_linux_buffer_params_v1_create_immed(Resource *resource, uint32_t buffer_id, int32_t width,
                                                 int32_t height, uint32_t format, uint32_t flags) override
    {
        // create_immed promises the buffer is usable, so a rejection is fatal
        // to the client rather than a "failed" event.
        if (!createBuffer(resource, buffer_id, width, height, format, flags)) {
            wl_resource_post_error(resource->handle, error_invalid_wl_buffer,
                                   "the dma-buf could not be imported");
        }
    }

private:
    struct ::wl_resource *createBuffer(Resource *resource, uint32_t bufferId, int32_t width, int32_t height,
                                       uint32_t format, uint32_t flags)
    {
        if (m_used) {
            wl_resource_post_error(resource->handle, error_already_used, "params object already used");
            return nullptr;
        }
        m_used = true;

        if (width <= 0 || height <= 0) {
            wl_resource_post_error(resource->handle, error_invalid_dimensions, "invalid size %dx%d", width,
                                   height);
            return nullptr;
        }
        if (m_description.planeCount == 0) {
            wl_resource_post_error(resource->handle, error_incomplete, "no planes were added");
            return nullptr;
        }
        for (int plane = 0; plane < m_description.planeCount; ++plane) {
            if (m_description.planes[plane].fd < 0) {
                wl_resource_post_error(resource->handle, error_incomplete, "plane %d is missing", plane);
                return nullptr;
            }
        }

        m_description.size = QSize(width, height);
        m_description.format = format;
        m_description.flags = flags;

        struct ::wl_resource *buffer =
            wl_resource_create(resource->client(), &wl_buffer_interface, 1, bufferId);
        if (!buffer) {
            wl_resource_post_no_memory(resource->handle);
            return nullptr;
        }

        // The buffer owns the file descriptors from here on.
        auto *description = new platform::DmabufDescription(m_description);
        for (platform::DmabufPlane &plane : m_description.planes)
            plane.fd = -1;
        m_description.planeCount = 0;

        wl_resource_set_implementation(buffer, &kBufferInterface, description, bufferResourceDestroyed);
        return buffer;
    }

    platform::DmabufDescription m_description;
    bool m_used = false;
};

} // namespace

LinuxDmabuf::LinuxDmabuf(QWaylandCompositor *compositor)
    : QWaylandCompositorExtensionTemplate<LinuxDmabuf>(compositor)
{
}

void LinuxDmabuf::initialize()
{
    QWaylandCompositorExtensionTemplate::initialize();

    auto *compositor = static_cast<QWaylandCompositor *>(extensionContainer());
    if (!compositor) {
        qWarning() << "LinuxDmabuf needs a compositor to attach to";
        return;
    }

    m_formats = platform::DmabufImporter::supportedFormats();
    if (m_formats.isEmpty()) {
        qInfo() << "B.QS offers no dma-buf formats; accelerated clients will use shared memory";
        return;
    }

    /*
     * A version 4 client reads the formats out of a sealed, read-only memfd and
     * refers to them by index, so the list is built once here.
     */
    QList<FormatTableEntry> table;
    table.reserve(m_formats.size());
    for (const platform::DmabufFormat &format : std::as_const(m_formats))
        table.append({ format.format, 0, format.modifier });

    m_formatTableSize = int(table.size() * sizeof(FormatTableEntry));
    m_formatTableFd = memfd_create("bqs-dmabuf-formats", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (m_formatTableFd >= 0) {
        if (write(m_formatTableFd, table.constData(), size_t(m_formatTableSize)) != m_formatTableSize) {
            ::close(m_formatTableFd);
            m_formatTableFd = -1;
        } else {
            fcntl(m_formatTableFd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
        }
    }

    const QByteArray renderNode = platform::DmabufImporter::drmRenderNode();
    struct stat deviceInfo = {};
    if (!renderNode.isEmpty() && stat(renderNode.constData(), &deviceInfo) == 0) {
        m_mainDevice = QByteArray(reinterpret_cast<const char *>(&deviceInfo.st_rdev),
                                  sizeof(deviceInfo.st_rdev));
    } else {
        // Without a device a client cannot pick a GPU to render on, so the
        // feedback interface would be worse than useless.
        qWarning() << "B.QS could not name its DRM device; accelerated clients may fall back to "
                      "shared memory";
    }

    init(compositor->display(), kProtocolVersion);
    qInfo().noquote() << "B.QS offers" << m_formats.size() << "dma-buf format and modifier pairs on"
                      << (renderNode.isEmpty() ? QByteArray("an unnamed device") : renderNode);
}

const struct wl_interface *LinuxDmabuf::interface()
{
    return QtWaylandServer::zwp_linux_dmabuf_v1::interface();
}

QByteArray LinuxDmabuf::interfaceName()
{
    return QByteArrayLiteral("zwp_linux_dmabuf_v1");
}

bool LinuxDmabuf::ownsBuffer(struct ::wl_resource *resource)
{
    return resource && wl_resource_instance_of(resource, &wl_buffer_interface, &kBufferInterface);
}

const platform::DmabufDescription *LinuxDmabuf::descriptionFor(struct ::wl_resource *resource)
{
    if (!ownsBuffer(resource))
        return nullptr;
    return static_cast<const platform::DmabufDescription *>(wl_resource_get_user_data(resource));
}

void LinuxDmabuf::zwp_linux_dmabuf_v1_bind_resource(Resource *resource)
{
    // From version 4 on the format list is only delivered through feedback.
    if (resource->version() >= 4)
        return;

    quint32 lastFormat = 0;
    bool haveLastFormat = false;
    for (const platform::DmabufFormat &format : std::as_const(m_formats)) {
        if (!haveLastFormat || format.format != lastFormat) {
            send_format(resource->handle, format.format);
            lastFormat = format.format;
            haveLastFormat = true;
        }
        send_modifier(resource->handle, format.format, quint32(format.modifier >> 32),
                      quint32(format.modifier & 0xFFFFFFFFu));
    }
}

void LinuxDmabuf::zwp_linux_dmabuf_v1_destroy(Resource *resource)
{
    wl_resource_destroy(resource->handle);
}

void LinuxDmabuf::zwp_linux_dmabuf_v1_create_params(Resource *resource, uint32_t params_id)
{
    new DmabufParams(resource->client(), params_id, resource->version());
}

void LinuxDmabuf::zwp_linux_dmabuf_v1_get_default_feedback(Resource *resource, uint32_t id)
{
    sendFeedback(resource->client(), id, resource->version());
}

void LinuxDmabuf::zwp_linux_dmabuf_v1_get_surface_feedback(Resource *resource, uint32_t id,
                                                           struct ::wl_resource *surface)
{
    // One output on one GPU: a surface has nothing better to be told than the
    // default.
    Q_UNUSED(surface);
    sendFeedback(resource->client(), id, resource->version());
}

void LinuxDmabuf::sendFeedback(struct ::wl_client *client, uint32_t id, int version)
{
    if (m_formatTableFd < 0 || m_mainDevice.isEmpty()) {
        // Answer with an empty feedback object rather than leaving the client
        // waiting for a "done" that will never come.
        auto *feedback = new QtWaylandServer::zwp_linux_dmabuf_feedback_v1(client, id, version);
        feedback->send_done();
        return;
    }

    new DmabufFeedback(client, id, qMin(version, kFeedbackVersion), m_mainDevice, m_formatTableFd,
                       m_formatTableSize, m_formats.size());
}

} // namespace bqs
