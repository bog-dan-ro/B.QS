#include "shell/Deskbar.hpp"

#include "decorations/BeLook.hpp"

#include <QDebug>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QTime>

namespace bqs::shell {
namespace {

constexpr int kDeskbarWidth = 168;
constexpr int kFrameWidth = 2;
constexpr int kLogoHeight = 24;
constexpr int kLogoPadding = 3;
constexpr int kLogoMargin = 4;
constexpr int kClockMargin = 8;
constexpr int kEntryTextMargin = 6;

} // namespace

Deskbar::Deskbar(QWidget *parent) : ShellWidget(parent), m_clockTimer(this)
{
    setMouseTracking(true);
    m_logo = QImage(QStringLiteral(":/bqs/bqs-logo.png"));
    if (m_logo.isNull())
        qWarning() << "B.QS could not load its Deskbar logo";
    m_headerHeight = qMax(kLogoHeight + 2 * (kLogoPadding + kLogoMargin), QFontMetrics(font()).height() + 8);
    m_trayHeight = qMax(22, QFontMetrics(font()).height() + 6);
    m_entryHeight = qMax(21, QFontMetrics(font()).height() + 6);

    updateClock();
    m_clockTimer.setInterval(1000);
    connect(&m_clockTimer, &QTimer::timeout, this, &Deskbar::updateClock);
    m_clockTimer.start();
}

void Deskbar::setEntries(const QList<Entry> &entries)
{
    if (m_entries == entries)
        return;

    m_entries = entries;
    m_pressedEntry = -1;
    invalidate();
}

void Deskbar::setMenuOpen(bool open)
{
    if (m_menuOpen == open)
        return;

    m_menuOpen = open;
    invalidate();
}

int Deskbar::preferredWidth() const
{
    return kDeskbarWidth;
}

QSize Deskbar::preferredSize() const
{
    const int height = m_headerHeight + 2 + m_trayHeight + 1 + m_entries.size() * m_entryHeight;
    return QSize(kDeskbarWidth, height);
}

QPoint Deskbar::menuAnchor() const
{
    return QPoint(width(), m_headerHeight);
}

void Deskbar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);

    /*
     * The reference Deskbar is three bands: a light logo strip, a darker tray
     * that carries the clock, and one gradient row per window, each separated by
     * a single line. Its left edge is a dark outline with a light line inside.
     */
    const QRect header(kFrameWidth, 0, width() - kFrameWidth, m_headerHeight);
    look::paintVerticalGradient(&painter, header, look::deskbarHeaderTop(), look::deskbarHeaderBottom());
    painter.fillRect(QRect(header.left(), header.bottom() + 1, header.width(), 1), look::panelDim());
    painter.fillRect(QRect(header.left(), header.bottom() + 2, header.width(), 1), look::frameEdge());

    const QRect tray = trayRect();
    painter.fillRect(tray, look::deskbarTray());
    painter.fillRect(QRect(tray.left(), tray.bottom() + 1, tray.width(), 1), look::deskbarTraySeparator());

    const QRect logo = logoRect();
    look::paintBevel(&painter, logo, look::panel(), m_logoPressed || m_menuOpen);
    if (!m_logo.isNull()) {
        const QRect target = logo.adjusted(kLogoPadding, kLogoPadding, -kLogoPadding, -kLogoPadding);
        // Scaled once per size change so that every repaint is a plain blit.
        if (m_scaledLogo.size() != target.size())
            m_scaledLogo = m_logo.scaled(target.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        painter.drawImage(target.topLeft()
                                  + QPoint((target.width() - m_scaledLogo.width()) / 2,
                                           (target.height() - m_scaledLogo.height()) / 2),
                          m_scaledLogo);
    }

    painter.setPen(look::text());
    painter.drawText(tray.adjusted(0, 0, -kClockMargin, 0), Qt::AlignVCenter | Qt::AlignRight, m_clock);

    const QFontMetrics metrics(font());
    for (int index = 0; index < m_entries.size(); ++index) {
        const Entry &entry = m_entries.at(index);
        const QRect row = entryRect(index);
        if (entry.active || index == m_pressedEntry) {
            look::paintVerticalGradient(&painter, row.adjusted(0, 0, 0, -1), look::selectionTop(),
                                        look::selectionBottom());
        } else {
            look::paintVerticalGradient(&painter, row.adjusted(0, 0, 0, -1), look::deskbarRowTop(),
                                        look::deskbarRowBottom());
        }
        painter.fillRect(QRect(row.left(), row.bottom(), row.width(), 1), look::deskbarRowSeparator());

        // A miniature window: a tab over a body, in the frame's own colours.
        const QRect glyph(row.left() + kEntryTextMargin, row.top() + (row.height() - 11) / 2, 13, 11);
        painter.fillRect(QRect(glyph.left(), glyph.top(), 7, 3),
                         entry.active ? look::activeTab() : look::inactiveTab());
        painter.fillRect(QRect(glyph.left(), glyph.top() + 3, glyph.width(), glyph.height() - 3),
                         look::documentBackground());
        painter.setPen(look::frameLine());
        painter.drawRect(QRect(glyph.left(), glyph.top() + 3, glyph.width() - 1, glyph.height() - 4));

        const QRect textArea(glyph.right() + 6, row.top(), row.right() - glyph.right() - 6 - 4, row.height());
        painter.setPen(look::text());
        // The reference elides a long window name in the middle.
        painter.drawText(textArea, Qt::AlignVCenter | Qt::AlignLeft,
                         metrics.elidedText(entry.title, Qt::ElideMiddle, textArea.width()));
    }

    painter.fillRect(QRect(0, 0, 1, height()), look::frameEdge());
    painter.fillRect(QRect(1, 0, 1, height()), look::deskbarHeaderTop());
    painter.fillRect(QRect(0, height() - 1, width(), 1), look::frameEdge());
}

