#include "shell/Shell.hpp"
#include "platform/DisplayManager.hpp"
#include "shell/Desktop.hpp"
#include "shell/SettingsService.hpp"
#include "settings/DeskbarSettings.hpp"
#include "settings/SettingsBus.hpp"

#include "decorations/BeLook.hpp"
#include "shell/MenuView.hpp"
#include "shell/HelperSupervisor.hpp"
#include "shell/Session.hpp"
#include "shell/ShellWidget.hpp"
#include "shell/ToolTipView.hpp"
#include "shell/applications/ApplicationIcon.hpp"
#include "shell/applications/ApplicationRegistry.hpp"
#include "shell/applications/DesktopMenu.hpp"
#include "shell/audio/AudioService.hpp"
#include "shell/deskbar/AudioManagerView.hpp"
#include "shell/deskbar/Deskbar.hpp"
#include "shell/deskbar/TrayWidget.hpp"
#include "shell/deskbar/NotificationManagerView.hpp"
#include "shell/deskbar/RunningAppWidget.hpp"
#include "shell/notifications/NotificationService.hpp"
#include "shell/statusnotifier/DBusMenuModel.hpp"
#include "shell/statusnotifier/StatusNotifierItemProxy.hpp"
#include "shell/statusnotifier/StatusNotifierManager.hpp"
#include "wm/Window.hpp"
#include "wm/WindowManager.hpp"

#include <QCoreApplication>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>

// Qt-only headers: the layer comparisons below need the type; the code using B.Secret is #ifdef'd.
#include "shell/secret/SecretChannel.hpp"
#include "shell/secret/SecretMark.hpp"
#include "shell/secret/SecretPromptView.hpp"
#include <QMouseEvent>
#include <QResizeEvent>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <limits>

namespace bqs::shell {
namespace {

//! Menu item ids at or above zero index into the session's application list.
constexpr int kQuitItemId = -2;
constexpr int kDisplaysItemId = std::numeric_limits<int>::max();
constexpr int kShowAllWindowsItemId = -3;
constexpr int kHideAllWindowsItemId = -4;
constexpr int kCloseApplicationItemId = -5;
constexpr int kPinItemId = -6;
constexpr int kOpenItemId = -7;
constexpr int kDesktopItemId = std::numeric_limits<int>::max() - 1;

//! The preference applications, by the executable name they are launched, raised and pinned by.
constexpr QLatin1StringView kDesktopPreferences("bqs-desktop-settings");
constexpr QLatin1StringView kDisplayPreferences("bqs-display-settings");

//! A helper executable of ours: beside bqs first, as installed and as built, then on PATH.
QString findHelperProgram(const QString &name)
{
    const QString beside = QStandardPaths::findExecutable(name, {QCoreApplication::applicationDirPath()});
    return beside.isEmpty() ? QStandardPaths::findExecutable(name) : beside;
}

} // namespace

Shell::Shell(wm::WindowManager *windowManager, const QString &waylandSocket, QObject *parent)
    : QObject(parent), m_windowManager(windowManager)
{
    m_session = new Session(waylandSocket, this);
    m_pinned = settings::DeskbarSettings::load().pinned;
    m_desktop = new Desktop({}, {}, this);
    m_desktopView = new DesktopView(m_desktop);
    m_desktopView->show();
    connect(this, &QObject::destroyed, m_desktopView, &QObject::deleteLater);
    connect(m_desktopView, &ShellWidget::damaged, this, [this](const QRegion &region) {
        addDamage(region.translated(m_outputGeometry.topLeft()));
    });
    connect(m_desktop, &Desktop::changed, this, [this] {
        addDamage(m_displayManager ? m_displayManager->desktopGeometry() : m_outputGeometry);
    });
    connect(m_desktop, &Desktop::iconThemeChanged, this, [this] {
        m_session->updateClientTheme();
        reloadMenu();
        if (!m_menuVisible)
            prepareLauncher();
    });
    m_desktopService = new DesktopService(m_desktop, this);
    if (!exportSettingsService(m_desktopService, settings::bus::desktopPath)) {
        delete m_desktopService;
        m_desktopService = nullptr;
    }
    m_statusNotifierManager = new StatusNotifierManager(this);

    m_deskbar = new Deskbar(m_statusNotifierManager);
    m_deskbar->installEventFilter(this);
    m_deskbar->show();
    m_menu = new MenuView;
    m_toolTip = new ToolTipView;
    m_toolTip->hide();
    m_audioManager = new AudioManagerView(audio::AudioService::instance());
    m_audioManager->hide();
    m_notificationManager = new NotificationManagerView(notifications::NotificationService::instance());
    m_notificationManager->hide();

    // A layer reports damage in its own coordinates.
    const auto onOutput = [](const QRegion &region, const QRect &geometry) {
        return region.translated(geometry.topLeft()) & QRegion(geometry);
    };
    connect(m_deskbar, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        addDamage(onOutput(region, m_deskbarGeometry));
    });
    connect(m_menu, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        if (m_menuVisible)
            addDamage(onOutput(region, m_menuGeometry));
    });
    connect(m_toolTip, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        if (m_toolTipVisible)
            addDamage(onOutput(region, m_toolTipGeometry));
    });
    connect(m_audioManager, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        if (m_audioManagerVisible)
            addDamage(onOutput(region, m_audioManagerGeometry));
    });
    connect(m_notificationManager, &ShellWidget::damaged, this, [this, onOutput](const QRegion &region) {
        if (m_notificationManagerVisible)
            addDamage(onOutput(region, m_notificationManagerGeometry));
    });
    connect(m_deskbar, &Deskbar::logoClicked, this, [this] {
        if (m_menuVisible) {
            closeMenu();
            return;
        }
        // The reference opens the Be menu beside the Deskbar, not over it.
        openMenu(m_deskbarGeometry.topLeft(), MenuCorner::TopRight);
    });
    connect(m_deskbar, &Deskbar::applicationActivated, this, [this](const QString &applicationId) {
        const QList<QPointer<wm::Window>> windows = m_runningApplications.value(applicationId);
        if (windows.isEmpty()) {
            // A pin with no windows: start the application. The resync
            // unchecks the row the click checked.
            launchPinned(applicationId);
            syncWindowList();
            return;
        }
        wm::Window *active = m_windowManager->activeWindow();
        if (active && windows.contains(active)) {
            m_windowManager->setMinimized(active, true);
            return;
        }
        for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
            if (*it && !(*it)->isMinimized()) {
                m_windowManager->activate(*it);
                return;
            }
        }
        for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
            if (*it) {
                m_windowManager->activate(*it);
                return;
            }
        }
    });
    connect(m_deskbar, &Deskbar::widthChanged, this, [this](int) {
        relayout();
    });
    connect(m_deskbar, &Deskbar::applicationMenuRequested, this, &Shell::openRunningApplicationMenu);
    connect(m_deskbar, &Deskbar::statusItemActivated, this, [this](StatusNotifierItemProxy *item) {
        if (item)
            m_windowManager->activateMinimizedForProcess(item->processId());
    });
    connect(m_deskbar, &Deskbar::statusMenuRequested, this, &Shell::openStatusMenu);
    connect(m_deskbar, &Deskbar::statusToolTipRequested, this, &Shell::showStatusToolTip);
    connect(m_deskbar, &Deskbar::statusToolTipHidden, this, &Shell::hideStatusToolTip);
    connect(m_deskbar, &Deskbar::customMenuRequested, this, &Shell::openCustomMenu);
    connect(m_deskbar, &Deskbar::toolTipRequested, this, &Shell::showToolTip);
    connect(m_deskbar, &Deskbar::toolTipHidden, this, &Shell::hideToolTip);
    connect(m_deskbar, &Deskbar::audioManagerRequested, this, &Shell::toggleAudioManager);
    connect(m_audioManager, &AudioManagerView::closeRequested, this, &Shell::closeAudioManager);
    connect(m_deskbar, &Deskbar::notificationManagerRequested, this, &Shell::toggleNotificationManager);
    connect(m_notificationManager, &NotificationManagerView::closeRequested, this, &Shell::closeNotificationManager);
    connect(m_menu, &MenuView::triggered, this, &Shell::activateMenuItem);
    connect(m_menu, &MenuView::dismissed, this, &Shell::closeMenu);
    // Queued: the launcher is replaced by the item's menu, and the click that
    // asked for it is still being delivered to the launcher.
    connect(m_menu, &MenuView::launcherContextMenuRequested, this, [this](int id, const QPoint &position) {
        openLauncherItemMenu(id, m_menuGeometry.topLeft() + position);
    }, Qt::QueuedConnection);
    connect(m_windowManager, &wm::WindowManager::windowListChanged, this, &Shell::syncWindowList);
    connect(m_windowManager, &wm::WindowManager::activeWindowChanged, this, [this](wm::Window *window) {
        if (window)
            m_desktopFocused = false;
    });
    connect(m_windowManager, &wm::WindowManager::fullscreenChanged, this, [this](bool hasFullscreen) {
        m_deskbar->setPaused(hasFullscreen);
    });
    connect(m_session, &Session::applicationsChanged, this, [this] {
        reloadMenu();
        if (m_menuVisible && !m_activeDBusMenu && !m_customMenuHandler)
            openMenu(m_menuAnchor, m_menuCorner);
        else if (!m_menuVisible) {
            prepareLauncher();
            QTimer::singleShot(0, this, [this] {
                if (!m_menuVisible && m_menu->mode() == MenuView::Mode::Launcher)
                    m_menu->backingImage(1.0);
            });
        }
    });

    reloadMenu();
    prepareLauncher();
    m_menu->show();
    QTimer::singleShot(0, this, [this] {
        if (!m_menuVisible && m_menu->mode() == MenuView::Mode::Launcher)
            m_menu->backingImage(1.0);
    });
    syncWindowList();
}

