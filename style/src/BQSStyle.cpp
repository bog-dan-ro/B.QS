#include <bqs/style/BQSStyle.hpp>

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QLinearGradient>
#include <QPainter>
#include <QProgressBar>
#include <QScrollBar>
#include <QSlider>
#include <QSplitterHandle>
#include <QStyleOptionButton>
#include <QStyleOptionComboBox>
#include <QStyleOptionGroupBox>
#include <QStyleOptionHeader>
#include <QStyleOptionMenuItem>
#include <QStyleOptionProgressBar>
#include <QStyleOptionSlider>
#include <QStyleOptionSpinBox>
#include <QStyleOptionTab>
#include <QStyleOptionTabBarBase>
#include <QWidget>

#include <algorithm>

namespace bqs::style {
namespace {

// Values and tint math match Haiku's InterfaceDefs.cpp defaults. The drawing
// structure follows HaikuControlLook and qt6-haikuplugins, but stays entirely
// inside QPainter so BQSStyle has no Haiku runtime dependency.
constexpr int kFrameWidth = 2;
constexpr int kControlHeight = 24;
constexpr int kCheckSize = 15;
constexpr int kRadioSize = 17;
constexpr int kScrollBarExtent = 15;
constexpr int kScrollBarMinSlider = 26;
constexpr int kSliderThickness = 14;
constexpr int kSliderLength = 18;
constexpr int kSpacing = 6;

const QColor kPanel{ 216, 216, 216 };
const QColor kControl{ 222, 222, 222 };
const QColor kDocument{ 255, 255, 255 };
const QColor kText{ 0, 0, 0 };
const QColor kDisabledText{ 108, 108, 108 };
const QColor kControlBorder{ 172, 172, 172 };
const QColor kControlMark{ 27, 82, 140 };
const QColor kNavigation{ 0, 0, 229 };
const QColor kMenuSelection{ 153, 153, 153 };
const QColor kListSelection{ 190, 190, 190 };
const QColor kProgress{ 50, 150, 255 };

QColor tintColor(const QColor &color, qreal tint)
{
    const auto channel = [tint](int value) {
        const qreal result = tint < 1.0 ? 255.0 - (255.0 - value) * tint : value * (2.0 - tint);
        return qBound(0, int(result), 255);
    };
    return QColor(channel(color.red()), channel(color.green()), channel(color.blue()), color.alpha());
}

QColor mixColor(const QColor &foreground, const QColor &background, qreal amount)
{
    return QColor(int(foreground.red() * amount + background.red() * (1.0 - amount)),
                  int(foreground.green() * amount + background.green() * (1.0 - amount)),
                  int(foreground.blue() * amount + background.blue() * (1.0 - amount)));
}

QLinearGradient linearGradient(const QRect &rect, const QColor &base, qreal firstTint, qreal lastTint,
                               bool horizontalControl = true)
{
    const QPointF start = rect.topLeft();
    const QPointF end = horizontalControl ? QPointF(rect.left(), rect.bottom()) : QPointF(rect.right(), rect.top());
    QLinearGradient gradient(start, end);
    gradient.setColorAt(0.0, tintColor(base, firstTint));
    gradient.setColorAt(1.0, tintColor(base, lastTint));
    return gradient;
}

QLinearGradient buttonGradient(const QRect &rect, const QColor &base, bool enabled, bool pressed, bool hovered,
                               bool horizontalControl = true)
{
    qreal top = pressed ? 1.135 : 0.60;
    qreal middle1 = 0.75;
    qreal middle2 = 0.90;
    qreal bottom = pressed ? 1.105 : 1.01;

    if (!enabled) {
        top = (top + 1.0) / 2.0;
        middle1 = (middle1 + 1.0) / 2.0;
        middle2 = (middle2 + 1.0) / 2.0;
        bottom = (bottom + 1.0) / 2.0;
    } else if (hovered) {
        constexpr qreal hoverFactor = 0.85;
        top *= hoverFactor;
        middle1 *= hoverFactor;
        middle2 *= hoverFactor;
        bottom *= hoverFactor;
    }

    const QPointF start = rect.topLeft();
    const QPointF end = horizontalControl ? QPointF(rect.left(), rect.bottom()) : QPointF(rect.right(), rect.top());
    QLinearGradient gradient(start, end);
    gradient.setColorAt(0.0, tintColor(base, top));
    if (!pressed) {
        gradient.setColorAt(132.0 / 255.0, tintColor(base, middle1));
        gradient.setColorAt(136.0 / 255.0, tintColor(base, middle2));
    }
    gradient.setColorAt(1.0, tintColor(base, bottom));
    return gradient;
}

void drawFrame(QPainter *painter, QRect rect, const QColor &left, const QColor &top, const QColor &right,
               const QColor &bottom)
{
    if (!rect.isValid())
        return;
    painter->setPen(left);
    painter->drawLine(rect.bottomLeft(), rect.topLeft());
    painter->setPen(top);
    painter->drawLine(rect.topLeft() + QPoint(1, 0), rect.topRight());
    painter->setPen(right);
    painter->drawLine(rect.topRight() + QPoint(0, 1), rect.bottomRight());
    painter->setPen(bottom);
    painter->drawLine(rect.bottomRight() - QPoint(1, 0), rect.bottomLeft() + QPoint(1, 0));
}

void drawButtonSurface(QPainter *painter, QRect rect, const QPalette &palette, QStyle::State state,
                       bool isDefault = false, bool horizontalControl = true)
{
    if (!rect.isValid())
        return;

    const bool enabled = state & QStyle::State_Enabled;
    const bool pressed = state & (QStyle::State_Sunken | QStyle::State_On);
    const bool focused = state & QStyle::State_HasFocus;
    const bool hovered = enabled && (state & QStyle::State_MouseOver);
    const QColor background = palette.color(QPalette::Window);
    const QColor base = palette.color(QPalette::Button);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);

    if (isDefault && rect.width() > 6 && rect.height() > 6) {
        const QColor indicator = enabled ? kControlBorder : mixColor(kControlBorder, background, 0.5);
        painter->setPen(indicator);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(rect.adjusted(0, 0, -1, -1));
        painter->drawRect(rect.adjusted(1, 1, -2, -2));
        rect.adjust(3, 3, -3, -3);
    }

    const QColor edgeShadow = enabled ? tintColor(background, 1.10) : tintColor(background, 1.04);
    const QColor edgeLight = enabled ? tintColor(background, 0.70) : tintColor(background, 0.88);
    drawFrame(painter, rect, edgeShadow, edgeShadow, edgeLight, edgeLight);
    rect.adjust(1, 1, -1, -1);

    const QColor frameLight = focused ? kNavigation : tintColor(base, enabled ? 1.35 : 1.145);
    const QColor frameShadow = focused ? kNavigation : tintColor(base, enabled ? 1.485 : 1.26);
    if (pressed)
        drawFrame(painter, rect, frameShadow, frameShadow, frameLight, frameLight);
    else
        drawFrame(painter, rect, frameLight, frameLight, frameShadow, frameShadow);
    rect.adjust(1, 1, -1, -1);

