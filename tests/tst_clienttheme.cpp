// The theme B.QS hands to the Qt clients it launches: the file it writes for
// lxqt-qtplugin, read back the way the plugin reads it, and the environment
// the Session gives clients.
#include "shell/ClientTheme.hpp"
#include "shell/Session.hpp"

#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

using bqs::shell::ClientTheme;
using bqs::shell::Session;

class tst_clienttheme : public QObject
{
    Q_OBJECT

private slots:
    void configReadsBackAsTheplugin();
    void emptyIconThemeFallsBackToHicolor();
    void sessionPointsClientsAtTheFile();
    void sessionKeepsAThemeTheUserChose();
    void sessionNeedsThePlugin();
    void updateRewritesTheFile();
};

static ClientTheme sample()
{
    ClientTheme theme;
    theme.iconTheme = QStringLiteral("breeze");
    theme.style = QStringLiteral("BQS");
    theme.font = QFont(QStringLiteral("Sans Serif"), 9);
    theme.fixedFont = QFont(QStringLiteral("Monospace"), 9);
    return theme;
}

void tst_clienttheme::configReadsBackAsTheplugin()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("lxqt.conf"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bqs::shell::clientThemeConfig(sample()));
    file.close();

    // lxqt-qtplugin does settings.value("font").toString(). A bare value with a
    // comma reads back as a list, and toString() of that is empty: the font was
    // silently ignored when this was first tried.
    // [General] is QSettings' default group: its keys have no prefix, as the plugin reads them.
    QSettings settings(path, QSettings::IniFormat);
    QCOMPARE(settings.value(QStringLiteral("icon_theme")).toString(), QStringLiteral("breeze"));
    QCOMPARE(settings.value(QStringLiteral("tool_button_style")).toString(),
             QStringLiteral("ToolButtonIconOnly"));
    QCOMPARE(settings.value(QStringLiteral("Qt/style")).toString(), QStringLiteral("BQS"));
    QCOMPARE(settings.value(QStringLiteral("Qt/font")).toString(), sample().font.toString());
    QCOMPARE(settings.value(QStringLiteral("Qt/fixedFont")).toString(), sample().fixedFont.toString());
    QFont parsed;
    QVERIFY(parsed.fromString(settings.value(QStringLiteral("Qt/font")).toString()));
    QCOMPARE(parsed.pointSize(), 9);
}

void tst_clienttheme::emptyIconThemeFallsBackToHicolor()
{
    ClientTheme theme = sample();
    theme.iconTheme.clear();
    theme.style.clear();
    const QByteArray config = bqs::shell::clientThemeConfig(theme);
    QVERIFY(config.contains("icon_theme=\"hicolor\""));
    // "style=" alone would match tool_button_style=: look for the key at the start of a line.
    QVERIFY(!config.contains("\nstyle="));
}

void tst_clienttheme::sessionPointsClientsAtTheFile()
{
    qunsetenv("QT_QPA_PLATFORMTHEME");
    qputenv("XDG_CONFIG_DIRS", "/etc/xdg:/opt/xdg");
    QTemporaryDir dir;
    Session session(QStringLiteral("bqs-test"));
    QVERIFY(session.setUpClientTheme(dir.path(), true));
    QVERIFY(QFile::exists(dir.filePath(QStringLiteral("lxqt/lxqt.conf"))));
    const QProcessEnvironment environment = session.environment();
    QCOMPARE(environment.value(QStringLiteral("QT_QPA_PLATFORMTHEME")), QStringLiteral("lxqt"));
    // Ours first, the inherited ones kept after it.
    QCOMPARE(environment.value(QStringLiteral("XDG_CONFIG_DIRS")), dir.path() + QStringLiteral(":/etc/xdg:/opt/xdg"));
    qunsetenv("XDG_CONFIG_DIRS");
}

void tst_clienttheme::sessionKeepsAThemeTheUserChose()
{
    qputenv("QT_QPA_PLATFORMTHEME", "qt6ct");
    QTemporaryDir dir;
    Session session(QStringLiteral("bqs-test"));
    QVERIFY(!session.setUpClientTheme(dir.path(), true));
    QCOMPARE(session.environment().value(QStringLiteral("QT_QPA_PLATFORMTHEME")), QStringLiteral("qt6ct"));
    QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("lxqt/lxqt.conf"))));
    qunsetenv("QT_QPA_PLATFORMTHEME");
}

void tst_clienttheme::sessionNeedsThePlugin()
{
    qunsetenv("QT_QPA_PLATFORMTHEME");
    QTemporaryDir dir;
    Session session(QStringLiteral("bqs-test"));
    QVERIFY(!session.setUpClientTheme(dir.path(), false));
    QVERIFY(!session.environment().contains(QStringLiteral("QT_QPA_PLATFORMTHEME")));
}

void tst_clienttheme::updateRewritesTheFile()
{
    qunsetenv("QT_QPA_PLATFORMTHEME");
    QTemporaryDir dir;
    Session session(QStringLiteral("bqs-test"));
    QVERIFY(session.setUpClientTheme(dir.path(), true));
    const QString path = dir.filePath(QStringLiteral("lxqt/lxqt.conf"));
    QFile(path).remove();
    session.updateClientTheme();
    QVERIFY(QFile::exists(path));
    QSettings settings(path, QSettings::IniFormat);
    QVERIFY(!settings.value(QStringLiteral("icon_theme")).toString().isEmpty());
}

QTEST_MAIN(tst_clienttheme)
#include "tst_clienttheme.moc"