void Shell::setOutputSize(const QSize &size)
{
    setOutputGeometry(QRect(QPoint(), size));
}

bool Shell::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_deskbar && event->type() == QEvent::LayoutRequest)
        relayout();
    if (watched == m_deskbar && event->type() == QEvent::Resize && !m_outputSize.isEmpty()) {
        const QRect previous = m_deskbarGeometry;
        m_deskbarGeometry.setSize(static_cast<QResizeEvent *>(event)->size());
        addDamage(QRegion(previous) | m_deskbarGeometry);
    }
    return QObject::eventFilter(watched, event);
}

void Shell::setOutputGeometry(const QRect &geometry)
{
    if (m_outputGeometry == geometry)
        return;
    m_outputGeometry = geometry;
    m_outputSize = geometry.size();
    m_deskbar->setMaxWidth((std::max)(Deskbar::kDeskbarMinWidth, geometry.width() / 2));
    relayout();
}

Shell::~Shell()
{
    if (m_desktopService)
        withdrawSettingsService(settings::bus::desktopPath);
    if (m_displayService)
        withdrawSettingsService(settings::bus::displaysPath);
}

void Shell::setDisplayManager(platform::DisplayManager *manager)
{
    m_displayManager = manager;
    connect(manager, &platform::DisplayManager::changed, this, &Shell::relayout);
    m_displayService = new DisplayService(manager, this);
    if (!exportSettingsService(m_displayService, settings::bus::displaysPath)) {
        delete m_displayService;
        m_displayService = nullptr;
    }
    reloadMenu();
    // A Displays pin can start something now.
    syncWindowList();
}

void Shell::setSecretMarkHidden(bool hidden)
{
#ifdef BQS_HAVE_BSECRET
    if (!m_secretMark || m_secretMark->isMarkHidden() == hidden)
        return;
    m_secretMark->setMarkHidden(hidden);
    m_deskbar->invalidate(); // now, not through Qt's next update: the very next frame must have it
#else
    Q_UNUSED(hidden);
#endif
}

void Shell::startSessionServices()
{
    // First: every client launched from here on, the agent included, gets the theme, and B.Secret's SSH
    // environment (set as it starts).
    m_session->setUpClientTheme();
    if (!qEnvironmentVariableIsSet("BQS_NO_SECRET"))
        startSecretService();
    if (!qEnvironmentVariableIsSet("BQS_NO_POLKIT_AGENT"))
        startPolkitAgent();
}

void Shell::startSecretService()
{
#ifdef BQS_HAVE_BSECRET
    if (m_secretChannel)
        return;
    const QString core = QStringLiteral(BQS_BSECRET_CORE);
    if (!QFileInfo(core).isExecutable()) {
        qInfo().noquote() << "bsecret-core is not installed (" << core << "); no B.Secret in this session";
        return;
    }
    // [Secret] sshAgent, on unless set to false: B.Secret is the session's SSH agent (handoff 05, A1).
    const QString key = QStringLiteral("Secret/sshAgent");
    const bool sshAgent = qEnvironmentVariableIsSet("BQS_SETTINGS_FILE")
            ? QSettings(qEnvironmentVariable("BQS_SETTINGS_FILE"), QSettings::IniFormat).value(key, true).toBool()
            : QSettings(QStringLiteral("BQS"), QStringLiteral("B.QS")).value(key, true).toBool();
    QProcessEnvironment environment = m_session->environment();
    if (sshAgent)
        environment.insert(QStringLiteral("BSECRET_SSH_AGENT"), QStringLiteral("1"));
    auto *channel = new SecretChannel(core, environment);
    // Single sign-on: B.Secret asks which program B.QS started for a process (B.Secret docs/sso.md).
    channel->setLaunchLookup([session = m_session](quint64 inode) { return session->launchedProgram(inode); });
    attachSecretChannel(channel);
    channel->start();
    startSshAgent(sshAgent);
#endif
}

/*!
 * The session's SSH agent: B.Secret's socket when \a bsecret, else a plain ssh-agent whose confirmations
 * (keys added with ssh-add -c) go through bsecret-askpass. Either way SSH_ASKPASS is bsecret-askpass. Off,
 * the card stays verified after ssh-agent's PKCS#11 use and any program of the user signs (handoff 05, F3/F4).
 */
void Shell::startSshAgent(bool bsecret)
{
#ifdef BQS_HAVE_BSECRET
    const QString askpass = QStringLiteral(BQS_BSECRET_ASKPASS);
    const QString usedAskpass = QFileInfo(askpass).isExecutable() ? askpass : QString();
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (runtime.isEmpty()) {
        m_session->setSshEnvironment({}, usedAskpass);
        return;
    }
    if (bsecret) {
        m_session->setSshEnvironment(runtime + QStringLiteral("/bsecret/ssh-agent"), usedAskpass);
        return;
    }
    m_session->setSshEnvironment({}, usedAskpass); // ssh-agent runs askpass with its own environment
    const QString program = QStandardPaths::findExecutable(QStringLiteral("ssh-agent"));
    if (program.isEmpty() || m_sshAgent)
        return;
    const QString socket = runtime + QStringLiteral("/bqs-ssh-agent");
    m_sshAgent = new HelperSupervisor(program, { QStringLiteral("-D"), QStringLiteral("-a"), socket },
                                      m_session->environment(), {}, this);
    m_sshAgent->setPrepare([socket](QProcess &) {
        QFile::remove(socket); // an earlier agent's: ssh-agent refuses to bind over it
        return true;
    });
    m_sshAgent->start();
    m_session->setSshEnvironment(socket, usedAskpass);
#else
    Q_UNUSED(bsecret);
#endif
}

