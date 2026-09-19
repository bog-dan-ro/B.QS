#pragma once

#include "shell/deskbar/DeskbarButton.hpp"

namespace bqs::shell {

class RunningAppWidget final : public DeskbarButton
{
    Q_OBJECT

public:
    explicit RunningAppWidget(const QString &applicationId, QWidget *parent = nullptr);

    QString applicationId() const;
    void setApplicationName(const QString &name);
    void setApplicationIcon(const QIcon &icon);
    void setActive(bool active);
    void setWindowCount(int count);

Q_SIGNALS:
    void applicationActivated(const QString &applicationId);

private:
    QString m_applicationId;
};

} // namespace bqs::shell
