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
    //! Zero windows: a pinned application that is not running, with no window list to open.
    void setWindowCount(int count);
    bool isRunning() const;

Q_SIGNALS:
    void applicationActivated(const QString &applicationId);
    void applicationMenuRequested(const QString &applicationId, const QPoint &position);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    QString m_applicationId;
};

} // namespace bqs::shell