#ifdef BQS_HAVE_BSECRET
void Shell::attachSecretChannel(SecretChannel *channel)
{
    delete m_secretChannel;
    m_secretChannel = channel;
    channel->setParent(this);
    if (!m_secretPrompt) {
        // One view for the shell's life; the answers are wired to each channel, with it as context.
        m_secretPrompt = new SecretPromptView;
        m_secretPrompt->hide();
        // The session's mark (handoff 05, A8): picked once, shown in the Deskbar and on B.Secret's prompts.
        const SecretMark mark = SecretMark::random();
        m_secretPrompt->setMark(mark);
        if (m_deskbar && m_deskbar->trayWidget()) {
            m_secretMark = new SecretMarkApplet(mark);
            m_deskbar->trayWidget()->addCustomWidget(m_secretMark, TrayLayout::Anchor::TopLeft, 3);
        }
        connect(m_secretPrompt, &ShellWidget::damaged, this, [this](const QRegion &region) {
            if (m_secretPromptVisible)
                addDamage(region.translated(m_secretPromptGeometry.topLeft()) & QRegion(m_secretPromptGeometry));
        });
        connect(m_secretPrompt, &SecretPromptView::sizeChanged, this, [this] {
            if (m_secretPromptVisible)
                placeSecretPrompt();
        });
    }
    connect(m_secretPrompt, &SecretPromptView::answeredSecret, channel, [this](std::optional<QByteArray> secret) {
        const SecretChannel::Prompt prompt = m_secretPrompt->prompt();
        closeSecretPrompt();
        m_secretChannel->answerSecret(prompt, std::move(secret));
    });
    connect(m_secretPrompt, &SecretPromptView::answeredConsent, channel, [this](uint8_t consent) {
        const SecretChannel::Prompt prompt = m_secretPrompt->prompt();
        closeSecretPrompt();
        m_secretChannel->answerConsent(prompt, consent);
    });
    connect(m_secretPrompt, &SecretPromptView::answeredSsh, channel,
            [this](uint8_t consent, std::optional<QByteArray> pin) {
                const SecretChannel::Prompt prompt = m_secretPrompt->prompt();
                closeSecretPrompt();
                m_secretChannel->answerSsh(prompt, consent, std::move(pin));
            });
    connect(channel, &SecretChannel::promptReceived, this, [this](const SecretChannel::Prompt &prompt) {
        m_secretPrompt->showPrompt(prompt);
        showSecretPrompt();
    });
    connect(channel, &SecretChannel::promptWithdrawn, this, &Shell::closeSecretPrompt);
}
#endif

void Shell::showSecretPrompt()
{
#ifdef BQS_HAVE_BSECRET
    // Modal and on top: nothing else of the shell stays open under it.
    closeMenu();
    closeAudioManager();
    closeNotificationManager();
    hideToolTip();
    m_keyboardTarget = nullptr;
    m_secretPromptVisible = true;
    m_secretPrompt->show();
    placeSecretPrompt();
#endif
}

void Shell::placeSecretPrompt()
{
#ifdef BQS_HAVE_BSECRET
    const QSize size = m_secretPrompt->sizeHint();
    m_secretPrompt->resize(size);
    m_damage |= QRegion(m_secretPromptGeometry);
    m_secretPromptGeometry = QRect(QPoint(m_outputGeometry.x() + (m_outputGeometry.width() - size.width()) / 2,
                                          m_outputGeometry.y() + (m_outputGeometry.height() - size.height()) / 2),
                                   size);
    m_damage |= QRegion(m_secretPromptGeometry);
    emit damaged();
#endif
}

void Shell::closeSecretPrompt()
{
    if (!m_secretPromptVisible)
        return;
    m_secretPromptVisible = false;
    if (m_pointerLayer == m_secretPrompt) {
        m_pointerLayer = nullptr;
        m_pointerTarget = nullptr;
    }
    if (m_hoverLayer == m_secretPrompt)
        m_hoverLayer = nullptr;
#ifdef BQS_HAVE_BSECRET
    m_secretPrompt->hide();
#endif
    m_damage |= QRegion(m_secretPromptGeometry);
    emit damaged();
}

void Shell::startPolkitAgent()
{
    if (m_polkitAgent)
        return;
    const QString program = findHelperProgram(QStringLiteral("bqs-polkit-agent"));
    if (program.isEmpty()) {
        qInfo() << "bqs-polkit-agent is not installed; actions that need authorization will be refused";
        return;
    }
    // Exit 0 is "another agent of ours is already running"; 2 is "polkitd refused the
    // registration", which a restart does not change.
    HelperSupervisor::Policy policy;
    policy.finalExitCodes = {0, 2};
    m_polkitAgent = new HelperSupervisor(program, {}, m_session->environment(), policy, this);
    m_polkitAgent->start();
}

void Shell::openDisplaySettings()
{
    launchPreferences(kDisplayPreferences, tr("Displays"));
}

/*!
 * Bring a preference application's window forward, or start it.
 *
 * The executable is looked for beside B.QS first - the build tree, or the
 * installed bin directory - and on PATH after that. A second request while one
 * is starting is dropped rather than starting a second copy.
 */
void Shell::launchPreferences(const QString &desktopId, const QString &name)
{
    closeMenu();
    closeAudioManager();
    closeNotificationManager();
    hideToolTip();
    emit preferencesRequested(desktopId);
    for (wm::Window *window : m_windowManager->windowsInCreationOrder()) {
        if (window->applicationId() != desktopId)
            continue;
        if (window->isMinimized())
            m_windowManager->setMinimized(window, false);
        m_windowManager->activate(window);
        m_launches.remove(desktopId);
        return;
    }
    const auto starting = m_launches.constFind(desktopId);
    if (starting != m_launches.cend() && starting->isValid() && starting->elapsed() < 5000)
        return;

    const QString program = findHelperProgram(desktopId);
    if (program.isEmpty()) {
        qWarning().noquote() << "B.QS cannot find" << desktopId << "beside" << QCoreApplication::applicationDirPath()
                             << "or on PATH";
        return;
    }
    ApplicationEntry application;
    application.id = desktopId;
    application.name = name;
    // Exec= quoting, as the launcher parses it: the path may contain spaces.
    application.exec = QLatin1Char('"') + program + QLatin1Char('"');
    m_launches[desktopId].start();
    m_session->launch(application);
}

QColor Shell::desktopColor() const
{
    return m_desktop->options().color;
}

DesktopView *Shell::desktopView(const QRect &output)
{
    // A plain colour is cleared by the renderer; only a wallpaper is drawn.
    if (m_desktop->wallpaper().isNull())
        return nullptr;
    if (output == m_outputGeometry)
        return m_desktopView;
    return m_backdrops.value(output.topLeft());
}

void Shell::openDesktopSettings()
{
    launchPreferences(kDesktopPreferences, tr("Desktop"));
}

void Shell::openUrl(const QUrl &url)
{
    ApplicationEntry opener;
    opener.id = QStringLiteral("bqs-open");
    opener.name = tr("Open file");
    opener.exec = QStringLiteral("xdg-open %u");
    // Reuse the session's argument expansion and environment; no shell quoting.
    m_session->launch(opener, {url});
}