    const QColor bevelLight = tintColor(base, pressed ? 1.17 : (enabled ? 0.20 : 0.59));
    const QColor bevelShadow = tintColor(base, pressed ? 1.17 : (enabled ? 1.105 : 1.0));
    if (pressed) {
        painter->setPen(bevelLight);
        painter->drawLine(rect.topLeft(), rect.bottomLeft());
        painter->drawLine(rect.topLeft(), rect.topRight());
        rect.adjust(1, 1, 0, 0);
        painter->setPen(bevelShadow);
        painter->drawLine(rect.topLeft(), rect.bottomLeft());
        painter->drawLine(rect.topLeft(), rect.topRight());
        rect.adjust(1, 1, 0, 0);
    } else {
        drawFrame(painter, rect, bevelLight, bevelLight, bevelShadow, bevelShadow);
        rect.adjust(1, 1, -1, -1);
    }

    if (rect.isValid())
        painter->fillRect(rect, buttonGradient(rect, base, enabled, pressed, hovered, horizontalControl));
    painter->restore();
}

void drawInsetFrame(QPainter *painter, QRect rect, const QColor &base, bool focused, const QBrush &fill)
{
    if (!rect.isValid())
        return;
    painter->save();
    painter->fillRect(rect, fill);
    const QColor focus = focused ? kNavigation : tintColor(base, 1.40);
    drawFrame(painter, rect, tintColor(base, 1.10), tintColor(base, 1.10), tintColor(base, 0.60),
              tintColor(base, 0.60));
    rect.adjust(1, 1, -1, -1);
    drawFrame(painter, rect, focus, focus, focused ? focus : tintColor(base, 1.25),
              focused ? focus : tintColor(base, 1.25));
    painter->restore();
}

void drawArrow(QPainter *painter, const QRect &rect, Qt::ArrowType type, const QColor &color)
{
    const QPoint center = rect.center();
    const int radius = std::max(2, std::min(rect.width(), rect.height()) / 4);
    QPolygon arrow;
    switch (type) {
    case Qt::LeftArrow:
        arrow << QPoint(center.x() - radius, center.y()) << QPoint(center.x() + radius, center.y() - radius)
              << QPoint(center.x() + radius, center.y() + radius);
        break;
    case Qt::RightArrow:
        arrow << QPoint(center.x() + radius, center.y()) << QPoint(center.x() - radius, center.y() - radius)
              << QPoint(center.x() - radius, center.y() + radius);
        break;
    case Qt::UpArrow:
        arrow << QPoint(center.x(), center.y() - radius) << QPoint(center.x() - radius, center.y() + radius)
              << QPoint(center.x() + radius, center.y() + radius);
        break;
    case Qt::DownArrow:
        arrow << QPoint(center.x(), center.y() + radius) << QPoint(center.x() - radius, center.y() - radius)
              << QPoint(center.x() + radius, center.y() - radius);
        break;
    case Qt::NoArrow:
        return;
    }
    painter->save();
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->drawPolygon(arrow);
    painter->restore();
}

void drawMenuCheck(QPainter *painter, const QRect &rect, const QColor &color, bool exclusive)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    if (exclusive) {
        painter->drawEllipse(QRectF(rect.center().x() - 2.5, rect.center().y() - 2.5, 5.0, 5.0));
    } else {
        QPen pen(color, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(pen);
        const QPoint c = rect.center();
        painter->drawPolyline(QPolygon() << QPoint(c.x() - 4, c.y()) << QPoint(c.x() - 1, c.y() + 3)
                                         << QPoint(c.x() + 5, c.y() - 4));
    }
    painter->restore();
}

QColor optionTextColor(const QStyleOption *option, QPalette::ColorRole role = QPalette::Text)
{
    if (!(option->state & QStyle::State_Enabled))
        return option->palette.color(QPalette::Disabled, role);
    if (option->state & QStyle::State_Selected)
        return option->palette.color(QPalette::HighlightedText);
    return option->palette.color(role);
}

void drawHaikuCheckBox(QPainter *painter, const QStyleOption *option)
{
    const QRect box =
            QStyle::alignedRect(option->direction, Qt::AlignCenter, QSize(kCheckSize, kCheckSize), option->rect);
    const QColor base = option->palette.color(QPalette::Window);
    const bool enabled = option->state & QStyle::State_Enabled;
    const bool pressed = option->state & QStyle::State_Sunken;
    const bool focused = option->state & QStyle::State_HasFocus;

    painter->save();
    drawFrame(painter, box, tintColor(base, 1.10), tintColor(base, 1.10), tintColor(base, 0.60), tintColor(base, 0.60));
    QRect inner = box.adjusted(1, 1, -1, -1);
    const QColor frame = focused ? kNavigation : tintColor(base, pressed ? 1.50 : (enabled ? 1.40 : 1.15));
    painter->setPen(frame);
    painter->drawRect(inner.adjusted(0, 0, -1, -1));
    inner.adjust(1, 1, -1, -1);
    painter->fillRect(inner, linearGradient(inner, base, enabled ? 0.15 : 0.40, enabled ? 0.0 : 0.20));

    if (option->state & (QStyle::State_On | QStyle::State_NoChange)) {
        QColor mark = enabled ? kControlMark : mixColor(kControlMark, base, 0.4);
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(mark, 2.2, Qt::SolidLine, Qt::RoundCap));
        const QRect markRect = box.adjusted(4, 4, -4, -4);
        if (option->state & QStyle::State_NoChange) {
            painter->drawLine(markRect.left(), markRect.center().y(), markRect.right(), markRect.center().y());
        } else {
            painter->drawLine(markRect.topLeft(), markRect.bottomRight());
            painter->drawLine(markRect.bottomLeft(), markRect.topRight());
        }
    }
    painter->restore();
}

void drawHaikuRadioButton(QPainter *painter, const QStyleOption *option)
{
    const QRect box =
            QStyle::alignedRect(option->direction, Qt::AlignCenter, QSize(kRadioSize, kRadioSize), option->rect);
    const QColor base = option->palette.color(QPalette::Window);
    const bool enabled = option->state & QStyle::State_Enabled;
    const bool pressed = option->state & QStyle::State_Sunken;
    const bool focused = option->state & QStyle::State_HasFocus;
    const QColor border = focused ? kNavigation : tintColor(base, pressed ? 1.50 : (enabled ? 1.45 : 1.15));

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    QLinearGradient outer(box.topLeft(), box.bottomRight());
    outer.setColorAt(0.0, enabled ? tintColor(base, 1.11) : base);
    outer.setColorAt(1.0, enabled ? tintColor(base, 0.55) : base);
    painter->setBrush(outer);
    painter->drawEllipse(QRectF(box.adjusted(0, 0, -1, -1)));

    QRect inner = box.adjusted(1, 1, -2, -2);
    QLinearGradient borderGradient(inner.topLeft(), inner.bottomRight());
    borderGradient.setColorAt(0.0, border);
    borderGradient.setColorAt(1.0, tintColor(border, 0.80));
    painter->setBrush(borderGradient);
    painter->drawEllipse(QRectF(inner));
    inner.adjust(1, 1, -1, -1);
    painter->setBrush(linearGradient(inner, base, enabled ? 0.15 : 0.40, enabled ? 0.0 : 0.20));
    painter->drawEllipse(QRectF(inner));
    if (option->state & QStyle::State_On) {
        painter->setBrush(enabled ? kControlMark : mixColor(kControlMark, base, 0.4));
        painter->drawEllipse(QRectF(inner.adjusted(4, 4, -4, -4)));
    }
    painter->restore();
}

