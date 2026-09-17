#include <bqs/style/BQSStyle.hpp>

#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QPolygon>
#include <QStyleOption>
#include <QStyleOptionButton>
#include <QStyleOptionMenuItem>
#include <QStyleOptionProgressBar>
#include <QStyleOptionSlider>
#include <QStyleOptionTab>

#include <algorithm>

namespace bqs::style {
namespace {

constexpr int kFrameWidth = 2;
constexpr int kControlHeight = 24;
constexpr int kIndicatorSize = 13;
constexpr int kScrollBarExtent = 16;
constexpr int kScrollBarMinSlider = 18;
constexpr int kSpacing = 6;

const QColor kWindow{ 216, 216, 216 };
const QColor kLight{ 255, 255, 255 };
const QColor kMidLight{ 238, 238, 238 };
const QColor kMid{ 160, 160, 160 };
const QColor kDark{ 96, 96, 96 };
const QColor kShadow{ 32, 32, 32 };
const QColor kText{ 0, 0, 0 };
const QColor kBase{ 255, 255, 255 };
const QColor kHighlight{ 0, 0, 128 };
const QColor kHighlightedText{ 255, 255, 255 };

void drawBevel(QPainter *painter, QRect rect, const QPalette &palette, bool sunken, const QBrush &fill)
{
    if (!rect.isValid())
        return;

    painter->save();
    painter->setPen(Qt::NoPen);
    painter->setBrush(fill);
    painter->drawRect(rect.adjusted(2, 2, -2, -2));

    const QColor outerTopLeft = sunken ? palette.color(QPalette::Dark) : palette.color(QPalette::Light);
    const QColor outerBottomRight = sunken ? palette.color(QPalette::Light) : palette.color(QPalette::Shadow);
    const QColor innerTopLeft = sunken ? palette.color(QPalette::Shadow) : palette.color(QPalette::Midlight);
    const QColor innerBottomRight = sunken ? palette.color(QPalette::Midlight) : palette.color(QPalette::Dark);

    painter->setPen(outerTopLeft);
    painter->drawLine(rect.topLeft(), rect.topRight() - QPoint(1, 0));
    painter->drawLine(rect.topLeft(), rect.bottomLeft() - QPoint(0, 1));

    painter->setPen(outerBottomRight);
    painter->drawLine(rect.bottomLeft(), rect.bottomRight());
    painter->drawLine(rect.topRight(), rect.bottomRight());

    const QRect inner = rect.adjusted(1, 1, -1, -1);
    painter->setPen(innerTopLeft);
    painter->drawLine(inner.topLeft(), inner.topRight() - QPoint(1, 0));
    painter->drawLine(inner.topLeft(), inner.bottomLeft() - QPoint(0, 1));

    painter->setPen(innerBottomRight);
    painter->drawLine(inner.bottomLeft(), inner.bottomRight());
    painter->drawLine(inner.topRight(), inner.bottomRight());
    painter->restore();
}

void drawArrow(QPainter *painter, const QRect &rect, Qt::ArrowType type, const QColor &color)
{
    const QPoint c = rect.center();
    QPolygon polygon;

    switch (type) {
    case Qt::LeftArrow:
        polygon << QPoint(c.x() - 3, c.y()) << QPoint(c.x() + 2, c.y() - 4) << QPoint(c.x() + 2, c.y() + 4);
        break;
    case Qt::RightArrow:
        polygon << QPoint(c.x() + 3, c.y()) << QPoint(c.x() - 2, c.y() - 4) << QPoint(c.x() - 2, c.y() + 4);
        break;
    case Qt::UpArrow:
        polygon << QPoint(c.x(), c.y() - 3) << QPoint(c.x() - 4, c.y() + 2) << QPoint(c.x() + 4, c.y() + 2);
        break;
    case Qt::DownArrow:
        polygon << QPoint(c.x(), c.y() + 3) << QPoint(c.x() - 4, c.y() - 2) << QPoint(c.x() + 4, c.y() - 2);
        break;
    case Qt::NoArrow:
        return;
    }

    painter->save();
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->drawPolygon(polygon);
    painter->restore();
}

void drawCheckMark(QPainter *painter, const QRect &rect, const QColor &color)
{
    const int x = rect.left();
    const int y = rect.top();
    const int w = rect.width();
    const int h = rect.height();

    QPolygon check;
    check << QPoint(x + w / 5, y + h / 2) << QPoint(x + (2 * w) / 5, y + (3 * h) / 4)
          << QPoint(x + (4 * w) / 5, y + h / 4);

    painter->save();
    QPen pen(color, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
    painter->setPen(pen);
    painter->drawPolyline(check);
    painter->restore();
}

QColor textColor(const QStyleOption *option)
{
    if (!(option->state & QStyle::State_Enabled))
        return option->palette.color(QPalette::Disabled, QPalette::Text);
    if (option->state & QStyle::State_Selected)
        return option->palette.color(QPalette::HighlightedText);
    return option->palette.color(QPalette::Text);
}

} // namespace

void BQSStyle::polish(QPalette &palette)
{
    QCommonStyle::polish(palette);
    palette = standardPalette();
}

QPalette BQSStyle::standardPalette() const
{
    QPalette palette;
    palette.setColor(QPalette::Window, kWindow);
    palette.setColor(QPalette::WindowText, kText);
    palette.setColor(QPalette::Base, kBase);
    palette.setColor(QPalette::AlternateBase, QColor(232, 232, 232));
    palette.setColor(QPalette::Text, kText);
    palette.setColor(QPalette::Button, kWindow);
    palette.setColor(QPalette::ButtonText, kText);
    palette.setColor(QPalette::Light, kLight);
    palette.setColor(QPalette::Midlight, kMidLight);
    palette.setColor(QPalette::Mid, kMid);
    palette.setColor(QPalette::Dark, kDark);
    palette.setColor(QPalette::Shadow, kShadow);
    palette.setColor(QPalette::Highlight, kHighlight);
    palette.setColor(QPalette::HighlightedText, kHighlightedText);
    palette.setColor(QPalette::ToolTipBase, QColor(255, 255, 220));
    palette.setColor(QPalette::ToolTipText, kText);
    palette.setColor(QPalette::Link, QColor(0, 0, 160));
    palette.setColor(QPalette::LinkVisited, QColor(96, 0, 128));

    palette.setColor(QPalette::Disabled, QPalette::WindowText, kDark);
    palette.setColor(QPalette::Disabled, QPalette::Text, kDark);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, kDark);
    palette.setColor(QPalette::Disabled, QPalette::Highlight, kMid);
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, kMidLight);
    return palette;
}