void Shell::showDesktop()
{
    closeMenu();
    if (!m_hiddenWindows.isEmpty()) {
        const auto windows = std::exchange(m_hiddenWindows, {});
        const auto active = m_desktopPreviousActive;
        for (const auto &window : windows) {
            if (window && m_windowManager->windowsInCreationOrder().contains(window))
                m_windowManager->setMinimized(window, false);
        }
        if (active && m_windowManager->windowsInCreationOrder().contains(active))
            m_windowManager->activate(active);
        m_desktopFocused = false;
        return;
    }
    m_desktopPreviousActive = m_windowManager->activeWindow();
    for (auto *window : m_windowManager->windowsInCreationOrder()) {
        if (!window->isMinimized())
            m_hiddenWindows.append(window);
    }
    for (const auto &window : std::as_const(m_hiddenWindows)) {
        if (window)
            m_windowManager->setMinimized(window, true);
    }
    m_desktopFocused = true;
}

void Shell::openDesktopMenu(const QPoint &position)
{
    const QList<MenuItem> items = {
        MenuItem::action(tr("Applications…"), 0),
        MenuItem::action(tr("Desktop Settings…"), 1),
        MenuItem::action(tr("Open Desktop folder"), 2),
        MenuItem::action(tr("Open Home"), 3),
        MenuItem::action(tr("Terminal"), 4),
        MenuItem::divider(),
        MenuItem::action(m_hiddenWindows.isEmpty() ? tr("Show Desktop    Super+D") : tr("Restore windows    Super+D"), 5)
    };
    openCustomMenu(items, position, [this, position](int id) {
        switch (id) {
        case 0: openMenu(position, MenuCorner::TopLeft); break;
        case 1: openDesktopSettings(); break;
        case 2:
            QDir().mkpath(m_desktop->directory());
            openUrl(QUrl::fromLocalFile(m_desktop->directory()));
            break;
        case 3: openUrl(QUrl::fromLocalFile(QDir::homePath())); break;
        case 4: {
            ApplicationEntry terminal;
            terminal.id = QStringLiteral("bqs-terminal");
            terminal.name = tr("Terminal");
            terminal.exec = QStringLiteral("x-terminal-emulator");
            m_session->launch(terminal);
            break;
        }
        case 5: showDesktop(); break;
        }
    });
}

void Shell::setX11Display(const QString &display)
{
    m_session->setX11Display(display);
}

QList<Shell::Layer> Shell::layers() const
{
    QList<Layer> result;
    if (!m_deskbarGeometry.isEmpty())
        result.append({ m_deskbar, m_deskbarGeometry });
    if (m_menuVisible)
        result.append({ m_menu, m_menuGeometry });
    if (m_audioManagerVisible)
        result.append({ m_audioManager, m_audioManagerGeometry });
    if (m_notificationManagerVisible)
        result.append({ m_notificationManager, m_notificationManagerGeometry });
    if (m_toolTipVisible)
        result.append({ m_toolTip, m_toolTipGeometry, true, false });
#ifdef BQS_HAVE_BSECRET
    if (m_secretPromptVisible)
        result.append({ m_secretPrompt, m_secretPromptGeometry });
#endif
    return result;
}

bool Shell::handlePointerPress(const QPoint &position, Qt::MouseButton button)
{
    const auto previousClickTarget = std::exchange(m_lastClickTarget, {});
    m_desktopFocused = false;
    m_pointerPosition = position;
    m_keyboardTarget = nullptr;
    hideStatusToolTip();
    QPoint local;
    ShellWidget *layer = layerAt(position, &local);

#ifdef BQS_HAVE_BSECRET
    // A B.Secret prompt is modal: a click elsewhere, or during its input guard, does nothing.
    if (m_secretPromptVisible && (layer != m_secretPrompt || !m_secretPrompt->acceptsInput()))
        return true;
#endif
    if (m_menuVisible && layer != m_menu) {
        // A click that dismisses a menu is swallowed, so it cannot also land in
        // whatever the menu was covering.
        closeMenu();
        return true;
    }
    if (m_audioManagerVisible && layer != m_audioManager) {
        closeAudioManager();
        return true;
    }
    if (m_notificationManagerVisible && layer != m_notificationManager) {
        closeNotificationManager();
        return true;
    }

    if (!layer)
        return false;

    m_pointerLayer = layer;
    QWidget *child = layer->childAt(local);
    m_pointerTarget = child ? child : static_cast<QWidget *>(layer);
    m_keyboardTarget = m_pointerTarget;
    const bool doubleClick = button == Qt::LeftButton && previousClickTarget == m_pointerTarget
        && m_lastClickButton == button && m_clickTimer.isValid()
        && m_clickTimer.elapsed() <= QApplication::doubleClickInterval()
        && (position - m_lastClickPosition).manhattanLength() <= QApplication::startDragDistance();
    if (doubleClick) {
        m_clickTimer.invalidate();
    } else {
        m_lastClickTarget = m_pointerTarget;
        m_lastClickPosition = position;
        m_lastClickButton = button;
        m_clickTimer.start();
    }
    deliverMouse(m_pointerTarget, doubleClick ? QEvent::MouseButtonDblClick : QEvent::MouseButtonPress,
                 m_pointerTarget->mapFrom(layer, local), position, button,
                 button);
    return true;
}

bool Shell::handlePointerMove(const QPoint &position)
{
    m_pointerPosition = position;
    QPoint local;
    ShellWidget *layer = layerAt(position, &local);
    setHoverLayer(layer);
    QWidget *hoverTarget = nullptr;
    if (layer) {
        QWidget *child = layer->childAt(local);
        hoverTarget = child ? child : static_cast<QWidget *>(layer);
    }
    setHoverTarget(hoverTarget);

    // If a widget has grabbed the pointer (e.g. scrollbar, button, view),
    // it MUST receive the drag move events.
    if (m_pointerTarget && m_pointerLayer) {
        const QRect layerGeom = (m_pointerLayer == m_secretPrompt) ? m_secretPromptGeometry
                              : (m_pointerLayer == m_notificationManager) ? m_notificationManagerGeometry
                              : (m_pointerLayer == m_menu) ? m_menuGeometry
                              : (m_pointerLayer == m_audioManager) ? m_audioManagerGeometry
                              : m_deskbarGeometry;
        QPoint layerLocal = position - layerGeom.topLeft();
        deliverMouse(m_pointerTarget, QEvent::MouseMove, m_pointerTarget->mapFrom(m_pointerLayer, layerLocal), position,
                     Qt::NoButton, Qt::LeftButton);
        return true;
    }

    // An open popup menu takes over a drag as soon as the pointer enters it, so the
    // BeOS press-drag-release gesture picks an item.
    if (m_menuVisible && layer == m_menu && m_menu->mode() == MenuView::Mode::Popup) {
        deliverMouse(m_menu, QEvent::MouseMove, local, position, Qt::NoButton, Qt::LeftButton);
        return true;
    }

    if (!layer)
        return false;

    QWidget *child = layer->childAt(local);
    QWidget *target = child ? child : static_cast<QWidget *>(layer);
    deliverMouse(target, QEvent::MouseMove, target->mapFrom(layer, local), position, Qt::NoButton, Qt::NoButton);
    return true;
}

