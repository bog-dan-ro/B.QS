#pragma once

#include <QDBusConnection>
#include <QObject>

namespace bqs::shell {

class StatusNotifierHost final : public QObject
{
    Q_OBJECT

public:
    explicit StatusNotifierHost(QObject *parent = nullptr);
    ~StatusNotifierHost() override;

    QString serviceName() const;
    bool isAvailable() const;

private:
    QDBusConnection m_bus;
    QString m_serviceName;
    bool m_available = false;
};

} // namespace bqs::shell
