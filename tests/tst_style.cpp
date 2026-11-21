// BQSStyle's geometry, checked through the widgets that lay themselves out with it.
#include <bqs/style/BQSStyle.hpp>

#include <QApplication>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QSpinBox>
#include <QStyleOptionSpinBox>
#include <QtTest>

#include <memory>

class StyleTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void spinBoxShowsItsRange_data();
    void spinBoxShowsItsRange();
    void spinBoxIsAControlHigh();
};

void StyleTest::initTestCase()
{
    QApplication::setStyle(new bqs::style::BQSStyle);
}

void StyleTest::spinBoxShowsItsRange_data()
{
    QTest::addColumn<int>("minimum");
    QTest::addColumn<int>("maximum");
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("suffix");
    QTest::addColumn<bool>("buttons");
    QTest::addColumn<bool>("frame");

    // What the preference applications ask for: a colour channel, a DPI and a position.
    QTest::newRow("channel") << 0 << 255 << QString() << QString() << true << true;
    QTest::newRow("dpi") << 96 << 384 << QString() << QStringLiteral(" DPI") << true << true;
    QTest::newRow("position") << -32768 << 32768 << QStringLiteral("X: ") << QString() << true << true;
    QTest::newRow("digit") << 0 << 9 << QString() << QString() << true << true;
    QTest::newRow("no buttons") << -32768 << 32768 << QString() << QString() << false << true;
    // As an item view's editor makes it.
    QTest::newRow("frameless") << 0 << 255 << QString() << QString() << true << false;
}

/*
 * A spin box at its size hint shows its widest value whole, in the field that
 * the style leaves between its frame and its buttons. QAbstractSpinBox measures
 * the widest text and asks the style for the box around it, so the style's size
 * and its edit-field rectangle have to agree.
 */
void StyleTest::spinBoxShowsItsRange()
{
    QFETCH(int, minimum);
    QFETCH(int, maximum);
    QFETCH(QString, prefix);
    QFETCH(QString, suffix);
    QFETCH(bool, buttons);
    QFETCH(bool, frame);

    QSpinBox spin;
    spin.setFrame(frame);
    spin.setRange(minimum, maximum);
    spin.setPrefix(prefix);
    spin.setSuffix(suffix);
    if (!buttons)
        spin.setButtonSymbols(QAbstractSpinBox::NoButtons);
    spin.resize(spin.sizeHint());
    spin.show();
    QVERIFY(QTest::qWaitForWindowExposed(&spin));
    QCOMPARE(spin.size(), spin.sizeHint());

    auto *edit = spin.findChild<QLineEdit *>();
    QVERIFY(edit);
    const QFontMetrics metrics = edit->fontMetrics();
    // QLineEdit keeps 2 px on either side of its text, and 1 px for the cursor.
    constexpr int kLineEditMargins = 2 * 2 + 1;
    for (int value : {minimum, maximum}) {
        spin.setValue(value);
        const QString text = edit->text();
        const int needed = metrics.horizontalAdvance(text) + kLineEditMargins;
        QVERIFY2(edit->width() >= needed, qPrintable(QStringLiteral("\"%1\" needs %2 px, the field is %3 px")
                                                             .arg(text)
                                                             .arg(needed)
                                                             .arg(edit->width())));
    }

    // The field stays inside the box and clear of the buttons.
    QStyleOptionSpinBox option;
    option.initFrom(&spin);
    option.buttonSymbols = spin.buttonSymbols();
    option.frame = spin.hasFrame();
    option.subControls = QStyle::SC_SpinBoxFrame | QStyle::SC_SpinBoxEditField;
    if (buttons)
        option.subControls |= QStyle::SC_SpinBoxUp | QStyle::SC_SpinBoxDown;
    QVERIFY(spin.rect().contains(edit->geometry()));
    for (auto control : {QStyle::SC_SpinBoxUp, QStyle::SC_SpinBoxDown}) {
        const QRect button = spin.style()->subControlRect(QStyle::CC_SpinBox, &option, control, &spin);
        QCOMPARE(button.isValid(), buttons);
        QVERIFY(!button.intersects(edit->geometry()));
    }

    // One frame: the field inside is plain background up to the text, which
    // QLineEdit starts 2 px in.
    spin.setValue(maximum);
    const QImage image = spin.grab().toImage();
    const QColor base = spin.palette().color(QPalette::Base);
    for (int y = edit->geometry().top(); y <= edit->geometry().bottom(); ++y) {
        const QPoint pixel(edit->geometry().left(), y);
        QVERIFY2(image.pixelColor(pixel) == base, qPrintable(QStringLiteral("%1,%2 is %3")
                                                                     .arg(pixel.x())
                                                                     .arg(pixel.y())
                                                                     .arg(image.pixelColor(pixel).name())));
    }
}

//! A spin box is a text field with buttons, as high as the line edits beside it.
void StyleTest::spinBoxIsAControlHigh()
{
    QSpinBox spin;
    QDoubleSpinBox decimal;
    QLineEdit line;
    QCOMPARE(spin.sizeHint().height(), line.sizeHint().height());
    QCOMPARE(decimal.sizeHint().height(), line.sizeHint().height());
    QCOMPARE(spin.minimumSizeHint().height(), line.sizeHint().height());
}

QTEST_MAIN(StyleTest)
#include "tst_style.moc"