void drawSliderGroove(QPainter *painter, const QRect &rect, const QPalette &palette, bool enabled, bool horizontal)
{
    const QColor base = palette.color(QPalette::Window);
    const QColor fill = tintColor(base, 1.147);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(tintColor(fill, enabled ? 1.50 : 1.25));
    painter->setBrush(linearGradient(rect, fill, enabled ? 1.10 : 1.03, enabled ? 0.80 : 0.90, horizontal));
    painter->drawRoundedRect(QRectF(rect.adjusted(0, 0, -1, -1)), 3.0, 3.0);
    painter->restore();
}

/*
 * A spin box is Haiku's BSpinner: a text field in an inset frame, with the -
 * and + buttons side by side at its trailing end. The buttons are a little
 * narrower than the box is high.
 */
int spinButtonWidth(int height)
{
    return std::min(18, std::max(9, height * 3 / 5));
}

/*
 * What a spin box keeps around its text field, for a box of the given height:
 * the frame, a pixel of air before the text, and the buttons after it.
 * subControlRect() places the field with these margins and sizeFromContents()
 * adds them to the text QAbstractSpinBox measured, so that its widest value
 * always fits. Left to right; visualRect() mirrors the field.
 */
QMargins spinFieldMargins(const QStyleOptionSpinBox &spin, int height)
{
    const int frame = spin.frame ? kFrameWidth : 0;
    const int lead = frame + (spin.frame ? 1 : 0);
    const bool buttons = spin.buttonSymbols != QAbstractSpinBox::NoButtons;
    const int trail = buttons ? 2 * spinButtonWidth(height) + 2 : lead;
    return QMargins(lead, frame, trail, frame);
}

} // namespace

void BQSStyle::polish(QPalette &palette)
{
    QCommonStyle::polish(palette);
    palette = standardPalette();
}

void BQSStyle::polish(QWidget *widget)
{
    QCommonStyle::polish(widget);
    if (qobject_cast<QAbstractButton *>(widget) || qobject_cast<QComboBox *>(widget)
        || qobject_cast<QAbstractSlider *>(widget) || qobject_cast<QAbstractSpinBox *>(widget)
        || qobject_cast<QProgressBar *>(widget) || qobject_cast<QSplitterHandle *>(widget)) {
        widget->setAttribute(Qt::WA_Hover, true);
    }
}

QPalette BQSStyle::standardPalette() const
{
    QPalette palette;
    palette.setColor(QPalette::Window, kPanel);
    palette.setColor(QPalette::WindowText, kText);
    palette.setColor(QPalette::Base, kDocument);
    palette.setColor(QPalette::AlternateBase, kDocument);
    palette.setColor(QPalette::Text, kText);
    palette.setColor(QPalette::Button, kControl);
    palette.setColor(QPalette::ButtonText, kText);
    palette.setColor(QPalette::Light, Qt::white);
    palette.setColor(QPalette::Midlight, Qt::white);
    palette.setColor(QPalette::Mid, QColor(199, 199, 199));
    palette.setColor(QPalette::Dark, QColor(85, 85, 85));
    palette.setColor(QPalette::Shadow, Qt::black);
    palette.setColor(QPalette::Highlight, kListSelection);
    palette.setColor(QPalette::HighlightedText, kText);
    palette.setColor(QPalette::ToolTipBase, QColor(255, 255, 216));
    palette.setColor(QPalette::ToolTipText, kText);
    palette.setColor(QPalette::Link, QColor(51, 102, 187));
    palette.setColor(QPalette::LinkVisited, QColor(145, 112, 155));
    palette.setColor(QPalette::PlaceholderText, kDisabledText);

    palette.setColor(QPalette::Disabled, QPalette::WindowText, kDisabledText);
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(199, 199, 199));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, kDisabledText);
    palette.setColor(QPalette::Disabled, QPalette::Button, kControl);
    palette.setColor(QPalette::Disabled, QPalette::Base, QColor(239, 239, 239));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, kPanel);
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, kText);
    return palette;
}

