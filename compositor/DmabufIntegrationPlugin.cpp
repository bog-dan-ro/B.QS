#include "compositor/DmabufIntegrationPlugin.hpp"

#include "compositor/DmabufClientBuffer.hpp"

#include <QtCore/QDebug>

namespace bqs {

QtWayland::ClientBufferIntegration *BqsDmabufIntegrationPlugin::create(const QString &key,
                                                                       const QStringList &paramList)
{
    Q_UNUSED(paramList);

    qWarning("BQSDIAG: plugin create() entered with key '%s'", qPrintable(key));
    if (key.compare(QLatin1String("bqs-dmabuf"), Qt::CaseInsensitive) != 0)
        return nullptr;

    qWarning("BQSDIAG: returning DmabufClientBufferIntegration");
    return new DmabufClientBufferIntegration;
}

} // namespace bqs