int BQSStyle::pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const
{
    switch (metric) {
    case PM_DefaultFrameWidth:
        return kFrameWidth;
    case PM_ButtonMargin:
        return 6;
    case PM_ButtonDefaultIndicator:
        return 1;
    case PM_IndicatorWidth:
    case PM_IndicatorHeight:
    case PM_ExclusiveIndicatorWidth:
    case PM_ExclusiveIndicatorHeight:
        return kIndicatorSize;
    case PM_CheckBoxLabelSpacing:
    case PM_RadioButtonLabelSpacing:
        return kSpacing;
    case PM_ScrollBarExtent:
        return kScrollBarExtent;
    case PM_ScrollBarSliderMin:
        return kScrollBarMinSlider;
    case PM_TabBarTabHSpace:
        return 16;
    case PM_TabBarTabVSpace:
        return 8;
    case PM_MenuHMargin:
    case PM_MenuVMargin:
        return 2;
    case PM_MenuPanelWidth:
        return 2;
    case PM_LayoutHorizontalSpacing:
    case PM_LayoutVerticalSpacing:
        return kSpacing;
    case PM_SmallIconSize:
    case PM_ButtonIconSize:
    case PM_ToolBarIconSize:
        return 16;
    case PM_TitleBarHeight:
        return 20;
    default:
        return QCommonStyle::pixelMetric(metric, option, widget);
    }
}

