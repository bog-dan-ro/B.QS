# B.QS Application Discovery

This document defines how B.QS discovers desktop applications for the Deskbar, launcher, search, favorites, and related shell UI.

The scope is intentionally limited to **application discovery**.

B.QS does **not** discover packages, query package managers, use AppStream, or maintain a software catalog.

---

## Core rule

The source of truth for installed desktop applications is:

```text
XDG application directories
        +
*.desktop files
```

B.QS must not build its application list by scanning:

```text
/usr/bin
/usr/local/bin
PATH
dpkg/rpm/pacman databases
Flatpak package databases
AppStream metadata
```

Package managers are responsible for installing applications and their desktop entries.

B.QS only consumes the resulting desktop entries.

---

# Application directories

B.QS must follow the XDG Base Directory rules.

Applications are discovered below:

```text
$XDG_DATA_HOME/applications
$XDG_DATA_DIRS/applications
```

Typical defaults are:

```text
~/.local/share/applications
/usr/local/share/applications
/usr/share/applications
```

The session may expose additional XDG data directories.

For example, Flatpak normally exports desktop files through paths such as:

```text
~/.local/share/flatpak/exports/share/applications
/var/lib/flatpak/exports/share/applications
```

These should be discovered through the session's `XDG_DATA_DIRS`.

B.QS should therefore avoid special-case Flatpak discovery.

If a Flatpak application exports a valid `.desktop` file into the XDG data path, it is simply another application entry.

---

# Session environment

The B.QS session should define:

```text
XDG_CURRENT_DESKTOP=BQS
```

This is used when evaluating desktop-entry visibility rules such as:

```ini
OnlyShowIn=BQS;
NotShowIn=BQS;
```

B.QS should preserve or construct a correct `XDG_DATA_DIRS` for applications launched inside the session.

---

# Application registry

Application discovery should be implemented as a shell-level service:

```text
ApplicationRegistry
        │
        ├── discover XDG application directories
        ├── scan *.desktop files
        ├── resolve desktop-file IDs and overrides
        ├── parse application metadata
        ├── apply visibility rules
        ├── maintain an in-memory index
        └── notify shell UI when the index changes
```

Consumers may include:

```text
Deskbar
launcher
application search
favorites
Open With
```

The compositor, renderer, and window manager should not contain application-discovery policy.

Suggested source layout:

```text
shell/
├── applications/
│   ├── ApplicationRegistry.h
│   ├── ApplicationRegistry.cpp
│   ├── DesktopEntry.h
│   ├── DesktopEntry.cpp
│   ├── ApplicationLauncher.h
│   └── ApplicationLauncher.cpp
│
├── deskbar/
└── launcher/
```

---

# Desktop file IDs and precedence

Applications must be indexed by their desktop-file ID rather than only by their visible name.

Examples:

```text
org.kde.konsole.desktop
firefox.desktop
org.gnome.Nautilus.desktop
```

XDG directory precedence must be respected.

A desktop entry in a higher-priority XDG data directory overrides an entry with the same desktop-file ID in a lower-priority directory.

Conceptually:

```text
~/.local/share/applications
        ↓ higher priority

/usr/local/share/applications

/usr/share/applications
        ↓ lower priority
```

The exact order must follow:

```text
XDG_DATA_HOME
then each entry in XDG_DATA_DIRS, in order
```

This allows a user-local desktop entry to override or hide a system-provided one.

---

# Required desktop-entry fields

B.QS should support at least the following fields from `[Desktop Entry]`.

## Identity and presentation

```ini
Type=
Name=
GenericName=
Comment=
Icon=
```

Localized variants must be supported where applicable:

```ini
Name[ro]=
GenericName[ro]=
Comment[ro]=
```

B.QS should select the best available localization for the current locale.

---

## Launching

```ini
Exec=
TryExec=
Terminal=
Path=
DBusActivatable=
```

`Type=Application` is the relevant type for application discovery.

Entries of unrelated types should not appear as launchable applications.

---

## Visibility

```ini
Hidden=
NoDisplay=
OnlyShowIn=
NotShowIn=
```

Recommended behavior:

```text
Hidden=true
    suppress the desktop-file ID entirely,
    including lower-priority copies

NoDisplay=true
    keep the entry available internally,
    but do not show it in normal launcher/Deskbar listings

OnlyShowIn=
    show only if BQS matches

NotShowIn=
    hide if BQS matches
```

`TryExec=` should be honored.

If the referenced executable is unavailable, the application should not be shown as launchable.

---

## Search and classification

```ini
Categories=
Keywords=
MimeType=
```

These are useful for:

```text
launcher grouping
application search
Open With
future category menus
```

`Categories=` should not be treated as the unique identity of an application.

---

## Desktop actions

B.QS should eventually support:

```ini
Actions=
```

and matching action groups such as:

```ini
[Desktop Action NewWindow]
Name=New Window
Exec=...
```

These can later be exposed from context menus in the Deskbar or launcher.

They are not required for the first minimal implementation.

---

# Internal representation

A minimal internal representation may look like:

