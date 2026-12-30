// Every Qt test runs inside this box. It must never touch the real desktop: no
// real clipboard, keys, speech server, session bus or user files.
//  - PATH holds ONLY fake tools, so a real ydotool or wl-copy cannot be found.
//  - HOME and the XDG directories are temporary.
//  - The platform is offscreen and the session bus address points nowhere.
// Call Sandbox::instance() before creating the application object.
#pragma once
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QString>
#include <QTemporaryDir>

class Sandbox {
public:
    static Sandbox &instance() { static Sandbox s; return s; }
    QString root() const { return m_dir.path(); }
    QString tools() const { return root() + "/bin"; }
    QString path(const QString &name) const { return root() + '/' + name; }

    // Log files: copy.log (one line per wl-copy call), keys.log (one line per
    // ydotool call), argv.log (every argument any tool received).
    void installTools() {
        const QString t = root();
        tool("wl-copy", "printf '%s\\n' \"wl-copy $*\" >> '" + t + "/argv.log'\n"
             "[ -f '" + t + "/copy.fail' ] && exit 1\n"
             "/bin/cat > '" + t + "/selection'\n"
             "printf 'copy\\n' >> '" + t + "/copy.log'\n");
        tool("wl-paste", "printf '%s\\n' \"wl-paste $*\" >> '" + t + "/argv.log'\n"
             "if [ -f '" + t + "/paste.newline' ]; then /bin/cat '" + t + "/selection'; echo; "
             "elif [ -f '" + t + "/paste.stale' ]; then printf 'someone else'; else /bin/cat '" + t + "/selection'; fi\n");
        tool("ydotool", "printf '%s\\n' \"ydotool $*\" >> '" + t + "/argv.log'\n"
             "printf '%s\\n' \"$*\" >> '" + t + "/keys.log'\n"
             "/bin/cp '" + t + "/selection' '" + t + "/selection.at-paste' 2>/dev/null\n"
             "[ -f '" + t + "/keys.fail' ] && exit 1\nexit 0\n");
        tool("nemo-speech", "printf '%s\\n' \"nemo-speech $*\" >> '" + t + "/argv.log'\nexit 1\n");
    }
    void reset() {
        for (const auto *f : {"copy.log", "keys.log", "argv.log", "selection", "selection.at-paste",
                              "copy.fail", "paste.stale", "paste.newline", "keys.fail"})
            QFile::remove(path(f));
        installTools();
    }
    QByteArray read(const QString &name) const {
        QFile f(path(name));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    int lines(const QString &name) const { return read(name).count('\n'); }
    void write(const QString &name, const QByteArray &body) const {
        QFile f(path(name));
        if (!f.open(QIODevice::WriteOnly) || f.write(body) != body.size()) qFatal("sandbox: cannot write %s", qPrintable(name));
    }
    // Stops the whole run if a tool could resolve to anything outside the box.
    void guard() const {
        for (const auto *name : {"ydotool", "wl-copy", "wl-paste", "nemo-speech"}) {
            const auto found = QStandardPaths::findExecutable(name);
            if (!found.isEmpty() && !found.startsWith(tools() + '/'))
                qFatal("SAFETY: a real %s would be run (%s)", name, qPrintable(found));
        }
        if (qgetenv("PATH") != tools().toUtf8()) qFatal("SAFETY: PATH is not limited to the fake tools");
        if (qgetenv("QT_QPA_PLATFORM") != "offscreen") qFatal("SAFETY: not offscreen");
    }
private:
    Sandbox() {
        if (!m_dir.isValid()) qFatal("sandbox: no temporary directory");
        const auto t = m_dir.path().toUtf8();
        QDir().mkpath(tools());
        qputenv("PATH", tools().toUtf8());
        qputenv("HOME", t + "/home");
        qputenv("XDG_STATE_HOME", t + "/state");
        qputenv("XDG_CONFIG_HOME", t + "/config");
        qputenv("XDG_DATA_HOME", t + "/data");
        qputenv("XDG_CACHE_HOME", t + "/cache");
        qputenv("XDG_RUNTIME_DIR", t + "/runtime");
        QDir().mkpath(root() + "/runtime");
        QFile::setPermissions(root() + "/runtime", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("QT_QPA_PLATFORM", "offscreen");
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/sayline-test-bus");
        qunsetenv("WAYLAND_DISPLAY");
        qunsetenv("DISPLAY");
        qunsetenv("YDOTOOL_SOCKET");
        qunsetenv("SAYLINE_WORDS");
        qunsetenv("SAYLINE_TERMINAL_CLASSES");
        qputenv("SAYLINE_PORT", "1");
        qputenv("SAYLINE_DESKTOP", "kde");  // tests that mean another desktop say so
        installTools();
        guard();
    }
    void tool(const QString &name, const QString &body) const {
        const auto file = tools() + '/' + name;
        QFile f(file);
        if (!f.open(QIODevice::WriteOnly)) qFatal("sandbox: cannot write %s", qPrintable(file));
        f.write(("#!/bin/sh\n" + body).toUtf8());
        f.close();
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    QTemporaryDir m_dir;
};