QSize BQSStyle::sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &contentsSize,
                                 const QWidget *widget) const
{
    QSize size = QCommonStyle::sizeFromContents(type, option, contentsSize, widget);

    switch (type) {
    case CT_PushButton:
        size += QSize(16, 8);
        size.setHeight(std::max(size.height(), kControlHeight));
        break;
    case CT_CheckBox:
    case CT_RadioButton:
        size.setHeight(std::max(size.height(), kIndicatorSize + 4));
        break;
    case CT_LineEdit:
    case CT_ComboBox:
    case CT_SpinBox:
        size += QSize(6, 4);
        size.setHeight(std::max(size.height(), kControlHeight));
        break;
    case CT_TabBarTab:
        size += QSize(8, 2);
        size.setHeight(std::max(size.height(), kControlHeight));
        break;
    case CT_MenuItem:
        size += QSize(18, 4);
        size.setHeight(std::max(size.height(), 20));
        break;
    default:
        break;
    }

    return size;
}

int BQSStyle::styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                        QStyleHintReturn *returnData) const
{
    switch (hint) {
    case SH_EtchDisabledText:
    case SH_DitherDisabledText:
        return 0;
    case SH_ScrollBar_MiddleClickAbsolutePosition:
        return 1;
    default:
        return QCommonStyle::styleHint(hint, option, widget, returnData);
    }
}

QRect BQSStyle::subControlRect(ComplexControl control, const QStyleOptionComplex *option, SubControl subControl,
                               const QWidget *widget) const
{
    if (control != CC_ScrollBar)
        return QCommonStyle::subControlRect(control, option, subControl, widget);

    const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
    if (!slider)
        return QCommonStyle::subControlRect(control, option, subControl, widget);

    const QRect rect = slider->rect;
    const bool horizontal = slider->orientation == Qt::Horizontal;
    const int extent = pixelMetric(PM_ScrollBarExtent, option, widget);
    const int length = horizontal ? rect.width() : rect.height();
    const int grooveLength = std::max(0, length - (2 * extent));

    QRect subLine;
    QRect addLine;
    QRect groove;

    if (horizontal) {
        subLine = QRect(rect.left(), rect.top(), extent, rect.height());
        addLine = QRect(rect.right() - extent + 1, rect.top(), extent, rect.height());
        groove = QRect(subLine.right() + 1, rect.top(), grooveLength, rect.height());
    } else {
        subLine = QRect(rect.left(), rect.top(), rect.width(), extent);
        addLine = QRect(rect.left(), rect.bottom() - extent + 1, rect.width(), extent);
        groove = QRect(rect.left(), subLine.bottom() + 1, rect.width(), grooveLength);
    }

    if (subControl == SC_ScrollBarSubLine)
        return subLine;
    if (subControl == SC_ScrollBarAddLine)
        return addLine;
    if (subControl == SC_ScrollBarGroove)
        return groove;

    int sliderLength = grooveLength;
    if (slider->maximum > slider->minimum) {
        const qint64 range = qint64(slider->maximum) - qint64(slider->minimum);
        const qint64 page = std::max(0, slider->pageStep);
        const qint64 denominator = range + page;
        if (denominator > 0)
            sliderLength = int((qint64(grooveLength) * page) / denominator);
        const int minimumSlider = std::min(pixelMetric(PM_ScrollBarSliderMin, option, widget), grooveLength);
        sliderLength = std::clamp(sliderLength, minimumSlider, grooveLength);
    }

    const int sliderTravel = std::max(0, grooveLength - sliderLength);
    const int sliderPos = QStyle::sliderPositionFromValue(slider->minimum, slider->maximum, slider->sliderPosition,
                                                          sliderTravel, slider->upsideDown);

    QRect handle;
    if (horizontal)
        handle = QRect(groove.left() + sliderPos, groove.top(), sliderLength, groove.height());
    else
        handle = QRect(groove.left(), groove.top() + sliderPos, groove.width(), sliderLength);

    if (subControl == SC_ScrollBarSlider)
        return handle;

    if (subControl == SC_ScrollBarSubPage) {
        if (horizontal)
            return QRect(groove.left(), groove.top(), std::max(0, handle.left() - groove.left()), groove.height());
        return QRect(groove.left(), groove.top(), groove.width(), std::max(0, handle.top() - groove.top()));
    }

    if (subControl == SC_ScrollBarAddPage) {
        if (horizontal)
            return QRect(handle.right() + 1, groove.top(), std::max(0, groove.right() - handle.right()),
                         groove.height());
        return QRect(groove.left(), handle.bottom() + 1, groove.width(),
                     std::max(0, groove.bottom() - handle.bottom()));
    }

    return QRect();
}

