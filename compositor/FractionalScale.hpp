#pragma once

#include <functional>
#include <memory>
#include <QtGlobal>

class QWaylandCompositor;
class QWaylandSurface;

namespace bqs {

//! Preferred raster scales for clients using wp_viewport to scale their buffers.
class FractionalScaleManager final
{
public:
    using ScaleForSurface = std::function<qreal(QWaylandSurface *)>;
    FractionalScaleManager(QWaylandCompositor *compositor, ScaleForSurface scaleForSurface);
    ~FractionalScaleManager();
    void update();
private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace bqs
