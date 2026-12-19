#pragma once

#include "wm/ShellSurface.hpp"

#include <QPointer>
#include <QWaylandXdgShell>

namespace bqs {

//! An xdg-shell toplevel, as the window manager sees it.
class XdgShellSurface final : public wm::ShellSurface
{
    Q_OBJECT

public:
    static void handleWindowGeometryRequest(QWaylandXdgSurface *xdgSurface, const QRect &geometry);
    explicit XdgShellSurface(QWaylandXdgToplevel *toplevel, QObject *parent = nullptr);

    QWaylandSurface *surface() const override;
    QString title() const override;
    QString applicationId() const override;
    qint64 processId() const override;
    bool isMapped() const override;
    QRect windowGeometry() const override;
    QSize minimumSize() const override;
    QSize maximumSize() const override;
    QWaylandSurface *parentSurface() const override;
    bool isModal() const override;
    bool isDecorated() const override;
    QWaylandOutput *requestedFullscreenOutput() const override;

    void configure(const QSize &size, bool active, bool maximized, bool fullscreen,
                   bool resizing) override;
    void forceNextConfigure() override;
    void requestClose() override;

private:
    QPointer<QWaylandXdgToplevel> m_toplevel;
    QPointer<QWaylandOutput> m_fullscreenOutput;
    QSize m_configuredSize;
    QList<QWaylandXdgToplevel::State> m_configuredStates;
    bool m_configureSent = false;
};

} // namespace bqs
