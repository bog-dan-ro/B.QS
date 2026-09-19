#include "shell/deskbar/DeskbarButton.hpp"

#include "decorations/BeLook.hpp"

#include <QFontMetrics>
#include <QPaintEvent>
#include <QPainter>

namespace bqs::shell {
namespace {

constexpr int kDeskbarWidth = 136;
constexpr int kHeaderHeight = 24;
constexpr int kApplicationHeight = 22;
constexpr int kIconSize = 16;
constexpr int kIconLeft = 8;
constexpr int kTextLeft = 32;
constexpr int kDisclosureWidth = 15;

} // namespace

DeskbarButton::DeskbarButton(Role role, QWidget *parent) : QAbstractButton(parent), m_role(role)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setIconSize(role == Role::Header ? QSize(63, 22) : QSize(kIconSize, kIconSize));
}

DeskbarButton::Role DeskbarButton::role() const
{
    return m_role;
}

void DeskbarButton::setDisclosureVisible(bool visible)
{
    if (m_disclosureVisible == visible)
        return;
    m_disclosureVisible = visible;
    updateGeometry();
    update();
}

bool DeskbarButton::isDisclosureVisible() const
{
    return m_disclosureVisible;
}

void DeskbarButton::setGroupCount(int count)
{
    count = qMax(1, count);
    if (m_groupCount == count)
        return;
    m_groupCount = count;
    updateGeometry();
    update();
}

int DeskbarButton::groupCount() const
{
    return m_groupCount;
}

QSize DeskbarButton::sizeHint() const
{
    if (m_role == Role::Header)
        return QSize(kDeskbarWidth, kHeaderHeight);

    const int countWidth = m_groupCount > 1 ? qMax(12, fontMetrics().horizontalAdvance(QString::number(m_groupCount)) + 4)
                                             : 0;
    const int right = (m_disclosureVisible ? kDisclosureWidth : 6) + countWidth;
    return QSize(qMax(kDeskbarWidth, kTextLeft + fontMetrics().horizontalAdvance(text()) + right),
                 kApplicationHeight);
}

void DeskbarButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);
    if (m_role == Role::Header)
        paintHeader(&painter);
    else
        paintApplication(&painter);
}

void DeskbarButton::paintHeader(QPainter *painter)
{
    const QRect frame = rect();
    const QRect fill = frame.adjusted(1, 1, -1, -2);
    look::paintVerticalGradient(painter, fill, look::deskbarHeaderTop(), look::deskbarHeaderBottom());

    // The reference header is a compact raised strip with a dark outside edge
    // and a second shadow immediately above the tray.
    painter->fillRect(QRect(frame.left(), frame.top(), frame.width(), 1), look::frameEdge());
    painter->fillRect(QRect(frame.left(), frame.top(), 1, frame.height()), look::frameEdge());
    painter->fillRect(QRect(frame.right(), frame.top(), 1, frame.height()), look::frameEdge());
    painter->fillRect(QRect(frame.left() + 1, frame.top() + 1, frame.width() - 2, 1),
                      look::deskbarHeaderTop());
    painter->fillRect(QRect(frame.left() + 1, frame.bottom() - 1, frame.width() - 2, 1),
                      look::shadow(look::deskbarHeaderBottom()));
    painter->fillRect(QRect(frame.left(), frame.bottom(), frame.width(), 1), look::frameEdge());

    if (isDown() || isChecked()) {
        QColor shade = look::shadow(look::deskbarHeaderBottom());
        shade.setAlpha(48);
        painter->fillRect(fill, shade);
    }

    if (!icon().isNull()) {
        const QSize targetSize = iconSize().boundedTo(fill.size());
        QRect target(QPoint(), targetSize);
        target.moveCenter(fill.center() + QPoint(isDown() ? 1 : 0, isDown() ? 1 : 0));
        icon().paint(painter, target, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
    }
}

void DeskbarButton::paintApplication(QPainter *painter)
{
    const QRect area = rect();
    const bool highlighted = isChecked() || isDown() || underMouse();
    const QColor top = highlighted ? look::selectionTop() : look::deskbarRowTop();
    const QColor bottom = highlighted ? look::selectionBottom() : look::deskbarRowBottom();

    look::paintVerticalGradient(painter, area.adjusted(0, 0, -1, -1), top, bottom);
    painter->fillRect(QRect(area.left(), area.top(), area.width() - 1, 1), top);
    painter->fillRect(QRect(area.left(), area.top() + 1, 1, qMax(0, area.height() - 2)),
                      highlighted ? look::selectionTop() : look::deskbarHeaderBottom());
    painter->fillRect(QRect(area.right(), area.top(), 1, area.height()), look::frameEdge());
    painter->fillRect(QRect(area.left(), area.bottom(), area.width(), 1),
                      highlighted ? look::selectionEdge() : look::deskbarRowSeparator());

    if (!icon().isNull()) {
        const QRect iconArea(area.left() + kIconLeft, area.center().y() - kIconSize / 2, kIconSize, kIconSize);
        icon().paint(painter, iconArea, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
    }

    const QString countText = m_groupCount > 1 ? QString::number(m_groupCount) : QString();
    const int countWidth = countText.isEmpty() ? 0 : qMax(12, fontMetrics().horizontalAdvance(countText) + 4);
    const int textRight = (m_disclosureVisible ? kDisclosureWidth : 5) + countWidth;
    const QRect textArea = area.adjusted(kTextLeft, 0, -textRight, -1);
    const QString label = fontMetrics().elidedText(text(), Qt::ElideRight, textArea.width());
    painter->setPen(isEnabled() ? look::text() : look::dimmedText());
    painter->drawText(textArea, Qt::AlignLeft | Qt::AlignVCenter, label);

    if (!countText.isEmpty()) {
        const QRect countArea(area.right() - kDisclosureWidth - countWidth + 1, area.top(), countWidth,
                              area.height() - 1);
        painter->setPen(isEnabled() ? look::text() : look::dimmedText());
        painter->drawText(countArea, Qt::AlignCenter, countText);
    }

    if (m_disclosureVisible) {
        const QPoint center(area.right() - 7, area.center().y());
        painter->setPen(highlighted ? look::panelBright() : look::frameEdge());
        painter->drawLine(center + QPoint(-1, -2), center + QPoint(1, 0));
        painter->drawLine(center + QPoint(1, 0), center + QPoint(-1, 2));
    }

    if (hasFocus()) {
        QPen focusPen(look::text(), 1, Qt::DotLine);
        painter->setPen(focusPen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(area.adjusted(3, 2, -4, -3));
    }
}

} // namespace bqs::shell