bool Shell::handlePointerRelease(const QPoint &position, Qt::MouseButton button)
{
    m_pointerPosition = position;
#ifdef BQS_HAVE_BSECRET
    // Modal: a release whose press the prompt swallowed must not reach a client either.
    if (m_secretPromptVisible && !(m_pointerTarget && m_pointerLayer == m_secretPrompt))
        return true;
#endif
    // A menu is opened by the release, never by the press: a menu that appeared
    // under the pointer on press would be dismissed by its own release.
    if (m_desktopMenuPending) {
        m_desktopMenuPending = false;
        if (button == Qt::RightButton) {
            openDesktopMenu(position);
            return true;
        }
    }

    QPoint local;
    ShellWidget *layer = layerAt(position, &local);

    if (m_pointerTarget && m_pointerLayer) {
        QWidget *target = m_pointerTarget;
        ShellWidget *pointerLayer = m_pointerLayer;
        m_pointerTarget = nullptr;
        m_pointerLayer = nullptr;

        const QRect layerGeometry = (pointerLayer == m_secretPrompt) ? m_secretPromptGeometry
                                  : (pointerLayer == m_menu) ? m_menuGeometry
                                  : (pointerLayer == m_audioManager) ? m_audioManagerGeometry
                                  : (pointerLayer == m_notificationManager) ? m_notificationManagerGeometry
                                  : m_deskbarGeometry;
        deliverMouse(target, QEvent::MouseButtonRelease, target->mapFrom(pointerLayer, position - layerGeometry.topLeft()),
                     position, button, Qt::NoButton);
        return true;
    }

    if (m_menuVisible && layer == m_menu && m_menu->mode() == MenuView::Mode::Popup) {
        m_pointerTarget = nullptr;
        m_pointerLayer = nullptr;
        deliverMouse(m_menu, QEvent::MouseButtonRelease, local, position, button, Qt::NoButton);
        return true;
    }

    return layer != nullptr;
}

bool Shell::handleMouseWheel(const QPoint &angleDelta)
{
    if (m_menuVisible && m_hoverLayer == m_menu
            && m_menu->scroll(angleDelta.y(), m_pointerPosition - m_menuGeometry.topLeft()))
        return true;

    QPoint local;
    ShellWidget *layer = layerAt(m_pointerPosition, &local);
    if (layer) {
        QWidget *child = layer->childAt(local);
        QWidget *target = child ? child : static_cast<QWidget *>(layer);
        if (target) {
            const QPoint targetLocal = target->mapFrom(layer, local);
            QWheelEvent wheelEvent(targetLocal, m_pointerPosition, QPoint(), angleDelta,
                                   Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(target, &wheelEvent);
            if (wheelEvent.isAccepted())
                return true;
        }
    }

    return false;
}

bool Shell::handleDesktopPress(const QPoint &position, Qt::MouseButton button)
{
    Q_UNUSED(position);
    m_keyboardTarget = nullptr;
    m_desktopFocused = true;

    if (m_menuVisible) {
        closeMenu();
        return true;
    }
    if (m_audioManagerVisible) {
        closeAudioManager();
        return true;
    }
    if (m_notificationManagerVisible) {
        closeNotificationManager();
        return true;
    }

    // A click on the desktop focuses it, for Menu / Shift+F10.
    if (button == Qt::LeftButton)
        return true;
    if (button != Qt::RightButton)
        return false;

    m_desktopMenuPending = true;
    return true;
}

bool Shell::handleKeyPress(QKeyEvent *event)
{
#ifdef BQS_HAVE_BSECRET
    // Every key goes to an open B.Secret prompt and none to a client: the PIN is typed into B.QS.
    if (m_secretPromptVisible)
        return m_secretPrompt->handleKey(event);
#endif
    if (m_menuVisible)
        return m_menu->handleKey(event);
    if (event->key() == Qt::Key_D && event->modifiers() == Qt::MetaModifier) {
        if (!event->isAutoRepeat())
            showDesktop();
        return true;
    }
    if (m_desktopFocused && !m_audioManagerVisible && !m_notificationManagerVisible) {
        if (event->key() == Qt::Key_Menu || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
            openDesktopMenu(m_outputGeometry.topLeft() + QPoint(20, 20));
            return true;
        }
    }
    if (event->key() == Qt::Key_Menu
        || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier)) {
        // Only a Deskbar row that received input owns this shortcut; client
        // windows must keep their own Menu / Shift+F10 context-menu handling.
        auto *target = qobject_cast<RunningAppWidget *>(m_keyboardTarget.data());
        if (target) {
            const QPoint anchor = m_deskbarGeometry.topLeft() + target->mapTo(m_deskbar, QPoint());
            openRunningApplicationMenu(target->applicationId(), anchor);
            return true;
        }
    }
    if (m_audioManagerVisible) {
        if (event->key() == Qt::Key_Escape) {
            closeAudioManager();
            return true;
        }
    }
    if (m_notificationManagerVisible) {
        if (event->key() == Qt::Key_Escape) {
            closeNotificationManager();
            return true;
        }
    }

    // Clicking the desktop owns keyboard input until another client/layer is
    // activated; ordinary typing must not reach the previously active client.
    return m_desktopFocused;
}

bool Shell::handleKeyRelease(QKeyEvent *event)
{
    // The shell's layers act on presses; the release of a key it consumed is
    // only kept from the client that never saw the press.
    Q_UNUSED(event);
    return false;
}

void Shell::cycleWindows(bool reverse)
{
    if (!m_windowManager->cycleWindows(reverse))
        return;

    closeMenu();
    closeAudioManager();
    closeNotificationManager();
    hideToolTip();
    m_desktopFocused = false;
    m_keyboardTarget = nullptr;
}

bool Shell::isPointerGrabbed() const
{
    return !m_pointerTarget.isNull();
}

QRegion Shell::takeDamage()
{
    QRegion result = m_damage;
    m_damage = QRegion();
    return result;
}

void Shell::addDamage(const QRegion &region)
{
    m_damage |= region;
    emit damaged();
}

bool Shell::coversPoint(const QPoint &position) const
{
    return layerAt(position, nullptr) != nullptr;
}

Qt::CursorShape Shell::cursorShape(const QPoint &position) const
{
    if (m_pointerTarget)
        return m_pointerTarget->cursor().shape();

    QPoint local;
    ShellWidget *layer = layerAt(position, &local);
    if (!layer)
        return Qt::ArrowCursor;

    QWidget *child = layer->childAt(local);
    QWidget *target = child ? child : static_cast<QWidget *>(layer);
    return target ? target->cursor().shape() : Qt::ArrowCursor;
}

void Shell::relayout()
{
    if (m_outputSize.isEmpty())
        return;
    m_desktopView->resize(m_outputSize);
    // Prepare output backdrops during layout so rendering only reads caches.
    if (m_displayManager) {
        for (const auto &output : m_displayManager->configurations()) {
            if (!output.enabled || output.geometry() == m_outputGeometry)
                continue;
            auto *&view = m_backdrops[output.position];
            if (!view) {
                view = new DesktopView(m_desktop);
                connect(this, &QObject::destroyed, view, &QObject::deleteLater);
                view->show();
            }
            view->resize(output.geometry().size());
        }
    }

    const QRect previousDeskbar = m_deskbarGeometry;
    const int width = qMin(m_deskbar->preferredWidth(), m_outputSize.width());
    const int height = qMin(m_deskbar->preferredSize().height(), m_outputSize.height());
    m_deskbarGeometry = QRect(m_outputGeometry.right() + 1 - width, m_outputGeometry.top(), width, height);
    m_deskbar->resize(m_deskbarGeometry.size());
    if (previousDeskbar != m_deskbarGeometry)
        m_damage |= QRegion(previousDeskbar) | QRegion(m_deskbarGeometry);

    // The Deskbar floats above the window stack, so a zoomed window stops at its
    // edge instead of disappearing underneath it.
    m_windowManager->setAvailableFrameRect(
            QRect(m_outputGeometry.topLeft(), QSize(m_outputSize.width() - m_deskbarGeometry.width(), m_outputSize.height())));

    if (m_menuVisible) {
        if (!m_runningApplicationMenuId.isEmpty())
            openRunningApplicationMenu(m_runningApplicationMenuId, m_menuAnchor);
        else
            positionMenu();
    }

    emit damaged();
}

