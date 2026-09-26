#include "shell/ToolTipView.hpp"

#include "decorations/BeLook.hpp"

#include <algorithm>
#include <QFontMetrics>
#include <QPainter>

namespace bqs::shell {
namespace {

constexpr int kMargin = 6;
constexpr int kIconSize = 22;
constexpr int kTextGap = 5;

} // namespace

ToolTipView::ToolTipView(QWidget *parent) : ShellWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
}

void ToolTipView::setContent(const QIcon &icon, const QString &title, const QString &subTitle)
{
    if (m_icon.cacheKey() == icon.cacheKey() && m_title == title && m_subTitle == subTitle)
        return;
    m_icon = icon;
    m_title = title;
    m_subTitle = subTitle;
    invalidate();
}

QSize ToolTipView::preferredSize() const
{
    const QFontMetrics metrics(font());
    QFont titleFont = font();
    titleFont.setBold(true);
    const QFontMetrics titleMetrics(titleFont);

    int textWidth = !m_title.isEmpty() ? titleMetrics.horizontalAdvance(m_title) : 0;
    const QStringList subLines = !m_subTitle.isEmpty() ? m_subTitle.split(QLatin1Char('\n')) : QStringList();
    for (const QString &line : subLines)
        textWidth = (std::max)(textWidth, metrics.horizontalAdvance(line));

    const int lines = (!m_title.isEmpty() ? 1 : 0) + int(subLines.size());
    const int textHeight = (std::max)(1, lines) * metrics.height();
    const int iconWidth = m_icon.isNull() ? 0 : kIconSize + kTextGap;
    return QSize(2 * kMargin + iconWidth + textWidth, 2 * kMargin + (std::max)(kIconSize, textHeight));
}

void ToolTipView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::ToolTipBase));
    painter.setPen(look::frameEdge());
    painter.drawRect(rect().adjusted(0, 0, -1, -1));

    int textLeft = kMargin;
    if (!m_icon.isNull()) {
        m_icon.paint(&painter, QRect(kMargin, (height() - kIconSize) / 2, kIconSize, kIconSize));
        textLeft += kIconSize + kTextGap;
    }
    painter.setPen(palette().color(QPalette::ToolTipText));
    const QFontMetrics metrics(font());
    int baseline = kMargin + metrics.ascent();
    if (!m_title.isEmpty()) {
        QFont titleFont = font();
        titleFont.setBold(true);
        painter.setFont(titleFont);
        painter.drawText(textLeft, baseline, m_title);
        baseline += metrics.height();
    }
    if (!m_subTitle.isEmpty()) {
        painter.setFont(font());
        const QStringList subLines = m_subTitle.split(QLatin1Char('\n'));
        for (const QString &line : subLines) {
            painter.drawText(textLeft, baseline, line);
            baseline += metrics.height();
        }
    }
}

} // namespace bqs::shell