int BQSStyle::pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const
{
    switch (metric) {
    case PM_ToolTipLabelFrameWidth:
    case PM_DefaultFrameWidth:
        return kFrameWidth;
    case PM_ButtonMargin:
        return 6;
    case PM_ButtonDefaultIndicator:
        return 3;
    case PM_ButtonShiftHorizontal:
    case PM_ButtonShiftVertical:
        return 0;
    case PM_IndicatorWidth:
    case PM_IndicatorHeight:
        return kCheckSize;
    case PM_ExclusiveIndicatorWidth:
    case PM_ExclusiveIndicatorHeight:
        return kRadioSize;
    case PM_CheckBoxLabelSpacing:
    case PM_RadioButtonLabelSpacing:
    case PM_LayoutHorizontalSpacing:
    case PM_LayoutVerticalSpacing:
        return kSpacing;
    case PM_ScrollBarExtent:
        return kScrollBarExtent;
    case PM_ScrollBarSliderMin:
        return kScrollBarMinSlider;
    case PM_ScrollView_ScrollBarSpacing:
        return 0;
    case PM_SliderThickness:
        return kSliderThickness;
    case PM_SliderLength:
        return kSliderLength;
    case PM_SplitterWidth:
        return 10;
    case PM_TabBarTabHSpace:
        return 14;
    case PM_TabBarTabVSpace:
        return 7;
    case PM_TabBarTabShiftHorizontal:
    case PM_TabBarTabShiftVertical:
        return 0;
    case PM_TabBarScrollButtonWidth:
        return 16;
    case PM_TabBar_ScrollButtonOverlap:
        return 0;
    case PM_MenuHMargin:
    case PM_MenuVMargin:
        return 1;
    case PM_MenuPanelWidth:
        return 2;
    case PM_MenuBarHMargin:
    case PM_MenuBarVMargin:
    case PM_MenuBarItemSpacing:
        return 0;
    case PM_HeaderMargin:
        return 1;
    case PM_SmallIconSize:
    case PM_ButtonIconSize:
    case PM_ToolBarIconSize:
    case PM_ListViewIconSize:
        return 16;
    case PM_LargeIconSize:
    case PM_IconViewIconSize:
    case PM_MessageBoxIconSize:
        return 32;
    case PM_TitleBarHeight:
        return 29;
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
        size += QSize(7, 2);
        size.setWidth(std::max(size.width(), 64));
        size.setHeight(std::max(size.height(), kControlHeight));
        if (const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option);
            button && (button->features & QStyleOptionButton::DefaultButton)) {
            size += QSize(6, 6);
        }
        break;
    case CT_CheckBox:
        size += QSize(1, 1);
        size.setHeight(std::max(size.height(), kCheckSize + 2));
        break;
    case CT_RadioButton:
        size += QSize(1, 1);
        size.setHeight(std::max(size.height(), kRadioSize + 2));
        break;
    case CT_LineEdit:
        // A frameless edit lives inside another control - a spin box, an
        // editable combo box, an item editor - which decides the height.
        if (const auto *frame = qstyleoption_cast<const QStyleOptionFrame *>(option);
            !frame || frame->lineWidth > 0) {
            size.setHeight(std::max(size.height(), kControlHeight));
        }
        break;
    case CT_SpinBox:
        // contentsSize is the widest text, measured by QAbstractSpinBox, at the
        // height of its frameless edit. Add back exactly what subControlRect()
        // takes for the frame and the buttons: QCommonStyle reserves room for
        // one stacked button, and ours are two, side by side.
        if (const auto *spin = qstyleoption_cast<const QStyleOptionSpinBox *>(option)) {
            const int height = std::max(contentsSize.height() + 2 * (spin->frame ? kFrameWidth : 0), kControlHeight);
            const QMargins margins = spinFieldMargins(*spin, height);
            size = QSize(contentsSize.width() + margins.left() + margins.right(), height);
        } else {
            size.setHeight(std::max(size.height(), kControlHeight));
        }
        break;
    case CT_ComboBox:
        size += QSize(28, 5);
        size.setWidth(std::max(size.width(), 64));
        size.setHeight(std::max(size.height(), kControlHeight));
        break;
    case CT_Slider:
        if (const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option)) {
            if (slider->orientation == Qt::Horizontal)
                size.setHeight(std::max(size.height(), kSliderThickness + 12));
            else
                size.setWidth(std::max(size.width(), kSliderThickness + 12));
        }
        break;
    case CT_TabBarTab:
        size.setHeight(std::max(size.height(), kControlHeight));
        break;
    case CT_MenuBar:
        size += QSize(0, 1);
        break;
    case CT_MenuBarItem:
        size += QSize(8, -1);
        break;
    case CT_MenuItem:
        if (const auto *menu = qstyleoption_cast<const QStyleOptionMenuItem *>(option)) {
            if (menu->menuItemType == QStyleOptionMenuItem::Separator) {
                size.setHeight(9);
            } else {
                const QString label = menu->text.section(QLatin1Char('\t'), 0, 0);
                const QString shortcut = menu->text.section(QLatin1Char('\t'), 1, 1);
                size.setHeight(std::max(menu->fontMetrics.height() + 4, 20));
                size.setWidth(std::max(100,
                                       menu->fontMetrics.horizontalAdvance(label)
                                               + menu->fontMetrics.horizontalAdvance(shortcut) + 56));
            }
        }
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
    case SH_UnderlineShortcut:
    case SH_Menu_AllowActiveAndDisabled:
    case SH_DialogButtonBox_ButtonsHaveIcons:
    case SH_MessageBox_CenterButtons:
    case SH_ScrollBar_Transient:
        return 0;
    case SH_ScrollBar_MiddleClickAbsolutePosition:
    case SH_Menu_MouseTracking:
    case SH_MenuBar_MouseTracking:
    case SH_ItemView_ShowDecorationSelected:
    case SH_ScrollView_FrameOnlyAroundContents:
        return 1;
    case SH_LineEdit_PasswordCharacter:
        return 0x00b7;
    case SH_Menu_SubMenuPopupDelay:
        return 50;
    case SH_ComboBox_Popup:
        if (const auto *combo = qstyleoption_cast<const QStyleOptionComboBox *>(option))
            return !combo->editable;
        return 0;
    default:
        return QCommonStyle::styleHint(hint, option, widget, returnData);
    }
}