const ApplicationEntry *Shell::findApplication(const QString &applicationId) const
{
    ApplicationRegistry *registry = m_session->applicationRegistry();
    if (const ApplicationEntry *entry = registry->findById(applicationId))
        return entry;
    if (!applicationId.endsWith(QLatin1String(".desktop"))) {
        if (const ApplicationEntry *entry = registry->findById(applicationId + QStringLiteral(".desktop")))
            return entry;
    }
    for (const ApplicationEntry &entry : registry->applications()) {
        if (entry.id.compare(applicationId, Qt::CaseInsensitive) == 0
            || entry.id.compare(applicationId + QStringLiteral(".desktop"), Qt::CaseInsensitive) == 0) {
            return &entry;
        }
    }
    return nullptr;
}

Shell::KnownApplication Shell::knownApplication(const QString &applicationId) const
{
    QString bare = applicationId;
    if (bare.endsWith(QLatin1String(".desktop")))
        bare.chop(8);
    // Ours, whether or not their .desktop files are installed.
    if (bare == kDesktopPreferences)
        return { bare, tr("Desktop"), themedIcon({QStringLiteral("preferences-desktop-wallpaper")}), true };
    if (bare == kDisplayPreferences) {
        return { bare, tr("Displays"), themedIcon({QStringLiteral("preferences-desktop-display")}),
                 m_displayManager != nullptr };
    }
    if (const ApplicationEntry *entry = findApplication(applicationId))
        return { entry->id, entry->name, applicationIcon(entry->icon), true };
    return { applicationId, {}, {}, false };
}

void Shell::syncWindowList()
{
    QList<RunningAppsArea::Application> applications;
    QHash<QString, qsizetype> indexById;
    m_runningApplications.clear();

    // Pins first, in the order they were pinned, running or not. A pin whose
    // application is not installed (any more) stays saved and hidden.
    for (const QString &id : std::as_const(m_pinned)) {
        const KnownApplication pinned = knownApplication(id);
        if (!pinned.launchable || indexById.contains(pinned.key))
            continue;
        indexById.insert(pinned.key, applications.size());
        applications.append({ pinned.key, pinned.name, pinned.icon, 0, false });
    }

    for (wm::Window *window : m_windowManager->windowsInCreationOrder()) {
        const bool active = window == m_windowManager->activeWindow();
        KnownApplication known;
        if (window->applicationId().isEmpty())
            known.key = QStringLiteral("window:%1").arg(quintptr(window), 0, 16);
        else
            known = knownApplication(window->applicationId());
        m_runningApplications[known.key].append(window);
        m_launches.remove(known.key);

        const auto found = indexById.constFind(known.key);
        if (found != indexById.cend()) {
            RunningAppsArea::Application &application = applications[*found];
            ++application.windowCount;
            application.active |= active;
            continue;
        }

        QString name = known.name.isEmpty() ? window->title() : known.name;
        if (name.isEmpty())
            name = known.key.startsWith(QLatin1String("window:")) ? QStringLiteral("Untitled") : known.key;
        indexById.insert(known.key, applications.size());
        applications.append({ known.key, name, known.icon, 1, active });
    }

    m_deskbar->setApplications(applications);
    relayout();
}

void Shell::setPinned(const QString &id, bool pinned)
{
    if (id.isEmpty() || m_pinned.contains(id) == pinned)
        return;
    if (pinned)
        m_pinned.append(id);
    else
        m_pinned.removeAll(id);
    settings::DeskbarSettings stored;
    stored.pinned = m_pinned;
    if (!stored.save())
        qWarning().noquote() << "B.QS could not save the Deskbar's pins to" << settings::DeskbarSettings::defaultFile();
    syncWindowList();
}

void Shell::launchPinned(const QString &key)
{
    if (key == kDesktopPreferences) {
        openDesktopSettings();
        return;
    }
    if (key == kDisplayPreferences) {
        if (m_displayManager)
            openDisplaySettings();
        return;
    }
    const ApplicationEntry *entry = findApplication(key);
    if (!entry)
        return;
    // Its first window ends the wait (syncWindowList); an application that
    // never maps one may be started again after a while.
    const auto starting = m_launches.constFind(key);
    if (starting != m_launches.cend() && starting->isValid() && starting->elapsed() < 5000)
        return;
    m_launches[key].start();
    emit pinnedApplicationLaunched(key);
    m_session->launch(*entry);
}

void Shell::openLauncherItemMenu(int itemId, const QPoint &anchor)
{
    if (!m_menuVisible || m_menu->mode() != MenuView::Mode::Launcher)
        return;
    QString key;
    if (itemId == kDesktopItemId) {
        key = kDesktopPreferences;
    } else if (itemId == kDisplaysItemId) {
        key = kDisplayPreferences;
    } else if (itemId >= 0 && itemId < m_session->applications().size()) {
        key = m_session->applications().at(itemId).id;
    }
    if (key.isEmpty())
        return;

    const bool pinned = m_pinned.contains(key);
    QList<MenuItem> items = {
        MenuItem::action(tr("Open"), kOpenItemId),
        MenuItem::divider(),
        MenuItem::action(pinned ? tr("Unpin from Deskbar") : tr("Pin to Deskbar"), kPinItemId),
    };
    openCustomMenu(items, anchor, [this, key, pinned](int id) {
        if (id == kOpenItemId) {
            // As a click in the launcher: a new copy, even when one is running.
            if (key == kDesktopPreferences)
                openDesktopSettings();
            else if (key == kDisplayPreferences)
                openDisplaySettings();
            else if (const ApplicationEntry *entry = findApplication(key))
                m_session->launch(*entry);
        } else if (id == kPinItemId) {
            setPinned(key, !pinned);
        }
    });
}

