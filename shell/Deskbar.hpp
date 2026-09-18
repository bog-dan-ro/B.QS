#pragma once

#include "shell/ShellWidget.hpp"

#include <QImage>
#include <QList>
#include <QString>
#include <QTimer>

namespace bqs::shell {

/*!
 * The Deskbar: the BeOS panel docked in the top-right corner.
 *
 * It holds the Be menu button, a clock and one row per managed window. The rows
 * are the desktop's window list: the active window is marked, and clicking a row
 * activates it.
 */
class Deskbar final : public ShellWidget
{
    Q_OBJECT

public:
    struct Entry
    {
        QString title;
        bool active = false;

        bool operator==(const Entry &other) const = default;
    };

    explicit Deskbar(QWidget *parent = nullptr);

    void setEntries(const QList<Entry> &entries);
    void setMenuOpen(bool open);

    int preferredWidth() const;
    QSize preferredSize() const;
    //! Where the Be menu should appear, in Deskbar-local coordinates.
    QPoint menuAnchor() const;

Q_SIGNALS:
    void logoClicked();
    void entryActivated(int index);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;

private:
    QRect logoRect() const;
    QRect trayRect() const;
    QRect entryRect(int index) const;
    int entryAt(const QPoint &position) const;
    void updateClock();

    QList<Entry> m_entries;
    QImage m_logo;
    QImage m_scaledLogo;
    QTimer m_clockTimer;
    QString m_clock;
    int m_headerHeight = 25;
    int m_trayHeight = 22;
    int m_entryHeight = 21;
    int m_pressedEntry = -1;
    bool m_logoPressed = false;
    bool m_menuOpen = false;
};

} // namespace bqs::shell
