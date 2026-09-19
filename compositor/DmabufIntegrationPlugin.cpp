#include "compositor/DmabufIntegrationPlugin.hpp"

#include "compositor/DmabufClientBuffer.hpp"

#include <QtCore/QDebug>

namespace bqs {

QtWayland::ClientBufferIntegration *BqsDmabufIntegrationPlugin::create(const QString &key,
                                                                       const QStringList &paramList)
{
    Q_UNUSED(paramList);

    if (key.compare(QLatin1String("bqs-dmabuf"), Qt::CaseInsensitive) != 0)
        return nullptr;

    return new DmabufClientBufferIntegration;
}

} // namespace bqs