void Shell::openRunningApplicationMenu(QString applicationId, const QPoint &anchor)
{
    QList<QPointer<wm::Window>> windows;
    QList<MenuItem> items;
    bool hasVisible = false;
    bool hasHidden = false;
    for (const QPointer<wm::Window> &window : m_runningApplications.value(applicationId)) {
        if (!window)
            continue;
        const bool hidden = window->isMinimized();
        QString title = window->title();
        if (title.isEmpty())
            title = tr("Untitled window");
        items.append(MenuItem::action(hidden ? tr("Show %1").arg(title) : tr("Hide %1").arg(title),
                                      windows.size()));
        windows.append(window);
        hasVisible |= !hidden;
        hasHidden |= hidden;
    }
    const bool pinned = m_pinned.contains(applicationId);
    const bool pinnable = pinned || knownApplication(applicationId).launchable;
    const QString pinLabel = pinned ? tr("Unpin from Deskbar") : tr("Pin to Deskbar");
    if (windows.isEmpty()) {
        if (!pinned) {
            closeMenu();
            return;
        }
        // A pin with nothing running: start it, or let it go.
        items = { MenuItem::action(tr("Open"), kOpenItemId), MenuItem::divider(),
                  MenuItem::action(pinLabel, kPinItemId) };
        openCustomMenu(items, anchor, [this, applicationId](int id) {
            if (id == kOpenItemId)
                launchPinned(applicationId);
            else if (id == kPinItemId)
                setPinned(applicationId, false);
        });
        m_runningApplicationMenuId = applicationId;
        return;
    }

    items.append(MenuItem::divider());
    items.append(MenuItem::action(tr("Show all windows"), kShowAllWindowsItemId, hasHidden));
    items.append(MenuItem::action(tr("Hide all windows"), kHideAllWindowsItemId, hasVisible));
    items.append(MenuItem::divider());
    if (pinnable)
        items.append(MenuItem::action(pinLabel, kPinItemId));
    items.append(MenuItem::action(tr("Close app"), kCloseApplicationItemId));

    openCustomMenu(items, anchor, [this, windows, applicationId, pinned](int id) {
        if (id == kPinItemId) {
            setPinned(applicationId, !pinned);
            return;
        }
        // Window changes can reenter the shell; the menu owns guarded snapshots.
        const auto managed = [this](const QPointer<wm::Window> &window) {
            return window && m_windowManager->windowsInCreationOrder().contains(window);
        };
        if (id >= 0 && id < windows.size()) {
            const QPointer<wm::Window> &window = windows.at(id);
            if (managed(window))
                m_windowManager->setMinimized(window, !window->isMinimized());
        } else if (id == kShowAllWindowsItemId || id == kHideAllWindowsItemId) {
            for (const QPointer<wm::Window> &window : windows) {
                if (managed(window))
                    m_windowManager->setMinimized(window, id == kHideAllWindowsItemId);
            }
        } else if (id == kCloseApplicationItemId) {
            // Close dialogs before their parents, through the normal client protocol.
            for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
                if (managed(*it))
                    (*it)->sendClose();
            }
        }
    });
    m_runningApplicationMenuId = applicationId;
}

void Shell::openMenu(const QPoint &anchor, MenuCorner corner)
{
    m_activeDBusMenu = nullptr;
    m_customMenuHandler = nullptr;
    m_runningApplicationMenuId.clear();
    showMenuItems(m_menuItems, anchor, corner, true);
}

void Shell::prepareLauncher()
{
    if (m_launcherPrepared && m_menu->mode() == MenuView::Mode::Launcher)
        return;
    m_menu->setMenuCategories(m_session->desktopMenu().categories());
    m_menu->setLauncherItems(m_menuItems);
    m_menu->resize(m_menu->preferredSize());
    m_launcherPrepared = true;
}

void Shell::openStatusMenu(StatusNotifierItemProxy *item, const QPoint &anchor)
{
    m_customMenuHandler = nullptr;
    m_runningApplicationMenuId.clear();
    if (!item)
        return;
    DBusMenuModel *model = item->menuModel();
    if (!model) {
        item->contextMenu(anchor);
        return;
    }

    m_activeDBusMenu = model;
    m_statusMenuAnchor = anchor;
    connect(model, &DBusMenuModel::layoutChanged, this, &Shell::showStatusMenu, Qt::UniqueConnection);
    model->aboutToShow();
    if (!model->actions().isEmpty())
        showStatusMenu();
}

void Shell::showStatusMenu()
{
    if (!m_activeDBusMenu)
        return;
    QList<MenuItem> items;
    for (const DBusMenuModel::Action &action : m_activeDBusMenu->actions()) {
        if (action.separator)
            items.append(MenuItem::divider());
        else
            items.append(MenuItem::action(action.label, action.id, action.enabled, action.checked, action.depth,
                                          QIcon::fromTheme(action.iconName)));
    }
    if (items.isEmpty())
        return;
    showMenuItems(items, m_statusMenuAnchor, MenuCorner::TopRight, false);
}

void Shell::showMenuItems(const QList<MenuItem> &items, const QPoint &anchor, MenuCorner corner, bool applicationMenu)
{
    hideStatusToolTip();
    if (m_audioManagerVisible)
        closeAudioManager();
    if (m_notificationManagerVisible)
        closeNotificationManager();
    if (applicationMenu)
        prepareLauncher();
    else
        m_menu->setItems(items);

    m_menuAnchor = anchor;
    m_menuCorner = corner;
    m_menuVisible = true;
    m_menu->clearHighlight();
    m_deskbar->setMenuOpen(applicationMenu);
    positionMenu();
}

void Shell::positionMenu()
{
    const QRect screen = m_windowManager->outputGeometryAt(m_menuAnchor);
    const QSize preferred = m_menu->preferredSize();
    const QSize size = m_menu->mode() == MenuView::Mode::Popup ? preferred.boundedTo(screen.size()) : preferred.boundedTo(screen.size());
    m_menu->resize(size);

    QPoint topLeft = m_menuAnchor;
    if (m_menuCorner == MenuCorner::TopRight || topLeft.x() + size.width() > (screen.right() + 1))
        topLeft.setX(m_menuAnchor.x() - size.width());
    topLeft.setX(qBound(screen.left(), topLeft.x(), qMax(screen.left(), screen.right() + 1 - size.width())));
    topLeft.setY(qBound(screen.top(), topLeft.y(), qMax(screen.top(), screen.bottom() + 1 - size.height())));

    m_damage |= QRegion(m_menuGeometry);
    m_menuGeometry = QRect(topLeft, size);
    m_damage |= QRegion(m_menuGeometry);
    emit damaged();
}

void Shell::openCustomMenu(const QList<MenuItem> &items, const QPoint &anchor, std::function<void(int)> onTriggered)
{
    m_activeDBusMenu = nullptr;
    m_runningApplicationMenuId.clear();
    m_customMenuHandler = std::move(onTriggered);
    showMenuItems(items, anchor, MenuCorner::TopRight, false);
}

void Shell::showToolTip(const QIcon &icon, const QString &title, const QString &subTitle, const QPoint &anchor)
{
    const QRect screen = m_windowManager->outputGeometryAt(anchor);
    if (m_menuVisible)
        return;
    m_toolTip->setContent(icon, title, subTitle);
    const QSize size = m_toolTip->preferredSize();
    QPoint topLeft = anchor + QPoint(12, 18);
    if (topLeft.x() + size.width() > screen.right() + 1)
        topLeft.setX(anchor.x() - size.width() - 8);
    topLeft.setX(qBound(screen.left(), topLeft.x(), qMax(screen.left(), screen.right() + 1 - size.width())));
    topLeft.setY(qBound(screen.top(), topLeft.y(), qMax(screen.top(), screen.bottom() + 1 - size.height())));
    const QRect geometry(topLeft, size);
    if (m_toolTipVisible && geometry == m_toolTipGeometry)
        return;
    m_damage |= QRegion(m_toolTipGeometry);
    m_toolTipGeometry = geometry;
    m_toolTip->resize(size);
    m_toolTipVisible = true;
    m_toolTip->show();
    m_damage |= QRegion(m_toolTipGeometry);
    emit damaged();
}

void Shell::hideToolTip()
{
    if (!m_toolTipVisible)
        return;
    m_toolTipVisible = false;
    m_toolTip->hide();
    m_damage |= QRegion(m_toolTipGeometry);
    emit damaged();
}

void Shell::showStatusToolTip(StatusNotifierItemProxy *item, const QPoint &anchor)
{
    if (!item)
        return;
    showToolTip(item->toolTipIcon(), item->toolTipTitle(), item->toolTipSubTitle(), anchor);
}

void Shell::hideStatusToolTip()
{
    hideToolTip();
}