```cpp
struct ApplicationEntry
{
    QString id;
    QString desktopFile;

    QString name;
    QString genericName;
    QString comment;

    QString icon;
    QString exec;
    QString tryExec;
    QString workingDirectory;

    QStringList categories;
    QStringList keywords;
    QStringList mimeTypes;

    bool terminal = false;
    bool noDisplay = false;
    bool dbusActivatable = false;
};
```

Additional state may be retained internally for:

```text
Hidden
OnlyShowIn
NotShowIn
desktop actions
localization data
source directory priority
```

---

# Registry API

A minimal API could be:

```cpp
class ApplicationRegistry : public QObject
{
    Q_OBJECT

public:
    void reload();

    const QList<ApplicationEntry> &applications() const;

    const ApplicationEntry *
    findById(QStringView desktopId) const;

signals:
    void applicationsChanged();

private:
    QList<ApplicationEntry> m_apps;
};
```

The implementation may internally use:

```text
QHash<QString, ApplicationEntry>
```

for desktop-file-ID lookup and expose a sorted list to the UI.

---

# Directory discovery

Qt may be used to obtain standard application locations:

```cpp
QStandardPaths::standardLocations(
    QStandardPaths::ApplicationsLocation);
```

However, B.QS should keep the XDG precedence rules explicit and testable.

A reasonable implementation strategy is:

```text
1. determine XDG_DATA_HOME
2. determine XDG_DATA_DIRS
3. append "/applications"
4. scan directories in precedence order
5. derive desktop-file IDs
6. resolve overrides
7. parse surviving entries
8. apply visibility rules
9. build the registry
```

Nested subdirectories inside `applications/` must be handled according to desktop-file-ID rules rather than assuming that every desktop entry lives directly at the directory root.

---

# Change detection

B.QS should not rescan the complete application database every time the Deskbar opens.

The registry should be kept in memory.

Initially, change detection can use:

```text
QFileSystemWatcher
```

on the relevant XDG application directories.

When desktop entries are added, removed, or changed:

```text
filesystem change
      │
      ▼
ApplicationRegistry refresh
      │
      ▼
applicationsChanged()
      │
      ▼
Deskbar / launcher refresh
```

A full cache/database comparable to KDE's KSycoca is not required initially.

If profiling later shows that startup or rescanning is too expensive, B.QS may add a persistent cache without changing the public registry API.

---

# Launching applications

Application discovery and application launching should remain separate responsibilities.

```text
ApplicationRegistry
        │
        ▼
ApplicationEntry
        │
        ▼
ApplicationLauncher
        │
        ▼
process / D-Bus activation
```

The registry describes applications.

The launcher decides how to start them.

---

# Exec parsing

`Exec=` must not be passed directly through a shell.

Do not implement launching as:

```cpp
QProcess::startDetached(
    "/bin/sh",
    {"-c", entry.exec});
```

Desktop-entry command lines have their own quoting and field-code rules.

B.QS should parse `Exec=` according to the Desktop Entry specification and then invoke the program directly.

Relevant field codes include:

```text
%f    one file
%F    multiple files
%u    one URL
%U    multiple URLs
%i    icon
%c    application name
%k    desktop-file path
%%    literal %
```

The final launch should conceptually become:

```cpp
QProcess::startDetached(program, arguments);
```

This also works naturally for Flatpak-exported desktop entries because their exported `Exec=` already contains the correct Flatpak invocation.

---

# Icons

The `Icon=` field should be treated as an icon name or path according to the desktop-entry rules.

For icon names, B.QS should use the standard icon-theme lookup mechanism rather than assuming a fixed filesystem path.

Conceptually:

```text
desktop entry
    Icon=org.example.App
            │
            ▼
      icon theme lookup
            │
            ▼
       application icon
```

This keeps native, locally installed, and Flatpak-exported applications on the same path.

---

# Sorting and presentation

The registry should expose application metadata, not hard-code a particular Deskbar layout.

A basic launcher can sort visible applications by localized `Name`.

Future presentation may use:

```text
Categories
favorites
recently launched applications
search score
custom B.QS menu structure
```

These are shell presentation policies and should not affect application discovery itself.

---

# Minimal first implementation

The first version needs only:

```text
XDG directory discovery
.desktop scanning
desktop-file-ID precedence
Type=Application
localized Name
Icon
Exec
TryExec
Hidden
NoDisplay
OnlyShowIn
NotShowIn
Categories
Keywords
Terminal
in-memory registry
QFileSystemWatcher refresh
safe Exec parsing
```

Not required initially:

```text
package discovery
AppStream
software installation
package updates
package-manager integration
persistent KSycoca-like database
complex menu specification implementation
desktop actions
D-Bus activation
recent applications
usage statistics
```

---

# Design principle

The B.QS application list represents:

> **applications exposed to the desktop session**

not:

> **packages installed on the operating system**

Therefore the canonical discovery pipeline is:

```text
package / local install / Flatpak
              │
              ▼
       exports *.desktop
              │
              ▼
        XDG data paths
              │
              ▼
    ApplicationRegistry
              │
              ▼
      B.QS shell UI
```

This keeps B.QS independent of the Linux distribution, package manager, and application installation technology.