void BQSStyle::drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                             const QWidget *widget) const
{
    if (!option || !painter)
        return;

    const bool sunken = option->state & (State_Sunken | State_On);

    switch (element) {
    case PE_PanelButtonCommand:
    case PE_PanelButtonBevel:
    case PE_PanelButtonTool:
        drawBevel(painter, option->rect, option->palette, sunken, option->palette.brush(QPalette::Button));
        return;

    case PE_Frame:
    case PE_FrameLineEdit:
    case PE_PanelMenu:
        drawBevel(painter, option->rect, option->palette, true, option->palette.brush(QPalette::Base));
        return;

    case PE_PanelLineEdit:
        painter->fillRect(option->rect.adjusted(kFrameWidth, kFrameWidth, -kFrameWidth, -kFrameWidth),
                          option->palette.brush(QPalette::Base));
        return;

    case PE_IndicatorCheckBox: {
        const QRect box =
                alignedRect(option->direction, Qt::AlignCenter, QSize(kIndicatorSize, kIndicatorSize), option->rect);
        drawBevel(painter, box, option->palette, true, option->palette.brush(QPalette::Base));
        if (option->state & State_On)
            drawCheckMark(painter, box.adjusted(2, 2, -2, -2), textColor(option));
        return;
    }

    case PE_IndicatorRadioButton: {
        const QRect box =
                alignedRect(option->direction, Qt::AlignCenter, QSize(kIndicatorSize, kIndicatorSize), option->rect);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, false);
        painter->setPen(option->palette.color(QPalette::Dark));
        painter->setBrush(option->palette.brush(QPalette::Base));
        painter->drawEllipse(box.adjusted(0, 0, -1, -1));
        painter->setPen(option->palette.color(QPalette::Light));
        painter->drawArc(box.adjusted(1, 1, -1, -1), 45 * 16, 180 * 16);
        if (option->state & State_On) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(textColor(option));
            painter->drawEllipse(box.adjusted(4, 4, -4, -4));
        }
        painter->restore();
        return;
    }

    case PE_FrameFocusRect:
        painter->save();
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(option->palette.color(QPalette::Text), 1, Qt::DotLine));
        painter->drawRect(option->rect.adjusted(0, 0, -1, -1));
        painter->restore();
        return;

    case PE_IndicatorArrowLeft:
        drawArrow(painter, option->rect, Qt::LeftArrow, textColor(option));
        return;
    case PE_IndicatorArrowRight:
        drawArrow(painter, option->rect, Qt::RightArrow, textColor(option));
        return;
    case PE_IndicatorArrowUp:
        drawArrow(painter, option->rect, Qt::UpArrow, textColor(option));
        return;
    case PE_IndicatorArrowDown:
        drawArrow(painter, option->rect, Qt::DownArrow, textColor(option));
        return;
    case PE_IndicatorSpinUp:
        drawArrow(painter, option->rect, Qt::UpArrow, textColor(option));
        return;
    case PE_IndicatorSpinDown:
    case PE_IndicatorButtonDropDown:
        drawArrow(painter, option->rect, Qt::DownArrow, textColor(option));
        return;

    default:
        QCommonStyle::drawPrimitive(element, option, painter, widget);
        return;
    }
}

