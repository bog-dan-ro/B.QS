#pragma once

#include "compositor/Selection.hpp"

#include "qwayland-server-primary-selection-unstable-v1.h"

#include <memory>

class QWaylandCompositor;

namespace bqs {

//! The text marked last, which a middle click pastes.
class PrimarySelection final : public Selection, public QtWaylandServer::zwp_primary_selection_device_v1
{
    Q_OBJECT

public:
    explicit PrimarySelection(QWaylandCompositor *compositor);
    ~PrimarySelection() override;

protected:
    void sendSelection(wl_client *client) override;
    void zwp_primary_selection_device_v1_set_selection(Resource *resource, wl_resource *source,
                                                       uint32_t serial) override;
    void zwp_primary_selection_device_v1_destroy(Resource *resource) override;

private:
    class Manager;

    void sendSelection(Resource *resource);

    std::unique_ptr<Manager> m_manager;
};

} // namespace bqs