QRect BQSStyle::subControlRect(ComplexControl control, const QStyleOptionComplex *option, SubControl subControl,
                               const QWidget *widget) const
{
    if (!option)
        return QRect();

    if (control == CC_ScrollBar) {
        const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (!slider)
            return QCommonStyle::subControlRect(control, option, subControl, widget);
        const QRect rect = slider->rect;
        const bool horizontal = slider->orientation == Qt::Horizontal;
        const int extent = std::min(kScrollBarExtent, horizontal ? rect.width() / 2 : rect.height() / 2);
        QRect subLine;
        QRect addLine;
        QRect groove;
        if (horizontal) {
            subLine = QRect(rect.left(), rect.top(), extent, rect.height());
            addLine = QRect(rect.right() - extent + 1, rect.top(), extent, rect.height());
            groove = QRect(subLine.right() + 1, rect.top(), std::max(0, rect.width() - 2 * extent), rect.height());
        } else {
            subLine = QRect(rect.left(), rect.top(), rect.width(), extent);
            addLine = QRect(rect.left(), rect.bottom() - extent + 1, rect.width(), extent);
            groove = QRect(rect.left(), subLine.bottom() + 1, rect.width(), std::max(0, rect.height() - 2 * extent));
        }
        if (subControl == SC_ScrollBarSubLine)
            return subLine;
        if (subControl == SC_ScrollBarAddLine)
            return addLine;
        if (subControl == SC_ScrollBarGroove)
            return groove;

        const int grooveLength = horizontal ? groove.width() : groove.height();
        int sliderLength = grooveLength;
        if (slider->maximum > slider->minimum) {
            const qint64 range = qint64(slider->maximum) - slider->minimum;
            const qint64 page = std::max(0, slider->pageStep);
            sliderLength = page > 0 ? int(qint64(grooveLength) * page / (range + page)) : kScrollBarMinSlider;
            sliderLength = std::clamp(sliderLength, std::min(kScrollBarMinSlider, grooveLength), grooveLength);
        }
        const int travel = std::max(0, grooveLength - sliderLength);
        const int position = sliderPositionFromValue(slider->minimum, slider->maximum, slider->sliderPosition, travel,
                                                     slider->upsideDown);
        const QRect handle = horizontal ? QRect(groove.left() + position, groove.top(), sliderLength, groove.height())
                                        : QRect(groove.left(), groove.top() + position, groove.width(), sliderLength);
        if (subControl == SC_ScrollBarSlider)
            return handle;
        if (subControl == SC_ScrollBarSubPage) {
            return horizontal
                    ? QRect(groove.left(), groove.top(), std::max(0, handle.left() - groove.left()), groove.height())
                    : QRect(groove.left(), groove.top(), groove.width(), std::max(0, handle.top() - groove.top()));
        }
        if (subControl == SC_ScrollBarAddPage) {
            return horizontal ? QRect(handle.right() + 1, groove.top(), std::max(0, groove.right() - handle.right()),
                                      groove.height())
                              : QRect(groove.left(), handle.bottom() + 1, groove.width(),
                                      std::max(0, groove.bottom() - handle.bottom()));
        }
        return QRect();
    }

    if (control == CC_Slider) {
        const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (!slider)
            return QCommonStyle::subControlRect(control, option, subControl, widget);
        const bool horizontal = slider->orientation == Qt::Horizontal;
        const int span = std::max(0, (horizontal ? slider->rect.width() : slider->rect.height()) - kSliderLength);
        const int position = sliderPositionFromValue(slider->minimum, slider->maximum, slider->sliderPosition, span,
                                                     slider->upsideDown);
        if (subControl == SC_SliderHandle) {
            QRect handle = horizontal ? QRect(slider->rect.left() + position, 0, kSliderLength, kSliderThickness)
                                      : QRect(0, slider->rect.top() + position, kSliderThickness, kSliderLength);
            if (horizontal)
                handle.moveCenter(QPoint(handle.center().x(), slider->rect.center().y()));
            else
                handle.moveCenter(QPoint(slider->rect.center().x(), handle.center().y()));
            return handle;
        }
        if (subControl == SC_SliderGroove) {
            QRect groove = slider->rect;
            if (horizontal) {
                groove.adjust(kSliderLength / 2, 0, -kSliderLength / 2, 0);
                groove.setHeight(7);
                groove.moveCenter(QPoint(groove.center().x(), slider->rect.center().y()));
            } else {
                groove.adjust(0, kSliderLength / 2, 0, -kSliderLength / 2);
                groove.setWidth(7);
                groove.moveCenter(QPoint(slider->rect.center().x(), groove.center().y()));
            }
            return groove;
        }
    }

    if (control == CC_ComboBox) {
        const auto *combo = qstyleoption_cast<const QStyleOptionComboBox *>(option);
        if (!combo)
            return QCommonStyle::subControlRect(control, option, subControl, widget);
        const int arrowWidth = std::min(20, combo->rect.width());
        QRect arrow(combo->rect.right() - arrowWidth + 1, combo->rect.top(), arrowWidth, combo->rect.height());
        arrow = visualRect(combo->direction, combo->rect, arrow);
        if (subControl == SC_ComboBoxArrow)
            return arrow;
        if (subControl == SC_ComboBoxEditField) {
            QRect edit = combo->rect.adjusted(7, 3, -arrowWidth - 3, -3);
            return visualRect(combo->direction, combo->rect, edit);
        }
        if (subControl == SC_ComboBoxFrame)
            return combo->rect;
    }

    if (control == CC_SpinBox) {
        const auto *spin = qstyleoption_cast<const QStyleOptionSpinBox *>(option);
        if (!spin)
            return QCommonStyle::subControlRect(control, option, subControl, widget);
        if (subControl == SC_SpinBoxFrame)
            return spin->rect;
        if (subControl == SC_SpinBoxEditField) {
            const QRect edit = spin->rect.marginsRemoved(spinFieldMargins(*spin, spin->rect.height()));
            return visualRect(spin->direction, spin->rect, edit);
        }
        if (spin->buttonSymbols == QAbstractSpinBox::NoButtons)
            return QRect();
        const int buttonWidth = spinButtonWidth(spin->rect.height());
        QRect up(spin->rect.right() - buttonWidth + 1, spin->rect.top(), buttonWidth, spin->rect.height());
        QRect down(up.left() - buttonWidth, spin->rect.top(), buttonWidth, spin->rect.height());
        if (subControl == SC_SpinBoxUp)
            return visualRect(spin->direction, spin->rect, up);
        if (subControl == SC_SpinBoxDown)
            return visualRect(spin->direction, spin->rect, down);
    }

    return QCommonStyle::subControlRect(control, option, subControl, widget);
}