void Deskbar::mousePressEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();
    if (logoRect().contains(position)) {
        m_logoPressed = true;
        invalidate();
        return;
    }

    m_pressedEntry = entryAt(position);
    if (m_pressedEntry >= 0)
        invalidate();
}

void Deskbar::mouseReleaseEvent(QMouseEvent *event)
{
    const QPoint position = event->position().toPoint();
    const bool onLogo = m_logoPressed && logoRect().contains(position);
    const int entry = m_pressedEntry;

    m_logoPressed = false;
    m_pressedEntry = -1;
    invalidate();

    if (onLogo)
        emit logoClicked();
    else if (entry >= 0 && entry == entryAt(position))
        emit entryActivated(entry);
}

void Deskbar::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_logoPressed && m_pressedEntry < 0)
        return;

    const QPoint position = event->position().toPoint();
    const bool logoHeld = m_logoPressed && logoRect().contains(position);
    const bool entryHeld = m_pressedEntry >= 0 && m_pressedEntry == entryAt(position);
    if (!logoHeld && m_logoPressed)
        invalidate();
    if (!entryHeld && m_pressedEntry >= 0)
        invalidate();
}

QRect Deskbar::logoRect() const
{
    const qreal aspect = m_logo.isNull() ? 1.0 : qreal(m_logo.width()) / m_logo.height();
    const int buttonHeight = kLogoHeight + 2 * kLogoPadding;
    const int buttonWidth = qRound(kLogoHeight * aspect) + 2 * kLogoPadding;
    return QRect(kFrameWidth + kLogoMargin, (m_headerHeight - buttonHeight) / 2, buttonWidth, buttonHeight);
}

QRect Deskbar::trayRect() const
{
    return QRect(kFrameWidth, m_headerHeight + 3, width() - kFrameWidth, m_trayHeight);
}

QRect Deskbar::entryRect(int index) const
{
    const int top = trayRect().bottom() + 2 + index * m_entryHeight;
    return QRect(kFrameWidth, top, width() - kFrameWidth, m_entryHeight);
}

int Deskbar::entryAt(const QPoint &position) const
{
    for (int index = 0; index < m_entries.size(); ++index) {
        if (entryRect(index).contains(position))
            return index;
    }
    return -1;
}

void Deskbar::updateClock()
{
    const QString now = QTime::currentTime().toString(QStringLiteral("HH:mm"));
    if (now == m_clock)
        return;

    m_clock = now;
    invalidate();
}

} // namespace bqs::shell