void BQSStyle::drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                           const QWidget *widget) const
{
    if (!option || !painter)
        return;

    switch (element) {
    case CE_PushButton: {
        const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option);
        if (!button) {
            QCommonStyle::drawControl(element, option, painter, widget);
            return;
        }

        QRect rect = button->rect;
        if (button->features & QStyleOptionButton::DefaultButton) {
            painter->save();
            painter->setPen(button->palette.color(QPalette::Shadow));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(rect.adjusted(0, 0, -1, -1));
            painter->restore();
            rect.adjust(1, 1, -1, -1);
        }

        const bool pressed = button->state & (State_Sunken | State_On);
        drawBevel(painter, rect, button->palette, pressed, button->palette.brush(QPalette::Button));

        QStyleOptionButton label(*button);
        label.rect = rect.adjusted(4, 2, -4, -2);
        if (pressed)
            label.rect.translate(1, 1);
        QCommonStyle::drawControl(CE_PushButtonLabel, &label, painter, widget);

        if (button->state & State_HasFocus) {
            QStyleOptionFocusRect focus;
            focus.rect = rect.adjusted(4, 4, -4, -4);
            focus.state = button->state;
            focus.direction = button->direction;
            focus.palette = button->palette;
            focus.fontMetrics = button->fontMetrics;
            focus.styleObject = button->styleObject;
            drawPrimitive(PE_FrameFocusRect, &focus, painter, widget);
        }
        return;
    }

    case CE_MenuBarItem: {
        const bool active = option->state & (State_Selected | State_Sunken);
        if (active)
            drawBevel(painter, option->rect, option->palette, option->state & State_Sunken,
                      option->palette.brush(QPalette::Button));
        else
            painter->fillRect(option->rect, option->palette.brush(QPalette::Window));
        QCommonStyle::drawControl(element, option, painter, widget);
        return;
    }

    case CE_MenuItem: {
        const auto *menu = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
        if (!menu) {
            QCommonStyle::drawControl(element, option, painter, widget);
            return;
        }

        if (menu->menuItemType == QStyleOptionMenuItem::Separator) {
            const int y = menu->rect.center().y();
            painter->setPen(menu->palette.color(QPalette::Dark));
            painter->drawLine(menu->rect.left() + 4, y, menu->rect.right() - 4, y);
            painter->setPen(menu->palette.color(QPalette::Light));
            painter->drawLine(menu->rect.left() + 4, y + 1, menu->rect.right() - 4, y + 1);
            return;
        }

        const bool selected = menu->state & State_Selected;
        painter->fillRect(menu->rect,
                          selected ? menu->palette.brush(QPalette::Highlight) : menu->palette.brush(QPalette::Window));

        const int checkColumn = 20;
        QRect checkRect(menu->rect.left() + 3, menu->rect.center().y() - 7, 14, 14);
        if (menu->checkType != QStyleOptionMenuItem::NotCheckable && menu->checked) {
            QStyleOption checkOption(*menu);
            checkOption.rect = checkRect;
            checkOption.state |= State_On;
            if (selected) {
                QPalette p = checkOption.palette;
                p.setColor(QPalette::Text, p.color(QPalette::HighlightedText));
                checkOption.palette = p;
            }
            drawPrimitive(PE_IndicatorCheckBox, &checkOption, painter, widget);
        }

        const QString label = menu->text.section(QLatin1Char('\t'), 0, 0);
        const QString shortcut = menu->text.section(QLatin1Char('\t'), 1, 1);
        const QColor fg = selected
                ? menu->palette.color(QPalette::HighlightedText)
                : ((menu->state & State_Enabled) ? menu->palette.color(QPalette::Text)
                                                 : menu->palette.color(QPalette::Disabled, QPalette::Text));

        painter->setPen(fg);
        const QRect textRect = menu->rect.adjusted(checkColumn + 4, 0, -22, 0);
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextShowMnemonic, label);
        if (!shortcut.isEmpty())
            painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignRight, shortcut);

        if (menu->menuItemType == QStyleOptionMenuItem::SubMenu) {
            const QRect arrowRect(menu->rect.right() - 16, menu->rect.center().y() - 6, 12, 12);
            drawArrow(painter, arrowRect, menu->direction == Qt::RightToLeft ? Qt::LeftArrow : Qt::RightArrow, fg);
        }
        return;
    }

    case CE_TabBarTabShape: {
        const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
        if (!tab) {
            QCommonStyle::drawControl(element, option, painter, widget);
            return;
        }
        const bool selected = tab->state & State_Selected;
        QRect rect = tab->rect;
        if (!selected)
            rect.adjust(0, 2, 0, 0);
        drawBevel(painter, rect, tab->palette, false, tab->palette.brush(QPalette::Button));
        return;
    }

    case CE_TabBarTab: {
        const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
        if (!tab) {
            QCommonStyle::drawControl(element, option, painter, widget);
            return;
        }
        drawControl(CE_TabBarTabShape, tab, painter, widget);
        QStyleOptionTab label(*tab);
        if (!(tab->state & State_Selected))
            label.rect.translate(0, 1);
        QCommonStyle::drawControl(CE_TabBarTabLabel, &label, painter, widget);
        return;
    }

    case CE_ProgressBarGroove:
        drawBevel(painter, option->rect, option->palette, true, option->palette.brush(QPalette::Base));
        return;

    case CE_ProgressBarContents: {
        const auto *progress = qstyleoption_cast<const QStyleOptionProgressBar *>(option);
        if (!progress) {
            QCommonStyle::drawControl(element, option, painter, widget);
            return;
        }
        QRect inner = progress->rect.adjusted(2, 2, -2, -2);
        if (!inner.isValid())
            return;

        int width = 0;
        if (progress->minimum == 0 && progress->maximum == 0) {
            width = inner.width() / 2;
        } else if (progress->maximum > progress->minimum) {
            const double fraction =
                    double(progress->progress - progress->minimum) / double(progress->maximum - progress->minimum);
            width = int(std::clamp(fraction, 0.0, 1.0) * inner.width());
        }
        if (width > 0)
            painter->fillRect(QRect(inner.left(), inner.top(), width, inner.height()),
                              progress->palette.brush(QPalette::Highlight));
        return;
    }

    default:
        QCommonStyle::drawControl(element, option, painter, widget);
        return;
    }
}