void Shell::closeMenu()
{
    if (!m_menuVisible)
        return;

    m_menuVisible = false;
    m_desktopMenuPending = false;
    m_customMenuHandler = nullptr;
    m_runningApplicationMenuId.clear();
    m_damage |= QRegion(m_menuGeometry);
    m_menu->clearHighlight();
    m_menu->resetLauncherSearch();
    m_deskbar->setMenuOpen(false);
    m_activeDBusMenu = nullptr;
    if (m_pointerLayer == m_menu) {
        m_pointerLayer = nullptr;
        m_pointerTarget = nullptr;
    }
    if (m_hoverLayer == m_menu)
        m_hoverLayer = nullptr;
    emit damaged();
}

void Shell::openAudioManager(const QPoint &anchor)
{
    if (m_menuVisible)
        closeMenu();
    if (m_notificationManagerVisible)
        closeNotificationManager();
    hideToolTip();

    const QSize size = m_audioManager->sizeHint();
    m_audioManager->resize(size);

    int x = m_deskbarGeometry.left() - size.width() - 2;
    int y = anchor.y();
    x = qBound(m_outputGeometry.left(), x, qMax(m_outputGeometry.left(), m_outputGeometry.right() + 1 - size.width()));
    y = qBound(m_outputGeometry.top(), y, qMax(m_outputGeometry.top(), m_outputGeometry.bottom() + 1 - size.height()));

    m_damage |= QRegion(m_audioManagerGeometry);
    m_audioManagerGeometry = QRect(QPoint(x, y), size);
    m_audioManagerVisible = true;
    m_audioManager->show();
    m_audioManager->refresh();
    m_damage |= QRegion(m_audioManagerGeometry);
    emit damaged();
}

void Shell::closeAudioManager()
{
    if (!m_audioManagerVisible)
        return;

    m_audioManagerVisible = false;
    m_audioManager->hide();
    m_damage |= QRegion(m_audioManagerGeometry);
    if (m_pointerLayer == m_audioManager) {
        m_pointerLayer = nullptr;
        m_pointerTarget = nullptr;
    }
    if (m_hoverLayer == m_audioManager)
        m_hoverLayer = nullptr;
    emit damaged();
}

void Shell::toggleAudioManager(const QPoint &anchor)
{
    if (m_audioManagerVisible)
        closeAudioManager();
    else
        openAudioManager(anchor);
}

void Shell::openNotificationManager(const QPoint &anchor)
{
    if (m_menuVisible)
        closeMenu();
    if (m_audioManagerVisible)
        closeAudioManager();
    hideToolTip();

    const QSize size = m_notificationManager->sizeHint();
    m_notificationManager->resize(size);

    int x = m_deskbarGeometry.left() - size.width() - 2;
    int y = anchor.y();
    x = qBound(m_outputGeometry.left(), x, qMax(m_outputGeometry.left(), m_outputGeometry.right() + 1 - size.width()));
    y = qBound(m_outputGeometry.top(), y, qMax(m_outputGeometry.top(), m_outputGeometry.bottom() + 1 - size.height()));

    m_damage |= QRegion(m_notificationManagerGeometry);
    m_notificationManagerGeometry = QRect(QPoint(x, y), size);
    m_notificationManagerVisible = true;
    m_notificationManager->show();
    m_notificationManager->refresh();
    m_damage |= QRegion(m_notificationManagerGeometry);
    emit damaged();
}

void Shell::closeNotificationManager()
{
    if (!m_notificationManagerVisible)
        return;

    m_notificationManagerVisible = false;
    m_notificationManager->hide();
    m_damage |= QRegion(m_notificationManagerGeometry);
    if (m_pointerLayer == m_notificationManager) {
        m_pointerLayer = nullptr;
        m_pointerTarget = nullptr;
    }
    if (m_hoverLayer == m_notificationManager)
        m_hoverLayer = nullptr;
    emit damaged();
}

void Shell::toggleNotificationManager(const QPoint &anchor)
{
    if (m_notificationManagerVisible)
        closeNotificationManager();
    else
        openNotificationManager(anchor);
}

void Shell::activateMenuItem(int id)
{
    QPointer<DBusMenuModel> dbusMenu = m_activeDBusMenu;
    auto customHandler = std::move(m_customMenuHandler);
    m_customMenuHandler = nullptr;
    closeMenu();

    if (customHandler) {
        customHandler(id);
        return;
    }

    if (dbusMenu) {
        dbusMenu->trigger(id);
        return;
    }

    if (id == kDisplaysItemId) {
        openDisplaySettings();
        return;
    }
    if (id == kDesktopItemId) {
        openDesktopSettings();
        return;
    }

    if (id == kQuitItemId) {
        emit quitRequested();
        return;
    }

    const QList<ApplicationEntry> &applications = m_session->applications();
    if (id >= 0 && id < applications.size())
        m_session->launch(applications.at(id));
}

ShellWidget *Shell::layerAt(const QPoint &position, QPoint *layerLocal) const
{
    const QList<Layer> stack = layers();
    for (auto it = stack.crbegin(); it != stack.crend(); ++it) {
        if (!it->acceptsInput)
            continue;
        if (!it->geometry.contains(position))
            continue;
        if (layerLocal)
            *layerLocal = position - it->geometry.topLeft();
        return it->widget;
    }
    return nullptr;
}

void Shell::deliverMouse(QWidget *target, QEvent::Type type, const QPoint &local, const QPoint &global,
                         Qt::MouseButton button, Qt::MouseButtons buttons)
{
    if (!target)
        return;

    QMouseEvent event(type, QPointF(local), QPointF(local), QPointF(global), button, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &event);
}

void Shell::setHoverLayer(ShellWidget *layer)
{
    if (m_hoverLayer == layer)
        return;

    if (m_hoverLayer) {
        setHoverTarget(nullptr);
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(m_hoverLayer, &leave);
    }
    m_hoverLayer = layer;
    if (m_hoverLayer) {
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(m_hoverLayer, &enter);
    }
}

void Shell::setHoverTarget(QWidget *target)
{
    if (m_hoverTarget == target)
        return;
    if (m_hoverTarget) {
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(m_hoverTarget, &leave);
    }
    m_hoverTarget = target;
    if (m_hoverTarget) {
        QEvent enter(QEvent::Enter);
        QCoreApplication::sendEvent(m_hoverTarget, &enter);
    }
}

void Shell::reloadMenu()
{
    m_launcherPrepared = false;
    m_menuItems.clear();
    // The preference applications are named for what they set; the keywords
    // find them by the details.
    const KnownApplication desktop = knownApplication(kDesktopPreferences);
    m_menuItems.append(MenuItem::launcher(desktop.name, tr("Desktop color, wallpaper and icon theme"),
                                         kDesktopItemId, {QStringLiteral("Settings")},
                                         {tr("desktop"), tr("wallpaper"), tr("background"), tr("icons"), tr("theme")},
                                         desktop.icon));
    if (const KnownApplication displays = knownApplication(kDisplayPreferences); displays.launchable)
        m_menuItems.append(MenuItem::launcher(displays.name, tr("Resolution, refresh rate, layout and UI scale"),
                                             kDisplaysItemId, {QStringLiteral("Settings")},
                                             {tr("display"), tr("displays"), tr("monitor"), tr("resolution"), tr("dpi")},
                                             displays.icon));
    const QList<ApplicationEntry> &applications = m_session->applications();
    for (int index = 0; index < applications.size(); ++index) {
        const ApplicationEntry &application = applications.at(index);
        const QString description = application.comment.isEmpty() ? application.genericName : application.comment;
        m_menuItems.append(MenuItem::launcher(application.name, description, index, application.categories,
                                              application.keywords, applicationIcon(application.icon),
                                              application.id));
    }
}

} // namespace bqs::shell