void BQSStyle::drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                             const QWidget *widget) const
{
    if (!option || !painter)
        return;

    switch (element) {
    case PE_PanelButtonCommand:
    case PE_PanelButtonBevel:
    case PE_PanelButtonTool: {
        bool isDefault = false;
        if (const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option))
            isDefault = button->features & QStyleOptionButton::DefaultButton;
        if (element == PE_PanelButtonTool && (option->state & QStyle::State_AutoRaise)
            && !(option->state & (QStyle::State_MouseOver | QStyle::State_Sunken | QStyle::State_On))) {
            return;
        }
        drawButtonSurface(painter, option->rect, option->palette, option->state, isDefault);
        return;
    }
    case PE_FrameDefaultButton:
        return;
    case PE_Frame:
        painter->save();
        painter->setPen(tintColor(option->palette.color(QPalette::Window), 1.30));
        painter->drawRect(option->rect.adjusted(0, 0, -1, -1));
        painter->restore();
        return;
    case PE_FrameGroupBox: {
        painter->save();
        QRect frame = option->rect;
        const QColor base = option->palette.color(QPalette::Window);
        drawFrame(painter, frame, tintColor(base, 1.03), tintColor(base, 1.03), tintColor(base, 0.80),
                  tintColor(base, 0.80));
        frame.adjust(1, 1, -1, -1);
        painter->setPen(tintColor(base, 1.30));
        painter->drawRect(frame.adjusted(0, 0, -1, -1));
        frame.adjust(1, 1, -1, -1);
        drawFrame(painter, frame, tintColor(base, 0.80), tintColor(base, 0.80), tintColor(base, 1.03),
                  tintColor(base, 1.03));
        painter->restore();
        return;
    }
    case PE_PanelLineEdit:
        // A frameless edit is only its background; the spin box or combo box
        // around it has the frame. Framing it again drew a second sunken
        // border inside every spin box.
        if (const auto *frame = qstyleoption_cast<const QStyleOptionFrame *>(option);
            frame && frame->lineWidth == 0) {
            painter->fillRect(option->rect, option->palette.brush(QPalette::Base));
            return;
        }
        [[fallthrough]];
    case PE_FrameLineEdit:
        drawInsetFrame(painter, option->rect, option->palette.color(QPalette::Window), option->state & State_HasFocus,
                       option->palette.brush(QPalette::Base));
        return;
    case PE_FrameMenu:
    case PE_PanelMenu: {
        painter->save();
        painter->fillRect(option->rect, option->palette.brush(QPalette::Window));
        painter->setPen(QColor(137, 137, 137));
        painter->drawRect(option->rect.adjusted(0, 0, -1, -1));
        drawFrame(painter, option->rect.adjusted(1, 1, -2, -2), QColor(231, 231, 231), QColor(231, 231, 231),
                  QColor(190, 190, 190), QColor(190, 190, 190));
        painter->restore();
        return;
    }
    case PE_FrameTabWidget: {
        QStyleOption frame(*option);
        drawPrimitive(PE_FrameGroupBox, &frame, painter, widget);
        return;
    }
    case PE_FrameTabBarBase: {
        const auto *baseOption = qstyleoption_cast<const QStyleOptionTabBarBase *>(option);
        if (!baseOption)
            return;
        painter->save();
        painter->setPen(tintColor(option->palette.color(QPalette::Window), 1.30));
        const QRect rect = option->rect;
        switch (baseOption->shape) {
        case QTabBar::RoundedNorth:
        case QTabBar::TriangularNorth:
            painter->drawLine(rect.topLeft(), rect.topRight());
            break;
        case QTabBar::RoundedSouth:
        case QTabBar::TriangularSouth:
            painter->drawLine(rect.bottomLeft(), rect.bottomRight());
            break;
        case QTabBar::RoundedWest:
        case QTabBar::TriangularWest:
            painter->drawLine(rect.topLeft(), rect.bottomLeft());
            break;
        case QTabBar::RoundedEast:
        case QTabBar::TriangularEast:
            painter->drawLine(rect.topRight(), rect.bottomRight());
            break;
        }
        painter->restore();
        return;
    }
    case PE_IndicatorCheckBox:
    case PE_IndicatorItemViewItemCheck:
        drawHaikuCheckBox(painter, option);
        return;
    case PE_IndicatorRadioButton:
        drawHaikuRadioButton(painter, option);
        return;
    case PE_FrameFocusRect:
        painter->save();
        painter->setPen(kNavigation);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(option->rect.adjusted(0, 0, -1, -1));
        painter->restore();
        return;
    case PE_IndicatorArrowLeft:
        drawArrow(painter, option->rect, Qt::LeftArrow, optionTextColor(option));
        return;
    case PE_IndicatorArrowRight:
        drawArrow(painter, option->rect, Qt::RightArrow, optionTextColor(option));
        return;
    case PE_IndicatorArrowUp:
    case PE_IndicatorSpinUp:
        drawArrow(painter, option->rect, Qt::UpArrow, optionTextColor(option));
        return;
    case PE_IndicatorArrowDown:
    case PE_IndicatorSpinDown:
    case PE_IndicatorButtonDropDown:
        drawArrow(painter, option->rect, Qt::DownArrow, optionTextColor(option));
        return;
    case PE_IndicatorToolBarSeparator: {
        painter->save();
        const QColor base = option->palette.color(QPalette::Window);
        const bool horizontalToolbar = option->state & State_Horizontal;
        if (horizontalToolbar) {
            const int x = option->rect.center().x();
            painter->setPen(tintColor(base, 1.10));
            painter->drawLine(x, option->rect.top() + 5, x, option->rect.bottom() - 5);
            painter->setPen(tintColor(base, 0.60));
            painter->drawLine(x + 1, option->rect.top() + 5, x + 1, option->rect.bottom() - 5);
        } else {
            const int y = option->rect.center().y();
            painter->setPen(tintColor(base, 1.10));
            painter->drawLine(option->rect.left() + 5, y, option->rect.right() - 5, y);
            painter->setPen(tintColor(base, 0.60));
            painter->drawLine(option->rect.left() + 5, y + 1, option->rect.right() - 5, y + 1);
        }
        painter->restore();
        return;
    }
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
        drawButtonSurface(painter, button->rect, button->palette, button->state,
                          button->features & QStyleOptionButton::DefaultButton);
        QStyleOptionButton label(*button);
        const int inset = (button->features & QStyleOptionButton::DefaultButton) ? 6 : 3;
        label.rect.adjust(inset, inset / 2, -inset, -inset / 2);
        if (button->state & (State_Sunken | State_On))
            label.rect.translate(1, 1);
        QCommonStyle::drawControl(CE_PushButtonLabel, &label, painter, widget);
        return;
    }
    case CE_MenuBarItem: {
        const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
        if (!item) {
            QCommonStyle::drawControl(element, option, painter, widget);
            return;
        }
        const bool active = item->state & (State_Selected | State_Sunken);
        painter->save();
        if (active) {
            painter->fillRect(item->rect, linearGradient(item->rect, kMenuSelection, 1.05, 0.90));
            painter->setPen(tintColor(kMenuSelection, 1.15));
            painter->drawRect(item->rect.adjusted(0, 0, -1, -1));
        } else {
            painter->fillRect(item->rect,
                              buttonGradient(item->rect, item->palette.color(QPalette::Window), true, false, false));
        }
        painter->setPen(optionTextColor(item));
        painter->drawText(item->rect, Qt::AlignCenter | Qt::TextSingleLine | Qt::TextHideMnemonic, item->text);
        painter->restore();
        return;
    }
    case CE_MenuBarEmptyArea:
        painter->fillRect(option->rect,
                          buttonGradient(option->rect, option->palette.color(QPalette::Window), true, false, false));
        painter->setPen(tintColor(option->palette.color(QPalette::Window), 1.295));
        painter->drawLine(option->rect.bottomLeft(), option->rect.bottomRight());
        return;
    case CE_MenuItem: {
        const auto *menu = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
        if (!menu) {
            QCommonStyle::drawControl(element, option, painter, widget);
            return;
        }
        painter->save();
        if (menu->menuItemType == QStyleOptionMenuItem::Separator) {
            painter->fillRect(menu->rect, menu->palette.brush(QPalette::Window));
            const int y = menu->rect.center().y();
            painter->setPen(tintColor(kPanel, 1.147));
            painter->drawLine(menu->rect.left() + 2, y, menu->rect.right() - 2, y);
            painter->setPen(tintColor(kPanel, 0.385));
            painter->drawLine(menu->rect.left() + 2, y + 1, menu->rect.right() - 2, y + 1);
            painter->restore();
            return;
        }

        const bool enabled = menu->state & State_Enabled;
        const bool selected = enabled && (menu->state & State_Selected);
        if (selected) {
            painter->fillRect(menu->rect, linearGradient(menu->rect, kMenuSelection, 1.05, 0.90));
            painter->setPen(tintColor(kMenuSelection, 1.10));
            painter->drawLine(menu->rect.bottomLeft(), menu->rect.bottomRight());
        } else {
            painter->fillRect(menu->rect, menu->palette.brush(QPalette::Window));
        }

        const QColor foreground = enabled ? kText : tintColor(kPanel, 1.407);
        const int indicatorWidth = std::max(18, menu->maxIconWidth + 4);
        QRect indicator(menu->rect.left() + 2, menu->rect.top(), indicatorWidth, menu->rect.height());
        indicator = visualRect(menu->direction, menu->rect, indicator);
        if (!menu->icon.isNull()) {
            const QIcon::Mode mode = enabled ? (selected ? QIcon::Active : QIcon::Normal) : QIcon::Disabled;
            const QPixmap icon = menu->icon.pixmap(QSize(16, 16), mode, menu->checked ? QIcon::On : QIcon::Off);
            const QRect iconRect =
                    alignedRect(menu->direction, Qt::AlignCenter, icon.size() / icon.devicePixelRatio(), indicator);
            painter->drawPixmap(iconRect, icon);
        } else if (menu->checked) {
            drawMenuCheck(painter, indicator.adjusted(3, 3, -3, -3), foreground,
                          menu->checkType == QStyleOptionMenuItem::Exclusive);
        }

        QRect textRect = menu->rect.adjusted(indicatorWidth + 7, 0, -24, 0);
        textRect = visualRect(menu->direction, menu->rect, textRect);
        const QString label = menu->text.section(QLatin1Char('\t'), 0, 0);
        const QString shortcut = menu->text.section(QLatin1Char('\t'), 1, 1);
        painter->setPen(foreground);
        QFont font = menu->font;
        if (menu->menuItemType == QStyleOptionMenuItem::DefaultItem)
            font.setBold(true);
        painter->setFont(font);
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine | Qt::TextHideMnemonic,
                          label);
        if (!shortcut.isEmpty())
            painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignRight | Qt::TextSingleLine, shortcut);
        if (menu->menuItemType == QStyleOptionMenuItem::SubMenu) {
            QRect arrowRect(menu->rect.right() - 17, menu->rect.top() + 3, 14, menu->rect.height() - 6);
            arrowRect = visualRect(menu->direction, menu->rect, arrowRect);
            drawArrow(painter, arrowRect, menu->direction == Qt::RightToLeft ? Qt::LeftArrow : Qt::RightArrow,
                      foreground);
        }
        painter->restore();
        return;
    }
    case CE_TabBarTabShape: {
        const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
        if (!tab) {
            QCommonStyle::drawControl(element, option, painter, widget);
            return;
        }
        painter->save();
        QRect rect = tab->rect;
        const bool selected = tab->state & State_Selected;
        const QColor base = tab->palette.color(QPalette::Window);
        if (!selected) {
            if (tab->shape == QTabBar::RoundedNorth || tab->shape == QTabBar::TriangularNorth)
                rect.adjust(0, 2, 0, 0);
            else if (tab->shape == QTabBar::RoundedSouth || tab->shape == QTabBar::TriangularSouth)
                rect.adjust(0, 0, 0, -2);
            else if (tab->shape == QTabBar::RoundedWest || tab->shape == QTabBar::TriangularWest)
                rect.adjust(2, 0, 0, 0);
            else
                rect.adjust(0, 0, -2, 0);
        }
        const QColor topLeft = selected ? tintColor(base, 0.55) : tintColor(base, 0.80);
        const QColor bottomRight = selected ? tintColor(base, 1.20) : tintColor(base, 1.12);
        drawFrame(painter, rect, topLeft, topLeft, bottomRight, bottomRight);
        rect.adjust(1, 1, -1, -1);
        painter->fillRect(rect, linearGradient(rect, base, selected ? 0.60 : 0.85, selected ? 1.0 : 1.05));
        painter->restore();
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
        drawInsetFrame(painter, option->rect, option->palette.color(QPalette::Window), false,
                       option->palette.brush(QPalette::Window));
        return;
    case CE_ProgressBarContents: {
        const auto *progress = qstyleoption_cast<const QStyleOptionProgressBar *>(option);
        if (!progress)
            return;
        QRect inner = progress->rect.adjusted(2, 2, -2, -2);
        if (!inner.isValid())
            return;
        const bool horizontal = progress->state & State_Horizontal;
        const bool indeterminate = progress->minimum == 0 && progress->maximum == 0;
        const qreal fraction = indeterminate ? 1.0
                                             : qBound(0.0,
                                                      qreal(progress->progress - progress->minimum)
                                                              / std::max(1, progress->maximum - progress->minimum),
                                                      1.0);
        QRect filled = inner;
        if (horizontal)
            filled.setWidth(int(inner.width() * fraction));
        else
            filled.setTop(inner.bottom() - int(inner.height() * fraction) + 1);
        if (!filled.isValid())
            return;
        painter->save();
        const QPointF start = filled.topLeft();
        const QPointF end =
                horizontal ? QPointF(filled.left(), filled.bottom()) : QPointF(filled.right(), filled.top());
        QLinearGradient gradient(start, end);
        gradient.setColorAt(0.0, tintColor(kProgress, 0.55));
        gradient.setColorAt(0.52, tintColor(kProgress, 0.68));
        gradient.setColorAt(0.54, tintColor(kProgress, 0.76));
        gradient.setColorAt(1.0, tintColor(kProgress, 0.90));
        painter->fillRect(filled, gradient);
        painter->setPen(tintColor(kProgress, 1.35));
        painter->drawRect(filled.adjusted(0, 0, -1, -1));
        if (indeterminate) {
            painter->setPen(QPen(QColor(0, 0, 0, 35), 4));
            for (int x = filled.left() - filled.height(); x < filled.right(); x += 12)
                painter->drawLine(x, filled.bottom(), x + filled.height(), filled.top());
        }
        painter->restore();
        return;
    }
    case CE_HeaderSection: {
        const auto *header = qstyleoption_cast<const QStyleOptionHeader *>(option);
        drawButtonSurface(painter, option->rect, option->palette, option->state, false,
                          !header || header->orientation == Qt::Horizontal);
        return;
    }
    case CE_Splitter: {
        painter->save();
        painter->fillRect(option->rect, option->palette.brush(QPalette::Window));
        const bool horizontal = option->state & State_Horizontal;
        const QPoint center = option->rect.center();
        for (int offset = -3; offset <= 3; offset += 3) {
            const QPoint dot =
                    horizontal ? QPoint(center.x(), center.y() + offset) : QPoint(center.x() + offset, center.y());
            painter->setPen(tintColor(option->palette.color(QPalette::Window), 1.407));
            painter->drawPoint(dot);
            painter->setPen(tintColor(option->palette.color(QPalette::Window), 0.385));
            painter->drawPoint(dot + QPoint(1, 1));
        }
        painter->restore();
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

    if (control == CC_ScrollBar) {
        const auto *scroll = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (!scroll) {
            QCommonStyle::drawComplexControl(control, option, painter, widget);
            return;
        }
        const bool horizontal = scroll->orientation == Qt::Horizontal;
        const bool enabled = (scroll->state & State_Enabled) && scroll->minimum < scroll->maximum;
        painter->save();
        painter->setPen(tintColor(scroll->palette.color(QPalette::Window), 1.295));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(scroll->rect.adjusted(0, 0, -1, -1));

        if (scroll->subControls & SC_ScrollBarGroove) {
            QRect groove = subControlRect(CC_ScrollBar, scroll, SC_ScrollBarGroove, widget);
            groove = horizontal ? groove.adjusted(0, 1, 0, -1) : groove.adjusted(1, 0, -1, 0);
            painter->fillRect(groove,
                              linearGradient(groove, scroll->palette.color(QPalette::Window), enabled ? 1.10 : 0.90,
                                             enabled ? 1.05 : 0.80, horizontal));
        }

        const auto drawScrollButton = [&](SubControl subControl, Qt::ArrowType arrow) {
            if (!(scroll->subControls & subControl))
                return;
            QStyle::State state = scroll->state;
            if (!(scroll->activeSubControls & subControl) || !(scroll->state & State_Sunken))
                state &= ~State_Sunken;
            if (!enabled)
                state &= ~State_Enabled;
            const QRect rect = subControlRect(CC_ScrollBar, scroll, subControl, widget).adjusted(1, 1, -1, -1);
            drawButtonSurface(painter, rect, scroll->palette, state, false, horizontal);
            drawArrow(painter, rect.adjusted(3, 3, -3, -3), arrow, enabled ? kText : tintColor(kText, 0.59));
        };
        drawScrollButton(SC_ScrollBarSubLine, horizontal ? Qt::LeftArrow : Qt::UpArrow);
        drawScrollButton(SC_ScrollBarAddLine, horizontal ? Qt::RightArrow : Qt::DownArrow);

        if (scroll->subControls & SC_ScrollBarSlider) {
            QRect handle = subControlRect(CC_ScrollBar, scroll, SC_ScrollBarSlider, widget);
            handle = horizontal ? handle.adjusted(0, 1, 0, -1) : handle.adjusted(1, 0, -1, 0);
            QStyle::State state = scroll->state;
            if (!(scroll->activeSubControls & SC_ScrollBarSlider))
                state &= ~State_Sunken;
            if (!enabled)
                state &= ~State_Enabled;
            drawButtonSurface(painter, handle, scroll->palette, state, false, horizontal);
        }
        painter->restore();
        return;
    }

    if (control == CC_Slider) {
        const auto *slider = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (!slider) {
            QCommonStyle::drawComplexControl(control, option, painter, widget);
            return;
        }
        const bool horizontal = slider->orientation == Qt::Horizontal;
        const bool enabled = slider->state & State_Enabled;
        if (slider->subControls & SC_SliderGroove)
            drawSliderGroove(painter, subControlRect(CC_Slider, slider, SC_SliderGroove, widget), slider->palette,
                             enabled, horizontal);
        if (slider->subControls & SC_SliderTickmarks) {
            painter->save();
            const QColor dark = tintColor(slider->palette.color(QPalette::Window), 1.295);
            const int interval = slider->tickInterval > 0 ? slider->tickInterval : std::max(1, slider->pageStep);
            for (int value = slider->minimum; value <= slider->maximum; value += interval) {
                const int span =
                        horizontal ? slider->rect.width() - kSliderLength : slider->rect.height() - kSliderLength;
                const int pos =
                        sliderPositionFromValue(slider->minimum, slider->maximum, value, span, slider->upsideDown)
                        + kSliderLength / 2;
                painter->setPen(dark);
                if (horizontal) {
                    if (slider->tickPosition & QSlider::TicksAbove)
                        painter->drawLine(slider->rect.left() + pos, slider->rect.top(), slider->rect.left() + pos,
                                          slider->rect.top() + 4);
                    if (slider->tickPosition & QSlider::TicksBelow)
                        painter->drawLine(slider->rect.left() + pos, slider->rect.bottom() - 4,
                                          slider->rect.left() + pos, slider->rect.bottom());
                } else {
                    if (slider->tickPosition & QSlider::TicksLeft)
                        painter->drawLine(slider->rect.left(), slider->rect.top() + pos, slider->rect.left() + 4,
                                          slider->rect.top() + pos);
                    if (slider->tickPosition & QSlider::TicksRight)
                        painter->drawLine(slider->rect.right() - 4, slider->rect.top() + pos, slider->rect.right(),
                                          slider->rect.top() + pos);
                }
            }
            painter->restore();
        }
        if (slider->subControls & SC_SliderHandle) {
            const QRect handle = subControlRect(CC_Slider, slider, SC_SliderHandle, widget);
            QStyle::State state = slider->state;
            if (!(slider->activeSubControls & SC_SliderHandle))
                state &= ~State_Sunken;
            drawButtonSurface(painter, handle, slider->palette, state, false, horizontal);
            painter->save();
            const QColor dark = tintColor(slider->palette.color(QPalette::Button), 1.295);
            const QColor light = tintColor(slider->palette.color(QPalette::Button), 0.385);
            painter->setPen(dark);
            if (horizontal) {
                painter->drawLine(handle.center().x(), handle.top() + 4, handle.center().x(), handle.bottom() - 4);
                painter->setPen(light);
                painter->drawLine(handle.center().x() + 1, handle.top() + 4, handle.center().x() + 1,
                                  handle.bottom() - 4);
            } else {
                painter->drawLine(handle.left() + 4, handle.center().y(), handle.right() - 4, handle.center().y());
                painter->setPen(light);
                painter->drawLine(handle.left() + 4, handle.center().y() + 1, handle.right() - 4,
                                  handle.center().y() + 1);
            }
            painter->restore();
        }
        return;
    }

    if (control == CC_ComboBox) {
        const auto *combo = qstyleoption_cast<const QStyleOptionComboBox *>(option);
        if (!combo) {
            QCommonStyle::drawComplexControl(control, option, painter, widget);
            return;
        }
        drawButtonSurface(painter, combo->rect, combo->palette, combo->state, false);
        if (combo->subControls & SC_ComboBoxArrow) {
            const QRect arrow = subControlRect(CC_ComboBox, combo, SC_ComboBoxArrow, widget);
            painter->save();
            painter->setPen(tintColor(combo->palette.color(QPalette::Button), 1.105));
            const int separatorX = combo->direction == Qt::LeftToRight ? arrow.left() : arrow.right();
            painter->drawLine(separatorX, arrow.top() + 3, separatorX, arrow.bottom() - 3);
            drawArrow(painter, arrow.adjusted(4, 4, -4, -4), Qt::DownArrow,
                      optionTextColor(combo, QPalette::ButtonText));
            painter->restore();
        }
        return;
    }

    if (control == CC_SpinBox) {
        const auto *spin = qstyleoption_cast<const QStyleOptionSpinBox *>(option);
        if (!spin) {
            QCommonStyle::drawComplexControl(control, option, painter, widget);
            return;
        }
        if (spin->frame)
            drawInsetFrame(painter, spin->rect, spin->palette.color(QPalette::Window), spin->state & State_HasFocus,
                           spin->palette.brush(QPalette::Base));
        else
            painter->fillRect(spin->rect, spin->palette.brush(QPalette::Base));
        if (spin->buttonSymbols == QAbstractSpinBox::NoButtons)
            return;
        const auto drawSpinButton = [&](SubControl subControl, bool plus) {
            if (!(spin->subControls & subControl))
                return;
            const QRect rect = subControlRect(CC_SpinBox, spin, subControl, widget);
            QStyle::State state = spin->state;
            if (!(spin->activeSubControls & subControl) || !(spin->state & State_Sunken))
                state &= ~State_Sunken;
            drawButtonSurface(painter, rect, spin->palette, state, false);
            painter->save();
            painter->setPen(QPen((state & State_Enabled) ? tintColor(kPanel, 1.777) : tintColor(kPanel, 1.147), 1));
            const QPoint center = rect.center();
            painter->drawLine(center.x() - 3, center.y(), center.x() + 3, center.y());
            if (plus)
                painter->drawLine(center.x(), center.y() - 3, center.x(), center.y() + 3);
            painter->restore();
        };
        drawSpinButton(SC_SpinBoxDown, false);
        drawSpinButton(SC_SpinBoxUp, true);
        return;
    }

    QCommonStyle::drawComplexControl(control, option, painter, widget);
}

} // namespace bqs::style