void BQSStyle::drawComplexControl(ComplexControl control, const QStyleOptionComplex *option, QPainter *painter,
                                  const QWidget *widget) const
{
    if (!option || !painter)
        return;

    if (control != CC_ScrollBar) {
        QCommonStyle::drawComplexControl(control, option, painter, widget);
        return;
    }

    const auto *scroll = qstyleoption_cast<const QStyleOptionSlider *>(option);
    if (!scroll) {
        QCommonStyle::drawComplexControl(control, option, painter, widget);
        return;
    }

    const auto drawButton = [&](SubControl sc, Qt::ArrowType arrow) {
        if (!scroll->subControls.testFlag(sc))
            return;
        const QRect r = subControlRect(CC_ScrollBar, scroll, sc, widget);
        QStyleOption button;
        button.rect = r;
        button.palette = scroll->palette;
        button.state = scroll->state;
        if (scroll->activeSubControls.testFlag(sc)) {
            if (scroll->state & State_Sunken)
                button.state |= State_Sunken;
        } else {
            button.state &= ~State_Sunken;
        }
        drawPrimitive(PE_PanelButtonCommand, &button, painter, widget);
        drawArrow(painter, r.adjusted(2, 2, -2, -2), arrow, textColor(&button));
    };

    const QRect groove = subControlRect(CC_ScrollBar, scroll, SC_ScrollBarGroove, widget);
    if (scroll->subControls.testFlag(SC_ScrollBarGroove)) {
        painter->fillRect(groove, scroll->palette.brush(QPalette::Mid));
        painter->save();
        painter->setPen(scroll->palette.color(QPalette::Dark));
        painter->drawRect(groove.adjusted(0, 0, -1, -1));
        painter->restore();
    }

    const Qt::ArrowType subArrow = scroll->orientation == Qt::Horizontal ? Qt::LeftArrow : Qt::UpArrow;
    const Qt::ArrowType addArrow = scroll->orientation == Qt::Horizontal ? Qt::RightArrow : Qt::DownArrow;
    drawButton(SC_ScrollBarSubLine, subArrow);
    drawButton(SC_ScrollBarAddLine, addArrow);

    if (scroll->subControls.testFlag(SC_ScrollBarSlider)) {
        const QRect handle = subControlRect(CC_ScrollBar, scroll, SC_ScrollBarSlider, widget);
        QStyleOption handleOption;
        handleOption.rect = handle;
        handleOption.palette = scroll->palette;
        handleOption.state = scroll->state;
        if (scroll->activeSubControls.testFlag(SC_ScrollBarSlider) && (scroll->state & State_Sunken))
            handleOption.state |= State_Sunken;
        else
            handleOption.state &= ~State_Sunken;
        drawPrimitive(PE_PanelButtonCommand, &handleOption, painter, widget);
    }
}

} // namespace bqs::style
