#include "decorations/BeLook.hpp"

#include <QLinearGradient>
#include <QPainter>
#include <QRect>

namespace bqs::look {
namespace {

// Sampled from reference/haiku/apps-1.png and reference/haiku/deskbar.png.
const QColor kDesktop{ 51, 102, 152 };
const QColor kPanel{ 216, 216, 216 };
const QColor kPanelBright{ 246, 246, 246 };
const QColor kPanelMid{ 232, 232, 232 };
const QColor kPanelDim{ 214, 214, 214 };
const QColor kFrameLine{ 163, 163, 163 };
const QColor kFrameEdge{ 137, 137, 137 };
const QColor kActiveTab{ 255, 203, 0 };
const QColor kInactiveTab{ 232, 232, 232 };
const QColor kMenuInnerLight{ 231, 231, 231 };
const QColor kMenuInnerShadow{ 190, 190, 190 };
const QColor kSelectionTop{ 147, 147, 147 };
const QColor kSelectionBottom{ 163, 163, 163 };
const QColor kSelectionEdge{ 137, 137, 137 };
const QColor kDeskbarHeaderTop{ 247, 247, 247 };
const QColor kDeskbarHeaderBottom{ 220, 220, 220 };
const QColor kDeskbarTray{ 194, 194, 194 };
const QColor kDeskbarRowTop{ 235, 235, 235 };
const QColor kDeskbarRowBottom{ 209, 209, 209 };
const QColor kDeskbarRowSeparator{ 184, 184, 184 };
const QColor kDeskbarTraySeparator{ 165, 165, 165 };
const QColor kText{ 0, 0, 0 };
const QColor kDimmedText{ 80, 80, 80 };
const QColor kDocument{ 255, 255, 255 };

// The tab's inner bevel is darker than the start of its fill gradient. These
// are the tint factors used by Haiku's DefaultDecorator at the reference size.
constexpr qreal kTabGradientTint = 0.30;
constexpr qreal kTabBevelTint = 0.39;

} // namespace

QColor desktop()
{
    return kDesktop;
}

QColor panel()
{
    return kPanel;
}

QColor panelBright()
{
    return kPanelBright;
}

QColor panelMid()
{
    return kPanelMid;
}

QColor panelDim()
{
    return kPanelDim;
}

QColor frameLine()
{
    return kFrameLine;
}

QColor frameEdge()
{
    return kFrameEdge;
}

QColor activeTab()
{
    return kActiveTab;
}

QColor inactiveTab()
{
    return kInactiveTab;
}

qreal tabGradientTint()
{
    return kTabGradientTint;
}

qreal tabBevelTint()
{
    return kTabBevelTint;
}

QColor menuInnerLight()
{
    return kMenuInnerLight;
}

QColor menuInnerShadow()
{
    return kMenuInnerShadow;
}

QColor selectionTop()
{
    return kSelectionTop;
}

QColor selectionBottom()
{
    return kSelectionBottom;
}

QColor selectionEdge()
{
    return kSelectionEdge;
}

QColor deskbarHeaderTop()
{
    return kDeskbarHeaderTop;
}

QColor deskbarHeaderBottom()
{
    return kDeskbarHeaderBottom;
}

QColor deskbarTray()
{
    return kDeskbarTray;
}

QColor deskbarRowTop()
{
    return kDeskbarRowTop;
}

QColor deskbarRowBottom()
{
    return kDeskbarRowBottom;
}

QColor deskbarRowSeparator()
{
    return kDeskbarRowSeparator;
}

QColor deskbarTraySeparator()
{
    return kDeskbarTraySeparator;
}

QColor text()
{
    return kText;
}

QColor dimmedText()
{
    return kDimmedText;
}

QColor documentBackground()
{
    return kDocument;
}

QColor tint(const QColor &color, qreal factor)
{
    const auto shade = [factor](int channel) {
        const qreal value = factor < 1.0 ? 255.0 - (255.0 - channel) * factor : channel * (2.0 - factor);
        return qBound(0, qRound(value), 255);
    };
    return QColor(shade(color.red()), shade(color.green()), shade(color.blue()), color.alpha());
}

QColor light(const QColor &color)
{
    return tint(color, 0.25);
}

QColor shadow(const QColor &color)
{
    return tint(color, 1.3);
}

QColor outline(const QColor &color)
{
    return tint(color, 1.65);
}

void paintBevel(QPainter *painter, const QRect &rect, const QColor &fill, bool sunken)
{
    if (rect.isEmpty())
        return;

    painter->fillRect(rect, fill);

    const QColor topLeft = sunken ? shadow(fill) : light(fill);
    const QColor bottomRight = sunken ? light(fill) : shadow(fill);
    painter->fillRect(QRect(rect.left(), rect.top(), rect.width(), 1), topLeft);
    painter->fillRect(QRect(rect.left(), rect.top(), 1, rect.height()), topLeft);
    painter->fillRect(QRect(rect.left(), rect.bottom(), rect.width(), 1), bottomRight);
    painter->fillRect(QRect(rect.right(), rect.top(), 1, rect.height()), bottomRight);
}

void paintVerticalGradient(QPainter *painter, const QRect &rect, const QColor &top, const QColor &bottom)
{
    if (rect.isEmpty())
        return;

    QLinearGradient gradient(rect.topLeft(), QPoint(rect.left(), rect.bottom() + 1));
    gradient.setColorAt(0.0, top);
    gradient.setColorAt(1.0, bottom);
    painter->fillRect(rect, gradient);
}

} // namespace bqs::look
