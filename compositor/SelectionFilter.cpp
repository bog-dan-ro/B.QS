#include "compositor/SelectionFilter.hpp"

namespace bqs {

SelectionFilter::SelectionFilter()
{
    QObject::connect(&m_sourceDestroyed, &QWaylandDestroyListener::fired, &m_sourceDestroyed, [this] {
        m_sourceDestroyed.reset();
        m_source = nullptr;
    });
}

SelectionFilter::~SelectionFilter()
{
    // The sources outlive this: Qt destroys the clients after it.
    m_sourceDestroyed.reset();
}

void SelectionFilter::aboutToSetSelection(wl_resource *device, wl_resource *source)
{
    if (source && source == m_source) {
        Resource *resource = Resource::fromResource(device);
        m_qtDevice = resource->data_device_object;
        resource->data_device_object = this;
        return;
    }

    m_sourceDestroyed.reset();
    m_source = source;
    if (source)
        m_sourceDestroyed.listenForDestruction(source);
}

void SelectionFilter::data_device_set_selection(Resource *resource, wl_resource *, uint32_t)
{
    resource->data_device_object = m_qtDevice;
}

} // namespace bqs
