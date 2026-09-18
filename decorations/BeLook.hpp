#pragma once

#include <QColor>

class QPainter;
class QRect;

/*!
 * The BeOS/Haiku visual vocabulary shared by the window frame and the shell.
 *
 * Every colour here was sampled from the reference screenshots in
 * reference/haiku rather than guessed, and the accessor comments say where. The
 * frame is a flat panel grey with one-pixel rings, the active window tab is the
 * BeOS yellow, and the few gradients are the ones the reference actually has.
 *
 * When BQSStyle lands it should take its palette from here, so that the shell,
 * the window frame and ordinary widgets cannot drift apart.
 */
namespace bqs::look {

//! Desktop backdrop.
QColor desktop();

//! Window, menu and panel background.
QColor panel();
//! The three rings between a frame's outline and its inner line, outside in.
QColor panelBright();
QColor panelMid();
QColor panelDim();
//! A frame's outline on its top and left, and its line against the client.
QColor frameLine();
//! A frame's outline on its bottom and right, and a menu's or panel's outline.
QColor frameEdge();

//! Window tab fills and the two light tints used by Haiku's decorator.
QColor activeTab();
QColor inactiveTab();
qreal tabGradientTint();
qreal tabBevelTint();

//! Menu frame: a one-pixel light line inside the outline, shadowed at the far
//! corner, and the selected item's gradient.
QColor menuInnerLight();
QColor menuInnerShadow();
QColor selectionTop();
QColor selectionBottom();
QColor selectionEdge();

//! Deskbar: the logo strip gradient, the tray, and one window row.
QColor deskbarHeaderTop();
QColor deskbarHeaderBottom();
QColor deskbarTray();
QColor deskbarRowTop();
QColor deskbarRowBottom();
QColor deskbarRowSeparator();
QColor deskbarTraySeparator();

QColor text();
QColor dimmedText();
QColor documentBackground();

/*!
 * BeOS tint_color(): a factor below 1.0 blends towards white, a factor above
 * 1.0 scales towards black, so 0.0 is white and 2.0 is black.
 */
QColor tint(const QColor &color, qreal factor);
QColor light(const QColor &color);
QColor shadow(const QColor &color);
QColor outline(const QColor &color);

//! A one-pixel raised (or sunken) bevel around \a rect, filled with \a fill.
void paintBevel(QPainter *painter, const QRect &rect, const QColor &fill, bool sunken);
void paintVerticalGradient(QPainter *painter, const QRect &rect, const QColor &top, const QColor &bottom);

} // namespace bqs::look
